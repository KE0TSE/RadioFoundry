// SPDX-License-Identifier: MIT
// Copyright (c) 2026 N2UGS
// Copyright (c) 2026 MM ComTech
// Original: N2UGS CPS, https://github.com/einsteine77/n2ugs-cps
// The APRS map's street map (docs/spec/aprs-map.md 6 in the firmware): OpenStreetMap roads and,
// optionally, rivers and rail, in the radio's own format, written to the top of the ID database's room in the data
// flash. Built here from Overpass data, read back for the preview and the tests.
//
// Format "N2MP" version 1, little endian. A 256-byte header, then for each of three levels an index of its cells and
// their lines. A level is a grid of square cells over the map; a line is kept in every cell it crosses, in that cell's
// own coordinates (meters east and north of its south-west corner, in the level's unit), so the radio reads only the
// cells it shows. Level 0: 16 km cells, 16 m units, the major roads; level 1: 4 km, 4 m, down to tertiary roads;
// level 2: 1 km, 1 m, everything. Each simplified to its level's resolution.
import { crc32 } from "../flasher/bytes.js";

export const MAGIC = 0x504D324E;	// "N2MP"
export const VERSION = 1;
export const HEADER = 256;
export const MAX_BYTES = 0x200000;	// 2 MiB, the image's last
export const MAX_RADIUS_KM = 150;

// Line classes, in drawing order (the radio draws a level's lines as stored: minor first, so major roads end on top)
export const CLS = {
	MOTORWAY: 0, TRUNK: 1, PRIMARY: 2, SECONDARY: 3, TERTIARY: 4, STREET: 5, MINOR: 6, RAIL: 7, RIVER: 8, STREAM: 9,
	WATER: 10, PARK: 11,
};
const DRAW_ORDER = [11, 10, 9, 8, 6, 5, 7, 4, 3, 2, 1, 0];

export const LEVELS = [
	{ cell: 16384, shift: 4, tol: 60, classes: [0, 1, 2, 8, 10] },
	{ cell: 4096, shift: 2, tol: 12, classes: [0, 1, 2, 3, 4, 7, 8, 10] },
	{ cell: 1024, shift: 0, tol: 3, classes: [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11] },
];

const M_PER_E7_LAT = 0.0110574;	// meters per 1e-7 degree of latitude
const M_PER_E7_LON = 0.0111320;	// of longitude at the equator

// OpenStreetMap tags to a class (null: not drawn)
export function classify(tags) {
	const h = tags.highway, w = tags.waterway;
	if (h) {
		if (/^motorway(_link)?$/.test(h)) return CLS.MOTORWAY;
		if (/^trunk(_link)?$/.test(h)) return CLS.TRUNK;
		if (/^primary(_link)?$/.test(h)) return CLS.PRIMARY;
		if (/^secondary(_link)?$/.test(h)) return CLS.SECONDARY;
		if (/^tertiary(_link)?$/.test(h)) return CLS.TERTIARY;
		if (/^(residential|unclassified|living_street|road)$/.test(h)) return CLS.STREET;
		if (/^(service|track)$/.test(h)) return CLS.MINOR;
		return null;
	}
	if (tags.railway === "rail") return CLS.RAIL;
	if (w === "river" || w === "canal") return CLS.RIVER;
	if (w === "stream") return CLS.STREAM;
	if (tags.natural === "water" || tags.natural === "coastline") return CLS.WATER;
	if (tags.leisure === "park") return CLS.PARK;
	return null;
}

// The map's area: a square of radiusKm about the center, as a bounding box in degrees
export function bbox(lat, lon, radiusKm) {
	const dLat = (radiusKm * 1000) / (M_PER_E7_LAT * 1e7);
	const dLon = (radiusKm * 1000) / (M_PER_E7_LON * Math.cos((lat * Math.PI) / 180) * 1e7);
	return { south: lat - dLat, north: lat + dLat, west: lon - dLon, east: lon + dLon };
}

// The Overpass query for an area: roads always, rivers and rail and the rest by option
export function overpassQuery(b, { water = true, rail = true, minor = false, parks = false, streets = true } = {}) {
	const bb = `(${b.south.toFixed(5)},${b.west.toFixed(5)},${b.north.toFixed(5)},${b.east.toFixed(5)})`;
	const roads = "motorway|motorway_link|trunk|trunk_link|primary|primary_link|secondary|secondary_link|tertiary|" +
		"tertiary_link" + (streets ? "|residential|unclassified|living_street|road" : "") + (minor ? "|service|track" : "");
	const parts = [`way["highway"~"^(${roads})$"]${bb};`];
	if (water) parts.push(`way["waterway"~"^(river|canal|stream)$"]${bb};`, `way["natural"~"^(water|coastline)$"]${bb};`);
	if (rail) parts.push(`way["railway"="rail"]${bb};`);
	if (parks) parts.push(`way["leisure"="park"]${bb};`);
	return `[out:json][timeout:180];(${parts.join("")});out geom;`;
}

// Overpass JSON ("out geom") to lines: [{cls, pts: [[lat, lon], ...]}]
export function parseOverpass(json) {
	const out = [];
	for (const e of json.elements || []) {
		if (e.type !== "way" || !e.geometry || e.geometry.length < 2) continue;
		const cls = classify(e.tags || {});
		if (cls === null) continue;
		out.push({ cls, pts: e.geometry.map((g) => [g.lat, g.lon]) });
	}
	return out;
}

// Douglas-Peucker on [x, y] points in meters
function simplify(pts, tol) {
	if (pts.length <= 2) return pts.slice();
	const keep = new Uint8Array(pts.length);
	keep[0] = keep[pts.length - 1] = 1;
	const stack = [[0, pts.length - 1]];
	const t2 = tol * tol;
	while (stack.length) {
		const [a, b] = stack.pop();
		const [ax, ay] = pts[a], [bx, by] = pts[b];
		const dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
		let best = -1, bi = -1;
		for (let i = a + 1; i < b; i++) {
			const [px, py] = pts[i];
			let d;
			if (len2 === 0) d = (px - ax) ** 2 + (py - ay) ** 2;
			else {
				const t = Math.max(0, Math.min(1, ((px - ax) * dx + (py - ay) * dy) / len2));
				d = (px - ax - t * dx) ** 2 + (py - ay - t * dy) ** 2;
			}
			if (d > best) { best = d; bi = i; }
		}
		if (best > t2) {
			keep[bi] = 1;
			stack.push([a, bi], [bi, b]);
		}
	}
	return pts.filter((_, i) => keep[i]);
}

// Points added on segments longer than max meters, so no segment spans more than a cell or two (a cell's coordinates
// stay in 16 bits, and the radio's segments short)
function densify(pts, max) {
	const out = [pts[0]];
	for (let i = 1; i < pts.length; i++) {
		const [ax, ay] = pts[i - 1], [bx, by] = pts[i];
		const n = Math.ceil(Math.hypot(bx - ax, by - ay) / max);
		for (let k = 1; k < n; k++) out.push([ax + ((bx - ax) * k) / n, ay + ((by - ay) * k) / n]);
		out.push(pts[i]);
	}
	return out;
}

// The cells (cx, cy) a segment's bounding box touches, in a grid of cell meters
function segCells(p, q, cell, nx, ny) {
	const x0 = Math.max(0, Math.floor(Math.min(p[0], q[0]) / cell)), x1 = Math.min(nx - 1, Math.floor(Math.max(p[0], q[0]) / cell));
	const y0 = Math.max(0, Math.floor(Math.min(p[1], q[1]) / cell)), y1 = Math.min(ny - 1, Math.floor(Math.max(p[1], q[1]) / cell));
	const out = [];
	for (let y = y0; y <= y1; y++) for (let x = x0; x <= x1; x++) out.push(y * nx + x);
	return out;
}

// One cell's lines into bytes: [cls, n, x0 i16, y0 i16, then n - 1 deltas: i8 dx, i8 dy, or -128 then i16 dx, i16 dy]
function encodeCell(lines) {
	const out = [];
	const i16 = (v) => out.push(v & 0xFF, (v >> 8) & 0xFF);
	for (const { cls, pts } of lines) {
		out.push(cls, pts.length);
		i16(pts[0][0]);
		i16(pts[0][1]);
		for (let i = 1; i < pts.length; i++) {
			const dx = pts[i][0] - pts[i - 1][0], dy = pts[i][1] - pts[i - 1][1];
			if (dx >= -127 && dx <= 127 && dy >= -127 && dy <= 127) out.push(dx & 0xFF, dy & 0xFF);
			else {
				out.push(0x80);
				i16(dx);
				i16(dy);
			}
		}
	}
	return out;
}

// lines: parseOverpass's; area: {lat, lon, radiusKm}; returns {bytes, stats}
export function build(lines, { name = "", lat, lon, radiusKm }) {
	const b = bbox(lat, lon, radiusKm);
	const lat0 = Math.round(b.south * 1e7), lon0 = Math.round(b.west * 1e7);
	const kx = M_PER_E7_LON * Math.cos((lat * Math.PI) / 180), ky = M_PER_E7_LAT;
	const width = Math.ceil((Math.round(b.east * 1e7) - lon0) * kx), height = Math.ceil((Math.round(b.north * 1e7) - lat0) * ky);
	// every line in meters east and north of the south-west corner
	const proj = lines.map(({ cls, pts }) => ({
		cls, pts: pts.map(([la, lo]) => [(Math.round(lo * 1e7) - lon0) * kx, (Math.round(la * 1e7) - lat0) * ky]),
	}));
	proj.sort((p, q) => DRAW_ORDER.indexOf(p.cls) - DRAW_ORDER.indexOf(q.cls));
	const levels = [];
	const stats = { lines: lines.length, levels: [] };
	for (const L of LEVELS) {
		const nx = Math.max(1, Math.ceil(width / L.cell)), ny = Math.max(1, Math.ceil(height / L.cell));
		const unit = 1 << L.shift;
		const cells = Array.from({ length: nx * ny }, () => []);
		let kept = 0;
		for (const { cls, pts } of proj) {
			if (!L.classes.includes(cls)) continue;
			const s = densify(simplify(pts, L.tol), L.cell / 2);
			if (s.length < 2) continue;
			kept++;
			// runs of consecutive segments per cell: a run continues while its next segment is in the same cell
			const open = new Map();	// cell -> the run being built there
			for (let i = 0; i + 1 < s.length; i++) {
				const here = new Set(segCells(s[i], s[i + 1], L.cell, nx, ny));
				for (const [c, run] of open) {
					if (!here.has(c)) {
						cells[c].push({ cls, pts: run });
						open.delete(c);
					}
				}
				for (const c of here) {
					const ox = (c % nx) * L.cell, oy = Math.floor(c / nx) * L.cell;
					const q = (p) => [Math.round((p[0] - ox) / unit), Math.round((p[1] - oy) / unit)];
					let run = open.get(c);
					if (!run || run.length >= 255) {
						if (run) cells[c].push({ cls, pts: run });
						run = [q(s[i])];
						open.set(c, run);
					}
					const nq = q(s[i + 1]), last = run[run.length - 1];
					if (nq[0] !== last[0] || nq[1] !== last[1]) run.push(nq);
				}
			}
			for (const [c, run] of open) cells[c].push({ cls, pts: run });
		}
		const data = [];
		const index = new Uint32Array(nx * ny + 1);
		for (let c = 0; c < nx * ny; c++) {
			index[c] = data.length;
			const enc = encodeCell(cells[c].filter((l) => l.pts.length >= 2));
			for (const x of enc) data.push(x);
		}
		index[nx * ny] = data.length;
		levels.push({ ...L, nx, ny, index, data });
		stats.levels.push({ cells: nx * ny, lines: kept, bytes: data.length + index.length * 4 });
	}
	let size = HEADER;
	const at = [];
	for (const l of levels) {
		const indexOff = size;
		size += l.index.length * 4;
		const dataOff = size;
		size += l.data.length;
		at.push([indexOff, dataOff]);
	}
	const bytes = new Uint8Array(size);
	const dv = new DataView(bytes.buffer);
	dv.setUint32(0, MAGIC, true);
	bytes[4] = VERSION;
	bytes[5] = levels.length;
	dv.setUint16(6, HEADER, true);
	dv.setUint32(8, size, true);
	const nm = new TextEncoder().encode(name.replace(/[^\x20-\x7e]/g, "").slice(0, 23));
	bytes.set(nm, 16);
	dv.setInt32(40, lat0, true);
	dv.setInt32(44, lon0, true);
	dv.setUint32(48, Math.round(kx * 2 ** 32), true);
	dv.setUint32(52, Math.round(ky * 2 ** 32), true);
	dv.setUint32(56, width, true);
	dv.setUint32(60, height, true);
	levels.forEach((l, k) => {
		const o = 64 + k * 16;
		dv.setUint16(o, l.cell, true);
		bytes[o + 2] = l.shift;
		dv.setUint16(o + 4, l.nx, true);
		dv.setUint16(o + 6, l.ny, true);
		dv.setUint32(o + 8, at[k][0], true);
		dv.setUint32(o + 12, at[k][1], true);
		for (let c = 0; c < l.index.length; c++) dv.setUint32(at[k][0] + c * 4, l.index[c], true);
		bytes.set(l.data, at[k][1]);
	});
	dv.setUint32(12, crc32(bytes.subarray(HEADER)) >>> 0, true);
	stats.bytes = size;
	return { bytes, stats };
}

// The header, or null when the bytes aren't a map (or not one this reads)
export function readHeader(bytes) {
	if (!bytes || bytes.length < HEADER) return null;
	const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
	if (dv.getUint32(0, true) !== MAGIC || bytes[4] !== VERSION) return null;
	const size = dv.getUint32(8, true);
	if (size < HEADER || size > MAX_BYTES) return null;
	let name = "";
	for (let i = 16; i < 40 && bytes[i]; i++) name += String.fromCharCode(bytes[i]);
	const levels = [];
	for (let k = 0; k < bytes[5]; k++) {
		const o = 64 + k * 16;
		levels.push({ cell: dv.getUint16(o, true), shift: bytes[o + 2], nx: dv.getUint16(o + 4, true), ny: dv.getUint16(o + 6, true),
			index: dv.getUint32(o + 8, true), data: dv.getUint32(o + 12, true) });
	}
	return { size, crc: dv.getUint32(12, true), name, lat0: dv.getInt32(40, true), lon0: dv.getInt32(44, true),
		kx: dv.getUint32(48, true) / 2 ** 32, ky: dv.getUint32(52, true) / 2 ** 32, width: dv.getUint32(56, true),
		height: dv.getUint32(60, true), levels };
}

// The map whole and unchanged (its checksum), as the radio checks it
export function valid(bytes) {
	const h = readHeader(bytes);
	return !!h && bytes.length >= h.size && (crc32(bytes.subarray(HEADER, h.size)) >>> 0) === h.crc;
}

// Every line of level k: cb(cls, [[x, y] meters from the map's south-west corner, ...])
export function forEachLine(bytes, k, cb) {
	const h = readHeader(bytes);
	const L = h.levels[k];
	const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
	const unit = 1 << L.shift;
	for (let c = 0; c < L.nx * L.ny; c++) {
		let p = L.data + dv.getUint32(L.index + c * 4, true);
		const end = L.data + dv.getUint32(L.index + (c + 1) * 4, true);
		const ox = (c % L.nx) * L.cell, oy = Math.floor(c / L.nx) * L.cell;
		while (p < end) {
			const cls = bytes[p], n = bytes[p + 1];
			let x = dv.getInt16(p + 2, true), y = dv.getInt16(p + 4, true);
			p += 6;
			const pts = [[ox + x * unit, oy + y * unit]];
			for (let i = 1; i < n; i++) {
				if (bytes[p] === 0x80) {
					x += dv.getInt16(p + 1, true);
					y += dv.getInt16(p + 3, true);
					p += 5;
				} else {
					x += dv.getInt8(p);
					y += dv.getInt8(p + 1);
					p += 2;
				}
				pts.push([ox + x * unit, oy + y * unit]);
			}
			cb(cls, pts);
		}
	}
}
