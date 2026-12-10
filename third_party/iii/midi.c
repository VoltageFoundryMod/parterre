#include <string.h>

#include "tusb.h"

#include "midi.h"
#include "serial.h"

void midi_rx_noop(uint8_t data1, uint8_t data2, uint8_t data3) {
  (void)data1;
  (void)data2;
  (void)data3;
}
static midi_rx_callback_t rx_callback = &midi_rx_noop;

volatile uint8_t midi_rx_port = MIDI_PORT_USB;

void midi_task() {
  uint8_t packet[4];
  while (tud_midi_available()) {
    tud_midi_packet_read(packet);
#if 0
        rx_callback(packet[0] & 0xf, packet[0] & 0xf0, packet[1], packet[2]);
#else
    // is this expected? or are we off by 1B?
    rx_callback(packet[1], packet[2], packet[3]);
#endif
  }
}

// midi_tx() always takes 3 bytes, so shorter messages come padded with
// zeros (a clock is F8 00 00, a program change C0 05 00). The stream
// parser would send each padding byte as a stray one-byte packet, which a
// host can read as data under running status, so only the bytes that
// belong to a message are written; sysex passes through until F7.
static uint8_t tx_data_left = 0;  // data bytes the current message still has
static bool tx_in_sysex = false;

static uint8_t tx_data_len(uint8_t status) {
  switch (status & 0xf0) {
    case 0xc0:
    case 0xd0: return 1;
    case 0xf0:
      if (status == 0xf2) return 2;                    // song position
      if (status == 0xf1 || status == 0xf3) return 1;  // time code, song select
      return 0;
    default: return 2;
  }
}

static bool tx_keep(uint8_t b) {
  if (b >= 0xf8) return true;  // real time: anywhere, even inside a message
  if (b >= 0x80) {
    if (b == 0xf7 && !tx_in_sysex) return false;  // a stray end of sysex
    tx_in_sysex = b == 0xf0;  // any other status byte ends a sysex too
    tx_data_left = tx_data_len(b);
    return true;
  }
  if (tx_in_sysex) return true;
  if (tx_data_left > 0) {
    tx_data_left--;
    return true;
  }
  return false;  // padding, or data without a status byte
}

static void usb_tx(uint8_t data1, uint8_t data2, uint8_t data3) {
  //-- stream interface does more work - buffering on cable streams, sysex
  //filter, etc
  static const uint8_t cable_number = 0;
  const uint8_t in[3] = {data1, data2, data3};
  uint8_t packet[3];
  uint32_t n = 0;
  for (int i = 0; i < 3; i++) {
    if (tx_keep(in[i])) packet[n++] = in[i];
  }
  if (n > 0) tud_midi_stream_write(cable_number, packet, n);
}

// ports: USB first, then the device's
static struct {
  const char *name;
  midi_port_tx_t tx;
} ports[MIDI_PORT_MAX] = {{"usb", usb_tx}};
static int port_count = 1;
static uint32_t dest_mask = 1;  // USB, plus each sending port as it's added

int midi_port_add(const char *name, midi_port_tx_t tx) {
  if (port_count >= MIDI_PORT_MAX || name == NULL) return -1;
  const int n = port_count++;
  ports[n].name = name;
  ports[n].tx = tx;
  if (tx) dest_mask |= 1u << n;
  return n;
}

int midi_port_count(void) { return port_count; }

const char *midi_port_name(int port) {
  return port >= 0 && port < port_count ? ports[port].name : NULL;
}

int midi_port_find(const char *name) {
  for (int n = 0; name && n < port_count; n++) {
    if (strcmp(ports[n].name, name) == 0) return n;
  }
  return -1;
}

bool midi_port_sends(int port) { return port >= 0 && port < port_count && ports[port].tx; }

uint32_t midi_all_mask(void) {
  uint32_t mask = 0;
  for (int n = 0; n < port_count; n++) {
    if (ports[n].tx) mask |= 1u << n;
  }
  return mask;
}

uint32_t midi_dest_mask(void) { return dest_mask; }

void midi_set_dest_mask(uint32_t mask) { dest_mask = mask & midi_all_mask(); }

void midi_port_tx(int port, uint8_t data1, uint8_t data2, uint8_t data3) {
  if (midi_port_sends(port)) ports[port].tx(data1, data2, data3);
}

void midi_send(uint32_t mask, uint8_t data1, uint8_t data2, uint8_t data3) {
  for (int n = 0; n < port_count; n++) {
    if (mask & (1u << n)) midi_port_tx(n, data1, data2, data3);
  }
}

void midi_tx(uint8_t data1, uint8_t data2, uint8_t data3) {
  midi_send(dest_mask, data1, data2, data3);
}

void midi_set_rx_callback(midi_rx_callback_t callback) {
  rx_callback = callback;
}
