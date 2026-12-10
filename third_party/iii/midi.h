#ifndef PICO_WEAVE_MIDI_H
#define PICO_WEAVE_MIDI_H

#include "pico/stdlib.h"

extern void midi_task();

// MIDI ports. USB is port 0 and always there; a device adds its own (a TRS
// jack, a USB host, BLE) with midi_port_add(). Scripts name them: "usb",
// "trs" ... A port with no tx function only receives (a clock input).
#define MIDI_PORT_USB 0
#define MIDI_PORT_MAX 6
typedef void (*midi_port_tx_t)(uint8_t data1, uint8_t data2, uint8_t data3);
// Returns the new port's index, or -1 when the table is full. name is kept
// as given (a string literal).
extern int midi_port_add(const char *name, midi_port_tx_t tx);
extern int midi_port_count(void);
extern const char *midi_port_name(int port);
extern int midi_port_find(const char *name);  // -1 if there's no such port
extern bool midi_port_sends(int port);        // false for receive-only ports

// A script's message, to every port in mask (bit n = port n). Everything a
// script sends goes through here, so a device can watch its output by
// wrapping this one function.
extern void midi_send(uint32_t mask, uint8_t data1, uint8_t data2, uint8_t data3);
// To the ports a script sends to by default (midi_dest()).
extern void midi_tx(uint8_t data1, uint8_t data2, uint8_t data3);
// To one port, outside midi_send(): for a device's own traffic (MIDI thru).
extern void midi_port_tx(int port, uint8_t data1, uint8_t data2, uint8_t data3);

// The ports midi_tx() sends to: every port that sends, until a script says
// otherwise. Back to all when Lua restarts.
extern uint32_t midi_dest_mask(void);
extern void midi_set_dest_mask(uint32_t mask);
extern uint32_t midi_all_mask(void);

// Incoming messages: whoever delivers one sets midi_rx_port around the
// callback (USB by default), so the script learns where it came from.
typedef void (*midi_rx_callback_t)(uint8_t data1, uint8_t data2, uint8_t data3);
extern void midi_set_rx_callback(midi_rx_callback_t callback);
extern volatile uint8_t midi_rx_port;

// SysEx: a device feeds every byte its port receives (USB's are fed here);
// a whole message, F0 to F7 and at most MIDI_SYSEX_MAX bytes, goes to the
// sysex callback. A longer one is dropped and reported on the serial port.
// Each port's buffer is allocated with its first message, and kept.
#define MIDI_SYSEX_MAX 1024
typedef void (*midi_sysex_callback_t)(int port, const uint8_t *data, uint32_t len);
extern void midi_sysex_rx(int port, uint8_t b);
extern void midi_set_sysex_callback(midi_sysex_callback_t callback);

#endif // PICO_WEAVE_MIDI_H
