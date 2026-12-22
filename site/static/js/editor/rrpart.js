// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Joseph Bay (KE0TSE)
// From RadioReference (codeplug/rrimport.js): the Systems tab's "From RadioReference" and Open File on one of its
// CSV downloads open a form: the talkgroups file, the sites file, the system's type, name and IDs, which categories
// and sites, and how the channels are laid out. Import is one undoable change, and its notes say what stayed out.

import { register } from "./extensions.js";
import { detectRr, parseRrTalkgroups, parseRrSites, importRr, rrCategories, RrError, RR_P25, RR_T3 } from "../codeplug/rrimport.js";
import { MODE_LIMITS } from "../codeplug/channelmodes.js";

register({
	systemsActions(api) {
		return [api.button(api.t("editor.rr.button"), () => rrDialog(api))];
	},
	async openText(f, name, api) {
		if (f.kind !== "csv") return false;
		const which = detectRr(f.text);
		if (!which) return false;
		rrDialog(api, { [which]: { name, text: f.text } });
		return true;
	},
});

const hexOrNull = (v, max) => {
	v = String(v ?? "").trim();
	if (!v) return null;
	if (!/^[0-9a-f]+$/i.test(v)) return undefined;
	const n = parseInt(v, 16);
	return n <= max ? n : undefined;
};

export function rrDialog(api, given = {}) {
	const { t, h } = api;
	const st = { talkgroups: null, sites: null, tgName: "", siteName: "" };
	const shown = { talkgroups: h("span", { class: "ed-rr-file" }), sites: h("span", { class: "ed-rr-file" }) };
	const msg = h("p", { class: "small", role: "status" });
	const typeSel = h("select", { "aria-label": t("editor.modes.type") },
		h("option", { value: String(RR_P25) }, t("editor.mode_name.P25_TRUNK")), h("option", { value: String(RR_T3) }, t("editor.mode_name.DMR_TRUNK")));
	const name = h("input", { type: "text", maxlength: String(MODE_LIMITS.name), value: "" });
	const wacn = h("input", { type: "text", maxlength: "5", placeholder: t("editor.rr.any"), class: "mono" });
	const sysid = h("input", { type: "text", maxlength: "3", placeholder: t("editor.rr.any"), class: "mono" });
	const p25Ids = h("div", { class: "ed-rr-ids" }, h("label", {}, t("editor.p25.wacn"), wacn), h("label", {}, t("editor.p25.sysid"), sysid),
		h("p", { class: "small muted" }, t("editor.rr.ids_help")));
	const layout = h("select", {}, h("option", { value: "category" }, t("editor.rr.by_category")), h("option", { value: "talkgroup" }, t("editor.rr.by_talkgroup")));
	const cats = h("div", { class: "ed-rr-list" });
	const sites = h("div", { class: "ed-rr-list" });
	const type = () => Number(typeSel.value);

	const drawCats = () => {
		if (!st.talkgroups) return cats.replaceChildren(h("p", { class: "small muted" }, t("editor.rr.pick_tg_first")));
		cats.replaceChildren(...rrCategories(st.talkgroups, type()).map((c) => h("label", { class: "ed-rr-row" },
			h("input", { type: "checkbox", value: c.name, checked: c.heard > 0, disabled: c.heard === 0 }),
			` ${c.name} `, h("span", { class: "small muted" }, t("editor.rr.cat_count", { heard: c.heard, total: c.total })))));
	};
	const drawSites = () => {
		if (!st.sites) return sites.replaceChildren(h("p", { class: "small muted" }, t("editor.rr.no_sites")));
		// every site when they fit the codeplug's system entries; else the user picks the nearby ones
		const room = MODE_LIMITS.entries - api.model.systems.reduce((n, x) => n + x.entries.length, 0);
		const need = st.sites.reduce((n, s) => n + 1 + s.freqs.filter((f) => f.control || f.alternate).length, 0);
		sites.replaceChildren(
			need > room ? h("p", { class: "small notice warn" }, t("editor.rr.sites_room", { room })) : "",
			...st.sites.map((s, i) => h("label", { class: "ed-rr-row" },
				h("input", { type: "checkbox", value: String(i), checked: need <= room }),
				` ${s.site} ${s.name} `, h("span", { class: "small muted" }, [s.county, t("editor.rr.site_ctl", { n: s.freqs.filter((f) => f.control).length })].filter(Boolean).join(" · ")))));
	};
	const load = (which, file) => {
		try {
			if (which === "talkgroups") {
				st.talkgroups = parseRrTalkgroups(file.text);
				st.tgName = file.name;
				if (!name.value) name.value = file.name.replace(/\.[^.]*$/, "").replace(/[_-]+/g, " ").replace(/\btalkgroups?\b/i, "").trim().slice(0, MODE_LIMITS.name);
			} else {
				st.sites = parseRrSites(file.text);
				st.siteName = file.name;
			}
			shown[which].replaceChildren(file.name);
			msg.replaceChildren(t("editor.rr.loaded", { tg: st.talkgroups?.length ?? 0, sites: st.sites?.length ?? 0 }));
		} catch (e) {
			if (!(e instanceof RrError)) throw e;
			msg.replaceChildren(t(`editor.rr.err.${e.code}`, { name: file.name }));
		}
		drawCats();
		drawSites();
	};
	const picker = (which) => h("input", { type: "file", accept: ".csv,.txt", onchange: async (e) => {
		const f = e.target.files?.[0];
		if (f) load(which, { name: f.name, text: await f.text() });
	} });
	typeSel.addEventListener("change", () => {
		p25Ids.hidden = type() !== RR_P25;
		drawCats();
	});
	for (const [which, f] of Object.entries(given)) load(which, f);
	drawCats();
	drawSites();

	const row = (label, ...el) => h("label", {}, h("span", {}, label), ...el);
	const body = [h("div", { class: "ed-rr-form" },
		h("p", { class: "small" }, t("editor.rr.intro")),
		h("p", { class: "small muted" }, t("editor.rr.premium")),
		row(t("editor.rr.tg_file"), picker("talkgroups"), shown.talkgroups),
		row(t("editor.rr.site_file"), picker("sites"), shown.sites),
		msg,
		row(t("editor.modes.type"), typeSel),
		row(t("editor.col.name"), name),
		p25Ids,
		row(t("editor.rr.layout"), layout),
		h("h3", {}, t("editor.rr.categories")), cats,
		h("h3", {}, t("editor.rr.sites")), sites,
		h("p", { class: "small muted" }, t("editor.rr.listen_only")))];
	api.dialog(t("editor.rr.title"), body, t("editor.rr.import"), (close) => {
		if (!st.talkgroups) return msg.replaceChildren(t("editor.rr.pick_tg_first"));
		const w = hexOrNull(wacn.value, 0xFFFFF), s = hexOrNull(sysid.value, 0xFFF);
		if (type() === RR_P25 && (w === undefined || s === undefined)) return msg.replaceChildren(t("editor.rr.err.ids"));
		const picked = new Set([...cats.querySelectorAll("input:checked")].map((x) => x.value));
		const pickedSites = st.sites ? [...sites.querySelectorAll("input:checked")].map((x) => st.sites[Number(x.value)]) : [];
		let result = null, error = null;
		const sysName = name.value.trim() || "RadioReference";
		api.change(t("editor.rr.undo", { name: sysName }), () => {
			try {
				result = importRr(api.model, { type: type(), name: sysName, talkgroups: st.talkgroups, sites: pickedSites, categories: picked,
					layout: layout.value, wacn: type() === RR_P25 ? w : null, sysid: type() === RR_P25 ? s : null });
			} catch (e) {
				if (!(e instanceof RrError)) throw e;
				error = e;
				return false;
			}
		});
		if (error) return msg.replaceChildren(t(`editor.rr.err.${error.code}`, { name: st.tgName }));
		close();
		const c = result.counts;
		api.say(t("editor.rr.imported", { name: result.system.name, ...c }), result.notes.length ? "warn" : "ok");
		if (result.notes.length) {
			api.dialog(t("editor.rr.report_title"), [h("ul", {}, ...result.notes.map((x) => h("li", {}, t(`editor.rr.note.${x.code}`, { n: x.n })))),
				h("p", { class: "small muted" }, t("editor.rr.undo_hint"))], null, null, () => {}, { cancel: t("editor.close") });
		}
	});
}
