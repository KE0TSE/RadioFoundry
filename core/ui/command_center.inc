// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// Included by ui_menus.c. Selecting a target never asserts PTT.
static uint32_t disconnect_value;
static bool disconnect_typed;
static void disconnect_enter(void)
{
	disconnect_value = ui_disconnect_tg();
	disconnect_typed = false;
}
static bool disconnect_key(const input_event_t *e)
{
	if (e->gesture != GESTURE_PRESS)
		return false;
	if (e->action >= ACT_DIGIT_0 && e->action <= ACT_DIGIT_9) {
		uint32_t next = (disconnect_typed ? disconnect_value * 10u : 0u) + e->action - ACT_DIGIT_0;
		if (next > 16776415u) {
			ui_toast("TG too large");
			return true;
		}
		disconnect_value = next;
		disconnect_typed = true;
	} else if (e->action == ACT_NAV_LEFT && disconnect_typed)
		disconnect_value /= 10u;
	else if (e->action == ACT_NAV_UP || e->action == ACT_NAV_DOWN) {
		disconnect_value = disconnect_value == 400 ? 4000 : 400;
		disconnect_typed = false;
	} else if (e->action == ACT_SELECT) {
		if (disconnect_value && ui_svc_setting_set(UI_SET_DISCONNECT_TG, (int32_t)disconnect_value))
			ui_pop();
		else
			ui_toast("Enter a valid TG");
	} else
		return false;
	ui_dirty();
	return true;
}
static uint16_t disconnect_count(void) { return 1; }
static void disconnect_item(uint16_t i, ui_item_t *it)
{
	(void)i;
	str_copy(it->label, sizeof it->label, "TG");
	sbuf_t b;
	sb_init(&b, it->value, sizeof it->value);
	sb_u32(&b, disconnect_value, 1);
}
static const ui_scr_def_t disconnect_screen = {
	.name = "disconnect", .flags = SF_LIST | SF_FIELD, .prefix = TRN(SET_DISCONNECT_TG, "Disconnect TG"),
	.hint = MM_TG_HINT, .count = disconnect_count, .item = disconnect_item,
	.enter = disconnect_enter, .key = disconnect_key,
};

static uint32_t mm_recent_id(void)
{
	for (uint8_t i = 0; i < ui_recent_count(); i++) {
		const ui_recent_t *r = ui_recent_get(i);
		if (!r->out && !ui_recent_ysf(r) && r->src)
			return r->src;
	}
	return 0;
}
static uint16_t mm_ids_count(void) { return 5; }
static const char *mm_title(void) { return ui_frame()->arg == UI_SET_BUDDY ? "Buddies" : "Logbook"; }
static void mm_ids_item(uint16_t i, ui_item_t *it)
{
	uint32_t id = i ? (uint32_t)ui_svc_setting_get(ui_frame()->arg + i - 1) : mm_recent_id();
	sbuf_t b;
	sb_init(&b, it->value, sizeof it->value);
	if (id)
		sb_u32(&b, id, 1);
	if (!i)
		str_copy(it->label, sizeof it->label, id ? "Save last ID" : "No DMR caller");
	else if (!id || !ui_svc_dual_identity(id, it->label, sizeof it->label))
		str_copy(it->label, sizeof it->label, id ? "DMR" : "Empty");
}
static void mm_ids_select(uint16_t i, bool hold)
{
	uint8_t base = ui_frame()->arg;
	if (i) {
		if (hold)
			ui_svc_setting_set(base + i - 1, 0);
		else
			ui_toast("Hold OK to clear");
		return;
	}
	uint32_t id = mm_recent_id();
	if (!id)
		return;
	int slot = -1;
	for (int j = 0; j < 4; j++) {
		uint32_t old = ui_svc_setting_get(base + j);
		if (old == id) {
			ui_toast("Already saved");
			return;
		}
		if (!old && slot < 0)
			slot = j;
	}
	if (slot < 0)
		ui_toast("Full: hold OK to clear");
	else if (!ui_svc_setting_set(base + slot, (int32_t)id))
		ui_toast("Save failed");
}
static const ui_scr_def_t mm_ids_screen = {
	.name = "stations", .flags = SF_LIST | SF_FIELD, .title = mm_title, .count = mm_ids_count,
	.item = mm_ids_item, .select = mm_ids_select,
};

static unsigned command_mask(void)
{
	unsigned mask = 0x3ffu;
	if (!(feats() & UI_FEAT_SCAN)) mask &= ~(1u << 1);
#if CONFIG_SPECTRUM_SCOPE
	if (!ui_svc_scope_available())
#endif
		mask &= ~(1u << 2);
	if (!CONFIG_SATELLITE_TLE) mask &= ~(1u << 3);
	if (!CONFIG_GPS) mask &= ~(1u << 7);
	if (!CONFIG_DMR || ui_view()->ch.mode != RADIO_MODE_DMR || ui_view()->ch.rx_only)
		mask &= ~(1u << 8);
#if CONFIG_DMR_TRUNK
	if (ui_view()->t3.on) mask &= ~(1u << 8);
#endif
	return mask;
}
static void command_draw(void)
{
	char grid[7] = { 0 };
#if CONFIG_GPS_SKY
	ui_position_t pos;
	if (ui_svc_position(&pos) && pos.fix)
		ui_grid_locator(grid, pos.lat_e7, pos.lon_e7);
#endif
	ui_draw_command(ui_view(), &ui_st, ui_frame()->focus, command_mask(), grid);
}
static bool command_key(const input_event_t *e)
{
#if CONFIG_EM_TILE
	if (e->gesture == GESTURE_LONG && (e->action == ACT_DIGIT_0 ||
	    (e->action == ACT_SELECT && ui_frame()->focus == 9))) {
		ui_emergency_hold();
		return true;
	}
#endif
	ui_frame_t *f = ui_frame();
	if (e->gesture == GESTURE_LONG && e->action == ACT_DIGIT_9) {
		ui_push(SCR_DISCONNECT, 0);
		return true;
	}
	if (e->gesture != GESTURE_PRESS && e->action != ACT_ENC_STEP)
		return false;
	if (e->action >= ACT_DIGIT_0 && e->action <= ACT_DIGIT_9)
		f->focus = (e->action - ACT_DIGIT_0 + 9) % 10;
	else if (e->action != ACT_SELECT) {
		int step = e->action == ACT_NAV_UP ? -2 : e->action == ACT_NAV_DOWN ? 2 :
			e->action == ACT_NAV_LEFT ? -1 : e->action == ACT_NAV_RIGHT ? 1 :
			e->action == ACT_ENC_STEP ? (e->value < 0 ? -1 : 1) : 0;
		if (!step)
			return false;
		f->focus = (f->focus + 10 + step) % 10;
		ui_dirty();
		return true;
	}
	if (!(command_mask() & (1u << f->focus))) {
		ui_toast("Unavailable here");
		return true;
	}
	switch (f->focus) {
	case 0: ui_go_home(); break;
	case 1: ui_go_home(); ui_scan_toggle(); break;
#if CONFIG_SPECTRUM_SCOPE
	case 2: ui_push(SCR_SCOPE, 0); break;
#endif
#if CONFIG_SATELLITE_TLE
	case 3: ui_push(SCR_SATELLITE_PASSES, 0); break;
#endif
	case 4: ui_push(SCR_MM_IDS, UI_SET_PIN); break;
	case 5: ui_push(SCR_RECENT, 0); break;
	case 6: ui_push(SCR_MM_IDS, UI_SET_BUDDY); break;
	case 7: ui_push(CONFIG_GPS_SKY ? SCR_GPS : SCR_INFO, INFO_POSITION); break;
	case 8: {
		ui_target_t target = { .id = ui_disconnect_tg(), .group = true };
		ui_talk(&target, false);
		break;
	}
	case 9: ui_push(SCR_QUICK, 0); break;
	}
	return true;
}
static const ui_scr_def_t command_screen = {
	.name = "command", .flags = SF_FIELD | SF_NO_STRIP, .key = command_key, .draw = command_draw,
};
