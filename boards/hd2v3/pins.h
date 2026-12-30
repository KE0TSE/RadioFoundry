// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#ifndef HD2V3_PINS_H
#define HD2V3_PINS_H

// docs/spec/hardware-hd2v3.md sections 2-5 and 7. Input mapping measured in section 7.9.
// The two TX controls below may only ever be driven low. Never guess a PTT mapping.
enum {
	HD2_RF_SCL = 0x07,
	HD2_RF_SDA = 0x08,
	HD2_BACKLIGHT_PIN = 0x0F,
	HD2_BACKLIGHT_PWM = 0,
	HD2_BATTERY_ADC = 2,
	HD2_FLASH_CS = 0x12,
	HD2_OUTPUT_SELECT = 0x22, // 1 = built-in speaker, 0 = accessory
	HD2_PA_EN = 0x23,
	HD2_RX_EN = 0x24,
	HD2_ENCODER_B = 0x25, // B changes first on a right click
	HD2_ENCODER_A = 0x26,
	HD2_TOP = 0x27,
	HD2_BT_POWER = 0x28, // 1 = on
	HD2_SIDE_UPPER = 0x29,
	HD2_SPEAKER_AMP = 0x2A, // built-in speaker, 0 = on
	HD2_PTT = 0x2B,
	HD2_POWER_SENSE = 0x2C,
	HD2_POWER_HOLD = 0x2D,
	HD2_ACCESSORY_AMP = 0x2E, // 0 = on
	HD2_GPS_POWER = 0x2F, // 1 = on
	HD2_ACCESSORY_DETECT = 0x30, // input, 1 = nothing detected
	HD2_FM_AUDIO = 0x31, // 1 = RF chip's analog audio, 0 = codec
	HD2_UHF = 0x33,
	HD2_FM_RADIO = 0x34, // broadcast FM receiver, low for FM sound
	HD2_AUDIO_IDLE = 0x35, // function unknown, low as stock
	HD2_TX_ON = 0x36,
	HD2_BT_SPEAKER = 0x38, // sound to the Bluetooth module, 1 = on
	HD2_BT_STATUS = 0x39, // input, 1 = a headset is connected
	HD2_BT_MIC = 0x3A, // the module's microphone side, kept low
	HD2_BT_KEY = 0x3B, // the module's key, 1 = pressed
	HD2_PTC0 = 0x40,
	HD2_LCD_RESET = 0x42,
	HD2_KEY_COL_FIRST = 0x47,
	HD2_SIDE_LOWER = HD2_KEY_COL_FIRST, // active low only with rows high
	HD2_KEY_ROW_FIRST = 0x4B
};
#endif
