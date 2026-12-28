// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#ifndef HD2_V3_H
#define HD2_V3_H
#include "startup.h"

// Isolated diagnostic entry, before scheduling. No flash target calls it.
// Caller must have initialized RAM including the RAM-resident clock code.
void hd2_read_rf_id(hd2_startup_t *state);
bool hd2_setup_feed(void);
void hd2_weather_start(hd2_startup_t *s);
void hd2_weather_poll(hd2_startup_t *s);
// End listening after hd2_stop. Mutes the RF chip too if its bus can still be timed.
void hd2_weather_stop(hd2_startup_t *s, bool bus_ok);
bool hd2_v3_start(hd2_startup_t *state);
unsigned hd2_v3_start_fault(void); // hd2_guard_fault_t from the most recent start
// Poll until false. On failure the caller must park without feeding.
bool hd2_v3_poll(hd2_startup_t *state);

// Single caller after V3 startup. First valid reading uses one sample, then ten.
bool hd2_v3_battery(uint16_t *mv);
#endif
