// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#ifndef HD2V3_PINS_H
#define HD2V3_PINS_H

// V3.1.9 draft, docs/spec/hardware-hd2v3.md sections 2-4. No board measurements yet.
// Only the two TX controls below may be forced, and only low. Never guess a PTT mapping.
enum {
	HD2_RF_SCL = 0x07,
	HD2_RF_SDA = 0x08,
	HD2_FLASH_CS = 0x12,
	HD2_PA_EN = 0x23,
	HD2_RX_EN = 0x24,
	HD2_ENCODER_A = 0x25,
	HD2_ENCODER_B = 0x26,
	HD2_DIRECT_0 = 0x27,
	HD2_DIRECT_1 = 0x29,
	HD2_DIRECT_2 = 0x2B,
	HD2_UHF = 0x33,
	HD2_TX_ON = 0x36,
	HD2_LCD_RESET = 0x42
};
#endif
