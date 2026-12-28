// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// D-STAR in the codeplug (dstar_codeplug.h)
#include "config.h"
#if CONFIG_DSTAR	// the whole file
#include <string.h>
#include "dstar_codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/codeplug_tag.h"
#include "codeplug/codeplug_modes.h"

// n bytes of text, printable ASCII kept, cut at the first NUL, trailing spaces trimmed
static void text(const uint8_t *in, uint16_t n, char *out)
{
	uint16_t k = 0;

	for (; k < n && in[k] != 0; k++)
		out[k] = in[k] >= 0x20 && in[k] < 0x7F ? (char)in[k] : ' ';
	while (k > 0 && out[k - 1] == ' ')
		k--;
	out[k] = '\0';
}

bool dstar_route_load(uint16_t number, const channel_t *ch, dstar_route_t *out)
{
	uint8_t b[DSTAR_CP_ROUTE_LEN + CODEPLUG_TAG_HEAD_MAX];
	int len;

	memset(out, 0, sizeof(*out));
	if (ch->kind != CODEPLUG_KIND_DSTAR)
		return false;
	len = codeplug_tag_params(number, ch, b, DSTAR_CP_ROUTE_LEN);
	if (len < 0)
		return false;
	if (len < (int)DSTAR_CP_ROUTE_LEN)
		memset(b + (len > 0 ? len : 0), 0, DSTAR_CP_ROUTE_LEN - (uint16_t)(len > 0 ? len : 0));
	text(b, DSTAR_CP_CALL, out->ur);
	text(b + DSTAR_CP_CALL, DSTAR_CP_CALL, out->rpt1);
	text(b + 2 * DSTAR_CP_CALL, DSTAR_CP_CALL, out->rpt2);
	return true;
}

static void pad(uint8_t *out, const char *s)
{
	size_t n = strlen(s);

	memset(out, ' ', DSTAR_CP_CALL);
	memcpy(out, s, n > DSTAR_CP_CALL ? DSTAR_CP_CALL : n);
}

bool dstar_channel_save(uint16_t number, const channel_t *ch, const dstar_route_t *r)
{
	channel_t c = *ch;
	uint8_t blk[DSTAR_CP_ROUTE_LEN];
	uint16_t len = 0;
	codeplug_tag_t t = { .kind = CODEPLUG_KIND_DSTAR, .system = CODEPLUG_SYSTEM_NONE,
			     .flags = ch->rx_only ? 0u : CODEPLUG_TAG_TX };

	c.kind = CODEPLUG_KIND_DSTAR;
	c.system = CODEPLUG_SYSTEM_NONE;
	c.mode = RADIO_MODE_DMR;
	c.rx_only = true;
	if (r != NULL && (r->ur[0] || r->rpt1[0] || r->rpt2[0])) {
		pad(blk, r->ur);
		pad(blk + DSTAR_CP_CALL, r->rpt1);
		pad(blk + 2 * DSTAR_CP_CALL, r->rpt2);
		len = sizeof blk;
	}
	return codeplug_set_channel(number, &c) && (codeplug_tag_rewrite(number, c.name, &t, blk, len) ||
						     codeplug_tag_write(number, c.name, &t, blk, len));
}

void dstar_message_load(char out[DSTAR_MESSAGE_LEN + 1])
{
	uint8_t b[DSTAR_MESSAGE_LEN];
	int n = codeplug_kv_get(DSTAR_KEY_MESSAGE, b, sizeof b);

	text(b, n > 0 ? (uint16_t)n : 0, out);
}

bool dstar_message_save(const char *t)
{
	size_t n = strlen(t);

	return codeplug_kv_set(DSTAR_KEY_MESSAGE, t, (uint16_t)(n > DSTAR_MESSAGE_LEN ? DSTAR_MESSAGE_LEN : n));
}

void dstar_suffix_load(char out[DSTAR_CP_SUFFIX_LEN + 1])
{
	uint8_t b[DSTAR_CP_SUFFIX_LEN];
	int n = codeplug_kv_get(DSTAR_KEY_SUFFIX, b, sizeof b);

	text(b, n > 0 ? (uint16_t)n : 0, out);
}

bool dstar_suffix_save(const char *t)
{
	size_t n = strlen(t);

	return codeplug_kv_set(DSTAR_KEY_SUFFIX, t, (uint16_t)(n > DSTAR_CP_SUFFIX_LEN ? DSTAR_CP_SUFFIX_LEN : n));
}

// "W1ABC B" (a module after spaces) as D-STAR writes it: the module in the eighth place
static void module_call(char *field, const char *s)
{
	char c[DSTAR_CP_CALL + 1];
	size_t n = strlen(s);

	memset(c, ' ', DSTAR_CP_CALL);
	c[DSTAR_CP_CALL] = '\0';
	if (n >= 3 && n < DSTAR_CP_CALL && s[n - 2] == ' ' && s[n - 1] != ' ') {
		size_t base = n - 2;

		while (base > 0 && s[base - 1] == ' ')
			base--;
		memcpy(c, s, base);
		c[DSTAR_CP_CALL - 1] = s[n - 1];
	} else {
		memcpy(c, s, n > DSTAR_CP_CALL ? DSTAR_CP_CALL : n);
	}
	memcpy(field, c, DSTAR_CP_CALL);
}

void dstar_header_for(uint16_t number, const channel_t *ch, dstar_header_t *h)
{
	dstar_route_t r;
	char my[CODEPLUG_NAME_LEN + 1], sfx[DSTAR_CP_SUFFIX_LEN + 1];

	memset(h, 0, sizeof(*h));
	if (number == 0 || !dstar_route_load(number, ch, &r))
		memset(&r, 0, sizeof(r));
	dstar_call_set(h->ur, sizeof h->ur, r.ur[0] ? r.ur : "CQCQCQ");
	if (r.rpt1[0] && r.rpt2[0]) {
		h->flag[0] = DSTAR_FLAG1_REPEATER;
		module_call(h->rpt1, r.rpt1);
		module_call(h->rpt2, r.rpt2);
	} else {
		dstar_call_set(h->rpt1, sizeof h->rpt1, "DIRECT");
		dstar_call_set(h->rpt2, sizeof h->rpt2, "DIRECT");
	}
	codeplug_radio_name(my);
	my[DSTAR_CP_CALL] = '\0';
	for (char *p = my; *p; p++)
		if (*p >= 'a' && *p <= 'z')
			*p = (char)(*p - 'a' + 'A');
	dstar_call_set(h->my, sizeof h->my, my);
	dstar_suffix_load(sfx);
	dstar_call_set(h->suffix, sizeof h->suffix, sfx);
}

#endif	// CONFIG_DSTAR
