// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
// Forced into every file of the full image's host test: the register map on plain memory, no interrupts to mask.
#ifndef HD2_FULL_HOST_H
#define HD2_FULL_HOST_H
#include "platform.h"
#define hrc_irq_save() 0u
#define hrc_irq_restore(s) ((void)(s))
#define hrc_in_isr() true
#define hrc_barrier() ((void)0)
#endif
