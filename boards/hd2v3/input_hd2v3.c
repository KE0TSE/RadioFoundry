// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 MM ComTech
#include "hd2v3.h"
#include "pins.h"

#define PORT_B_BIT(pin) (1u << ((pin) - 32u))
#define DIRECT_BITS (PORT_B_BIT(HD2_TOP) | PORT_B_BIT(HD2_SIDE_UPPER) | PORT_B_BIT(HD2_PTT))
#define ENCODER_BITS (PORT_B_BIT(HD2_ENCODER_A) | PORT_B_BIT(HD2_ENCODER_B))

static uint8_t direct(uint32_t b)
{
	return (b & PORT_B_BIT(HD2_TOP) ? 1u : 0u) |
	       (b & PORT_B_BIT(HD2_SIDE_UPPER) ? 2u : 0u) |
	       (b & PORT_B_BIT(HD2_PTT) ? 4u : 0u);
}

bool hd2_track(hd2_inputs_t *inputs, const hd2_sample_t *s)
{
	if (s->direction_b & (DIRECT_BITS | ENCODER_BITS)) {
		inputs->tracking = false;
		inputs->changed_keys = 0;
		return false;
	}
	uint32_t b = s->levels_b;
	inputs->top = !(b & PORT_B_BIT(HD2_TOP));
	inputs->ptt = !(b & PORT_B_BIT(HD2_PTT));
	inputs->upper = !(b & PORT_B_BIT(HD2_SIDE_UPPER));
	uint8_t ab = QUAD_AB(b & PORT_B_BIT(HD2_ENCODER_A), b & PORT_B_BIT(HD2_ENCODER_B));
	if (!inputs->tracking) {
		inputs->idle_keys = direct(b);
		quad_init(&inputs->encoder, 2, QUAD_REST_EQUAL, ab);
		inputs->tracking = true;
	} else {
		quad_sample(&inputs->encoder, ab);
	}
	inputs->changed_keys = inputs->idle_keys ^ direct(b);
	return true;
}

uint16_t hd2_wrap_channel(uint16_t index, uint16_t count, int32_t clicks)
{
	if (!count)
		return 0;
	return (index + (clicks % count) + count) % count;
}

int hd2_identify(const hd2_sample_t *idle, const hd2_sample_t *held, const hd2_sample_t *released)
{
	if ((idle->direction_b | held->direction_b | released->direction_b) & DIRECT_BITS)
		return -1;
	if (idle->mux[1] != held->mux[1] || idle->mux[1] != released->mux[1])
		return -1;
	if ((idle->levels_b ^ released->levels_b) & DIRECT_BITS)
		return -1;
	switch ((idle->levels_b ^ held->levels_b) & DIRECT_BITS) {
	case PORT_B_BIT(HD2_TOP): return HD2_TOP - 32;
	case PORT_B_BIT(HD2_SIDE_UPPER): return HD2_SIDE_UPPER - 32;
	case PORT_B_BIT(HD2_PTT): return HD2_PTT - 32;
	default: return -1;
	}
}
