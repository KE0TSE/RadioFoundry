// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Forced into every file of the full image's host test: the register map on plain memory, no interrupts to mask.
#ifndef HD2_FULL_HOST_H
#define HD2_FULL_HOST_H
#include "platform.h"
// Functions, since the PCM stream takes their address. The real ones, C-SKY instructions, stay unused
static inline uint32_t test_irq_save(void) { return 0; }
static inline void test_irq_restore(uint32_t s) { (void)s; }
#define hrc_irq_save test_irq_save
#define hrc_irq_restore test_irq_restore
#define hrc_in_isr() true
#define hrc_barrier() ((void)0)
#endif
