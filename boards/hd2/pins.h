// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 jonmead
#ifndef HD2_PINS_H
#define HD2_PINS_H

// Viewed from above, clockwise crosses PTB5 first from 00. PTB6 is the high bit.
#define HD2_PIN_ENC_A 38u	// PTB6
#define HD2_PIN_ENC_B 37u	// PTB5

// Active-low keys on GPIOB, numbered in the HR_C7000 platform's pin scheme.
#define HD2_PIN_SWITCH 44u	// PTB12: high at the OFF detent
#define HD2_PIN_HOLD 45u	// PTB13: only output inherited high from the GPS V2 loader
#define HD2_PIN_SK1 41u	// PTB9
#define HD2_PIN_PTT 43u	// PTB11
#define HD2_UPDATE_MASK ((1u << (HD2_PIN_SK1 - 32u)) | (1u << (HD2_PIN_PTT - 32u)))

#endif
