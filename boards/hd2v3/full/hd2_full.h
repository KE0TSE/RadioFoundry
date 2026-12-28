// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Between the full image's board files. The files next door (pins.h, hd2v3.h, rf_link.h) are shared with the RAM tests.
#ifndef HD2_FULL_H
#define HD2_FULL_H
#include <stdbool.h>
#include <stdint.h>
#include "hal_audio.h"
#include "hal_display.h"
#include "hal_input.h"
#include "hal_power.h"
#include "hal_radio.h"
#include "hal_traits.h"
#include "hal_vocoder.h"
#include "config.h"
#include "modem/hrc7000/hrc7000.h"

// Bits of hd2_input.scan(): the matrix positions in hd2_key_name's order, then the keys with a pin of their own.
enum {
	KEY_1, KEY_2, KEY_3, KEY_STAR, KEY_4, KEY_5, KEY_6, KEY_0,
	KEY_7, KEY_8, KEY_9, KEY_HASH, KEY_MENU, KEY_UP, KEY_DOWN, KEY_EXIT,
	KEY_PTT, KEY_SK1, KEY_SK2, KEY_TOP,
	KEY_COUNT
};

extern const hal_display_t hd2_full_display;
extern const hal_input_t hd2_input;
extern const hal_power_t hd2_power;
extern const hal_radio_t hd2_radio;

// The LCD data lines are also the keypad's. Whoever holds the lock owns them, and leaves them to the LCD controller.
void hd2_lcdbus_lock(void);
void hd2_lcdbus_unlock(void);
// With the lock: the data lines as GPIOs, rows high and columns in, or back with the LCD controller.
void hd2_keypad_lines(bool gpio);
// Send again what a press of the lower side key, which holds LCD data line 0 low, spoiled. From the key scan.
void hd2_display_repair(void);

// The modem, for the beeps and DMR (dmr_full.c). Its set-up runs once, before anything else here uses it.
void hd2_modem_init(void);
extern hrc7000_t hd2_modem;

// DMR receive (dmr_full.c). Radio task only, but for the diagnostics
void hd2_dmr_enter(void);
void hd2_dmr_leave(void);
void hd2_dmr_watch(void);	// keeps the widest AF swing, every 20 ms in DMR
bool hd2_diag_line(uint8_t i, char *buf, uint8_t len);
void hd2_diag_reset(void);
void hd2_radio_diag(uint8_t *signal, uint8_t *noise, uint16_t *faults);	// the last reading, RF bus faults so far

// The speaker: FM sound, or beeps and DMR voice from the codec (audio_full.c; tone_full.c without DMR). Radio task only.
void hd2_audio_init(void);
void hd2_audio(bool on);	// FM sound wanted
uint8_t hd2_audio_poll(void);	// open and close what is due, follow the accessory pin. Milliseconds to the next call
void hd2_audio_mode(bool dmr);
void hd2_audio_cut(void);	// silent now, and what is playing stays so
void hd2_tone(uint16_t hz, uint8_t level);	// tone_full.c only
extern const hal_audio_t hd2_pcm;		// audio_full.c only
extern const hal_vocoder_t hd2_vocoder;		// decodes, never encodes (dmr_full.c)
#endif
