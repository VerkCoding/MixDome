// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The Stage's window: every part of the scene drawn where it sits, with three.js. The
// drawing, the floor, the labels and the camera are adapted from ReaperForVisual's
// web/stage.js, by the same author; what it draws is MixDome's scene, pushed by the plug-in:
//   - the plug-in calls mixdome.scene({...}) with each new scene the Stage's analysis wrote
//     (about 20 a second); every part eases towards its newest place at the screen's own rate;
//   - after the screen frame that drew a scene, the page answers mixdomeDrawn(number), and the
//     plug-in hands it the next one (never more than one waiting);
//   - once a second the page sends mixdomeReport(json): what it drew, for the tests;
//   - a part that falls silent moves back and fades away; the axes are in stage_map.js;
//   - names, colours, roles and hiding: the plug-in calls mixdome.labels([...]) when
//     any changed; a setting made here goes back by mixdomeSet(slot, {name, colour, role, hidden});
//   - the Estimated layer: a part the analysis has estimated is drawn where the mix puts
//     it (its fader, pan, width and the buses it goes through); before that, as it sounds on its
//     own track, and its details say so; a part the analysis finds others explain is
//     suggested as a bus, and the user says which it is;
//   - the response setting: fast, normal or slow, kept here per user like the
//     threshold, goes to the analysis by mixdomeResponse(name) when the page is ready and when it
//     changes; each scene says which one it was worked out with (r);
//   - the height: Hearing (where the ear hears each part, the centre of its loudness at its level
//     in the mix, core/hearing) or Signal (its spectral centre), switched in the top bar and kept
//     per user, Hearing until the user switches; the listening level Hearing works at, quiet,
//     normal or loud, goes to the analysis by mixdomeListening(name) as the response does;
//   - masking: the part whose details are shown goes to the analysis by mixdomeFocus(slot), -1
//     for none, and each scene carries what covers it (m): per octave band how far it stands over
//     or under the threshold the rest of the mix sets, how far its level stands over where the
//     average listener picks an instrument out of a mix, and the parts that cover it most;
//   - the buses (bu): where MixDome Bus First and Bus Last stand, the sound itself says where each
//     part is and whether that is sure (w, 2), la seconds behind what is heard; the line under the
//     top bar says what is missing and at which bus; a bus's parts can be drawn as one shape
//     (mixdomeSet(its Bus Last's slot, {whole})); the list has the buses in a place of their own;
//   - the top bar shows how much of the mix the Nodes explain (each scene's x, the share no Node
//     explains), and the line under it a notice when it stays low: sound from no Node (a track
//     without one, noise, an effect that changes over time);
//   - a part's details give its confidence (how far off its level in the mix can be, dB) and,
//     when the split between it and another part is in doubt, that part;
//   - the top bar names the point the figures are measured at: before the master's processing
//     (the Stage's own mix), as heard after it (a Node last on the master set to After master,
//     the tap), or after processing the Stage cannot follow (the analysis's detector); a part is
//     drawn as sure only when the analysis says so, else faint, its details giving the reasons
//     and Hearing's octave bands where its level is less sure; the notice names the detector's
//     cause; a Node that holds the whole mix is asked about (After master, bus or part);
//   - the window's areas keep their places and sizes whatever they show (index.html): the top
//     bar's items, the line under it, the panel of parts and buses on the left (the list as a tree
//     of buses unless nearest first is chosen, and the view's controls under it), the details on the
//     right (the editor, the numbers, the mix's own while no part is shown, and the key), each panel
//     hidden on its own to a rail; a label on the stage keeps its side;
//   - what the stage draws, never what the analysis does: each row's Follow (the part's hidden
//     setting, kept with the project) and Solo; Colour by, Labels and Show; Hold, Snapshot A and
//     Compare; a part's sign (its reason's kind while faint, else what it is), on its label or alone
//     over its shape; a part goes sure only after the analysis has said so for M.SURE_HOLD_S;
//   - the height on the ERB scale, ear level at 2 kHz and the band from 1 to 3.5 kHz, and a scale
//     of heights at the stage's left edge (stage_map.js);
//   - the language: English or Vietnamese, or as Windows' display language is, every text from
//     strings.js; the theme: Dark, Light, Pure black, Pure white, or as Windows is set; both kept
//     per user, and told to the plug-in (mixdomeTheme, mixdomeLanguage) for its own window.
// In a plain browser (no plug-in) the page waits; window.mixdome.scene can be called by hand.

import * as THREE from "./vendor/three/three.module.min.js";
import * as M from "./stage_map.js";
import { STRINGS } from "./strings.js";

const $ = (id) => document.getElementById(id);
const css = (v) => getComputedStyle(document.documentElement).getPropertyValue(v).trim();
// colours for parts the host gives none, and the editor's swatches: colours of Sanzo Wada's
// 配色總鑑, light ones on the dark grounds (空色, 柑子色, 紅梅色, 水浅葱, 若草色, 鬱金色, 鳩羽紫,
// 鴇色, 青磁色, 銀鼠) and deep ones on the light grounds (浅縹, 銀煤竹, 長春色, 納戸鼠, 麹塵,
// 臙脂色, 半色, 梅紫, 緑色, 藍鼠); the page's own colours are set in index.html
const PALETTES = {
  dark: ["#8eabd7", "#ff9705", "#de668b", "#60bec1", "#b9ca31", "#ffd505", "#ad7bcf", "#ffc2dd", "#8ac6ac", "#bec8cb"],
  light: ["#5376d1", "#af6a14", "#c6606f", "#0f919b", "#7f8312", "#e31119", "#9a5fc7", "#be47ab", "#1d875c", "#4b646b"],
};
const lightGround = (th) => th === "light" || th === "white";
let PALETTE = lightGround(document.documentElement.dataset.theme) ? PALETTES.light : PALETTES.dark;
const F_STAGE = 1, F_RUNNING = 2, F_SILENT = 4, F_LAG = 8, F_FREE = 16, F_EST = 32, F_FOUNDBUS = 64, F_INSOLVE = 128, F_OFFLINE = 256;
const F_TAP = 512, F_LOOKSAFTER = 1024, F_SURE = 2048, F_BYSOUND = 4096, F_WHOLE = 8192, F_FOLDED = 16384;
const M_READY = 1, M_NOPLACE = 2, NO_VALUE = -1000; // the masking's flags, and a value it does not have
const FADE_DB = 18;  // how far back a silent part moves while it fades
const FADE_TAU = 0.45; // seconds: how fast it fades
const UNSURE = 0.4;  // how strongly a part not drawn as sure is drawn, against a sure one
const SURE_TAU = 0.6; // seconds: how fast it goes faint or comes back (it goes sure only after M.SURE_HOLD_S)
const LOUD_DB = 12;   // Labels: Loud names the parts within this of the loudest
const LABEL_HOLD_MS = 500; // a label left out for want of room comes back only after this long with room
const call = (name, ...args) => { const f = window[name]; if (typeof f === "function") try { f(...args); } catch (e) {} };
const store = {
  get: (k) => { try { return localStorage.getItem(k); } catch (e) { return null; } },
  set: (k, v) => { try { localStorage.setItem(k, v); } catch (e) {} },
};

// ---------- the language ----------
// English, Vietnamese, or as Windows' display language is (WebView2 gives it as the browser's
// own). Every text the window writes comes from strings.js through t(); numbers through dec(),
// which writes Vietnamese with a decimal comma. A key a language lacks falls back to English.
const LANGS = ["en", "vi", "system"];
const LANG_BUTTONS = { en: "gen", vi: "gvi", system: "gsystem" };
let langChoice = "system";
{ const v = store.get("mixdome-stage-lang"); if (LANGS.includes(v)) langChoice = v; }
const windowsLang = () => (((navigator.languages && navigator.languages[0]) || navigator.language || "en").toLowerCase().startsWith("vi") ? "vi" : "en");
let lang = langChoice === "system" ? windowsLang() : langChoice;
function t(key, ...args) {
  const own = STRINGS[lang] || STRINGS.en;
  const e = key in own ? own[key] : STRINGS.en[key];
  return typeof e === "function" ? e(...args) : e === undefined ? key : e;
}
const dec = (v, digits) => { const s = v.toFixed(digits); return lang === "vi" ? s.replace(".", ",") : s; };

// ---------- the scene ----------
const canvas = $("stage");
const renderer = new THREE.WebGLRenderer({ canvas, antialias: true, alpha: true });
renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
renderer.setClearColor(0x000000, 0);
const scene = new THREE.Scene();
const camera = new THREE.PerspectiveCamera(42, 1, 0.1, 100); // its field of view: resize()
const hemi = new THREE.HemisphereLight(0xe6edff, 0x272512, 2.4); scene.add(hemi); // its ground colour: buildRoom
const sun = new THREE.DirectionalLight(0xfff3e2, 1.6); sun.position.set(3, 9, 5); scene.add(sun);
const target = new THREE.Vector3(0, 1.9, -3.3);
const VIEWS = { v3d: { yaw: -0.12, pitch: 0.36, r: 6.0 }, vtop: { yaw: 0, pitch: 1.5, r: 9.0 }, vfront: { yaw: 0, pitch: 0.06, r: 7.0 } };
const cam = Object.assign({}, VIEWS.v3d);
const vec = (p) => new THREE.Vector3(p.x, p.y, p.z);
const at = (az, dist, y) => vec(M.posOf(az, dist, y));

// The room: the floor with its level rings, the back wall's height scale, ear level (2 kHz)
// through the speakers' tweeters and the listener's ears, the band where hearing listens closest
// (1 to 3.5 kHz) on the wall, the speakers on their stands, the listener.
const RINGS_DB = [0, -10, -20, -30];
const DECADES_HZ = [100, 1000, 10000];
const room = new THREE.Group(); scene.add(room);
function line(points, color, opacity = 1) {
  const l = new THREE.Line(new THREE.BufferGeometry().setFromPoints(points),
    new THREE.LineBasicMaterial({ color, transparent: opacity < 1, opacity }));
  room.add(l);
  return l;
}
function arc(dist, y) {
  const pts = [];
  for (let a = -M.FLOOR_DEG; a <= M.FLOOR_DEG; a += 2) pts.push(at(a, dist, y));
  return pts;
}
function buildRoom() {
  for (const c of [...room.children]) {
    room.remove(c);
    c.traverse((o) => { if (o.geometry) o.geometry.dispose(); if (o.material) o.material.dispose(); });
  }
  const C = (v) => new THREE.Color(css(v));
  const floorC = C("--floor"), floorHi = C("--floor-hi"), grid = C("--grid"), accent = C("--accent"), second = C("--second"), gear = C("--gear");
  hemi.groundColor.copy(C("--raise"));
  // the floor: a sector of 65 degrees each side, lighter towards the listener
  const fg = new THREE.CircleGeometry(M.FLOOR_R, 96, Math.PI / 2 - M.FLOOR_DEG * Math.PI / 180, 2 * M.FLOOR_DEG * Math.PI / 180);
  const fp = fg.attributes.position, cols = [];
  for (let i = 0; i < fp.count; i++) {
    const c = floorHi.clone().lerp(floorC, Math.min(1, Math.hypot(fp.getX(i), fp.getY(i)) / M.FLOOR_R));
    cols.push(c.r, c.g, c.b);
  }
  fg.setAttribute("color", new THREE.Float32BufferAttribute(cols, 3));
  const floor = new THREE.Mesh(fg, new THREE.MeshBasicMaterial({ vertexColors: true, side: THREE.DoubleSide }));
  floor.rotation.x = -Math.PI / 2; room.add(floor);
  // the room's lines are kept faint, so that the parts stand out from them
  for (const db of RINGS_DB) line(arc(M.distOf(db), 0.004), grid, db === 0 ? 0.8 : 0.45);
  for (let a = -M.FLOOR_DEG; a <= M.FLOOR_DEG; a += 10) {
    const speaker = Math.abs(a) === M.SPEAKER_DEG;
    line([at(a, 0.35, 0.005), at(a, M.FLOOR_R, 0.005)], speaker ? second : grid, speaker ? 0.35 : a === 0 ? 0.45 : 0.28);
  }
  // the back wall: its edges, and the height scale from 20 Hz to 20 kHz (its top), the decades
  // stronger than the lines between them
  const top = M.BASE + M.HEIGHT;
  for (const a of [-M.FLOOR_DEG, M.FLOOR_DEG]) line([at(a, M.FLOOR_R, 0), at(a, M.FLOOR_R, top)], grid, 0.45);
  for (const hz of M.SCALE_HZ) line(arc(M.FLOOR_R, M.yOf(hz)), grid, DECADES_HZ.includes(hz) ? 0.3 : hz === M.Y_HI ? 0.2 : 0.14);
  // ear level, on the wall and as the listening triangle between the speakers and the listener
  line(arc(M.FLOOR_R, M.EAR_Y), accent, 0.6);
  const spk = [-M.SPEAKER_DEG, M.SPEAKER_DEG].map((s) => at(s, M.SPEAKER_DIST, M.EAR_Y));
  const ears = new THREE.Vector3(0, M.EAR_Y, 0);
  line([spk[0], ears, spk[1], spk[0]], second, 0.35);
  // the speakers: the tweeter at ear level, facing the listener, on a thin stand; drawn as their
  // edges alone, as the listener is, since from the 3D view they stand in front of the parts
  const gearMat = new THREE.MeshLambertMaterial({ color: gear, transparent: true, opacity: 0.6, depthWrite: false });
  const coneMat = new THREE.MeshBasicMaterial({ color: C("--bg") });
  for (const p of spk) {
    const g = new THREE.Group(); g.position.copy(p); g.lookAt(ears); room.add(g);
    const box = new THREE.LineSegments(new THREE.EdgesGeometry(new THREE.BoxGeometry(0.36, 0.6, 0.3)), new THREE.LineBasicMaterial({ color: gear, transparent: true, opacity: 0.7 }));
    box.position.y = -0.12; g.add(box);
    const tweeter = new THREE.Mesh(new THREE.CircleGeometry(0.05, 20), coneMat); tweeter.position.set(0, 0, 0.152); g.add(tweeter);
    const woofer = new THREE.Mesh(new THREE.CircleGeometry(0.11, 28), coneMat); woofer.position.set(0, -0.25, 0.152); g.add(woofer);
    const h = M.EAR_Y - 0.42;
    const stand = new THREE.Mesh(new THREE.CylinderGeometry(0.012, 0.012, h, 6), gearMat); stand.position.set(p.x, h / 2, p.z); room.add(stand);
    const foot = new THREE.Mesh(new THREE.CylinderGeometry(0.16, 0.16, 0.02, 24), gearMat); foot.position.set(p.x, 0.01, p.z); room.add(foot);
  }
  // the listener: a ring at ear level with a tick for the nose, facing ahead (-z), and the two
  // ears; nothing below it, so that it hides none of the parts behind it
  const ring = [];
  for (let a = 0; a <= 360; a += 10) ring.push(new THREE.Vector3(0.2 * Math.sin(a * Math.PI / 180), M.EAR_Y, 0.2 * Math.cos(a * Math.PI / 180)));
  line(ring, accent, 0.9);
  line([new THREE.Vector3(-0.07, M.EAR_Y, -0.19), new THREE.Vector3(0, M.EAR_Y, -0.32), new THREE.Vector3(0.07, M.EAR_Y, -0.19)], accent, 0.9);
  const earMat = new THREE.MeshBasicMaterial({ color: accent });
  for (const s of [-1, 1]) { const e = new THREE.Mesh(new THREE.SphereGeometry(0.025, 12, 8), earMat); e.position.set(s * 0.2, M.EAR_Y, 0); room.add(e); }
  // the band where hearing listens closest, 1 to 3.5 kHz: a light band on the wall between two lines
  const y0 = M.yOf(M.BAND_LO), y1 = M.yOf(M.BAND_HI), pos = [], idx = [];
  for (let a = -M.FLOOR_DEG, k = 0; a <= M.FLOOR_DEG; a += 2, k++) {
    const p0 = at(a, M.FLOOR_R - 0.01, y0), p1 = at(a, M.FLOOR_R - 0.01, y1);
    pos.push(p0.x, p0.y, p0.z, p1.x, p1.y, p1.z);
    if (k) idx.push(2 * k - 2, 2 * k - 1, 2 * k, 2 * k - 1, 2 * k + 1, 2 * k);
  }
  const bg = new THREE.BufferGeometry(); bg.setAttribute("position", new THREE.Float32BufferAttribute(pos, 3)); bg.setIndex(idx);
  room.add(new THREE.Mesh(bg, new THREE.MeshBasicMaterial({ color: accent, transparent: true, opacity: 0.07, side: THREE.DoubleSide, depthWrite: false })));
  line(arc(M.FLOOR_R, y0), accent, 0.25); line(arc(M.FLOOR_R, y1), accent, 0.25);
}

// ---------- labels ----------
// A label is measured only when its text changes, stands where a transform puts it, and every
// write comes after every read (ReaperForVisual: measured every frame, 120 labels cost 15-21 ms).
// A part's label goes above it, else to its right, its left or below it, wherever it overlaps no
// label placed before it; at most MAX_LABELS parts are labelled. So that labels do not jump: the
// labels shown in the last frame are placed before the others (the selected part's and the one
// under the mouse first of all, then nearest first), each tries the side it had first, and a label
// left out for want of room comes back only after LABEL_HOLD_MS with room for it.
const MAX_LABELS = 80;
const labelsEl = $("labels");
function label(cls) {
  const el = document.createElement("div");
  el.className = cls; el.style.display = "none";
  labelsEl.appendChild(el);
  return { el, cls, html: "", w: null, h: null, x: 0, y: 0, want: false, place: false, shown: false, tx: null, ty: null, part: false,
    placed: false, side: -1, roomSince: null };
}
function setLabel(L, html, cls) {
  if (html !== L.html) { L.el.innerHTML = html; L.html = html; L.w = null; }
  if (cls !== L.cls) { L.el.className = cls; L.cls = cls; }
}
const guides = [];
function guide(text, pos, cls = "lbl guide") { const L = label(cls); guides.push({ L, pos, text, cls }); }
function labelGuides() { for (const g of guides) setLabel(g.L, esc(g.text()), g.cls); for (const r of RULER) if (r.hz === M.EAR_HZ) r.el.textContent = t("g_ear"); rulerKey = ""; }
// in order of importance: a guide that would overlap one placed before it is left out
guide(() => t("g_band"), at(0, M.FLOOR_R + 0.05, M.yOf(M.BAND_HI) + 0.12), "lbl guide ear");
guide(() => t("g_you"), new THREE.Vector3(0, M.EAR_Y + 0.3, 0.1));
guide(() => "L 30°", at(-M.SPEAKER_DEG, M.SPEAKER_DIST, M.EAR_Y + 0.5));
guide(() => "R 30°", at(M.SPEAKER_DEG, M.SPEAKER_DIST, M.EAR_Y + 0.5));
for (const db of RINGS_DB) guide(() => (db === 0 ? t("g_mix") : `−${-db} dB`), at(M.SPEAKER_DEG + 14, M.distOf(db), 0.02));
// The height's scale at the stage's left edge (the wall's own lines run out of the 3D view): each
// line's height where it stands at the speakers' distance straight ahead, ear level in its colour
// and the band beside it; a line too close to the one under it is left out, and in the view from
// above, where heights do not show, the scale is not drawn.
const rulerEl = document.createElement("div"); rulerEl.id = "ruler"; labelsEl.appendChild(rulerEl);
const rulerBand = document.createElement("div"); rulerBand.className = "rband"; rulerEl.appendChild(rulerBand);
const RULER = M.SCALE_HZ.map((hz) => {
  const el = document.createElement("div");
  el.className = "rt" + (hz === M.EAR_HZ ? " ear" : "");
  el.textContent = hz >= 1000 ? `${hz / 1000} kHz` : `${hz} Hz`; // ear level's: its name too (labelGuides)
  rulerEl.appendChild(el);
  return { hz, el };
});
let rulerKey = "";
function placeRuler() {
  const h = canvas.clientHeight, on = cam.pitch < 1.1 && h > 0;
  if (!on) { if (rulerKey !== "off") { rulerEl.style.display = "none"; rulerKey = "off"; } return; }
  const yOn = (hz) => { const s = onScreen(at(0, M.SPEAKER_DIST, M.yOf(hz))); return s ? Math.round(s.y) : null; };
  const ys = RULER.map((r) => yOn(r.hz)), b0 = yOn(M.BAND_LO), b1 = yOn(M.BAND_HI), key = ys.join(",") + `|${b0},${b1}`;
  if (key === rulerKey) return;
  if (rulerKey === "off" || rulerKey === "") rulerEl.style.display = "";
  rulerKey = key;
  let above = Infinity;
  RULER.forEach((r, i) => {
    const y = ys[i], show = y !== null && y > 4 && y < h - 4 && (above - y >= 13 || r.hz === M.EAR_HZ);
    r.el.style.display = show ? "" : "none";
    if (show) { r.el.style.top = `${y}px`; above = y; }
  });
  const band = b0 !== null && b1 !== null;
  rulerBand.style.display = band ? "" : "none";
  if (band) { rulerBand.style.top = `${Math.min(b0, b1)}px`; rulerBand.style.height = `${Math.abs(b0 - b1)}px`; }
}

// ---------- the parts ----------
const sphereGeo = new THREE.SphereGeometry(1, 32, 20);
const footGeo = new THREE.CircleGeometry(1, 32); footGeo.rotateX(-Math.PI / 2); // a part's mark on the floor
const parts = new Map(); // by slot
let loudestRel = 0, mixPart = null, lastScene = null, pendingAck = null, appliedNumber = null, sceneAt = 0;
let tapMix = null; // the mix after the master's processing, from the tap in use (applyScene)
// the mix as the figures show it: as heard after the master's processing when the tap is in use
const mixShown = () => tapMix || mixPart;
let masking = null; // what covers the focus, from the newest scene (applyScene)
let way = M.WAY_ESTIMATE, late = 0, buses = []; // what the sound has a say in, how late its figures are (s), and the buses (applyScene)
let threshold = 40;
{ const v = Number(store.get("mixdome-stage-floor")); if (v >= 20 && v <= 60) threshold = v; }
// the analysis's response (how fast the parts follow the music), as the link numbers them: the
// user's choice, and what the newest scene was worked out with
const RESPONSES = ["normal", "fast", "slow"]; // as the link numbers them
let response = "normal", sceneResponse = null;
{ const v = store.get("mixdome-stage-response"); if (RESPONSES.includes(v)) response = v; }
// the height's measure: Hearing (core/hearing's heard centre) or Signal (the spectral centre)
const HEIGHTS = ["hearing", "signal"];
let height = "hearing", appliedHeight = null;
{ const v = store.get("mixdome-stage-height"); if (HEIGHTS.includes(v)) height = v; }
// how loud the user listens, for Hearing (as the link numbers them)
const LISTENINGS = ["normal", "quiet", "loud"]; // as the link numbers them
let listening = "normal";
{ const v = store.get("mixdome-stage-listening"); if (LISTENINGS.includes(v)) listening = v; }
// the analysis details: shown on a click in About, kept per user
let dev = store.get("mixdome-stage-dev") === "1";
const allLabels = () => guides.map((g) => g.L).concat([...parts.values()].map((p) => p.L));

// ---------- names, colours, roles ----------
// Per slot, from the link: hf hc hi hn what the host says (flags, colour, index, name), f c r h n
// what the user set (flags, colour, role, hidden, name). A part's name and colour: the user's,
// else the host's (a colour that is a plain grey is the host's lack of one: Cubase gives its mixer's
// grey to every track the user has not coloured), else "Node N" and the palette.
const H_NAME = 1, H_COLOUR = 2, H_INDEX = 4, S_NAME = 1, S_COLOUR = 2, S_ROLE = 4, S_HIDDEN = 8, S_WHOLE = 16;
const ROLES = ["part", "bus", "return", "after"];
const labelsOf = new Map();
const hex6 = (v) => "#" + (v & 0xffffff).toString(16).padStart(6, "0");
function greyish(v) {
  const r = (v >> 16) & 255, g = (v >> 8) & 255, b = v & 255, hi = Math.max(r, g, b), lo = Math.min(r, g, b);
  return hi === 0 || (hi - lo) / hi < 0.12;
}
const saidName = (slot) => { const l = labelsOf.get(slot); return l && (l.hf & H_NAME) && l.hn ? l.hn : ""; };
function hostName(p) { return saidName(p.slot) || t(p.whole ? "bus_n" : "node_n", p.slot); }
function nameOf(p) { const l = labelsOf.get(p.slot); return l && (l.f & S_NAME) && l.n ? l.n : hostName(p); }
function hostColour(p) {
  const l = labelsOf.get(p.slot);
  return l && (l.hf & H_COLOUR) && !greyish(l.hc) ? hex6(l.hc) : PALETTE[(p.slot - 1) % PALETTE.length];
}
function colourOf(p) { const l = labelsOf.get(p.slot); return l && (l.f & S_COLOUR) ? hex6(l.c) : hostColour(p); }
function roleOf(p) { const l = labelsOf.get(p.slot); return l && (l.f & S_ROLE) ? ROLES[l.r] || "part" : "part"; }
function hiddenByUser(p) { const l = labelsOf.get(p.slot); return !!(l && (l.f & S_HIDDEN) && l.h); }
// A bus is named by its Bus Last's settings, else as the host names its channel; the master, "the
// master". busAt: the bus a Bus First's slot begins (0: the master's, with or without a Bus First).
const busAt = (first) => buses.find((b) => (first === 0 ? M.isMaster(b) : b.first === first)) || null;
function busName(b) {
  if (!b || M.isMaster(b)) return t("the_master");
  const l = labelsOf.get(b.last);
  return (l && (l.f & S_NAME) && l.n) || saidName(b.last) || saidName(b.first) || t("bus_n", b.last >= 0 ? b.last : b.first);
}
const isWhole = (last) => { const l = labelsOf.get(last); return !!(l && (l.f & S_WHOLE)); };
// the host's track number, where it gives one (the list's track order)
function trackOf(p) { const l = labelsOf.get(p.slot); return l && (l.hf & H_INDEX) && l.hi > 0 ? l.hi : null; }
// the Node after the master's processing: the tap in use, or one the user set as that
const isAfter = (p) => p.tap || roleOf(p) === "after";
// the time the drawing stands at (s): now, or when the picture was held (Hold)
let held = false, heldAt = 0, heldScene = null;
const nowS = () => (held ? heldAt : performance.now() / 1000);
// drawn faint: a part the analysis does not give as sure, or has given as sure for less than
// M.SURE_HOLD_S on end (buses are drawn as they sound)
const drawnSure = (p) => p.tgt.isSure && M.heldSure(p.sureSince, nowS());
const unsure = (p) => !!p.tgt && !drawnSure(p) && roleOf(p) !== "bus" && !isAfter(p);
// in its hold: sure by the analysis, not yet drawn as sure
const inHold = (p) => !!p.tgt && p.tgt.isSure && !drawnSure(p) && roleOf(p) !== "bus" && !isAfter(p);
// not drawn and not counted: its bus is drawn as one shape in its place
const apart = (p) => !p.folded;
// the bus a part goes into as far as is known: now, else when it was last placed (-1 for none yet)
const treeBus = (p) => (typeof p.knownBus === "number" ? p.knownBus : p.bus);

function dress(p) {
  const col = colourOf(p), outline = roleOf(p) !== "part";
  if (col !== p.color) {
    p.color = col;
    paint(p);
  }
  if (outline !== p.mesh.material.wireframe) { p.mesh.material.wireframe = outline; p.mesh.material.needsUpdate = true; }
  const r = rows.get(p.slot);
  if (r && r.dot) r.dot.style.background = col;
}
// What the stage paints a part in, by Colour by: its own colour; its bus's (the bus it goes into, by
// that bus's colour; a part straight into the master in the ink's faint grey); sure or faint (the
// faint ones still settling in their own colour); or its reason's, as its sign has it.
const COLOUR_BYS = ["own", "bus", "sure", "reason"];
let colourBy = "own", KCOL = {};
{ const v = store.get("mixdome-stage-colour"); if (COLOUR_BYS.includes(v)) colourBy = v; }
function readKindColours() {
  KCOL = { ok: css("--ok"), warn: css("--warn"), none: css("--ink-3") };
  for (const k of ["setup", "effect", "settle", "overlap"]) KCOL[k] = css(`--k-${k}`);
}
function paintOf(p) {
  if (colourBy === "own" || !p.tgt) return p.color;
  if (colourBy === "bus") {
    if (p.whole) return p.color;
    const b = busAt(treeBus(p));
    return !b || M.isMaster(b) ? KCOL.none : colourOf({ slot: b.last >= 0 ? b.last : b.first });
  }
  if (!unsure(p)) return KCOL.ok;
  const k = faintKind(p);
  return colourBy === "sure" ? (k === "settle" ? KCOL.settle : KCOL.warn) : KCOL[k] || KCOL.settle;
}
function paint(p) {
  const col = paintOf(p);
  if (col === p.paint) return;
  p.paint = col;
  for (const m of [p.mesh.material, p.foot.material, p.drop.material]) m.color.set(col);
  p.lit = null; // the glow is set again with the new colour
}
function applyLabels(list) {
  labelsOf.clear();
  for (const l of list || []) labelsOf.set(l.s, l);
  for (const p of parts.values()) dress(p);
  renderList();
  showDetail(detailed(), true);
}
function setPart(p, what) {
  if (!p) return;
  call("mixdomeSet", p.slot, what);
}

function newPart(slot) {
  const color = PALETTE[(slot - 1) % PALETTE.length];
  const mesh = new THREE.Mesh(sphereGeo, new THREE.MeshLambertMaterial({ color, transparent: true, opacity: 0.92 }));
  const foot = new THREE.Mesh(footGeo, new THREE.MeshBasicMaterial({ color, transparent: true, opacity: 0.2, depthWrite: false }));
  const dropGeo = new THREE.BufferGeometry();
  dropGeo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(6), 3));
  const drop = new THREE.Line(dropGeo, new THREE.LineBasicMaterial({ color, transparent: true, opacity: 0.3 }));
  drop.frustumCulled = false; // its points move every frame; its bounds are never worked out
  for (const o of [mesh, foot, drop]) { o.visible = false; scene.add(o); }
  const p = { slot, mesh, foot, drop, L: label("lbl"), color: null, paint: null, lit: null, cur: null, tgt: null, last: null, fade: 1, sureK: UNSURE, show: false,
    sureSince: null, wasQuiet: false };
  mesh.userData.p = p;
  dress(p);
  return p;
}
function dropPart(p) {
  for (const o of [p.mesh, p.foot, p.drop]) { scene.remove(o); o.material.dispose(); }
  p.drop.geometry.dispose();
  p.L.el.remove();
  dropGhost(p.slot);
  if (selected === p) selected = null;
  if (hovered === p) hovered = null;
  if (pointed === p) pointed = null;
}

// A scene from the plug-in: p, [slot, flags, x, y (Hz), z (dB against the mix), width (%), lag,
// lag peak, offset, and the same four Estimated, and the fit; then Hearing's: the centre of the
// part's loudness (Hz, 0 for none), where a quarter and three quarters of it lie below, its
// loudness (sones) and that by octave band, 31.5 Hz to 16 kHz; its confidence, 0 to 1, the
// slot of the part it shares its sound with, -1 for none, why it is not drawn as sure (0 when it
// is, F_SURE; stage_map.reasonsOf), its sure bands (bit b: the analysis's band b), the bus it goes
// into (its Bus First's slot, 0 the master), the bus that why is about, -1 for none, and how far off
// its level can be, dB (F_BYSOUND)] for each
// part, slot 0 the mix itself, and the tap (F_TAP) the mix after the master's processing. The Own values when the part is not Estimated (F_EST), the Estimated ones when it is;
// Hearing's at its level in the mix when Estimated, else as its track sends it. m, the masking of
// the focus: [slot (-1 none), flags, heard out (dB), the octave bands' margins (dB), [[slot,
// share, 1 when much of its sound goes with the focus] of the parts covering it most]], NO_VALUE
// where there is none. x: the share of the mix no Node explains, 0 to 1 (-1: none yet); sh: the
// size of the mix's time shift, samples; t: the tap's slot (-1: none); d: the detector's cause
// (stage_map's CAUSE_), ev its evidence; ad: the share of the sound after the master's
// processing its gains do not explain (saturation, noise), ab the same per analysis band, and mv
// how fast the processing moves its gain per band (dB from frame to frame). w, la, bu: way, late and
// buses above (stage_map.busesOf). A bus drawn as one shape (F_WHOLE) is a part by its Bus Last's slot.
// null: no Stage holds the session's stage (a second Stage's window whose first was removed):
// the stage empties and the window waits for one.
function applyScene(s) {
  if (!s) {
    lastScene = null;
    mixPart = null;
    tapMix = null;
    masking = null;
    way = M.WAY_ESTIMATE; late = 0; buses = [];
    for (const p of parts.values()) dropPart(p);
    parts.clear();
    appliedNumber = null;
    pendingAck = null;
    renderList();
    renderState();
    showPoint();
    showMatch();
    showCost();
    showDetail(detailed());
    return;
  }
  // a held picture: the scene is answered, so that the plug-in goes on, and kept for when the
  // picture is let go
  if (held && s !== lastScene) { heldScene = s; pendingAck = s.n; return; }
  lastScene = s;
  sceneAt = performance.now();
  const seen = new Set();
  mixPart = null;
  tapMix = null;
  way = s.w | 0; late = typeof s.la === "number" ? s.la : 0; buses = M.busesOf(s.bu);
  for (const a of s.p || []) {
    const [slot, flags, x, hz, z, width, lag, peak, offset, ex, ey, ez, ew, fit, hy, hyLo, hyHi, sone, oct, conf, shares, why, sureBands, bus = -1, whyBus = -1, doubt = 0] = a;
    const hear = typeof hy === "number" ? { hz: hy, lo: hyLo, hi: hyHi, sone, oct: oct || [], inMix: (flags & F_EST) !== 0 } : null;
    if (flags & F_STAGE) { mixPart = { x, hz, width, flags, hear }; continue; }
    seen.add(slot);
    let p = parts.get(slot);
    if (!p) { p = newPart(slot); parts.set(slot, p); }
    const quiet = (flags & F_SILENT) !== 0 || (flags & F_RUNNING) === 0;
    p.debug = { flags, lag, peak, offset, fit, why, sureBands, own: { x, hz, z, width } };
    p.est = (flags & F_EST) !== 0;
    p.foundBus = (flags & F_FOUNDBUS) !== 0;
    p.looksAfter = (flags & F_LOOKSAFTER) !== 0;
    p.tap = (flags & F_TAP) !== 0;
    p.whole = (flags & F_WHOLE) !== 0;
    p.folded = (flags & F_FOLDED) !== 0;
    p.bus = bus;
    if (bus >= 0) p.knownBus = bus; // a silent part's way is not known: it keeps the last that was
    // the tap in use: the mix as heard, its own numbers (its level against the Stage's mix)
    if (p.tap && !quiet) tapMix = { x, hz, z, width, flags, hear };
    if (quiet) {
      p.wasQuiet = true; // heard again, its run of sure scenes begins anew
      // silent, or its Node no longer runs: it moves back from where it was last heard and fades
      p.tgt = p.last ? Object.assign({}, p.last, { fading: true, hz: height === "hearing" ? p.last.heardHz : p.last.sigHz }) : null;
      continue;
    }
    // the height by the switch: Hearing's centre, or (before its first, or with nothing of it
    // heard) the last it had, else Signal's; the fit, the confidence and the part it shares its
    // sound with kept with the values: a part gone silent keeps the ones it had when last heard
    // (the scene's own fit is 0 then, with nothing of it in the window)
    const sigHz = p.est ? ey : hz;
    if (hear && hear.hz > 0) p.lastHeardHz = hear.hz;
    const heardHz = p.lastHeardHz || sigHz;
    const shown = height === "hearing" ? heardHz : sigHz;
    // how sure: the analysis's word (F_SURE), why not (its reasons) and its sure bands, kept with
    // the values as the confidence is; the point they were measured at with them (through the tap
    // whenever it is in use, the detector on or not: stage_map.partPointOf)
    const confidence = typeof conf === "number" && conf > 0 ? conf : null, with_ = typeof shares === "number" && shares >= 0 ? shares : null;
    const isSure = (flags & F_SURE) !== 0, reasons = p.est || way === M.WAY_DECIDES ? M.reasonsOf(why | 0, s.d, way) : [];
    p.sureSince = M.sureSince(p.wasQuiet ? null : p.sureSince, isSure, sceneAt / 1000);
    p.wasQuiet = false;
    const point = way === M.WAY_DECIDES ? "stage" : M.partPointOf(s.t), bySound = (flags & F_BYSOUND) !== 0;
    p.tgt = p.est ? { az: ex, hz: shown, sigHz, heardHz, hear, rel: ez, width: ew, corr: M.corrOfWidth(ew), fading: false, est: true, fit, conf: confidence, with: with_,
        isSure, reasons, whyBus, sureBands: sureBands | 0, point, bySound, doubt }
      : { az: x, hz: shown, sigHz, heardHz, hear, rel: z, width, corr: M.corrOfWidth(width), fading: false, est: false, isSure: false, reasons, whyBus, sureBands: 0, point };
    p.last = p.tgt;
  }
  for (const [slot, p] of parts) if (!seen.has(slot)) { dropPart(p); parts.delete(slot); } // its Node was removed
  masking = Array.isArray(s.m) ? { slot: s.m[0], flags: s.m[1], heardOut: s.m[2], margins: s.m[3] || [], covers: s.m[4] || [] } : null;
  loudestRel = -Infinity;
  for (const p of parts.values()) if (p.tgt && !p.tgt.fading && apart(p) && !hiddenByUser(p) && !isAfter(p)) loudestRel = Math.max(loudestRel, p.tgt.rel);
  if (loudestRel === -Infinity) loudestRel = 0;
  appliedNumber = s.n;
  appliedHeight = height;
  sceneResponse = RESPONSES[s.r] || null;
  pendingAck = s.n; // answered after the next screen frame is drawn
  renderState();
  showPoint();
  showMatch();
  showCost();
  showDetail(detailed());
}

// What a part's look does not say by itself: [what it is, its short mark, why]. The reasons it is
// drawn faint by stage_map.reasonsOf's names; each is marked "measuring" or "less sure".
const REASON_MARKS = { following: "measuring", nolast: "lesssure", busstart: "lesssure", noplace: "lesssure", twice: "lesssure", busend: "lesssure", busmoves: "lesssure", behind: "lesssure", measuring: "measuring", processing: "lesssure", nonode: "lesssure", unfollowed: "lesssure", shared: "lesssure", unexplained: "lesssure" };
function marks(p) {
  const tg = p.tgt, m = [];
  if (!tg) return m;
  const add = (id, mark = id, about = null) => m.push([id, t(`mk_${mark}`), t(`why_${id}`, about === null ? "" : busName(about), about !== null && M.isMaster(about))]);
  if (p.whole) { const b = buses.find((x) => x.last === p.slot); add(b && (b.flags & M.BUS_NO_FIRST) ? "nofirst" : "whole"); }
  if (roleOf(p) === "bus") add("bus");
  if (roleOf(p) === "return") add("return");
  if (isAfter(p)) add("after");
  if (p.looksAfter && roleOf(p) === "part") add("mixq");
  else if (p.foundBus && roleOf(p) === "part") add("busq");
  if (!tg.est && roleOf(p) !== "bus" && !isAfter(p) && !p.foundBus && !p.looksAfter && !p.whole) add("own");
  if (inHold(p)) add("hold", "measuring");
  if (!tg.isSure && !isAfter(p)) for (const r of tg.reasons) {
    // what a bus's end leaves, said by its look where it has one
    const id = r === "busend" && (buses.find((b) => b.first === tg.whyBus)?.flags & M.BUS_MOVES) ? "busmoves" : r;
    if (REASON_MARKS[id]) add(id, REASON_MARKS[id], busAt(tg.whyBus));
  }
  if (tg.fading) add("silent");
  if (tg.corr !== null && tg.corr < 0) add("antiphase");
  if (p.debug && (p.debug.flags & F_FREE)) add("ownclock");
  return m;
}

// The spread of one part in Hearing, the selected one or the one under the mouse: a thin upright
// bar from where a quarter of its heard loudness lies below to where three quarters do.
const spreadMat = new THREE.MeshBasicMaterial({ color: 0xffffff, transparent: true, opacity: 0.8, depthWrite: false });
const spreadBar = new THREE.Mesh(new THREE.CylinderGeometry(0.016, 0.016, 1, 8), spreadMat);
const spreadCapGeo = new THREE.CylinderGeometry(0.075, 0.075, 0.012, 20);
const spreadCaps = [new THREE.Mesh(spreadCapGeo, spreadMat), new THREE.Mesh(spreadCapGeo, spreadMat)];
for (const o of [spreadBar, ...spreadCaps]) { o.visible = false; o.renderOrder = 2; scene.add(o); }
let spreadFor = null, spreadLo = 0, spreadHi = 0;
function showSpread(dt) {
  const q = height === "hearing" ? pointed || hovered || selected : null;
  const h = q && q.show && q.tgt ? q.tgt.hear : null;
  const on = !!(h && h.lo > 0 && h.hi > 0);
  for (const o of [spreadBar, ...spreadCaps]) o.visible = on;
  if (!on) { spreadFor = null; return; }
  const lo = M.yOf(h.lo), hi = M.yOf(h.hi);
  if (spreadFor !== q) { spreadFor = q; spreadLo = lo; spreadHi = hi; spreadMat.color.set(q.paint); }
  else { spreadLo = M.ease(spreadLo, lo, dt); spreadHi = M.ease(spreadHi, hi, dt); }
  const pos = q.mesh.position;
  spreadBar.position.set(pos.x, (spreadLo + spreadHi) / 2, pos.z);
  spreadBar.scale.set(1, Math.max(0.002, spreadHi - spreadLo), 1);
  spreadCaps[0].position.set(pos.x, spreadLo, pos.z);
  spreadCaps[1].position.set(pos.x, spreadHi, pos.z);
}

// ---------- what the stage draws: Show, Solo, Snapshot and Compare ----------
// Show: every part heard, or only those drawn as sure. Solo: only the soloed rows of the list and
// what goes through them (a part's slot, or "b" and a bus's Bus First's slot). Neither changes the
// analysis, nor is it kept with the project.
const SHOW_MODES = ["all", "sure"];
let showMode = "all";
{ const v = store.get("mixdome-stage-show"); if (SHOW_MODES.includes(v)) showMode = v; }
const solo = new Set();
const busKey = (b) => `b${b.first >= 0 ? b.first : "L" + b.last}`;
const ownBus = (p) => (p.whole ? buses.find((b) => b.last === p.slot) || null : null);
function soloed(p) {
  if (!solo.size || solo.has(p.slot)) return true;
  const own = ownBus(p);
  if (own && solo.has(busKey(own))) return true;
  return M.pathOf(own ? own.into : treeBus(p), buses).some((first) => solo.has(`b${first}`));
}
const viewed = (p) => (showMode !== "sure" || !unsure(p)) && soloed(p);
// Snapshot A: where every part drawn is now, kept while the window is open; Compare draws A as an
// outline of each part where it was, with a line to where it is now (by the height's switch now).
let snapA = null, snapTime = null, comparing = false;
const ghosts = new Map(); // by slot: { mesh, line }
function takeSnapshot() {
  snapA = new Map();
  for (const p of parts.values()) if (p.show && p.tgt && !p.tgt.fading)
    snapA.set(p.slot, { az: p.tgt.az, heardHz: p.tgt.heardHz, sigHz: p.tgt.sigHz, rel: p.tgt.rel, corr: p.tgt.corr });
  snapTime = new Date();
  viewTexts();
}
function dropGhost(slot) {
  const g = ghosts.get(slot);
  if (!g) return;
  for (const o of [g.mesh, g.line]) { scene.remove(o); o.material.dispose(); }
  g.line.geometry.dispose();
  ghosts.delete(slot);
}
function showGhosts() {
  for (const [slot, g] of ghosts) if (!comparing || !snapA || !snapA.has(slot)) { g.mesh.visible = g.line.visible = false; }
  if (!comparing || !snapA) return;
  for (const [slot, a] of snapA) {
    const p = parts.get(slot);
    let g = ghosts.get(slot);
    if (!p || !p.show) { if (g) g.mesh.visible = g.line.visible = false; continue; }
    if (!g) {
      const mesh = new THREE.Mesh(sphereGeo, new THREE.MeshBasicMaterial({ wireframe: true, transparent: true, opacity: 0.3, depthWrite: false }));
      const lg = new THREE.BufferGeometry(); lg.setAttribute("position", new THREE.BufferAttribute(new Float32Array(6), 3));
      const line = new THREE.Line(lg, new THREE.LineBasicMaterial({ transparent: true, opacity: 0.55 }));
      line.frustumCulled = false;
      scene.add(mesh); scene.add(line);
      g = { mesh, line, col: null }; ghosts.set(slot, g);
    }
    if (g.col !== p.paint) { g.col = p.paint; g.mesh.material.color.set(p.paint); g.line.material.color.set(p.paint); }
    const hz = height === "hearing" ? a.heardHz : a.sigHz, dist = M.distOf(a.rel), r = M.radOf(a.rel), y = M.yOf(hz > 0 ? hz : 500);
    g.mesh.position.copy(at(a.az, dist, y));
    g.mesh.scale.set(M.acrossOf(M.widthDeg(a.corr), dist, r), r, r);
    g.mesh.rotation.set(0, -a.az * Math.PI / 180, 0);
    const d = g.line.geometry.attributes.position, q = p.mesh.position, o = g.mesh.position;
    d.setXYZ(0, o.x, o.y, o.z); d.setXYZ(1, q.x, q.y, q.z); d.needsUpdate = true;
    g.mesh.visible = g.line.visible = true;
  }
}

// ---------- each screen frame ----------
// selected: clicked (on the stage or in the list); hovered: a row of the list under the mouse;
// pointed: a part under the mouse on the stage
let last = performance.now(), selected = null, hovered = null, pointed = null, hiddenShown = 0;
const times = [], works = []; // the last screen frames: the time between them, and the work in each (ms)
const glow = new THREE.Color();
function update(dt) {
  const k = (cur, tgt) => M.ease(cur, tgt, dt);
  for (const p of parts.values()) {
    const tg = p.tgt;
    if (!tg) { p.mesh.visible = p.foot.visible = p.drop.visible = false; p.show = false; continue; }
    const rel = tg.fading ? tg.rel - FADE_DB : tg.rel;
    const dist = M.distOf(rel), r = M.radOf(rel), y = M.yOf(tg.hz > 0 ? tg.hz : 500);
    const across = M.acrossOf(M.widthDeg(tg.corr), dist, r);
    if (!p.cur) p.cur = { az: tg.az, dist, y, r, across };
    const c = p.cur;
    c.az = k(c.az, tg.az); c.dist = k(c.dist, dist); c.y = k(c.y, y); c.r = k(c.r, r); c.across = k(c.across, across);
    p.fade = tg.fading ? p.fade * Math.exp(-dt / FADE_TAU) : Math.min(1, p.fade + dt / FADE_TAU);
    p.sureK = M.ease(p.sureK, unsure(p) ? UNSURE : 1, dt, SURE_TAU);
    paint(p);
    p.show = p.fade > 0.03 && apart(p) && !M.belowFloor(tg.rel, loudestRel, threshold) && !hiddenByUser(p) && !isAfter(p) && viewed(p);
    p.mesh.visible = p.foot.visible = p.drop.visible = p.show;
    if (!p.show) continue;
    const pos = at(c.az, c.dist, c.y), turn = -c.az * Math.PI / 180;
    const lit = p === selected || p === hovered || p === pointed;
    const w = lit ? 1 : M.weightOf(tg.rel, loudestRel);
    p.mesh.position.copy(pos);
    p.mesh.scale.set(c.across, c.r, c.r);
    p.mesh.rotation.set(0, turn, 0);
    // a wide part is drawn thinner, like a veil, so that it does not cover the parts inside it
    const veil = lit ? 1 : Math.min(1, Math.max(0.45, Math.sqrt(c.r / c.across)));
    // a part not drawn as sure is faint, even while lit: its details say why
    p.mesh.material.opacity = (0.3 + 0.62 * w) * veil * p.fade * p.sureK;
    if (lit !== p.lit) { p.lit = lit; p.mesh.material.emissive.copy(lit ? glow.set(p.paint).multiplyScalar(0.4) : glow.setRGB(0, 0, 0)); }
    p.foot.position.set(pos.x, 0.008, pos.z);
    p.foot.rotation.set(0, turn, 0);
    p.foot.scale.set(c.across, 1, c.r);
    p.foot.material.opacity = (lit ? 0.45 : 0.1 * w) * p.fade * p.sureK;
    const d = p.drop.geometry.attributes.position;
    d.setXYZ(0, pos.x, 0, pos.z); d.setXYZ(1, pos.x, Math.max(0, pos.y - c.r), pos.z); d.needsUpdate = true;
    p.drop.material.opacity = (lit ? 0.7 : 0.16 * w) * p.fade * p.sureK;
  }
  showSpread(dt);
  showGhosts();
  const hidden = [...parts.values()].filter((p) => p.tgt && !p.tgt.fading && apart(p) && !hiddenByUser(p) && !isAfter(p) && M.belowFloor(p.tgt.rel, loudestRel, threshold)).length;
  if (hidden !== hiddenShown) {
    hiddenShown = hidden;
    showFloorCount();
    renderState();
  }
}
function showFloorCount() { $("floorn").textContent = hiddenShown ? t("floor_now", hiddenShown) : ""; }

const tmp = new THREE.Vector3(), probe = new THREE.Vector3();
function onScreen(v) {
  if (!canvas.clientWidth || !canvas.clientHeight) return null;
  tmp.copy(v).project(camera);
  if (tmp.z > 1) return null;
  return { x: (tmp.x + 1) / 2 * canvas.clientWidth, y: (1 - tmp.y) / 2 * canvas.clientHeight };
}
const overlaps = (r, list) => list.some((q) => r.x0 < q.x1 + 2 && r.x1 > q.x0 - 2 && r.y0 < q.y1 + 1 && r.y1 > q.y0 - 1);
function rank(p) { return p === selected ? 1e9 : p === hovered || p === pointed ? 1e8 : (p.tgt && p.tgt.fading ? -50 : 0) + (p.tgt ? p.tgt.rel : -999); }
// the label's order: lit first, then those placed in the last frame, each group nearest first
const labelFirst = (p) => (p === selected || p === hovered || p === pointed ? 2 : 0) + (p.L.placed ? 1 : 0);
// A part's sign on the stage and in the list (the key explains each): while it is drawn faint, its
// reason's kind (stage_map.kindOf; one in its hold is settling); else what it is, in this order
// (LABEL_MARKS); null for none. The details give every mark in words.
const LABEL_MARKS = ["whole", "nofirst", "bus", "return", "mixq", "busq", "silent", "antiphase", "own", "measuring"];
const ROLE_SIGNS = { whole: "▢", nofirst: "!", bus: "▢", return: "↩", mixq: "?", busq: "?", silent: "·", antiphase: "±", own: "○", measuring: "…" };
const SIGN_KINDS = { nofirst: "setup", measuring: "settle" };
const faintKind = (p) => (inHold(p) ? "settle" : M.kindOf(p.tgt.reasons) || "settle");
function signOf(p) {
  const tg = p.tgt;
  if (!tg) return null;
  if (unsure(p) && (inHold(p) || M.kindOf(tg.reasons))) { const k = faintKind(p); return { cls: k, ch: M.KIND_SIGNS[k] }; }
  const ms = marks(p);
  for (const id of LABEL_MARKS) if (ms.some((x) => x[0] === id)) return { cls: SIGN_KINDS[id] || "role", ch: ROLE_SIGNS[id] };
  return null;
}
const signHtml = (sg) => (sg ? `<span class="sg ${sg.cls}">${sg.ch}</span>` : "");
// Labels: every part's name (All), the names of the parts within LOUD_DB of the loudest (Loud), or
// the selected one's (Selected); a part whose name is not shown keeps its sign over its shape. The
// part under the mouse and the selected one are always named.
const LABEL_MODES = ["all", "loud", "sel"];
let labelMode = "all";
{ const v = store.get("mixdome-stage-labels"); if (LABEL_MODES.includes(v)) labelMode = v; }
function labels() {
  const want = [], now = performance.now();
  for (const p of parts.values()) p.L.want = false;
  const shown = [...parts.values()].filter((p) => p.show).sort((a, b) => labelFirst(b) - labelFirst(a) || rank(b) - rank(a)).slice(0, MAX_LABELS);
  for (const p of shown) {
    const L = p.L, lit = p === selected || p === hovered || p === pointed, sg = signOf(p);
    const named = lit || labelMode === "all" || (labelMode === "loud" && p.tgt.rel >= loudestRel - LOUD_DB);
    if (!named && !sg) continue;
    const html = named ? `<i style="background:${esc(p.paint)}">${signHtml(sg)}</i><b>${esc(nameOf(p))}</b>` : signHtml(sg);
    setLabel(L, html, "lbl" + (named ? "" : " sign") + (p.tgt && p.tgt.fading ? " fading" : "") + (unsure(p) ? " unsure" : "") + (lit ? " sel" : ""));
    // a quieter part's label is fainter, as its shape is, and one not drawn as sure fainter still
    // (in steps, so the style is seldom written)
    const op = lit ? 1 : Math.round(10 * (0.45 + 0.55 * M.weightOf(p.tgt.rel, loudestRel)) * (unsure(p) ? 0.75 : 1)) / 10;
    if (op !== L.op) { L.el.style.opacity = String(op); L.op = op; }
    const c = onScreen(p.mesh.position);
    if (!c) continue;
    // how far the shape reaches on the screen: up to its top, and along its width
    probe.copy(p.mesh.position); probe.y += p.mesh.scale.y;
    const top = onScreen(probe);
    const a = p.cur.az * Math.PI / 180;
    probe.copy(p.mesh.position); probe.x += p.mesh.scale.x * Math.cos(a); probe.z += p.mesh.scale.x * Math.sin(a);
    const s = onScreen(probe);
    L.ry = top ? Math.abs(c.y - top.y) : 6;
    L.rx = s ? Math.hypot(s.x - c.x, s.y - c.y) : L.ry;
    L.cx = c.x; L.cy = c.y; L.want = true; L.part = true; L.lit = lit;
    want.push(L);
  }
  for (const g of guides) {
    const s = onScreen(g.pos);
    g.L.want = !!s;
    if (s) { g.L.x = s.x; g.L.y = s.y; g.L.part = false; g.L.lit = false; want.push(g.L); }
  }
  const fresh = want.filter((L) => L.w === null);
  for (const L of fresh) if (!L.shown) { L.el.style.display = ""; L.shown = true; }
  for (const L of fresh) { L.w = L.el.offsetWidth; L.h = L.el.offsetHeight; }
  const placed = [];
  for (const L of want) {
    L.place = false;
    const spots = L.part ? [
      [L.cx - L.w / 2, L.cy - L.ry - 3 - L.h], // above
      [L.cx + L.rx + 5, L.cy - L.h / 2],       // right
      [L.cx - L.rx - 5 - L.w, L.cy - L.h / 2], // left
      [L.cx - L.w / 2, L.cy + L.ry + 3],       // below
    ] : [[L.x - L.w / 2, L.y - L.h]];
    const order = spots.map((_, i) => i);
    if (L.side > 0 && L.side < spots.length) { order.splice(L.side, 1); order.unshift(L.side); }
    let free = -1;
    for (const i of order) {
      const [x0, y0] = spots[i];
      if (!overlaps({ x0, x1: x0 + L.w, y0, y1: y0 + L.h }, placed)) { free = i; break; }
    }
    if (free < 0) { L.roomSince = null; continue; }
    // one left out comes back only once it has had room for a while (a lit one at once)
    if (!L.placed && !L.lit) {
      if (L.roomSince === null) L.roomSince = now;
      if (now - L.roomSince < LABEL_HOLD_MS) continue;
    }
    const [x0, y0] = spots[free];
    placed.push({ x0, x1: x0 + L.w, y0, y1: y0 + L.h });
    L.place = true; L.px = x0; L.py = y0; L.side = free;
  }
  for (const L of allLabels()) {
    const on = L.want && L.place;
    L.placed = on;
    if (!on) L.side = L.want ? L.side : -1;
    if (on) {
      L.roomSince = null;
      const tx = Math.round(L.px), ty = Math.round(L.py);
      if (tx !== L.tx || ty !== L.ty) { L.el.style.transform = `translate(${tx}px, ${ty}px)`; L.tx = tx; L.ty = ty; }
    }
    if (on !== L.shown) { L.el.style.display = on ? "" : "none"; L.shown = on; }
  }
}
if (document.fonts) document.fonts.ready.then(() => { for (const L of allLabels()) L.w = null; });
function esc(s) { return String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c])); }

// The view is 42 degrees high on a 16:10 window or wider; on a narrower one it keeps that width
// (beside the list the stage is often near square, and the floor's far corners must stay in).
const FOV = 42, FOV_ASPECT = 16 / 10;
function resize() {
  const w = canvas.clientWidth, h = canvas.clientHeight;
  if (canvas.width !== Math.floor(w * renderer.getPixelRatio()) || canvas.height !== Math.floor(h * renderer.getPixelRatio())) {
    renderer.setSize(w, h, false); camera.aspect = w / Math.max(h, 1);
    camera.fov = camera.aspect >= FOV_ASPECT ? FOV
      : 2 * Math.atan(Math.tan(FOV * Math.PI / 360) * FOV_ASPECT / camera.aspect) * 180 / Math.PI;
    camera.updateProjectionMatrix();
  }
}
function placeCamera() {
  const cp = Math.cos(cam.pitch), sp = Math.sin(cam.pitch);
  camera.position.set(target.x + cam.r * cp * Math.sin(cam.yaw), target.y + cam.r * sp, target.z + cam.r * cp * Math.cos(cam.yaw));
  camera.lookAt(target);
}
function animate(now) {
  const w0 = performance.now();
  const dt = Math.min(0.1, (now - last) / 1000);
  times.push(now - last); if (times.length > 600) times.shift();
  last = now;
  resize(); placeCamera(); update(dt);
  renderer.render(scene, camera);
  labels();
  placeRuler();
  works.push(performance.now() - w0); if (works.length > 600) works.shift();
  // the scene applied before this frame is drawn: say so, and the plug-in hands over the next
  if (pendingAck !== null) { const n = pendingAck; pendingAck = null; call("mixdomeDrawn", n); }
  requestAnimationFrame(animate);
}

// ---------- the top bar, the line under it, the details ----------
const fmtAz = (az) => (Math.abs(az) < 0.5 ? t("centre") : `${dec(Math.abs(az), 1)}° ${az < 0 ? "L" : "R"}`);
const fmtHz = (hz) => (hz >= 1000 ? `${dec(hz / 1000, 2)} kHz` : `${Math.round(hz)} Hz`);
const fmtDb = (v) => { const a = Math.abs(v).toFixed(1); return a === "0.0" ? dec(0, 1) : `${v < 0 ? "−" : "+"}${dec(Math.abs(v), 1)}`; };
const fmtKHz = (hz) => (hz >= 1000 ? `${dec(hz / 1000, hz % 1000 ? 2 : 0)} kHz` : `${hz} Hz`);
const fmtShare = (v) => `${100 * v >= 9.95 ? dec(100 * v, 0) : dec(100 * v, 1)} %`;
const fmtBand = (lo, hi) => t("band", fmtKHz(lo), fmtKHz(hi));
// what the host is doing, read from the mix's own flags: rendering (its records passed over),
// or playing at a rate other than 1 (its position does not follow the audio)
const rendering = () => mixPart !== null && (mixPart.flags & F_OFFLINE) !== 0;
const ownClock = () => mixPart !== null && (mixPart.flags & F_FREE) !== 0 && !rendering();
function setText(el, text) { if (el.textContent !== text) el.textContent = text; }
function setClass(el, cls) { if (el.className !== cls) el.className = cls; }
// A place in the top bar of fixed width (index.html): its text whole when it fits, else its short
// form, cut if even that does not fit, and then the whole in the tooltip before the place's own.
function fitText(el, whole, brief = "", tip = "") {
  const tx = el.firstElementChild;
  setText(tx, whole);
  let cut = tx.scrollWidth > tx.clientWidth + 1;
  if (cut && brief && brief !== whole) setText(tx, brief);
  const title = cut ? whole + (/[.…!?:]$/.test(whole) ? "" : ".") + (tip ? " " + tip : "") : tip;
  if (el.title !== title) el.title = title;
}
// the parts heard now (the Node after the master's processing is the mix, not a part), and of
// them those still being measured
const heardNow = () => [...parts.values()].filter((p) => p.tgt && !p.tgt.fading && apart(p) && !isAfter(p));
// (a part not estimated yet is measured too, unless it waits for the user's answer: a bus or the
// mix after the master's processing, as the analysis finds it)
const measuring = (p) => (way === M.WAY_DECIDES ? p.tgt.reasons.includes("following") : p.tgt.est ? p.tgt.reasons.includes("measuring") : !p.foundBus && !p.looksAfter);
function renderState() {
  const st = $("state");
  if (!lastScene) { setClass(st, "pill waiting"); fitText(st, t("waiting")); return; }
  if (rendering()) { setClass(st, "pill idle"); fitText(st, t("rendering")); return; }
  const heard = heardNow(), live = heard.length;
  const meas = ownClock() ? 0 : heard.filter((p) => roleOf(p) !== "bus" && measuring(p)).length;
  const brief = live ? t("heard_n", live) : parts.size ? t("nothing_heard_s") : t("no_node");
  const whole = !live ? (parts.size ? t("nothing_heard") : brief)
    : brief + (meas ? t("and_measuring", meas) : "") + (hiddenShown ? t("and_not_drawn", hiddenShown) : "");
  setClass(st, `pill ${live ? "running" : "idle"}`);
  fitText(st, whole, brief, meas ? t(way === M.WAY_DECIDES ? "following_tip" : "measuring_tip") : "");
}
// the mix's centre by the switch (0: none yet)
function mixCentre() {
  const m = mixShown();
  if (!m) return 0;
  return height === "hearing" ? (m.hear && m.hear.hz > 0 ? m.hear.hz : 0) : m.hz;
}
// The point the figures are measured at (stage_map.pointOf), named in the top bar: before the
// master's processing, as heard after it (the tap; its tooltip gives what the processing adds that
// its gains do not explain), or after processing the Stage cannot follow.
function showPoint() {
  const el = $("point");
  if (!lastScene || rendering() || ownClock()) { setClass(el, "chip off"); return; }
  const pt = M.pointOf(lastScene.t, lastScene.d, way), ad = lastScene.ad;
  if (pt === "stage") { setClass(el, "chip ok"); fitText(el, t("pt_stage"), t("pt_stage_s"), t("pt_stage_tip", dec(late, 1))); return; }
  const id = pt === "after" || pt === "unfollowed" ? pt : "before";
  setClass(el, `chip ${pt === "after" ? "ok" : pt === "unfollowed" ? "warn" : "idle"}`);
  const bands = M.addedBands(lastScene.ab).map(([lo, hi, v]) => `${fmtBand(lo, hi)} ${fmtShare(v)}`);
  fitText(el, t(`pt_${id}`), t(`pt_${id}_s`), pt === "after" ? t("pt_after_tip") + (typeof ad === "number" ? t("pt_added", fmtShare(ad), bands.join(", ")) : "")
    : pt === "unfollowed" ? processingText(tapInUse()) : t("pt_before_tip"));
}
// What the detector's processing is and what to do, by whether the tap is in use: with it, the
// master's processing is followed, so what the Stage cannot follow comes before the Stage (on a bus
// after its Nodes); a reverb or delay return without a Node can look the same either way.
const tapInUse = () => !!lastScene && typeof lastScene.t === "number" && lastScene.t >= 0;
const processingText = (tap) => t(tap ? "proc_tap" : "proc_notap");
// How much of the mix the Nodes explain (1 less the scene's x, from the estimate's last solve),
// eased over about a second, while some part is heard. The notice names the cause the analysis
// has evidence for: the detector's (processing after the Nodes, or sound from no Node), at once;
// else a figure that stays under 60 % for 6 s while the parts are settled (none while most are
// still being measured, which lowers the figure by itself: the chip says it is being measured
// then). Hidden is hidden until its cause has gone: the detector quiet, or the figure back over 75 %.
let fitShown = null, lowSince = null, lowOff = false, causeOff = 0;
function showMatch() {
  const chip = $("match");
  const heard = heardNow();
  if (way === M.WAY_DECIDES) {
    // where the sound decides: how many of the parts heard are sure, and what is missing at the buses
    const of = rendering() || ownClock() ? [] : heard.filter((p) => roleOf(p) !== "bus"), sure = of.filter((p) => !unsure(p)).length;
    setClass(chip, !of.length ? "chip off" : sure === of.length ? "chip ok" : of.every((p) => !unsure(p) || measuring(p) || inHold(p)) ? "chip idle" : "chip warn");
    if (of.length) fitText(chip, t("sure_whole", sure, of.length), t("sure_brief", sure, of.length), t("sure_chip_tip"));
    fitShown = null; lowSince = null;
    const all = rendering() ? [] : M.issuesOf(buses);
    for (const key of busOff) if (!all.some((i) => i.key === key)) busOff.delete(key); // gone: said again when it is back
    noticeIssues = all.filter((i) => !busOff.has(i.key));
    showNotice(M.CAUSE_QUIET, null);
    return;
  }
  noticeIssues = [];
  const f = !heard.length || rendering() || ownClock() ? null : M.explainedOf(lastScene ? lastScene.x : undefined);
  const cause = lastScene && !rendering() && !ownClock() && heard.length ? lastScene.d | 0 : M.CAUSE_QUIET;
  if (cause === M.CAUSE_QUIET) causeOff = 0;
  if (f === null) { setClass(chip, "chip off"); fitShown = null; lowSince = null; showNotice(cause !== causeOff ? cause : M.CAUSE_QUIET, null); return; }
  fitShown = fitShown === null ? f : fitShown + (f - fitShown) * 0.05;
  const pct = Math.round(100 * fitShown);
  const now = performance.now();
  const settling = heard.filter((p) => roleOf(p) !== "bus" && measuring(p)).length * 2 > heard.length;
  setClass(chip, settling ? "chip idle" : `chip ${pct >= 85 ? "ok" : pct >= 60 ? "warn" : "bad"}`);
  fitText(chip, settling ? t("expl_measuring") : t("expl_whole", pct), settling ? t("expl_measuring_s") : t("expl_brief", pct),
    (settling ? t("settling_tip") : "") + t("match_tip"));
  if (fitShown < 0.6 && !settling) { if (lowSince === null) lowSince = now; }
  else { lowSince = null; if (fitShown > 0.75) lowOff = false; }
  // the low figure's notice only while the detector is quiet: its notice, shown or hidden, says more
  showNotice(cause !== causeOff ? cause : M.CAUSE_QUIET, cause === M.CAUSE_QUIET && lowSince !== null && now - lowSince > 6000 && !lowOff ? pct : null);
}
// The line under the bar (index.html): the notice, its first sentence, the whole under More and
// in its tooltip; with none, what the host is doing when that matters, else the mix's numbers.
let noticeShown = null, noticePct = null; // what the notice shows: a detector cause, "low" or "buses"
let noticeIssues = [];    // what is missing at the buses (stage_map.issuesOf), without what the user has hidden
const busOff = new Set(); // and the keys of that
function showNotice(cause, pct) {
  noticeShown = cause !== M.CAUSE_QUIET ? cause : pct !== null ? "low" : noticeIssues.length ? "buses" : null;
  noticePct = pct;
  renderLine();
}
function noticeTexts() {
  if (noticeShown === "buses") {
    const text = ({ id, bus }, kind) => t(`${kind}_${id}`, busName(bus), M.isMaster(bus));
    return [text(noticeIssues[0], "bl") + (noticeIssues.length > 1 ? t("n_and_more", noticeIssues.length - 1) : ""), noticeIssues.map((i) => text(i, "bn")).join("\n\n")];
  }
  if (noticeShown === M.CAUSE_PROCESSING) return [t("n_proc_line"), processingText(tapInUse())];
  if (noticeShown === M.CAUSE_NO_NODE) return [t("n_nonode_line"), t("n_nonode")];
  return [t("n_low_line", noticePct), t("n_low", noticePct)];
}
function renderLine() {
  const el = $("line"), tx = $("linetext");
  if (noticeShown !== null) {
    const [first, whole] = noticeTexts();
    setClass(el, "on");
    setText(tx, first);
    if (tx.title !== whole) tx.title = whole;
    setText($("moretext"), whole);
    return;
  }
  if (!$("more").hidden) { $("more").hidden = true; $("linemore").setAttribute("aria-expanded", "false"); }
  setClass(el, "");
  if (tx.title) tx.title = "";
  if (!lastScene) { setText(tx, ""); return; }
  if (rendering()) { setText(tx, t("line_rendering")); return; }
  if (ownClock()) { setText(tx, t("line_ownclock")); return; }
  const c = mixCentre(), m = mixShown();
  setText(tx, m && m.hz > 0 ? t("line_mix", !!tapMix, Math.abs(m.x) < 0.5 ? t("centred") : fmtAz(m.x), Math.round(m.width), height === "hearing", c > 0 ? fmtHz(c) : "-") : "");
}
$("linemore").addEventListener("click", () => {
  const open = $("more").hidden && noticeShown !== null;
  $("more").hidden = !open;
  $("linemore").setAttribute("aria-expanded", String(open));
});
$("linex").addEventListener("click", () => {
  if (noticeShown === "low") lowOff = true;
  else if (noticeShown === "buses") for (const i of noticeIssues) busOff.add(i.key);
  else if (noticeShown !== null) causeOff = noticeShown;
  $("more").hidden = true;
  $("linemore").setAttribute("aria-expanded", "false");
  showMatch();
});
function quantile(v, q) { const s = v.slice().sort((a, b) => a - b); return s.length ? s[Math.min(s.length - 1, Math.floor(s.length * q))] : 0; }
function showCost() {
  const el = $("cost");
  if (!lastScene || !dev) { el.hidden = true; return; }
  el.hidden = false;
  const mv = Array.isArray(lastScene.mv) && lastScene.mv.length && lastScene.t >= 0 ? Math.max(...lastScene.mv) : null;
  setText(el, t("cost_line", Math.round(lastScene.us || 0), typeof lastScene.sh === "number" ? dec(lastScene.sh, 2) : "-",
    typeof lastScene.ev === "number" ? lastScene.ev.toExponential(1) : "-", lastScene.d | 0, mv === null ? null : dec(mv, 2), dec(quantile(works, 0.5), 1)));
}
function setDev(on) {
  dev = on;
  store.set("mixdome-stage-dev", on ? "1" : "0");
  $("devbtn").textContent = on ? t("dev_hide") : t("dev_show");
  showCost();
  showDetail(detailed(), true);
}
const roleName = (r) => t(`role_${r}`);
// What the ear makes of the part (Hearing): its loudness by octave band; and, for the part whose
// details are shown, what covers it (masking): each band in its colour where it stands over the
// threshold the rest of the mix sets, faint near it, grey under it, with the margin in dB beneath.
const OCTAVE_NAMES = ["31", "63", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"];
const OCTAVE_HZ = [31.5, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000];
const fmtSone = (v) => `${v >= 10 ? dec(v, 0) : dec(v, 1)} sone`;
const fmtSigned = (v) => `${v > 0.05 ? "+" : v < -0.05 ? "−" : ""}${Math.abs(v).toFixed(0)}`;
const fmtOctave = (hz) => (hz >= 1000 ? `${hz / 1000} kHz` : `${dec(hz, hz % 1 ? 1 : 0)} Hz`);
// the focus's masking when it is this part's
const maskingOf = (p) => masking && masking.slot === p.slot ? masking : null;
function heardOutText(p) {
  const m = maskingOf(p), tg = p.tgt;
  if (!tg || tg.fading || isAfter(p) || p.whole) return "-";
  if (!m || !(m.flags & M_READY)) return "…";
  return m.heardOut === NO_VALUE ? t("never") : `${fmtSigned(m.heardOut)} dB`;
}
// the octave strip: ten bands always, empty when the part has no loudness (or none is shown)
function octStrip(p) {
  const mix = p ? null : mixShown(), tg = p && p.tgt;
  const h = tg && tg.hear && tg.hear.sone > 0 ? tg.hear : mix && mix.hear && mix.hear.sone > 0 ? mix.hear : null;
  const m = h && tg && !tg.fading && !isAfter(p) ? maskingOf(p) : null, ready = !!(m && (m.flags & M_READY));
  const most = h ? Math.max(...h.oct, 1e-9) : 1;
  return OCTAVE_NAMES.map((name, b) => {
    if (!h) return `<div class="oc"><div class="ob"></div><span>${name}</span><span class="mg"></span></div>`;
    const a = h.oct[b] || 0, g = ready ? m.margins[b] : NO_VALUE, has = ready && g !== NO_VALUE && a > 0;
    const state = !has ? "" : M.coverState(g);
    // an Estimated part's level in the band: less sure where the analysis does not give its band as sure
    const uns = !!tg && tg.est && a > 0 && !M.octaveSure(tg.sureBands, b);
    const tip = t("oct_tip", fmtOctave(OCTAVE_HZ[b]), a > 0 ? (a >= 0.05 ? fmtSone(a) : null) : undefined, has ? Math.round(Math.abs(g)) : null, g >= 0, uns);
    return `<div class="oc${uns ? " uns" : ""}" title="${esc(tip)}"><div class="ob"><i class="oh${state ? " " + state : ""}" style="height:${(100 * a / most).toFixed(1)}%;background:${p ? esc(p.color) : "var(--ink-2)"}"></i></div>` +
      `<span>${name}</span><span class="mg${state ? " " + state : ""}">${has ? fmtSigned(g) : ""}</span></div>`;
  }).join("");
}
// where the part is heard from: the point its values were measured at, the listening level, and
// where the middle half of its loudness lies
function hearingNote(p) {
  const tg = p.tgt, h = tg && tg.hear;
  if (!h || !(h.sone > 0)) return "";
  const where = isAfter(p) ? "after_mix" : !tg.est ? "own" : tg.point === "after" ? (tg.isSure ? "after" : "after_less") : tg.point === "stage" ? "stage" : "before";
  return `<div class="note">${esc(t("hear_note", where, tg.fading, t(`listen_${listening}`), fmtHz(h.lo), fmtHz(h.hi), tg.est && tg.point === "before"))}</div>`;
}
// What covers it: heard out, and the parts covering it most
function covering(p) {
  const tg = p.tgt, m = maskingOf(p);
  if (tg.fading || isAfter(p)) return "";
  if (p.whole) return `<div class="note">${esc(t("cover_whole"))}</div>`;
  if (m && (m.flags & M_NOPLACE)) return `<div class="note">${esc(t("cover_noplace"))}</div>`;
  if (!m || !(m.flags & M_READY)) return `<div class="note">${esc(t("cover_working"))}</div>`;
  const out = m.heardOut === NO_VALUE ? t("out_never") : m.heardOut >= 0 ? t("out_over", fmtSigned(m.heardOut)) : t("out_under", fmtSigned(m.heardOut));
  const names = m.covers.map(([slot, share, withIt]) => { const q = parts.get(slot); return q ? t("cover_part", nameOf(q), Math.round(100 * share), !!withIt) : null; }).filter(Boolean);
  const by = names.length ? t("covered_by", names.join(", ")) : t("covered_none");
  return `<div class="note" title="${esc(t("out_tip"))}">${esc(out)}</div><div class="note" title="${esc(t("cover_tip"))}">${esc(by)}</div>`;
}
// The part it shares its sound with when the split between the two is in doubt (the analysis
// names one from a doubt of 0.1).
function sharing(p) {
  const tg = p.tgt, q = tg && tg.est && tg.with !== null && tg.with !== undefined ? parts.get(tg.with) : null;
  if (!q || q === p) return "";
  return `<div class="note" title="${esc(t("share_tip"))}">${t("share_note", `<b>${esc(nameOf(q))}</b>`)}</div>`;
}
// With Compare on: how far the part has moved since Snapshot A
function sinceA(p) {
  const a = comparing && snapA ? snapA.get(p.slot) : null, tg = p.tgt;
  if (!a || !tg || tg.fading) return "";
  const then = height === "hearing" ? a.heardHz : a.sigHz, d = tg.az - a.az;
  return `<div class="note">${esc(t("since_a", Math.abs(d) < 0.5 ? null : `${dec(Math.abs(d), 1)}° ${d < 0 ? "L" : "R"}`, fmtDb(tg.rel - a.rel), then > 0 ? fmtHz(then) : "-", tg.hz > 0 ? fmtHz(tg.hz) : "-"))}</div>`;
}
// A Node set as after the master's processing: the mix as heard, in use or not (another is, or it
// is not heard yet)
function afterNote(p) {
  if (p.tap) {
    const ad = lastScene ? lastScene.ad : null, bands = M.addedBands(lastScene ? lastScene.ab : null).map(([lo, hi, v]) => `${fmtBand(lo, hi)} ${fmtShare(v)}`);
    return t("after_inuse") + (typeof ad === "number" ? t("after_added", fmtShare(ad), bands.join(", ")) : "");
  }
  const other = lastScene && lastScene.t >= 0 ? parts.get(lastScene.t) : null;
  return other && other !== p ? t("after_other", nameOf(other)) : t("after_notyet");
}
// what the part's place in the mix is: estimated, its own track's, a bus's
function inMixNote(p) {
  const tg = p.tgt;
  if (isAfter(p)) return afterNote(p);
  if (tg.bySound) return t("inmix_sound", M.pathOf(p.bus, buses).map((first) => busName(busAt(first))), dec(late, 1));
  if (tg.est) return t("inmix_est", tg.point === "after" ? (tg.isSure ? "after" : "after_less") : tg.point);
  if (roleOf(p) === "bus") return t("inmix_bus");
  if (p.foundBus || p.looksAfter) return t("inmix_ask");
  return t("inmix_own");
}
// the part whose details are shown: a row of the list under the mouse, else a part under it on the
// stage, else the selected one; the analysis works out what covers that one (mixdomeFocus)
const detailed = () => hovered || pointed || selected;
let focusSent;
// The numbers' area (index.html): the head, nine figures, the octave strip and the notes, each in
// its own place whatever part is shown, none or one not heard yet.
function showDetail(p, labelsChanged = false) {
  const slot = p ? p.slot : -1;
  if (slot !== focusSent) { focusSent = slot; call("mixdomeFocus", slot); }
  showRail();
  const tg = p ? p.tgt : null, mm = !p && lastScene && !rendering() ? mixShown() : null, m = mm && mm.hz > 0 ? mm : null;
  $("detail").classList.toggle("mix", !p);
  $("ddot").style.background = p ? p.color : "";
  setClass($("ddot"), p ? "dot" : "dot ring");
  setText($("dname"), p ? nameOf(p) : m ? t(tapMix ? "mix_row_heard" : "mix_row") : t("d_none"));
  const rc = p && roleOf(p) !== "part" ? roleName(roleOf(p)) : "";
  $("drole").hidden = !rc; setText($("drole"), rc);
  const st = !p ? (m ? t("d_mix_state") : "") : !tg ? t("st_notyet") : tg.fading ? t("st_last") : unsure(p) ? t(!tg.est ? "mk_own" : measuring(p) || inHold(p) ? "mk_measuring" : "mk_lesssure") : "";
  $("dstate").hidden = !st; setText($("dstate"), st);
  // values the analysis does not give as sure are set in a fainter ink (the marks below say why)
  const less = !!(p && tg && unsure(p) && !tg.fading);
  const val = (id, text, uns = false) => { const el = $(id); setText(el, text); if (el.classList.contains("uns") !== uns) el.classList.toggle("uns", uns); };
  const w = tg ? M.widthPct(tg.corr) : null;
  // while no part is shown, the mix's own: where it leans, how wide, its level (as heard, against
  // the Stage's mix), its centres and loudness, and how much of it the Nodes explain
  const mh = m && m.hear;
  val("v_at", tg ? fmtAz(tg.az) : m ? fmtAz(m.x) : "-", less);
  val("v_width", w !== null ? `${w} %` : m ? `${Math.round(m.width)} %` : "-", less);
  val("v_level", tg ? `${fmtDb(tg.rel)} dB` : m ? `${fmtDb(tapMix ? tapMix.z : 0)} dB` : "-", less);
  val("v_heardc", tg && tg.hear && tg.hear.hz > 0 ? fmtHz(tg.hear.hz) : mh && mh.hz > 0 ? fmtHz(mh.hz) : "-");
  val("v_specc", tg && tg.sigHz > 0 ? fmtHz(tg.sigHz) : m ? fmtHz(m.hz) : "-");
  val("v_loud", tg && tg.hear && tg.hear.sone > 0 ? fmtSone(tg.hear.sone) : mh && mh.sone > 0 ? fmtSone(mh.sone) : "-");
  val("v_out", p ? heardOutText(p) : "-");
  const doubt = tg && (tg.bySound || (tg.est && way !== M.WAY_DECIDES)) ? M.doubtOf(tg.doubt) : null;
  val("v_conf", doubt === null ? "-" : `±${dec(doubt, 1)} dB`);
  val("v_expl", tg && tg.est && !tg.bySound && way !== M.WAY_DECIDES && typeof tg.fit === "number" ? `${dec(100 * tg.fit, 1)} %`
    : m && way !== M.WAY_DECIDES && typeof fitShown === "number" ? `${dec(100 * fitShown, 1)} %` : "-");
  const strip = octStrip(p);
  if ($("doct").dataset.html !== strip) { $("doct").innerHTML = strip; $("doct").dataset.html = strip; }
  let text;
  if (!p) text = `<p class="hint">${esc(t(m ? "d_hint_mix" : "d_hint"))}</p>`;
  else if (!tg) text = `<p class="hint">${esc(t("d_notyet"))}</p>`;
  else {
    const d = p.debug || {};
    text = marks(p).filter(([id]) => !["own", "busq", "mixq", "bus", "return", "after", "whole"].includes(id)).map(([, m, why]) => `<div class="why">${esc(m)}: ${esc(why)}</div>`).join("") +
      (p.whole ? marks(p).filter(([id]) => id === "whole").map(([, , why]) => `<div class="note">${esc(t("whole_note", why))}</div>`).join("") : "") +
      sinceA(p) + covering(p) + sharing(p) + hearingNote(p) +
      `<div class="note">${esc(inMixNote(p))}</div>` +
      (dev ? `<div class="dbg">${esc(t("dbg_lag", typeof d.lag === "number" ? dec(d.lag, 2) : "-", !!(d.flags & F_LAG), typeof d.peak === "number" ? d.peak.toFixed(0) : "-", d.offset ?? 0))}</div>` : "");
  }
  if ($("dtext").dataset.html !== text) { $("dtext").innerHTML = text; $("dtext").dataset.html = text; }
  showEditor(selected, labelsChanged);
  showSuggestion(selected && (!hovered || hovered === selected) && (!pointed || pointed === selected) ? selected : null);
}

// A part the analysis finds to be a bus, or to hold the whole mix as a Node after the master's
// processing would: the page asks, the user answers; nothing is set until then. "After master"
// and "Mark as bus" set its role; "It is a part" says so for good (the analysis then never asks
// about it again), all undone in the editor's role buttons. Built only when what it asks changes,
// so that its buttons stay under the mouse.
let suggestFor = null;
function showSuggestion(p, force = false) {
  const el = $("dbus");
  const sound = way === M.WAY_DECIDES;
  const want = !p || roleOf(p) !== "part" || p.whole ? null : sound ? (p.looksAfter || p.foundBus ? `sound ${p.slot}` : null) : p.looksAfter ? `after ${p.slot}` : p.foundBus ? `bus ${p.slot}` : null;
  if (want === suggestFor && !force) return;
  suggestFor = want;
  if (want === null) { el.hidden = true; el.innerHTML = ""; return; }
  el.hidden = false;
  el.innerHTML = p.looksAfter && !sound
    ? `<div>${esc(t("ask_after"))}</div>
    <div class="row"><button type="button" id="safter" title="${esc(t("ask_after_after_tip"))}">${esc(t("role_after"))}</button>
    <button type="button" id="sbus" title="${esc(t("ask_bus_tip"))}">${esc(t("role_bus"))}</button>
    <button type="button" id="spart" title="${esc(t("ask_part_after_tip"))}">${esc(t("ask_part"))}</button></div>`
    : `<div>${esc(t(sound ? "ask_bus_sound" : "ask_bus"))}</div>
    <div class="row"><button type="button" id="sbus" title="${esc(t("ask_bus_tip"))}">${esc(t("ask_mark_bus"))}</button>
    <button type="button" id="spart" title="${esc(t("ask_part_tip"))}">${esc(t("ask_part"))}</button></div>`;
  if ($("safter")) $("safter").addEventListener("click", () => setPart(p, { role: 3 }));
  $("sbus").addEventListener("click", () => setPart(p, { role: 1 }));
  $("spart").addEventListener("click", () => setPart(p, { role: 0 }));
}

// The editor of the selected part, always in its place at the top of the panel, its controls off
// while nothing is selected: set again when the selection or its labels change, never while its
// name field is being typed in.
let editFor = null, sentName = "";
function showEditor(p, labelsChanged) {
  const name = $("ename");
  if (document.activeElement === name && editFor) return; // kept while its name is typed
  const controls = [name, $("ecolour"), $("ehide"), ...$("eroles").querySelectorAll("button")];
  if (!p) {
    if (editFor === null && !labelsChanged && name.disabled) return;
    editFor = null;
    for (const c of controls) c.disabled = true;
    name.value = ""; name.placeholder = t("e_none");
    $("ecolour").style.removeProperty("--sw");
    for (const b of $("eroles").querySelectorAll("button")) b.setAttribute("aria-pressed", "false");
    setText($("ehide"), t("hide")); $("ehide").setAttribute("aria-pressed", "false");
    closeSwatches();
    return;
  }
  if (editFor === p && !labelsChanged) return;
  editFor = p;
  for (const c of controls) c.disabled = false;
  if (p.whole) for (const b of $("eroles").querySelectorAll("button")) b.disabled = true; // a bus's shape is a bus
  const l = labelsOf.get(p.slot) || {}, role = roleOf(p);
  sentName = (l.f & S_NAME) ? l.n : "";
  name.value = sentName; name.placeholder = hostName(p);
  name.title = t("name_tip");
  $("ecolour").style.setProperty("--sw", p.color);
  for (const b of $("eroles").querySelectorAll("button")) b.setAttribute("aria-pressed", String(ROLES[Number(b.dataset.r)] === role));
  setText($("ehide"), hiddenByUser(p) ? t("show") : t("hide"));
  $("ehide").setAttribute("aria-pressed", String(hiddenByUser(p)));
  if (!$("swatches").hidden) buildSwatches(p);
}
{
  const name = $("ename");
  // each name sent once: Enter commits and leaves the field, and leaving it fires "change" too
  // (seen in Chromium: Enter, then change), which would send the same name again
  const commit = () => { const p = editFor, v = name.value.trim(); if (p && v !== sentName) { sentName = v; setPart(p, { name: v ? v : null }); } };
  name.addEventListener("keydown", (e) => {
    if (e.key === "Enter") { commit(); name.blur(); }
    else if (e.key === "Escape") { name.value = sentName; name.blur(); }
  });
  name.addEventListener("change", commit);
  name.addEventListener("blur", () => setTimeout(() => showEditor(selected, true), 0));
  for (const b of $("eroles").querySelectorAll("button")) b.addEventListener("click", () => setPart(editFor, { role: b.dataset.r === "0" ? null : Number(b.dataset.r) }));
  $("ehide").addEventListener("click", () => { if (editFor) setPart(editFor, { hidden: hiddenByUser(editFor) ? null : true }); });
  $("ecolour").addEventListener("click", () => { if ($("swatches").hidden && editFor) buildSwatches(editFor); else closeSwatches(); });
  document.addEventListener("pointerdown", (e) => { if (!$("swatches").hidden && !e.target.closest("#swatches, #ecolour")) closeSwatches(); });
}
// the colours to choose from, under the colour button: the track's own, then the palette's
function buildSwatches(p) {
  const el = $("swatches"), l = labelsOf.get(p.slot) || {}, mine = (l.f & S_COLOUR) ? hex6(l.c) : null;
  el.innerHTML = `<button type="button" data-c="" class="track${mine ? "" : " on"}" style="--sw:${hostColour(p)}" title="${esc(t("track_colour_tip"))}">${esc(t("track_colour"))}</button>` +
    PALETTE.map((c) => `<button type="button" data-c="${c}" class="${mine === c ? "on" : ""}" style="--sw:${c}" title="${c}"></button>`).join("");
  for (const b of el.querySelectorAll("[data-c]")) b.addEventListener("click", () => {
    setPart(p, { colour: b.dataset.c ? parseInt(b.dataset.c.slice(1), 16) : null });
    closeSwatches();
  });
  el.hidden = false;
  $("ecolour").setAttribute("aria-expanded", "true");
}
function closeSwatches() { $("swatches").hidden = true; $("ecolour").setAttribute("aria-expanded", "false"); }

const ray = new THREE.Raycaster(), mouse = new THREE.Vector2();
function pick(e, sticky) {
  const rc = canvas.getBoundingClientRect();
  mouse.set(((e.clientX - rc.left) / rc.width) * 2 - 1, -((e.clientY - rc.top) / rc.height) * 2 + 1);
  ray.setFromCamera(mouse, camera);
  const hits = ray.intersectObjects([...parts.values()].filter((p) => p.mesh.visible).map((p) => p.mesh));
  const p = hits.length ? hits[0].object.userData.p : null;
  if (sticky) {
    selected = p;
    const r = p && leftOn ? rows.get(p.whole ? `bus-${p.slot}` : p.slot) : null;
    if (r) r.tr.scrollIntoView({ block: "nearest" });
  } else if (p !== pointed) pointed = p;
  markRows();
  showDetail(detailed());
}
function setView(id) {
  for (const k of Object.keys(VIEWS)) $(k).setAttribute("aria-pressed", String(k === id));
  if (id) Object.assign(cam, VIEWS[id]);
}
for (const k of Object.keys(VIEWS)) $(k).addEventListener("click", () => setView(k));
let drag = null;
const pointers = new Map();
canvas.addEventListener("pointerdown", (e) => {
  canvas.setPointerCapture(e.pointerId); pointers.set(e.pointerId, { x: e.clientX, y: e.clientY });
  drag = { x: e.clientX, y: e.clientY, yaw: cam.yaw, pitch: cam.pitch, moved: false };
});
canvas.addEventListener("pointermove", (e) => {
  if (pointers.has(e.pointerId)) pointers.set(e.pointerId, { x: e.clientX, y: e.clientY });
  if (pointers.size === 2) {
    const [a, b] = [...pointers.values()]; const d = Math.hypot(a.x - b.x, a.y - b.y);
    if (drag && drag.pinch) cam.r = Math.max(4, Math.min(18, drag.r0 * drag.pinch / d)); else drag = { pinch: d, r0: cam.r };
    setView(null); return;
  }
  if (drag && !drag.pinch) {
    const dx = e.clientX - drag.x, dy = e.clientY - drag.y;
    if (Math.abs(dx) + Math.abs(dy) > 3) { drag.moved = true; setView(null); }
    if (drag.moved) { cam.yaw = drag.yaw - dx * 0.008; cam.pitch = Math.max(0.02, Math.min(1.5, drag.pitch + dy * 0.006)); }
  } else if (e.pointerType === "mouse") pick(e, false);
});
const endPointer = (e) => { pointers.delete(e.pointerId); if (drag && !drag.moved && !drag.pinch) pick(e, true); if (!pointers.size) drag = null; };
canvas.addEventListener("pointerup", endPointer);
canvas.addEventListener("pointercancel", endPointer);
canvas.addEventListener("pointerleave", () => { if (pointed) { pointed = null; markRows(); showDetail(detailed()); } });
canvas.addEventListener("wheel", (e) => { e.preventDefault(); cam.r = Math.max(4, Math.min(18, cam.r * (1 + Math.sign(e.deltaY) * 0.08))); setView(null); }, { passive: false });
$("floor").value = String(threshold);
$("floorv").textContent = `${threshold} dB`;
$("floor").addEventListener("input", (e) => {
  threshold = Number(e.target.value); $("floorv").textContent = `${threshold} dB`;
  store.set("mixdome-stage-floor", String(threshold));
  renderList();
});
// the texts that follow the height's switch
function heightTexts() {
  setText($("keyheight"), t(height === "hearing" ? "key_height_hearing" : "key_height_signal"));
}
function setHeight(h) {
  height = h;
  for (const k of HEIGHTS) $(`h${k}`).setAttribute("aria-pressed", String(k === h));
  heightTexts();
  if (lastScene) applyScene(lastScene); // drawn by the new height at once
  renderLine();
  renderList();
}
for (const k of HEIGHTS) $(`h${k}`).addEventListener("click", () => {
  setHeight(k);
  store.set("mixdome-stage-height", k);
});
function setListening(l) {
  listening = l;
  for (const k of LISTENINGS) $(`l${k}`).setAttribute("aria-pressed", String(k === l));
  call("mixdomeListening", l);
}
for (const k of LISTENINGS) $(`l${k}`).addEventListener("click", () => {
  setListening(k);
  store.set("mixdome-stage-listening", k);
});
function setResponse(r) {
  response = r;
  for (const k of RESPONSES) $(`r${k}`).setAttribute("aria-pressed", String(k === r));
  call("mixdomeResponse", r);
}
for (const k of RESPONSES) $(`r${k}`).addEventListener("click", () => {
  setResponse(k);
  store.set("mixdome-stage-response", k);
});
// the theme: Dark, Light, Pure black, Pure white, or Dark or Light as Windows is set for apps
// (WebView2 follows it); the plug-in is told which, so that its window is painted in the same
// colour before the page has loaded
const THEMES = ["dark", "light", "black", "white", "system"];
const lightQuery = window.matchMedia ? window.matchMedia("(prefers-color-scheme: light)") : null;
let theme = "dark";
{ const v = store.get("mixdome-stage-theme"); if (THEMES.includes(v)) theme = v; }
const themeNow = () => (theme === "system" ? (lightQuery && lightQuery.matches ? "light" : "dark") : theme);
function applyTheme() {
  const th = themeNow();
  if (th === "dark") delete document.documentElement.dataset.theme; else document.documentElement.dataset.theme = th;
  for (const k of THEMES) $(`t${k}`).setAttribute("aria-pressed", String(k === theme));
  PALETTE = lightGround(th) ? PALETTES.light : PALETTES.dark;
  readKindColours();
  for (const p of parts.values()) p.paint = null; // painted again in the theme's colours
  buildRoom();
  for (const p of parts.values()) dress(p);
  renderList();
  showDetail(detailed(), true);
  call("mixdomeTheme", th);
}
for (const k of THEMES) $(`t${k}`).addEventListener("click", () => {
  theme = k;
  store.set("mixdome-stage-theme", k);
  applyTheme();
});
if (lightQuery) lightQuery.addEventListener("change", () => { if (theme === "system") applyTheme(); });
// the language: every text written again; the plug-in is told which, for its own window's words
function applyLanguage() {
  lang = langChoice === "system" ? windowsLang() : langChoice;
  document.documentElement.lang = lang;
  for (const el of document.querySelectorAll("[data-t]")) setText(el, t(el.dataset.t));
  for (const el of document.querySelectorAll("[data-tt]")) el.title = t(el.dataset.tt);
  for (const el of document.querySelectorAll("[data-ta]")) el.setAttribute("aria-label", t(el.dataset.ta));
  for (const k of LANGS) $(LANG_BUTTONS[k]).setAttribute("aria-pressed", String(k === langChoice));
  $("abouttext").innerHTML = t("about_html");
  $("doct").setAttribute("aria-label", t("oct_aria"));
  $("devbtn").textContent = dev ? t("dev_hide") : t("dev_show");
  labelGuides();
  heightTexts();
  showFloorCount();
  orderTexts();
  viewTexts();
  renderState();
  showPoint();
  showMatch();
  renderLine();
  showCost();
  renderList();
  showDetail(detailed(), true);
  showSuggestion(suggestFor === null ? null : selected, true);
  call("mixdomeLanguage", lang);
}
for (const k of LANGS) $(LANG_BUTTONS[k]).addEventListener("click", () => {
  langChoice = k;
  store.set("mixdome-stage-lang", k);
  applyLanguage();
});
window.addEventListener("languagechange", () => { if (langChoice === "system") applyLanguage(); });
// About and Settings open under the bar, one at a time
function toggleBox(id, btn) {
  const box = $(id), open = box.hidden;
  for (const [b, k] of [["about", "aboutbtn"], ["settings", "setbtn"]]) { $(b).hidden = true; $(k).setAttribute("aria-expanded", "false"); }
  box.hidden = !open; $(btn).setAttribute("aria-expanded", String(open));
}
$("aboutbtn").addEventListener("click", () => toggleBox("about", "aboutbtn"));
$("setbtn").addEventListener("click", () => toggleBox("settings", "setbtn"));
$("devbtn").addEventListener("click", () => setDev(!dev));
{
  // the key: open until the user closes it; in a short window it starts closed
  const key = $("key"), v = store.get("mixdome-stage-key");
  key.open = v === "1" || (v === null && window.innerHeight >= 700);
  // kept only when the user opens or closes it (setting `open` above fires "toggle" too)
  key.querySelector("summary").addEventListener("click", () => setTimeout(() => store.set("mixdome-stage-key", key.open ? "1" : "0"), 0));
}
const head = document.querySelector("header");
new ResizeObserver(() => document.documentElement.style.setProperty("--head", `${head.offsetHeight}px`)).observe(head);

// ---------- the list of parts and buses, on the left ----------
// Every part as a row, in one of two orders. Tree (the first choice): as the sound goes to the mix,
// from the mix's own row down: the buses that go into the master and the parts that go straight
// into it, in the host's track order (the order the Nodes came in where the host gives none), each
// bus followed by what goes into it, set in by its depth; a part or bus whose way is not known goes
// under the master. A row never moves while its part plays, falls silent or goes under the floor (it
// is dimmed, the reason in its tooltip); a bus drawn as one shape has no rows under it, and the
// Node after the master's processing follows under its own heading. Nearest first: by level in the
// mix, as on the stage; once a second the list is sorted again, by each part's sort level
// (stage_map.sortLevel), which follows its level only when that moves more than LIST_GIVE_DB away,
// so that parts close in level do not swap back and forth; the buses, parts under the floor,
// silent ones, ones not heard yet and ones hidden follow under their own headings.
// Each row: Follow (draw it or not; kept with the project, as the editor's Hide is; a bus's, for all
// it carries) and Solo (draw only the soloed rows and what goes through them, while the window is
// open; the mix's row lets them all go), neither changing the analysis; the name; the sign, as on the
// stage; the level in the mix. A bus's ▾ draws it as one shape (its parts then leave the stage and
// the list), ▸ as its parts. Four times a second the rows change; while the mouse is over the list
// or a row is renamed its order holds still, so a click lands on the row it was aimed at.
const LIST_GIVE_DB = 1.5, SORT_EVERY_MS = 1000;
const listBody = $("listbody");
const rows = new Map(); // by key: a slot, "bus-" and a slot, "mix", a heading ("sep-...") or "empty"
const listWorks = []; // the work in each refresh of the list (ms)
// listHeld: the mouse is over the list; renaming: a row's name is being typed in. Either holds
// the order still: a row that moves loses the keyboard, and its field would close half typed.
let listSeq = "", listHeld = false, renaming = false, sortedAt = -Infinity;
const SECTIONS = ["heard", "buses", "after", "hidden", "silent", "notyet", "yours"];
let listOrder = Object.fromEntries(SECTIONS.map((k) => [k, []]));
const ORDERS = ["track", "level"];
let order = store.get("mixdome-stage-order") === "level" ? "level" : "track";
const EYE_SVG = '<svg viewBox="0 0 16 16" aria-hidden="true"><path d="M1.5 8s2.4-4.5 6.5-4.5S14.5 8 14.5 8 12.1 12.5 8 12.5 1.5 8 1.5 8z"/><circle cx="8" cy="8" r="2"/></svg>';
const SOLO_SVG = '<svg viewBox="0 0 16 16" aria-hidden="true"><circle cx="8" cy="8" r="5.5"/><circle cx="8" cy="8" r="1.8"/></svg>';

const barOf = (rel) => `${Math.round(100 * Math.max(0, Math.min(1, (rel + 40) / 40)))}%`;
function rowButton(cls, svg) {
  const b = document.createElement("button");
  b.type = "button"; b.className = cls; b.innerHTML = svg;
  return b;
}
function makeRow(key, kind) {
  const tr = document.createElement("tr");
  const r = { tr, kind, td: [], cls: null, title: null, name: null, dot: null, dim: false, uns: false, hid: false, editing: false, bar: null,
    depth: -1, sg: null, lv: null, eyeOff: null, soloOn: null };
  if (kind === "part" || kind === "mix" || kind === "bus") {
    for (let i = 0; i < 4; i++) { const td = document.createElement("td"); tr.appendChild(td); r.td.push(td); }
    r.td[0].className = "ctl"; r.td[1].className = "nm"; r.td[2].className = "sg"; r.td[3].className = "lv";
    if (kind !== "mix") { r.eye = rowButton("eye", EYE_SVG); r.td[0].append(r.eye); }
    r.solo = rowButton("solo", SOLO_SVG); r.td[0].append(r.solo);
    if (kind === "mix") { r.solo.style.marginLeft = "19px"; tr.dataset.mix = "1"; }
    if (kind === "bus") {
      r.fold = document.createElement("button");
      r.fold.type = "button"; r.fold.className = "fold";
      r.td[1].append(r.fold);
    }
    const dot = document.createElement("span");
    dot.className = kind === "mix" ? "dot ring" : "dot";
    if (kind === "part") { dot.style.background = parts.get(key).color; tr.dataset.slot = String(key); }
    r.dot = dot;
    r.name = document.createElement("span");
    r.td[1].append(dot, r.name);
  } else {
    const td = document.createElement("td"); td.colSpan = 4; tr.appendChild(td); r.td.push(td);
  }
  rows.set(key, r);
  return r;
}
function setRow(r, cls, title) {
  if (r.cls !== cls) { r.tr.className = cls; r.cls = cls; }
  if (r.title !== title) { r.tr.title = title; r.title = title; }
}
function setNote(r, text) { if (r.lv !== text) { r.td[0].textContent = text; r.lv = text; } }
function setDepth(r, d) { if (r.depth !== d) { r.depth = d; r.td[1].style.paddingLeft = `${4 + 12 * d}px`; } }
function setName(r, text) { if (!r.editing) setText(r.name, text); }
function setSign(r, sg) { const h = signHtml(sg); if (r.sg !== h) { r.td[2].innerHTML = h; r.sg = h; } }
function setLevel(r, text) { if (r.lv !== text) { r.td[3].textContent = text; r.lv = text; } }
function setBar(r, w) { if (r.bar !== w) { r.td[3].style.setProperty("--w", w); r.bar = w; } }
function setEye(r, off, disabled = false) {
  if (!r.eye) return;
  if (r.eyeOff !== off) { r.eyeOff = off; r.eye.classList.toggle("off", off); r.eye.setAttribute("aria-pressed", String(!off)); }
  if (r.eye.disabled !== disabled) r.eye.disabled = disabled;
  const tip = t(off ? "follow_off_tip" : "follow_on_tip");
  if (r.eye.title !== tip) { r.eye.title = tip; r.eye.setAttribute("aria-label", tip); }
}
function setSolo(r, on, tip) {
  if (r.soloOn !== on) { r.soloOn = on; r.solo.setAttribute("aria-pressed", String(on)); }
  if (r.solo.title !== tip) { r.solo.title = tip; r.solo.setAttribute("aria-label", tip); }
}
const rowClass = (p, r) => "part" + (r.dim ? " dim" : "") + (r.uns ? " uns" : "") + (r.hid ? " hid" : "") + (p === selected ? " sel" : "") + (p === hovered || p === pointed ? " hov" : "");
function busClass(r) {
  const p = parts.get(Number(r.tr.dataset.slot)), w = p && p.whole ? p : null;
  return "bus" + (r.dim ? " dim" : "") + (r.uns ? " uns" : "") + (r.hid ? " hid" : "") + (r.bad ? " bad" : "") +
    (w && w === selected ? " sel" : "") + (w && (w === hovered || w === pointed) ? " hov" : "");
}
function markRows() {
  for (const [k, r] of rows) if (r.kind === "part") { const p = parts.get(k); if (p) setRow(r, rowClass(p, r), r.title); }
    else if (r.kind === "bus") setRow(r, busClass(r), r.title);
}
// The buses with a Bus First or a Bus Last, in track order; what a bus carries (its parts, and
// those of the buses that go into it); the parts a row stands for
const busSlot = (b) => (b.last >= 0 ? b.last : b.first);
const busRows = () => buses.filter((b) => !M.isMaster(b))
  .sort((a, b) => (trackOf({ slot: busSlot(a) }) ?? 1e6 + busSlot(a)) - (trackOf({ slot: busSlot(b) }) ?? 1e6 + busSlot(b)) || busSlot(a) - busSlot(b));
function carried(b) {
  if (b.first < 0) return [];
  return [...parts.values()].filter((p) => {
    if (p.folded || isAfter(p)) return false;
    const own = ownBus(p);
    return own ? own !== b && M.pathOf(own.into, buses).includes(b.first) : M.pathOf(treeBus(p), buses).includes(b.first);
  });
}
function fillBus(b, depth) {
  const slot = busSlot(b), key = `bus-${slot}`, r = rows.get(key) || makeRow(key, "bus");
  r.tr.dataset.slot = String(slot);
  const q = parts.get(slot), p = q && q.whole ? q : null, tg = p ? p.tgt : null, st = p ? stateOf(p) : "";
  const whole = b.last >= 0 && isWhole(b.last), issues = M.issuesAt(b), kids = p ? [] : carried(b);
  r.dim = p ? st !== "heard" && st !== "buses" : !(b.flags & M.BUS_HEARD);
  r.uns = !!p && st === "heard" && unsure(p);
  r.hid = p ? hiddenByUser(p) : kids.length > 0 && kids.every(hiddenByUser);
  r.bad = issues.length > 0;
  if (r.fold.disabled !== (b.last < 0 || b.first < 0)) r.fold.disabled = b.last < 0 || b.first < 0;
  setText(r.fold, whole ? "▸" : "▾");
  const tip = t(whole ? "unfold_tip" : "fold_tip");
  if (r.fold.title !== tip) { r.fold.title = tip; r.fold.setAttribute("aria-label", tip); }
  r.fold.setAttribute("aria-expanded", String(!whole));
  const col = colourOf({ slot });
  if (r.col !== col) { r.dot.style.background = col; r.col = col; }
  const state = whole ? t(b.flags & M.BUS_HEARD ? "bus_working" : "mk_silent") : b.flags & M.BUS_HEARD ? t("bus_inside", b.children) : t("mk_silent");
  setRow(r, busClass(r), [busName(b), ...issues.map((id) => t(`bn_${id}`, busName(b), false)), issues.length ? "" : state,
    ...(p ? [whyOf(st), ...marks(p).filter(([id]) => id !== "silent" && id !== "nofirst").map(([, m, why]) => `${m}: ${why}`)] : []),
    b.last >= 0 ? t("rename_tip") : ""].filter(Boolean).join("\n"));
  setDepth(r, depth);
  setName(r, busName(b));
  setSign(r, issues.length ? { cls: "setup", ch: M.KIND_SIGNS.setup } : tg && !tg.fading ? signOf(p) : null);
  setLevel(r, tg ? fmtDb(tg.rel) : "");
  setBar(r, tg && !r.dim ? barOf(tg.rel) : "0%");
  setEye(r, r.hid, !p && !kids.length);
  setSolo(r, solo.has(busKey(b)), t("solo_bus_tip"));
  return key;
}
function fillPart(p, depth) {
  const tg = p.tgt, st = stateOf(p), row = rows.get(p.slot) || makeRow(p.slot, "part");
  row.dim = st !== "heard" && st !== "buses" && !(st === "after" && p.tap);
  // a part not drawn as sure: its row in a fainter ink, its reasons in its tooltip
  row.uns = st === "heard" && unsure(p);
  row.hid = hiddenByUser(p);
  setRow(row, rowClass(p, row), [nameOf(p), whyOf(st), ...marks(p).filter(([id]) => id !== "silent" && id !== "after").map(([, m, why]) => `${m}: ${why}`), t("rename_tip")]
    .filter(Boolean).join("\n"));
  setDepth(row, depth);
  setName(row, nameOf(p));
  setSign(row, tg && !tg.fading ? signOf(p) : null);
  setLevel(row, tg ? fmtDb(tg.rel) : "-");
  setBar(row, tg && !row.dim ? barOf(tg.rel) : "0%");
  setEye(row, row.hid);
  setSolo(row, solo.has(p.slot), t("solo_tip"));
  return p.slot;
}

// A group of parts, nearest first by their sort levels (each brought up to date here).
function sorted(group) {
  for (const p of group) p.sortRel = M.sortLevel(p.sortRel, p.tgt ? p.tgt.rel : -999, LIST_GIVE_DB);
  return group.sort((a, b) => b.sortRel - a.sortRel || a.slot - b.slot).map((p) => p.slot);
}
// A group of parts in track order (the host's numbers first, then the order the Nodes came in).
function inTrackOrder(group) {
  return group.sort((a, b) => (trackOf(a) ?? 1e6 + a.slot) - (trackOf(b) ?? 1e6 + b.slot) || a.slot - b.slot).map((p) => p.slot);
}

// a part's state, and the heading it goes under nearest first
const stateOf = (p) => (isAfter(p) ? "after" : hiddenByUser(p) ? "yours" : !p.tgt ? "notyet" : p.tgt.fading ? "silent"
  : M.belowFloor(p.tgt.rel, loudestRel, threshold) ? "hidden" : roleOf(p) !== "part" ? "buses" : "heard");
const heading = (sec) => (sec === "hidden" ? t("head_hidden", threshold) : t(`head_${sec}`));
const whyOf = (st) => (st === "hidden" ? t("why_row_hidden", threshold) : ["after", "silent", "notyet", "yours"].includes(st) ? t(`why_row_${st}`) : "");
function orderTexts() {
  for (const k of ORDERS) $(`o${k}`).setAttribute("aria-pressed", String(k === order));
}
// The line at the top of the panel, and its rail's name: how many buses have both ends and how
// many of the parts heard are drawn as sure (what else is amiss at a bus is the notice's)
function setupCounts() {
  const of = rendering() || ownClock() ? [] : heardNow().filter((p) => roleOf(p) !== "bus"), own = buses.filter((b) => !M.isMaster(b));
  return { of: of.length, sure: of.filter((p) => !unsure(p)).length, buses: own.length, whole: own.filter((b) => !(b.flags & (M.BUS_NO_LAST | M.BUS_NO_FIRST))).length };
}
let setupHtml = null;
function showSetup() {
  const c = setupCounts();
  const html = !lastScene ? esc(t("waiting")) : (c.buses ? `<b class="${c.whole < c.buses ? "warn" : ""}">${c.whole}/${c.buses}</b> ${esc(t("setup_buses"))} · ` : "") +
    (c.of ? `<b class="${c.sure < c.of ? "warn" : ""}">${c.sure}/${c.of}</b> ${esc(t("setup_sure"))}` : esc(t("setup_none")));
  if (html !== setupHtml) { $("setup").innerHTML = html; setupHtml = html; }
  setText($("railLtext"), t("parts_title") + (c.of ? ` · ${c.sure}/${c.of} ${t("sure_short")}` : ""));
}
function renderList() {
  showSetup();
  if (!leftOn) return;
  const w0 = performance.now();
  const keys = [];
  const note = (key, cls, text) => { const r = rows.get(key) || makeRow(key, "note"); setRow(r, cls, ""); setNote(r, text); keys.push(key); };
  if (!lastScene) note("empty", "empty", t("waiting"));
  else {
    const r = rows.get("mix") || makeRow("mix", "mix");
    const mm = mixShown(), m = mm && mm.hz > 0 ? mm : null;
    setRow(r, "mix", t(tapMix ? "mix_row_heard_tip" : way === M.WAY_DECIDES ? "mix_row_stage_tip" : "mix_row_tip"));
    setDepth(r, 0);
    setName(r, t(tapMix ? "mix_row_heard" : "mix_row"));
    setLevel(r, m ? dec(0, 1) : "-");
    setBar(r, m ? "100%" : "0%");
    setSolo(r, solo.size > 0, t(solo.size ? "solo_clear_tip" : "solo_none_tip"));
    if (r.solo.disabled !== !solo.size) r.solo.disabled = !solo.size;
    keys.push("mix");
    if (order === "track") {
      // the tree, from the master down; a bus's rows only once, whatever its way says
      const own = busRows(), firsts = new Set(own.map((b) => b.first).filter((f) => f >= 0)), seen = new Set();
      const known = (into) => into === 0 || firsts.has(into);
      const atTop = (into) => !known(into);
      const inTree = [...parts.values()].filter((p) => !p.folded && !p.whole && !isAfter(p));
      const walk = (first, depth) => {
        const kids = own.filter((b) => !seen.has(b) && (b.into === first || (first === 0 && atTop(b.into)))).map((b) => ({ b, at: trackOf({ slot: busSlot(b) }) ?? 1e6 + busSlot(b) }))
          .concat(inTree.filter((p) => treeBus(p) === first || (first === 0 && atTop(treeBus(p)))).map((p) => ({ p, at: trackOf(p) ?? 1e6 + p.slot })));
        kids.sort((a, b) => a.at - b.at);
        for (const k of kids) {
          if (k.p) { keys.push(fillPart(k.p, depth)); continue; }
          if (seen.has(k.b)) continue;
          seen.add(k.b);
          keys.push(fillBus(k.b, depth));
          if (k.b.first >= 0 && !(k.b.last >= 0 && isWhole(k.b.last))) walk(k.b.first, depth + 1);
        }
      };
      walk(0, 1);
      const after = inTrackOrder([...parts.values()].filter((p) => isAfter(p) && !p.folded));
      if (after.length) { note("sep-after", "sep", heading("after")); for (const slot of after) keys.push(fillPart(parts.get(slot), 0)); }
    } else {
      const group = Object.fromEntries(SECTIONS.map((k) => [k, []]));
      const now = new Map(); // slot -> its heading now
      for (const p of parts.values()) { if (p.folded || p.whole) continue; const sec = stateOf(p); group[sec].push(p); now.set(p.slot, sec); }
      if (listHeld || renaming || w0 - sortedAt < SORT_EVERY_MS) {
        // held, or sorted less than a second ago: every row stays where it is (a part that falls
        // silent or comes back goes to the end of its new heading); a new part goes last, a removed one goes
        const keep = (sec) => {
          const stay = listOrder[sec].filter((slot) => now.get(slot) === sec), had = new Set(stay);
          return stay.concat(group[sec].filter((p) => !had.has(p.slot)).map((p) => p.slot));
        };
        listOrder = Object.fromEntries(SECTIONS.map((k) => [k, keep(k)]));
      } else {
        listOrder = Object.fromEntries(SECTIONS.map((k) => [k, sorted(group[k])]));
        sortedAt = w0;
      }
      for (const slot of listOrder.heard) keys.push(fillPart(parts.get(slot), 1));
      const own = busRows();
      for (const sec of SECTIONS.slice(1)) if (listOrder[sec].length || (sec === "buses" && own.length)) {
        note(`sep-${sec}`, "sep", heading(sec));
        if (sec === "buses") for (const b of own) keys.push(fillBus(b, 1));
        for (const slot of listOrder[sec]) keys.push(fillPart(parts.get(slot), 1));
      }
    }
    if (!parts.size && !busRows().length) note("empty", "empty", t("list_empty"));
  }

  const seq = keys.join(",");
  if (seq !== listSeq) {
    const want = new Set(keys);
    for (const [k, r] of rows) if (!want.has(k)) { r.tr.remove(); rows.delete(k); }
    // in this order, moving only the rows out of place (a row moved loses the keyboard)
    let pos = listBody.firstChild;
    for (const k of keys) {
      const tr = rows.get(k).tr;
      if (tr === pos) pos = pos.nextSibling;
      else listBody.insertBefore(tr, pos);
    }
    listSeq = seq;
  }
  listWorks.push(performance.now() - w0); if (listWorks.length > 240) listWorks.shift();
}
for (const k of ORDERS) $(`o${k}`).addEventListener("click", () => {
  order = k;
  store.set("mixdome-stage-order", k);
  sortedAt = -Infinity;
  orderTexts();
  renderList();
});
function setHover(p) {
  if (p === hovered) return;
  hovered = p;
  markRows();
  showDetail(detailed());
}
const rowPart = (e) => { const tr = e.target.closest && e.target.closest("tr.part, tr.bus"); return tr ? parts.get(Number(tr.dataset.slot)) || null : null; };
const rowBus = (tr) => buses.find((b) => !M.isMaster(b) && busSlot(b) === Number(tr.dataset.slot)) || null;
listBody.addEventListener("pointerover", (e) => setHover(rowPart(e)));
listBody.addEventListener("pointerleave", () => setHover(null));
$("list").addEventListener("pointerenter", () => { listHeld = true; });
$("list").addEventListener("pointerleave", () => { listHeld = false; renderList(); });
// Follow: a part's, kept with the project (the editor's Hide); a bus's, for every part it carries,
// all drawn again when all were hidden, else all hidden
function follow(tr) {
  const p = parts.get(Number(tr.dataset.slot));
  if (tr.classList.contains("bus") && !(p && p.whole)) {
    const b = rowBus(tr), kids = b ? carried(b) : [];
    const off = kids.length > 0 && kids.every(hiddenByUser);
    for (const q of kids) if (hiddenByUser(q) !== !off) setPart(q, { hidden: off ? null : true });
    return;
  }
  if (p) setPart(p, { hidden: hiddenByUser(p) ? null : true });
}
function toggleSolo(tr) {
  if (tr.dataset.mix) solo.clear();
  else {
    const p = parts.get(Number(tr.dataset.slot)), b = tr.classList.contains("bus") ? rowBus(tr) : null;
    const key = b ? busKey(b) : p ? p.slot : null;
    if (key === null) return;
    if (solo.has(key)) solo.delete(key); else solo.add(key);
  }
  renderList();
  report();
}
listBody.addEventListener("click", (e) => {
  const btn = e.target.closest("button"), tr = e.target.closest("tr");
  if (btn && tr) {
    if (btn.classList.contains("fold")) { const slot = Number(tr.dataset.slot); call("mixdomeSet", slot, { whole: !isWhole(slot) }); return; }
    if (btn.classList.contains("eye")) { follow(tr); return; }
    if (btn.classList.contains("solo")) { toggleSolo(tr); return; }
  }
  const p = rowPart(e);
  if (!p || e.detail > 1) return;
  selected = selected === p ? null : p;
  markRows();
  showDetail(detailed());
});
listBody.addEventListener("dblclick", (e) => {
  // a bus's row is renamed whether or not it is drawn as one shape (its name is its Bus Last's)
  const tr = e.target.closest("tr.bus"), at = tr ? Number(tr.dataset.slot) : -1, bus = tr ? buses.find((b) => b.last === at) : null;
  const p = rowPart(e) || (bus ? { slot: at, whole: true } : null), r = p && rows.get(bus ? `bus-${at}` : p.slot);
  if (!r || r.editing || !e.target.closest("td.nm") || e.target.closest("button")) return;
  if (parts.has(p.slot)) { selected = parts.get(p.slot); markRows(); showDetail(detailed()); }
  const l = labelsOf.get(p.slot) || {}, was = (l.f & S_NAME) ? l.n : "";
  const input = document.createElement("input");
  input.type = "text"; input.maxLength = 60; input.spellcheck = false; input.className = "rename";
  input.value = was; input.placeholder = hostName(p);
  r.editing = true; renaming = true; r.name.hidden = true; r.td[1].classList.add("editing"); r.td[1].appendChild(input); input.focus(); input.select();
  let done = false;
  const finish = (keep) => {
    if (done) return; done = true;
    const v = input.value.trim();
    input.remove(); r.td[1].classList.remove("editing"); r.name.hidden = false; r.editing = false; renaming = false; r.name.textContent = "";
    if (keep && v !== was) setPart(p, { name: v ? v : null });
    renderList();
  };
  input.addEventListener("keydown", (k) => { if (k.key === "Enter") finish(true); else if (k.key === "Escape") finish(false); });
  input.addEventListener("blur", () => finish(true));
});
setInterval(renderList, 250);

// ---------- the two panels ----------
// Each hidden or shown on its own, by its button in the top bar, the button in its head or its
// rail, and kept per user; at first both are shown in a window 1280 px wide or more, else the
// details are hidden. Nothing opens or closes a panel by itself: with the details hidden, the
// rail shows a dot while a part is selected.
let leftOn = true, rightOn = window.innerWidth >= 1280;
{ const l = store.get("mixdome-stage-left"), r = store.get("mixdome-stage-right"); if (l === "1" || l === "0") leftOn = l === "1"; if (r === "1" || r === "0") rightOn = r === "1"; }
function setPanels() {
  document.body.classList.toggle("noL", !leftOn);
  document.body.classList.toggle("noR", !rightOn);
  $("partsbtn").setAttribute("aria-pressed", String(leftOn));
  $("listbtn").setAttribute("aria-pressed", String(rightOn));
  for (const L of allLabels()) L.w = null; // the stage's width changed
  renderList();
  showRail();
}
const showRail = () => $("railR").classList.toggle("dot", !rightOn && !!selected);
function panel(side, on) {
  if (side === "L") { leftOn = on; store.set("mixdome-stage-left", on ? "1" : "0"); }
  else { rightOn = on; store.set("mixdome-stage-right", on ? "1" : "0"); }
  setPanels();
}
$("partsbtn").addEventListener("click", () => panel("L", !leftOn));
$("listbtn").addEventListener("click", () => panel("R", !rightOn));
$("hideL").addEventListener("click", () => panel("L", false));
$("hideR").addEventListener("click", () => panel("R", false));
$("railL").addEventListener("click", () => panel("L", true));
$("railR").addEventListener("click", () => panel("R", true));
setPanels();

// ---------- the view's controls, under the list ----------
// Colour by, Labels and Show, kept per user; Hold, Snapshot A and Compare while the window is open.
function viewTexts() {
  for (const k of COLOUR_BYS) $(`c${k}`).setAttribute("aria-pressed", String(k === colourBy));
  for (const k of LABEL_MODES) $(`lb${k}`).setAttribute("aria-pressed", String(k === labelMode));
  for (const k of SHOW_MODES) $(`sh${k}`).setAttribute("aria-pressed", String(k === showMode));
  $("holdbtn").setAttribute("aria-pressed", String(held));
  $("heldtag").hidden = !held;
  $("cmpbtn").disabled = !snapA;
  $("cmpbtn").setAttribute("aria-pressed", String(comparing && !!snapA));
  $("snapbtn").title = snapA ? t("snap_again_tip", snapTime.toLocaleTimeString(lang === "vi" ? "vi-VN" : "en-GB")) : t("snap_tip");
}
for (const k of COLOUR_BYS) $(`c${k}`).addEventListener("click", () => { colourBy = k; store.set("mixdome-stage-colour", k); viewTexts(); });
for (const k of LABEL_MODES) $(`lb${k}`).addEventListener("click", () => { labelMode = k; store.set("mixdome-stage-labels", k); viewTexts(); });
for (const k of SHOW_MODES) $(`sh${k}`).addEventListener("click", () => { showMode = k; store.set("mixdome-stage-show", k); viewTexts(); });
function setHold(on) {
  held = on;
  if (on) heldAt = performance.now() / 1000;
  viewTexts();
  if (!on && heldScene) { const sc = heldScene; heldScene = null; applyScene(sc); }
}
$("holdbtn").addEventListener("click", () => setHold(!held));
$("snapbtn").addEventListener("click", () => { takeSnapshot(); comparing = true; viewTexts(); showDetail(detailed()); });
$("cmpbtn").addEventListener("click", () => { comparing = !comparing; viewTexts(); showDetail(detailed()); });

// ---------- the report, once a second, for the tests ----------
// What the page drew for the newest scene it applied: each part's values as received and the
// place stage_map gives them (the target, before easing), and the page's own cost.
function report() {
  if (appliedNumber === null) return;
  const stat = (v) => ({ median: +quantile(v, 0.5).toFixed(2), p95: +quantile(v, 0.95).toFixed(2), max: +(v.length ? Math.max(...v) : 0).toFixed(2) });
  const ps = [];
  for (const p of parts.values()) {
    const tg = p.tgt;
    if (!tg) { ps.push({ s: p.slot, none: 1, nm: nameOf(p), col: p.color, role: roleOf(p), mine: hiddenByUser(p) ? 1 : 0 }); continue; }
    const rel = tg.fading ? tg.rel - FADE_DB : tg.rel;
    ps.push({ s: p.slot, x: tg.az, hz: tg.hz, sh: tg.sigHz, hh: tg.hear ? tg.hear.hz : null, z: tg.rel, w: tg.width, fading: tg.fading ? 1 : 0, shown: p.show ? 1 : 0, est: tg.est ? 1 : 0,
      found: p.foundBus ? 1 : 0, after: isAfter(p) ? 1 : 0, looksAfter: p.looksAfter ? 1 : 0, fit: p.debug ? p.debug.fit : null,
      whole: p.whole ? 1 : 0, folded: p.folded ? 1 : 0, sound: tg.bySound ? 1 : 0, bus: p.bus, sure: tg.isSure ? 1 : 0, faint: unsure(p) ? 1 : 0, hold: inHold(p) ? 1 : 0,
      sign: (signOf(p) || {}).cls || null, reasons: tg.reasons, bands: tg.sureBands,
      nm: nameOf(p), col: p.color, role: roleOf(p), mine: hiddenByUser(p) ? 1 : 0,
      dist: M.distOf(rel), y: M.yOf(tg.hz > 0 ? tg.hz : 500), r: M.radOf(rel), across: M.acrossOf(M.widthDeg(tg.corr), M.distOf(rel), M.radOf(rel)) });
  }
  call("mixdomeReport", JSON.stringify({ n: appliedNumber, height: appliedHeight, listening, threshold, response, sceneResponse, loudestRel, mixFit: fitShown,
    point: lastScene ? M.pointOf(lastScene.t, lastScene.d, way) : null, notice: noticeShown, way, late, issues: M.issuesOf(buses).map((i) => i.key),
    work: stat(works), between: stat(times),
    view: { colour: colourBy, labels: labelMode, show: showMode, solo: [...solo], held: held ? 1 : 0, compare: comparing && snapA ? 1 : 0, left: leftOn ? 1 : 0, right: rightOn ? 1 : 0 },
    list: leftOn ? stat(listWorks) : null, parts: ps }));
}
setInterval(report, 1000);

// ---------- the plug-in's side ----------
window.mixdome = { scene: applyScene, labels: applyLabels };
// while a text field has the keyboard, the host is asked to leave the keys to the page
const isField = (el) => el && el.tagName === "INPUT" && el.type === "text";
document.addEventListener("focusin", (e) => { if (isField(e.target)) call("mixdomeTyping", true); });
document.addEventListener("focusout", (e) => { if (isField(e.target)) call("mixdomeTyping", false); });
// for tests and debugging in the browser's own tools: what is drawn, and how smoothly
window.mdStage = {
  parts: () => [...parts.values()].map((p) => ({ slot: p.slot, name: nameOf(p), colour: p.color, paint: p.paint, sign: signOf(p), role: roleOf(p), hidden: hiddenByUser(p), shown: p.show,
    estimated: !!p.est, foundBus: !!p.foundBus, looksAfter: !!p.looksAfter, after: isAfter(p), faint: unsure(p), target: p.tgt, drawn: p.cur })),
  point: () => (lastScene ? M.pointOf(lastScene.t, lastScene.d, way) : null),
  buses: () => buses.map((b) => Object.assign({ name: busName(b), whole: b.last > 0 && isWhole(b.last) }, b)),
  notice: () => (noticeShown === null ? null : $("moretext").textContent),
  set: (slot, what) => setPart(parts.get(slot), what),
  select: (slot) => { selected = parts.get(slot) || null; markRows(); showDetail(detailed()); },
  frames: () => ({ between: quantile(times, 0.5), work: quantile(works, 0.5) }),
  list: () => [...listBody.rows].map((tr) => [...tr.cells].map((td) => td.textContent)),
  // the panels, the view's controls and Solo, as the user sets them
  panels: (l, r) => { if (typeof l === "boolean") panel("L", l); if (typeof r === "boolean") panel("R", r); return { left: leftOn, right: rightOn }; },
  view: (what = {}) => {
    if (COLOUR_BYS.includes(what.colour)) colourBy = what.colour;
    if (LABEL_MODES.includes(what.labels)) labelMode = what.labels;
    if (SHOW_MODES.includes(what.show)) showMode = what.show;
    if (Array.isArray(what.solo)) { solo.clear(); for (const k of what.solo) solo.add(k); }
    if (typeof what.hold === "boolean") setHold(what.hold);
    if (what.snapshot) takeSnapshot();
    if (typeof what.compare === "boolean") comparing = what.compare;
    viewTexts(); renderList(); showDetail(detailed());
    return { colour: colourBy, labels: labelMode, show: showMode, solo: [...solo], held, compare: comparing, snapshot: !!snapA };
  },
  listCost: () => ({ n: listWorks.length, median: quantile(listWorks, 0.5), p95: quantile(listWorks, 0.95) }),
  mixFit: () => fitShown,
  lang: () => lang,
  bench: (n = 120) => {
    const w = [], yaw = cam.yaw;
    for (let i = 0; i < n; i++) {
      const w0 = performance.now();
      cam.yaw = yaw + 0.004 * (i % 50);
      resize(); placeCamera(); update(1 / 60); renderer.render(scene, camera); labels();
      w.push(performance.now() - w0);
    }
    cam.yaw = yaw;
    return { n, median: quantile(w, 0.5), p95: quantile(w, 0.95), shown: [...parts.values()].filter((p) => p.show).length };
  },
};

applyTheme(); // builds the room
applyLanguage(); // writes every text
setDev(dev);
showDetail(null);
renderState();
requestAnimationFrame((now) => { last = now; animate(now); });
setResponse(response);
setListening(listening);
setHeight(height);
call("mixdomeReady");
