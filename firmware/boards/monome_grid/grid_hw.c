// grid_hw.h for monome's iii grids (board.h): the key scan and LED drivers of
// tehn's iii-grid-2022/-one/-zero, fitted to our core 1 loop, plus the
// family's Lua calls pt_key_adc() and pt_grid_stats().

#include <string.h>

#include "grid_hw.h"
#include "hardware/adc.h"
#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "hardware/irq.h"
#include "lua.h"
#include "pico/time.h"
#include "serial.h"

//------------------------------------------------------------------------
// Keys
//
// GPIO16-21 select one position of an 8x8 quadrant (bits 0-2 = y, 3-5 = x)
// and ADC input n (GPIO26 + n) reads quadrant n: x + 8 for odd n, y + 8 for
// n >= 2. The 16x8 grids have two quadrants, the zero four. The ADC runs free
// in round robin, one conversion every ~200 us as on stock, which gives the
// mux that long to settle; its FIFO interrupt (on core 1, from RAM) reads each
// sample and moves the mux on after the last input.

#define PIN_MUX0 16
#define PIN_ADC0 26
#define QUADS (OG_KEY_COUNT / 64)
#define KEY_LO 0xd00  // pressed below this
#define KEY_HI 0xf00  // released above (hysteresis in between)
#define ADC_CLKDIV 10000.0f
#define MUX_SETTLE_US 200  // for one-off reads, about what the scan allows

static volatile bool key_down[OG_KEY_COUNT];
static volatile uint16_t key_adc[OG_KEY_COUNT];  // last reading, for pt_key_adc()
static uint8_t scan_x, scan_y;
static bool scanning = false;

static volatile uint32_t full_scans, skipped_samples;

// Key events, from the interrupt to og_hw_scan() (both on core 1).
#define EVENT_RING 64  // power of 2
static volatile struct {
  uint8_t index;
  uint8_t z;
} events[EVENT_RING];
static volatile uint8_t event_head, event_tail;

static void set_mux(uint8_t x, uint8_t y) {
  gpio_put_masked(0x3Fu << PIN_MUX0, (uint32_t)((x << 3) | y) << PIN_MUX0);
}

static void __not_in_flash_func(adc_irq)(void) {
  const bool overflow = adc_hw->fcs & ADC_FCS_OVER_BITS;
  const uint level = adc_fifo_get_level();
  uint16_t result = 0;
  while (!adc_fifo_is_empty()) result = adc_fifo_get();
  // A late interrupt (core 1 locked out by a flash write) finds several
  // samples, or a full FIFO that dropped some; then which input the last one
  // came from is unknown. Skip it and read this mux position again.
  if (overflow || level != 1) {
    if (overflow) adc_hw->fcs |= ADC_FCS_OVER_BITS;  // write 1 to clear
    skipped_samples++;
    return;
  }
  // The round robin has already moved on to the next input (stock relies on
  // this too: "somehow the roundrobin loses track" otherwise).
  const uint input = (adc_get_selected_input() + QUADS - 1) % QUADS;
  const uint8_t x = (uint8_t)(scan_x + (input & 1) * 8);
  const uint8_t y = (uint8_t)(scan_y + (input >> 1) * 8);
  const uint8_t i = (uint8_t)(y * OG_GRID_W + x);
  key_adc[i] = result;
  int8_t z = -1;
  if (!key_down[i] && result < KEY_LO) z = 1;
  if (key_down[i] && result > KEY_HI) z = 0;
  if (z >= 0) {
    key_down[i] = z;
    const uint8_t next = (uint8_t)((event_head + 1) & (EVENT_RING - 1));
    if (next != event_tail) {  // full: drop, like stock
      events[event_head].index = i;
      events[event_head].z = (uint8_t)z;
      event_head = next;
    }
  }
  if (input != QUADS - 1) return;
  scan_x = (scan_x + 1) & 7;
  if (scan_x == 0) {
    scan_y = (scan_y + 1) & 7;
    if (scan_y == 0) full_scans++;
  }
  set_mux(scan_x, scan_y);
}

static void keys_init(void) {
  for (uint i = 0; i < 6; i++) {
    gpio_init(PIN_MUX0 + i);
    gpio_set_dir(PIN_MUX0 + i, GPIO_OUT);
  }
  set_mux(0, 0);
  adc_init();
  // As stock: the 16x8 grids set up both pins, the zero only GPIO26.
  adc_gpio_init(PIN_ADC0);
#if QUADS == 2
  adc_gpio_init(PIN_ADC0 + 1);
#endif
}

// On core 1 (the first og_hw_scan), so the interrupt runs there.
static void scan_start(void) {
  memset((void *)key_down, 0, sizeof(key_down));
  scan_x = scan_y = 0;
  set_mux(0, 0);
  adc_select_input(0);
  adc_set_round_robin((1u << QUADS) - 1);
  adc_fifo_setup(true, false, 1, false, false);
  adc_set_clkdiv(ADC_CLKDIV);
  adc_irq_set_enabled(true);
  irq_set_exclusive_handler(ADC_IRQ_FIFO, adc_irq);
  irq_set_enabled(ADC_IRQ_FIFO, true);
  adc_run(true);
  scanning = true;
}

bool og_hw_read_key_raw(uint8_t x, uint8_t y, bool *pressed) {
  if (scanning || x >= OG_GRID_W || y >= OG_GRID_H) return false;
  set_mux(x & 7, y & 7);
  adc_select_input((uint)((x >> 3) + (y >> 3) * 2));
  busy_wait_us_32(MUX_SETTLE_US);
  *pressed = adc_read() < KEY_LO;
  return true;
}

void og_hw_scan(og_key_cb_t cb) {
  if (!scanning) scan_start();
  while (event_tail != event_head) {
    const uint8_t i = events[event_tail].index;
    const uint8_t z = events[event_tail].z;
    event_tail = (uint8_t)((event_tail + 1) & (EVENT_RING - 1));
    cb(i % OG_GRID_W, i / OG_GRID_W, z);
  }
}

//------------------------------------------------------------------------
// LEDs
//
// I2C0 at 400 kHz on GPIO0/1; GPIO2 takes the 2022's driver out of shutdown
// (all three set it). The drivers keep their power, and their last frame,
// while the RP2040 resets: grid.c blanks them first (og_grid_park), and the
// bus is cleared at boot in case a reset caught one in mid-transfer.

#define PIN_SDA 0
#define PIN_SCL 1
#define PIN_SD 2
#define LED_I2C i2c0
#define LED_TIMEOUT_US 10000  // a 129-byte write takes ~3 ms at 400 kHz

static bool present = false;
static volatile bool resync = false;  // a write failed: send the next frame regardless
static volatile uint32_t led_writes, led_failures;
static uint8_t frame_buf[1 + 128];  // register address + one driver's 128 LEDs

static bool i2c_send(uint8_t addr, const uint8_t *data, size_t len) {
  return i2c_write_timeout_us(LED_I2C, addr, data, len, false, LED_TIMEOUT_US) == (int)len;
}

static bool write_pair(uint8_t addr, uint8_t reg, uint8_t value) {
  const uint8_t d[2] = {reg, value};
  return i2c_send(addr, d, 2);
}

#if defined(OG_LED_IS31FL3731)

#define IS31_ADDR 0x74
#define IS31_PWM 0x24

// for m=0,15 do for i=0,15 do print(math.floor(((i/15)*(i/15))*(m*16+15))) end end
// with stock's edits: level 1 is at least 3, the driver ghosts below that.
static const uint8_t GAMMA[16][16] = {
    {0, 3, 3, 3, 3, 4, 4, 4, 5, 5, 6, 8, 9, 11, 13, 15},
    {0, 3, 3, 3, 4, 4, 5, 6, 8, 11, 13, 16, 19, 23, 27, 31},
    {0, 3, 3, 4, 4, 5, 7, 10, 13, 16, 20, 25, 30, 35, 40, 47},
    {0, 3, 3, 4, 5, 7, 10, 13, 17, 22, 28, 33, 40, 47, 54, 63},
    {0, 3, 4, 5, 5, 8, 12, 17, 22, 28, 35, 42, 50, 59, 68, 79},
    {0, 3, 4, 5, 6, 10, 15, 20, 27, 34, 42, 51, 60, 71, 82, 95},
    {0, 3, 4, 6, 7, 12, 17, 24, 31, 39, 49, 59, 71, 83, 96, 111},
    {0, 3, 4, 6, 9, 14, 20, 27, 36, 45, 56, 68, 81, 95, 110, 127},
    {0, 3, 5, 7, 10, 15, 22, 31, 40, 51, 63, 76, 91, 107, 124, 143},
    {0, 3, 5, 8, 11, 17, 25, 34, 45, 57, 70, 85, 101, 119, 138, 159},
    {0, 3, 6, 9, 12, 19, 28, 38, 49, 63, 77, 94, 112, 131, 152, 175},
    {0, 3, 6, 9, 13, 21, 30, 41, 54, 68, 84, 102, 122, 143, 166, 191},
    {0, 3, 6, 10, 14, 23, 33, 45, 58, 74, 92, 111, 132, 155, 180, 207},
    {0, 3, 6, 11, 15, 24, 35, 48, 63, 80, 99, 119, 142, 167, 194, 223},
    {0, 3, 7, 11, 16, 26, 38, 52, 67, 86, 106, 128, 152, 179, 208, 239},
    {0, 3, 5, 12, 18, 28, 40, 55, 72, 91, 113, 137, 163, 191, 222, 255},
};

static bool leds_init(void) {
  bool ok = write_pair(IS31_ADDR, 0xFD, 11);  // function page
  ok = ok && write_pair(IS31_ADDR, 0, 0);     // picture mode
  ok = ok && write_pair(IS31_ADDR, 1, 0);     // frame 1
  ok = ok && write_pair(IS31_ADDR, 6, 1);     // audio sync off
  ok = ok && write_pair(IS31_ADDR, 0xFD, 0);  // frame 1's page
  // LED control: the first 8 rows (2 bytes each) on, the ninth isn't connected
  uint8_t enable[1 + 18] = {0x00};
  memset(&enable[1], 0xFF, 16);
  ok = ok && i2c_send(IS31_ADDR, enable, sizeof(enable));
  frame_buf[0] = IS31_PWM;
  memset(&frame_buf[1], 0, 128);
  ok = ok && i2c_send(IS31_ADDR, frame_buf, sizeof(frame_buf));
  ok = ok && write_pair(IS31_ADDR, 0xFD, 11);
  ok = ok && write_pair(IS31_ADDR, 0x0A, 1);  // out of shutdown
  ok = ok && write_pair(IS31_ADDR, 0xFD, 0);
  return ok;
}

static bool leds_write(const uint8_t *levels, uint8_t intensity) {
  frame_buf[0] = IS31_PWM;
  for (int i = 0; i < 128; i++) frame_buf[1 + i] = GAMMA[intensity][levels[i]];
  return i2c_send(IS31_ADDR, frame_buf, sizeof(frame_buf));
}

#else  // IS31FL3729: one per 16x8 block

static const uint8_t IS31_ADDRS[] = OG_LED_IS31FL3729_ADDRS;
#define IS31_COUNT (sizeof(IS31_ADDRS) / sizeof(IS31_ADDRS[0]))
#define IS31_PWM 0x01
_Static_assert(IS31_COUNT * 128 == OG_KEY_COUNT, "one IS31FL3729 per 16x8 block");

// Global current per intensity, and PWM per level (stock's tables).
static const uint8_t IGAMMA[16] = {12, 15, 19, 22, 26, 29, 33, 36, 40, 43, 47, 50, 54, 57, 61, 65};
static const uint8_t MGAMMA[16] = {0,  3,  6,   12,  19,  28,  40,  55,
                                   72, 91, 113, 137, 163, 191, 222, 255};

static bool leds_init(void) {
  bool ok = true;
  for (unsigned c = 0; c < IS31_COUNT; c++) {
    const uint8_t a = IS31_ADDRS[c];
    ok = write_pair(a, 0xA0, 0x11) && ok;  // 8x16, out of shutdown
    ok = write_pair(a, 0xA1, 0x40) && ok;  // global current
    ok = write_pair(a, 0xB2, 0x02) && ok;  // PWM frequency
    ok = write_pair(a, 0xB0, 0x91) && ok;  // pull-up/down resistors
    for (uint8_t i = 0; i < 16; i++) ok = write_pair(a, (uint8_t)(0x90 + i), 0xFF) && ok;
    frame_buf[0] = IS31_PWM;
    memset(&frame_buf[1], 0, 128);
    ok = i2c_send(a, frame_buf, sizeof(frame_buf)) && ok;
  }
  return ok;
}

static bool leds_write(const uint8_t *levels, uint8_t intensity) {
  bool ok = true;
  for (unsigned c = 0; c < IS31_COUNT; c++) {
    const uint8_t a = IS31_ADDRS[c];
    ok = write_pair(a, 0xA1, IGAMMA[intensity]) && ok;
    frame_buf[0] = IS31_PWM;
    for (unsigned i = 0; i < 128; i++) frame_buf[1 + i] = MGAMMA[levels[c * 128 + i]];
    ok = i2c_send(a, frame_buf, sizeof(frame_buf)) && ok;
  }
  return ok;
}

#endif

// The I2C spec's bus clear: clocks until SDA is let go, then a STOP (as
// boards/open_grid/keypad.c does for the keypads).
static void bus_clear(void) {
  gpio_init(PIN_SDA);
  gpio_init(PIN_SCL);
  gpio_pull_up(PIN_SDA);
  gpio_pull_up(PIN_SCL);
  gpio_put(PIN_SDA, 0);  // as outputs they pull low; as inputs the pull-ups raise them
  gpio_put(PIN_SCL, 0);
  busy_wait_us_32(5);
  for (int i = 0; i < 9 && !gpio_get(PIN_SDA); i++) {
    gpio_set_dir(PIN_SCL, GPIO_OUT);
    busy_wait_us_32(5);
    gpio_set_dir(PIN_SCL, GPIO_IN);
    busy_wait_us_32(5);
  }
  gpio_set_dir(PIN_SCL, GPIO_OUT);
  busy_wait_us_32(5);
  gpio_set_dir(PIN_SDA, GPIO_OUT);
  busy_wait_us_32(5);
  gpio_set_dir(PIN_SCL, GPIO_IN);
  busy_wait_us_32(5);
  gpio_set_dir(PIN_SDA, GPIO_IN);
  busy_wait_us_32(5);
}

//------------------------------------------------------------------------
// grid_hw.h

void og_hw_init(void) {
  gpio_init(PIN_SD);
  gpio_set_dir(PIN_SD, GPIO_OUT);
  gpio_put(PIN_SD, 1);
  bus_clear();
  i2c_init(LED_I2C, OG_I2C_HZ);
  gpio_set_function(PIN_SDA, GPIO_FUNC_I2C);
  gpio_set_function(PIN_SCL, GPIO_FUNC_I2C);
  gpio_pull_up(PIN_SDA);
  gpio_pull_up(PIN_SCL);
  present = leds_init();
  keys_init();
}

// The drivers answer right away; nothing to wait for.
bool og_hw_wait_ready(uint32_t timeout_ms) {
  (void)timeout_ms;
  return present;
}

bool og_hw_present(void) { return present; }

void og_hw_write_leds(const uint8_t *levels, uint8_t intensity) {
  if (!present) return;
  led_writes++;
  const bool ok = leds_write(levels, intensity > 15 ? 15 : intensity);
  if (!ok) led_failures++;
  resync = !ok;
}

bool og_hw_needs_led_sync(void) { return resync; }

//------------------------------------------------------------------------
// Lua

// pt_key_adc(x, y): the key's last ADC reading (1-based; 0-4095, below 0xd00
// counts as pressed, above 0xf00 as released). For checking a grid's keys.
int og_l_key_adc(lua_State *l) {
  const int x = (int)lua_tointeger(l, 1) - 1;
  const int y = (int)lua_tointeger(l, 2) - 1;
  if (x < 0 || y < 0 || x >= OG_GRID_W || y >= OG_GRID_H) return 0;
  lua_pushinteger(l, key_adc[y * OG_GRID_W + x]);
  return 1;
}

// pt_grid_stats(reset): prints and returns full key scans per second, samples
// skipped (late interrupts), LED writes, failed LED writes.
// pt_grid_stats(true) prints, then starts counting again.
int og_l_grid_stats(lua_State *l) {
  static uint32_t since_us;
  const uint32_t now = time_us_32();
  const uint32_t elapsed_ms = (now - since_us) / 1000;
  const uint32_t scans_per_s =
      elapsed_ms ? (uint32_t)((uint64_t)full_scans * 1000 / elapsed_ms) : 0;
  serial("keys %lu scans/s, %lu samples skipped; leds %lu writes, %lu failed; over %lu s\r\n",
         (unsigned long)scans_per_s, (unsigned long)skipped_samples, (unsigned long)led_writes,
         (unsigned long)led_failures, (unsigned long)(elapsed_ms / 1000));
  lua_pushinteger(l, scans_per_s);
  lua_pushinteger(l, skipped_samples);
  lua_pushinteger(l, led_writes);
  lua_pushinteger(l, led_failures);
  if (lua_toboolean(l, 1)) {
    full_scans = skipped_samples = led_writes = led_failures = 0;
    since_us = now;
  }
  return 4;
}
