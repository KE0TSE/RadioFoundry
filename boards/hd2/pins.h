// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
#ifndef HD2_PINS_H
#define HD2_PINS_H

// Active-low keys on GPIOB, numbered in the HR_C7000 platform's pin scheme.
#define HD2_PIN_SK1 41u	// PTB9
#define HD2_PIN_PTT 43u	// PTB11
#define HD2_UPDATE_MASK ((1u << (HD2_PIN_SK1 - 32u)) | (1u << (HD2_PIN_PTT - 32u)))

#endif
