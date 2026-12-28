// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Original: MM ComTech firmware, https://github.com/KE0TSE/RadioFoundry
// The tactical themes' Home (docs/spec/ui.md 8.1). Included by ui_screens.c, after the standard Home's rows

// The signal ladder down the panel's right side: ten steps, lit of them on
static void field_ladder(int x, int y, int h, int lit, color_t on)
{
	int step = h / 10;
	for (int i = 0; i < 10; i++)
		gfx_fill(x, y + h - (i + 1) * step + 1, 7, step - 1, i < lit ? on : ui_field->line);
}

#define FIELD_PAD	7	// a panel's side to its text

// A panel over the display's width, and what is drawn from here to gfx_view(0, 0) inside it, right columns kept free
static void field_open(int y, int h, color_t edge, bool active, int right)
{
	ui_field_panel(0, y, gfx_width(), h, 7, edge, active);
	gfx_view(FIELD_PAD, FIELD_PAD + right);
}

// Home for one channel on a 160x128 display: the zone on a band, the channel, its talk target and chips in the main
// panel beside the signal ladder, what is happening or the last call in the one below. The rows themselves are the
// standard Home's (draw_place and the rest), so every state it can show reads the same here
static bool field_home(const radio_view_t *v, const ui_state_t *s)
{
	if (ui_field == NULL || s->large_text || ui_layout.zone_y < 0 || lang_wide(lang_current()))
		return false;
	const ui_field_t *t = ui_field;
	static ui_layout_t was;		// static: off the UI task's stack
	ui_layout_t *L = &ui_layout;
	was = *L;
	int w = gfx_width(), y = L->strip_h + 1;
	ui_field_backdrop(L->strip_h);

	gfx_fill(0, y, w, L->small->h + 1, t->bar);
	gfx_fill(0, y, 3, L->small->h + 1, t->accent);
	L->zone_y = y;
	y += L->small->h + 3;
	int rows = L->large->h + L->medium->h + L->small->h, main_h = rows + 4;
	color_t live = v->state == RS_TX ? t->tx : v->state == RS_TX_DENIED ? t->warn : v->state == RS_RX ? t->rx :
		s->scanning ? t->warn : t->accent;
	int lit;
	if (v->state == RS_TX) {	// the time out timer runs down
		unsigned used = v->tx_elapsed_ms / 1000u, left = v->tot_s > used ? v->tot_s - used : 0u;
		lit = v->tot_s ? (int)((10u * left + v->tot_s - 1u) / v->tot_s) : 10;
	} else {
		lit = v->rssi_dbm < 0 && v->rssi_dbm > -130 ? (v->rssi_dbm + 130) / 7 : 0;
	}
	gfx_view(FIELD_PAD - 1, 3);
	draw_zone(v);
	gfx_view(0, 0);
	field_open(y, main_h, live, true, 9);
	L->channel_y = y + 2;
	L->talk_y = L->channel_y + L->large->h;
	L->chips_y = L->talk_y + L->medium->h;
	draw_channel(v, s);
	draw_talk(v, s->label_first);
	if (s->banner.kind == UI_BANNER_NONE)	// a banner covers them half
		draw_chips(v, s);
	gfx_view(0, 0);
	field_ladder(w - FIELD_PAD - 7, y + 9, main_h - 16, lit, v->state == RS_TX ? t->tx : t->rx);
	y += main_h + 2;

	int bottom = s->hints ? L->hint_y - 1 : gfx_height();
	field_open(y, bottom - y, t->line, false, 0);
	L->activity_y = y + 1;
	L->activity_h = bottom - y - 2;
	draw_activity(v, s);
	gfx_view(0, 0);
	*L = was;
	return true;
}
