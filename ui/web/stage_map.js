// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// Where a part stands on the stage, as numbers only, so it can be tested without a browser
// (tests/stage_map_test.mjs). Adapted from ReaperForVisual's web/stage_map.js, by the same author; the
// axes are MixDome's (DESIGN.md section 2):
//   X      the azimuth in degrees (+ is right), the speakers at ±30°;
//   Y      height on a log scale of frequency, 20 Hz to 20 kHz (the range of hearing): the
//          spectral centroid (Signal) or the centre of the part's loudness as heard (Hearing);
//   Z      the level in the mix (called so, not depth): the part's K-weighted level against
//          the mix's, drawn as nearness: nearer and bigger when louder, over 30 dB;
//   width  half the breadth along the arc, 30° × (1 − left/right correlation): one point at 0 %,
//          speaker to speaker at 100 %, past the speakers when out of phase (up to ±60°). The
//          scene gives width as (1 − correlation) × 100 %; corrOfWidth turns it back.
// sortLevel (MixDome's) gives the list of parts beside the stage its order.
// Units: the floor's radius runs to 6.4, the speakers stand 3.0 out; y is up, -z is ahead.

export const Y_LO = 20, Y_HI = 20000, HEIGHT = 4.4, BASE = 0.15;
export const NEAR = 2.0, DEPTH = 3.6, SPAN_DB = 30;
export const SPEAKER_DEG = 30, FLOOR_DEG = 65, FLOOR_R = 6.4, SPEAKER_DIST = 3.0;

const clamp = (v, a, b) => Math.max(a, Math.min(b, v));

// Height of a centre in Hz (clamped to 20 Hz .. 20 kHz), on the ERB-number scale (Glasberg and
// Moore 1990: Cam = 21.366 log10(1 + 0.004368 f)), the scale of the ear's own filters that the
// Hearing model works on: each step of height is one width of the ear's filter, so a part's
// height says how far apart the ear hears it, and the range where most of a mix is heard (about
// 200 Hz to 5 kHz) takes more than half the wall, against a third on a log scale.
// The wall's scale: lines on the 1, 2, 5 series, as on an equaliser.
export const SCALE_HZ = [20, 100, 200, 500, 1000, 2000, 5000, 10000, 20000];
export const camOf = (hz) => 21.366 * Math.log10(1 + 0.004368 * hz);
export function yOf(hz) {
  const t = (camOf(Math.max(hz, 1)) - camOf(Y_LO)) / (camOf(Y_HI) - camOf(Y_LO));
  return clamp(t, 0, 1) * HEIGHT + BASE;
}

// Ear level: the listener's ears and the speakers' tweeters stand at 2 kHz, and a light band on
// the wall from 1 to 3.5 kHz is where hearing listens closest: where the ear is most sensitive at
// listening levels (about 2.5 to 4 kHz), where the voice's consonants carry what is said, and
// near the middle of the range a mix is heard in (the median heard centre of the mixes MixDome
// was tested on is about 1.3 kHz). A part drawn above the ears is heard above 2 kHz.
export const EAR_HZ = 2000, BAND_LO = 1000, BAND_HI = 3500;
export const EAR_Y = yOf(EAR_HZ);

// Level relative to the whole mix (dB) -> distance from the listener, and the sphere's radius.
export function distOf(rel) { return NEAR + clamp(-rel / SPAN_DB, 0, 1) * DEPTH; }
export function radOf(rel) { return 0.07 + Math.max(0, 1 + rel / SPAN_DB) * 0.24; }

// The scene's width (per cent, (1 - correlation) x 100) -> the correlation.
export function corrOfWidth(pct) { return pct === null || pct === undefined ? null : 1 - pct / 100; }

// Correlation (-1 .. 1, or null) -> half the breadth along the arc, in degrees, and as a per cent.
export function widthDeg(corr) { return corr === null || corr === undefined ? 0 : SPEAKER_DEG * clamp(1 - corr, 0, 2); }
export function widthPct(corr) { return corr === null || corr === undefined ? null : Math.round(100 * (1 - corr)); }

// A floor position: azimuth (deg), distance, height -> { x, y, z }.
export function posOf(az, dist, y) {
  const a = az * Math.PI / 180;
  return { x: dist * Math.sin(a), y, z: -dist * Math.cos(a) };
}

// The level a part is drawn by: its heard Z against the master's own (the whole mix). Without a
// master level (the master is silent), against the loudest part instead.
export function relOf(z, mixZ, loudestZ) {
  const ref = mixZ !== null && mixZ !== undefined ? mixZ : loudestZ;
  return ref === null || ref === undefined ? 0 : z - ref;
}

// Kept off the stage: a part more than `threshold` dB under the loudest part shown (noise floors,
// dither, bleed). A test session showed -86 dB of dither while stopped; the reference hid 34 dB down.
export function belowFloor(rel, loudestRel, threshold) { return rel < loudestRel - threshold; }

// How strongly a part is drawn, 0.3 to 1: full for the loudest part shown, fainter below it,
// down to 0.3 from 21 dB under it, so a quiet part, however wide, draws the eye less than a loud one.
export function weightOf(rel, loudestRel) { return clamp(1 - (loudestRel - rel) / 30, 0.3, 1); }

// How much of the mix the Nodes explain, from the scene's share of the mix no Node explains (x,
// 0 to 1, -1 before the estimate's first solve): null when there is none yet.
export function explainedOf(x) { return typeof x === "number" && x >= 0 ? clamp(1 - x, 0, 1) : null; }

// How an octave band of a part stands against what the rest of the mix covers (its margin over
// the masked threshold, dB): "over" from 3 dB up, "edge" within 3 dB of it, "under" below.
export const EDGE_DB = 3;
export function coverState(marginDb) { return marginDb >= EDGE_DB ? "over" : marginDb > -EDGE_DB ? "edge" : "under"; }

// Breadth along the arc at that distance, at least the sphere's own radius.
export function acrossOf(widthDegrees, dist, radius) { return Math.max(radius, dist * Math.sin(widthDegrees * Math.PI / 180)); }

// The list's order: a part's sort level follows its level
// in the mix only when that moves more than `give` dB away from it. Parts close in level keep
// their places, and with the list sorted by these levels no row stands under one more than
// 2 x give dB louder.
export function sortLevel(prev, rel, give) {
  return prev === null || prev === undefined || Math.abs(rel - prev) > give ? rel : prev;
}

// How sure a part is, and where the figures are measured (the analysis's words: layout.h's
// SceneWhy and the detector's cause, core/stage/detector.h).
export const WHY_MEASURING = 1, WHY_CONFIDENCE = 2, WHY_DETECTOR = 4, WHY_UNEXPLAINED = 16;
export const WHY_NO_PLACE = 32, WHY_NO_LAST = 64, WHY_BUS_START = 128, WHY_BUS_END = 256, WHY_BEHIND = 512, WHY_TWICE = 1024;
// what the sound itself has a say in (layout.h's SceneWay): nothing, what it is sure of, or everything
export const WAY_ESTIMATE = 0, WAY_ADDS = 1, WAY_DECIDES = 2;
export const CAUSE_QUIET = 0, CAUSE_PROCESSING = 1, CAUSE_NO_NODE = 2;

// Why a part is drawn faint, most telling first: what the mix makes of it is not followed closely
// enough, by the detector's cause ("processing" after the Nodes, "nonode" for sound from no Node,
// "unfollowed" when it gives none), "measuring", "shared" (other parts could take up some of its
// level), "unexplained" (the Nodes explain too little of the mix where it sounds). Where the sound decides (way):
// what is missing on its way to the Stage ("nolast", "busstart", "noplace"), "twice" (it goes into
// more than one bus), "busend" (what a bus
// does is not followed closely enough), "behind" (no time for it), "following" (not settled yet).
export function reasonsOf(why, cause, way = WAY_ESTIMATE) {
  const r = [];
  if (way === WAY_DECIDES) {
    if (why & WHY_NO_LAST) r.push("nolast");
    if (why & WHY_BUS_START) r.push("busstart");
    if (why & WHY_NO_PLACE) r.push("noplace");
    if (why & WHY_TWICE) r.push("twice");
    if (why & WHY_BUS_END) r.push("busend");
    if (why & WHY_BEHIND) r.push("behind");
    if (why & WHY_MEASURING) r.push("following");
    return r;
  }
  if (why & WHY_DETECTOR) r.push(cause === CAUSE_PROCESSING ? "processing" : cause === CAUSE_NO_NODE ? "nonode" : "unfollowed");
  if (why & WHY_MEASURING) r.push("measuring");
  if (why & WHY_CONFIDENCE) r.push("shared");
  if (why & WHY_UNEXPLAINED) r.push("unexplained");
  return r;
}

// The kind of reason a part is drawn faint for, by its first reason (reasonsOf's names), each with
// its own sign on the stage: set-up (a Bus First or Bus Last missing, or sound going where it cannot
// be followed), effect (what a bus or the master does to it is not followed closely enough),
// settling (still being measured, or no time yet to work it out) and overlap (another part sounds
// too much like it); null for none.
export const REASON_KINDS = { nolast: "setup", busstart: "setup", noplace: "setup", twice: "setup", nonode: "setup",
  busend: "effect", busmoves: "effect", processing: "effect", unfollowed: "effect",
  following: "settle", measuring: "settle", behind: "settle", shared: "overlap", unexplained: "overlap" };
export const KIND_SIGNS = { setup: "!", effect: "~", settle: "…", overlap: "≈" };
export function kindOf(reasons) { return reasons && reasons.length ? REASON_KINDS[reasons[0]] || "settle" : null; }

// A part is drawn as sure only once the analysis has given it as sure for SURE_HOLD_S seconds on
// end, and faint at once when it does not: so that a part whose sureness flickers stays faint
// instead of blinking. sureSince: when its present run of sure scenes began (s), null outside one.
export const SURE_HOLD_S = 2;
export const sureSince = (since, isSure, now) => (isSure ? (since === null || since === undefined ? now : since) : null);
export const heldSure = (since, now, hold = SURE_HOLD_S) => since !== null && since !== undefined && now - since >= hold;

// How far off a part's level can be, dB, as the details say it: a tenth at least, null where it is
// not known yet or too far to be a reading.
export function doubtOf(doubt) { return typeof doubt === "number" && doubt >= 0 && doubt < 20 ? Math.max(0.1, doubt) : null; }

// Where the figures are measured, as the top bar names it: "unfollowed" while the detector finds
// processing after the Nodes the Stage cannot follow; "after" with a Node after the master's
// processing in use (the tap, its slot >= 0); "stage" where the sound decides (the Stage last, the
// master's processing before it); else "before" (the Stage's own mix).
export function pointOf(tapSlot, cause, way = WAY_ESTIMATE) {
  if (way === WAY_DECIDES) return "stage";
  if (cause === CAUSE_PROCESSING) return "unfollowed";
  return tapOf(tapSlot) ? "after" : "before";
}
// A part's values are measured through the tap whenever it is in use, the detector on or not:
// "after" or "before".
export const partPointOf = (tapSlot) => (tapOf(tapSlot) ? "after" : "before");
const tapOf = (tapSlot) => typeof tapSlot === "number" && tapSlot >= 0;

// The analysis's bands (core/stage/records.h, kBandEdgesHz) and the centres of Hearing's octave
// bands, 31.5 Hz to 16 kHz.
export const BAND_EDGES_HZ = [20, 80, 160, 320, 640, 1280, 2560, 5120, 20000];
export const OCTAVE_CENTRES_HZ = [31.5, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000];
// The analysis band a frequency falls in (clamped to the first and the last).
export function bandOfHz(hz) {
  const last = BAND_EDGES_HZ.length - 2;
  for (let b = 0; b < last; b++) if (hz < BAND_EDGES_HZ[b + 1]) return b;
  return last;
}
// Whether a part's level is sure in Hearing's octave band i: bit b of its sure bands, b the
// analysis band the octave's centre falls in.
export function octaveSure(sureBands, i) { return ((sureBands >>> bandOfHz(OCTAVE_CENTRES_HZ[i])) & 1) === 1; }

// The bands where the master's processing adds at least `least` of the sound after it (the share
// its transfer leaves): [low Hz, high Hz, share].
export function addedBands(ab, least = 0.01) {
  const out = [];
  (ab || []).forEach((v, b) => { if (typeof v === "number" && v >= least && b < BAND_EDGES_HZ.length - 1) out.push([BAND_EDGES_HZ[b], BAND_EDGES_HZ[b + 1], v]); });
  return out;
}

// The buses as a scene has them: [its Bus First's slot, its Bus Last's, the bus it goes into (a Bus
// First's slot, 0 the master), flags (layout.h's SceneBusFlags), the shares left unexplained at its
// two ends, how many go into it], -1 for none.
export const BUS_HEARD = 1, BUS_NO_LAST = 2, BUS_NO_FIRST = 4, BUS_MASTER = 8, BUS_OPEN = 16, BUS_WHOLE = 32, BUS_LOST = 64, BUS_MOVES = 128;
export function busesOf(list) {
  return (list || []).map(([first, last, into, flags, start, end, children]) => ({ first, last, into, flags, start, end, children }));
}
export const isMaster = (b) => (b.flags & BUS_MASTER) !== 0;
// What is missing at a bus, most telling first: "nolast", "nofirst", "lost" (what it sends on goes
// nowhere known), "open" (it hears sound from no Node).
const ISSUES = [["nolast", BUS_NO_LAST], ["nofirst", BUS_NO_FIRST], ["lost", BUS_LOST], ["open", BUS_OPEN], ["moves", BUS_MOVES]];
export const issuesAt = (b) => ISSUES.filter(([, flag]) => b.flags & flag).map(([id]) => id);
// And at all of them, in that order: {id, bus, key}, the key the same as long as it is the same thing.
export function issuesOf(buses) {
  const out = [];
  for (const [id, flag] of ISSUES) for (const bus of buses) if (bus.flags & flag) out.push({ id, bus, key: `${id} ${bus.first} ${bus.last}` });
  return out;
}
// The buses a part goes through, from the one it goes into to the master: their Bus Firsts' slots,
// 0 the master; cut where one goes nowhere known.
export function pathOf(into, buses) {
  const out = [];
  for (let at = into; at >= 0 && !out.includes(at);) {
    out.push(at);
    if (at === 0) break;
    const b = buses.find((x) => x.first === at);
    if (!b || isMaster(b)) break;
    at = b.into;
  }
  return out;
}

// Easing towards a target over about tau seconds (frames come ten times a second; the screen
// draws at its own rate, so nothing jumps).
export function ease(cur, target, dt, tau = 0.12) { return cur + (target - cur) * (1 - Math.exp(-dt / tau)); }
