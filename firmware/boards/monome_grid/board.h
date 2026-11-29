#pragma once

// The monome_grid family: monome's own iii grids (grid 2022, grid one, grid
// zero), an unofficial port. The hardware code follows tehn's iii-grid-2022,
// iii-grid-one and iii-grid-zero (codeberg.org/tehn, GPL-3.0, v1.1.3): keys
// through a 6-bit mux into the ADC, LEDs on ISSI matrix drivers over I2C.
// monome's own UF2s stay the way back. What a family's board.h provides:
// src/grid_hw.h.

#define OG_GRID_W 16

#if defined(OG_BOARD_GRID_2022)
#define OG_BOARD_NAME "grid_2022"
#define OG_GRID_H 8
// One IS31FL3731; it has no global current, so intensity goes through a gamma table.
#define OG_LED_IS31FL3731 1
#define OG_DEVICE_ID "grid"
#define OG_SERIAL_ID "monome one"

#elif defined(OG_BOARD_GRID_ONE)
#define OG_BOARD_NAME "grid_one"
#define OG_GRID_H 8
// One IS31FL3729 per 16x8 half; intensity is its global current.
#define OG_LED_IS31FL3729_ADDRS {0x34}
#define OG_DEVICE_ID "grid one"
#define OG_SERIAL_ID "monome one"

#elif defined(OG_BOARD_GRID_ZERO)
#define OG_BOARD_NAME "grid_zero"
#define OG_GRID_H 16
#define OG_LED_IS31FL3729_ADDRS {0x34, 0x37}  // rows 0-7, rows 8-15
#define OG_DEVICE_ID "grid zero"
#define OG_SERIAL_ID "monome zero"

#else
#error "no board selected: configure with -DPT_BOARD=grid_2022, grid_one or grid_zero"
#endif

// No status LED, and the BOOT button is inside the case: skip the clean-boot
// window at power-up (main.c), it would only delay the boot. Clean boot here
// is the mode key, as on stock: hold it in serial mode to come back to iii
// with init.lua skipped.
#define OG_BOOT_WINDOW_MS 0

// The family's own Lua calls (grid_hw.c), added to the device library.
struct lua_State;
int og_l_key_adc(struct lua_State *l);
int og_l_grid_stats(struct lua_State *l);
#define OG_BOARD_LUA_FUNCS {"pt_key_adc", og_l_key_adc}, {"pt_grid_stats", og_l_grid_stats},
#define OG_BOARD_HELP                                                    \
  "  pt_key_adc(x,y)  last ADC reading of a key (0-4095, pressed low)\n" \
  "  pt_grid_stats(reset)  key scans/s, skipped samples, LED writes\n"

#ifndef OG_I2C_HZ
#define OG_I2C_HZ 400000
#endif
