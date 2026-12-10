// MIDI clock in C.
//
// The internal clock sends F8 (24 a beat) to the ports a script chose, on
// a timeline kept in C: each tick's time is the last one's plus the period,
// so the tempo holds however late a tick goes out. The ticks go out from
// the main loop when it is free; while Lua runs, a hardware alarm at each
// tick's time sets a Lua count hook (lua_sethook may be called from an
// interrupt, as lua.c's Ctrl-C handler does), so the tick goes out at the
// script's next instruction, not when its callback ends. Only a long call
// into C (a flash write) holds it up. The script gets each tick afterwards,
// in event_midi as an F8 from the port "internal", every one of them, so
// it counts them as it counts a clock received.
//
// A Start or Continue the script sends brings the next tick forward to
// now: followers start on the first F8 after it, and so does the script.
//
// The clock received (F8 from any port) is measured over the last beat for
// clock_bpm().

#include "clock.h"

#include "lua.h"
#include "pico/time.h"

#include "midi.h"
#include "vm.h"

#define MIDI_CLOCK 0xf8
#define MIDI_START 0xfa
#define MIDI_CONTINUE 0xfb

#define BPM_MIN 20.0f
#define BPM_MAX 300.0f
// further behind than this (the script held the loop in a long call into C)
// the clock starts afresh from now instead of sending the ticks it missed
#define CATCHUP_US 1000000u
// ticks the script hasn't had yet, at most (a script too slow for its clock
// drops the oldest rather than fall further behind)
#define OWED_MAX 96u

// times are in µs × 256, so the period keeps its fraction of a µs
static volatile bool running = false;
static uint64_t next_q8 = 0;
static uint64_t period_q8 = 0;
static float bpm_set = 0.0f;
static uint32_t tx_mask = 0;
static bool tx_follow_dest = true;
static uint32_t owed = 0;
static alarm_id_t alarm = 0;
static int internal_port = -1;

// the clock received: times of its last RX_SPAN + 1 ticks, a ring
#define RX_SPAN 24
#define RX_MIN 6         // intervals needed for a tempo
#define RX_TIMEOUT_US 1000000u
static uint64_t rx_times[RX_SPAN + 1];
static uint32_t rx_count = 0;
static int rx_port = -1;

void clock_init(void) {
  if (internal_port < 0) internal_port = midi_port_add("internal", NULL);
}

int clock_internal_port(void) { return internal_port; }

static void send_due(void);

static void hook(lua_State *l, lua_Debug *ar) {
  (void)ar;
  lua_sethook(l, NULL, 0, 0);
  send_due();
}

// interrupt: a tick is due; Lua sends it at its next instruction
static int64_t on_alarm(alarm_id_t id, void *user) {
  (void)id;
  (void)user;
  alarm = 0;
  if (running && L != NULL) lua_sethook(L, hook, LUA_MASKCOUNT, 1);
  return 0;
}

static void arm(void) {
  if (alarm > 0) cancel_alarm(alarm);
  alarm = 0;
  if (!running) return;
  // fire_if_past: a time already gone calls on_alarm now
  const alarm_id_t id = add_alarm_at(from_us_since_boot(next_q8 >> 8), on_alarm, NULL, true);
  if (id > 0) alarm = id;  // none free: the main loop still sends on time when it can
}

static void send_due(void) {
  if (!running) return;
  const uint64_t now_q8 = time_us_64() << 8;
  if (now_q8 < next_q8) return;
  if (now_q8 - next_q8 > ((uint64_t)CATCHUP_US << 8)) next_q8 = now_q8;
  while (now_q8 >= next_q8) {
    midi_send(tx_follow_dest ? midi_dest_mask() : tx_mask, MIDI_CLOCK, 0, 0);
    if (owed < OWED_MAX) owed++;
    next_q8 += period_q8;
  }
  arm();
}

void clock_task(void) {
  send_due();
  // the ticks sent so far, to the script; more may come while it runs
  for (uint32_t n = owed; n > 0 && owed > 0; n--) {
    owed--;
    vm_handle_clock_tick();
  }
}

static float clamp_bpm(float bpm) {
  return bpm < BPM_MIN ? BPM_MIN : bpm > BPM_MAX ? BPM_MAX : bpm;
}

void clock_internal_start(float bpm, uint32_t mask, bool follow_dest) {
  bpm_set = clamp_bpm(bpm);
  // a beat is 60 s / bpm, a tick a 24th of it: 2.5e6 µs / bpm
  period_q8 = (uint64_t)(2500000.0 * 256.0 / (double)bpm_set);
  tx_mask = mask;
  tx_follow_dest = follow_dest;
  if (!running) {
    owed = 0;
    next_q8 = time_us_64() << 8;  // the first tick now
    running = true;
  }
  arm();
}

void clock_internal_stop(void) {
  running = false;
  arm();  // cancels it
  owed = 0;
  bpm_set = 0.0f;
}

float clock_internal_bpm(void) { return running ? bpm_set : 0.0f; }

void clock_sent(uint8_t status) {
  if (!running || (status != MIDI_START && status != MIDI_CONTINUE)) return;
  next_q8 = time_us_64() << 8;
  arm();
}

void clock_received(uint8_t status, int port) {
  if (status != MIDI_CLOCK) return;
  const uint64_t now = time_us_64();
  // another source, or the first tick after a pause: measure afresh
  if (port != rx_port || (rx_count > 0 && now - rx_times[(rx_count - 1) % (RX_SPAN + 1)] > RX_TIMEOUT_US)) {
    rx_port = port;
    rx_count = 0;
  }
  rx_times[rx_count++ % (RX_SPAN + 1)] = now;
}

float clock_received_bpm(int *port) {
  if (port) *port = rx_port;
  if (rx_count < RX_MIN + 1) return 0.0f;
  const uint32_t span = rx_count - 1 < RX_SPAN ? rx_count - 1 : RX_SPAN;
  const uint64_t newest = rx_times[(rx_count - 1) % (RX_SPAN + 1)];
  const uint64_t oldest = rx_times[(rx_count - 1 - span) % (RX_SPAN + 1)];
  if (time_us_64() - newest > RX_TIMEOUT_US || newest <= oldest) return 0.0f;
  // span ticks took newest - oldest µs; 24 ticks a beat
  return (float)(2500000.0 * (double)span / (double)(newest - oldest));
}

void clock_reset(void) {
  clock_internal_stop();
  rx_count = 0;
}
