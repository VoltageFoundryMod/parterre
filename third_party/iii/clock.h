#ifndef PICO_WEAVE_CLOCK_H
#define PICO_WEAVE_CLOCK_H

#include "pico/stdlib.h"

// MIDI clock in C: an internal clock that sends steady ticks whatever the
// script is doing, and the tempo of the clock received. See clock.c.

// Adds the "internal" port (receive only: the internal clock's ticks reach
// event_midi from it). Call once, after the device has added its own ports.
extern void clock_init(void);
// Sends the ticks that fell due and hands the script those it hasn't had.
// Main loop.
extern void clock_task(void);

// The internal clock: bpm 20-300 (clamped), its F8 to the ports in mask, or
// to midi_dest's ports at each tick when follow_dest. Changing the tempo
// keeps the phase: the new spacing starts from the next tick.
extern void clock_internal_start(float bpm, uint32_t mask, bool follow_dest);
extern void clock_internal_stop(void);
// Its tempo, or 0 when it's stopped.
extern float clock_internal_bpm(void);
// The port the internal clock's ticks come from, for event_midi.
extern int clock_internal_port(void);

// Every message the script sends (midi_send): a Start (FA) or Continue (FB)
// brings the next tick forward to now, so followers start on it.
extern void clock_sent(uint8_t status);
// Every message received (vm_handle_midi): F8 measures the tempo.
extern void clock_received(uint8_t status, int port);
// The received clock's tempo over the last beat (24 clocks), and its port;
// 0 when none has come in the last second.
extern float clock_received_bpm(int *port);

// Before the Lua state closes: the internal clock stops, its alarm with it.
extern void clock_reset(void);

#endif // PICO_WEAVE_CLOCK_H
