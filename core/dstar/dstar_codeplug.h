// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// D-STAR in the codeplug (docs/spec/dstar.md 7): a D-STAR channel's route (kind 9's parameter block: URCALL, RPT1 and
// RPT2, eight characters each, space padded, the layout the Codeplug Editor writes), and the radio-wide text message
// and MY suffix in the key-value area. MY is the radio's callsign (codeplug_radio_name).
#ifndef RFOUNDRY_DSTAR_CODEPLUG_H
#define RFOUNDRY_DSTAR_CODEPLUG_H

#include <stdbool.h>
#include <stdint.h>
#include "codeplug/codeplug.h"
#include "dstar.h"

#define DSTAR_CP_CALL		8u
#define DSTAR_CP_ROUTE_LEN	(3u * DSTAR_CP_CALL)	// UR, RPT1, RPT2
#define DSTAR_CP_SUFFIX_LEN	4u
// Keys (codeplug_kv.h): the text message, kind 9's place in the mode settings run (0x0A00 + kind), and MY's suffix
#define DSTAR_KEY_MESSAGE	0x0A09u
#define DSTAR_KEY_SUFFIX	0x000Bu

typedef struct {
	char ur[DSTAR_CP_CALL + 1], rpt1[DSTAR_CP_CALL + 1], rpt2[DSTAR_CP_CALL + 1];	// trailing spaces trimmed
} dstar_route_t;

// Channel number's route (a D-STAR channel read by codeplug_channel). False when it has no live tag; an empty block
// reads as CQCQCQ, direct
bool dstar_route_load(uint16_t number, const channel_t *ch, dstar_route_t *out);
// What a transmission's header says on channel number (0: the VFO, CQCQCQ direct): the route, MY the radio's
// callsign and the suffix. The repeater flag when RPT1 and RPT2 are both set
void dstar_header_for(uint16_t number, const channel_t *ch, dstar_header_t *h);
// Write channel number as a D-STAR channel (kind 9) with route r (NULL: an empty block, CQCQCQ direct). The base
// record is the safe stand-in, DMR receive only, as nxdn_conv_save writes it; a tag of the kind already there keeps
// what it stores after the route
bool dstar_channel_save(uint16_t number, const channel_t *ch, const dstar_route_t *r);
void dstar_message_load(char out[DSTAR_MESSAGE_LEN + 1]);
bool dstar_message_save(const char *text);
void dstar_suffix_load(char out[DSTAR_CP_SUFFIX_LEN + 1]);
bool dstar_suffix_save(const char *text);

#endif
