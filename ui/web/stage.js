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
//   - the top bar shows how much of the mix the Nodes explain (each scene's x, the share no Node
//     explains), and the line under it a notice when it stays low: sound from no Node (a track
//     without one, noise, an effect that changes over time);
//   - a part's details give its confidence (how far its numbers stand on the mix itself) and,
//     when the split between it and another part is in doubt, that part;
//   - the top bar names the point the figures are measured at: before the master's processing
//     (the Stage's own mix), as heard after it (a Node last on the master set to After master,
//     the tap), or after processing the Stage cannot follow (the analysis's detector); a part is
//     drawn as sure only when the analysis says so, else faint, its details giving the reasons
//     and Hearing's octave bands where its level is less sure; the notice names the detector's
//     cause; a Node that holds the whole mix is asked about (After master, bus or part);
//   - the window's areas keep their places and sizes whatever they show (index.html): the top
//     bar's items, the line under it, the editor, the numbers and the list's columns; the list in
//     the host's track order unless nearest first is chosen; a label on the stage keeps its side;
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
const F_TAP = 512, F_LOOKSAFTER = 1024, F_SURE = 2048;
const M_READY = 1, M_NOPLACE = 2, NO_VALUE = -1000; // the masking's flags, and a value it does not have
const FADE_DB = 18;  // how far back a silent part moves while it fades
const FADE_TAU = 0.45; // seconds: how fast it fades
const UNSURE = 0.4;  // how strongly a part not drawn as sure is drawn, against a sure one
const SURE_TAU = 0.6; // seconds: how fast it goes faint or comes back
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
const target = new THREE.Vector3(0, 1.45, -3.0);
const VIEWS = { v3d: { yaw: -0.5, pitch: 0.4, r: 9.2 }, vtop: { yaw: 0, pitch: 1.45, r: 10.8 }, vfront: { yaw: 0, pitch: 0.05, r: 9.8 } };
const cam = Object.assign({}, VIEWS.v3d);
const vec = (p) => new THREE.Vector3(p.x, p.y, p.z);
const at = (az, dist, y) => vec(M.posOf(az, dist, y));

// The room: the floor with its level rings, the back wall's height scale, ear level (3 kHz)
// through the speakers' tweeters and the listener's ears, the speakers on their stands, the listener.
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
  // the floor: a sector of 40 degrees each side, lighter towards the listener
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
  // the speakers: the tweeter at ear level, facing the listener, on a stand; seen through, as the
  // listener is, since from the 3D view the left one stands in front of the parts in the centre
  const gearMat = new THREE.MeshLambertMaterial({ color: gear, transparent: true, opacity: 0.6, depthWrite: false });
  const coneMat = new THREE.MeshBasicMaterial({ color: C("--bg") });
  for (const p of spk) {
    const g = new THREE.Group(); g.position.copy(p); g.lookAt(ears); room.add(g);
    const box = new THREE.Mesh(new THREE.BoxGeometry(0.36, 0.6, 0.3), gearMat); box.position.y = -0.12; g.add(box);
    const tweeter = new THREE.Mesh(new THREE.CircleGeometry(0.05, 20), coneMat); tweeter.position.set(0, 0, 0.152); g.add(tweeter);
    const woofer = new THREE.Mesh(new THREE.CircleGeometry(0.11, 28), coneMat); woofer.position.set(0, -0.25, 0.152); g.add(woofer);
    const h = M.EAR_Y - 0.42;
    const stand = new THREE.Mesh(new THREE.CylinderGeometry(0.03, 0.03, h, 10), gearMat); stand.position.set(p.x, h / 2, p.z); room.add(stand);
    const foot = new THREE.Mesh(new THREE.CylinderGeometry(0.16, 0.16, 0.02, 24), gearMat); foot.position.set(p.x, 0.01, p.z); room.add(foot);
  }
  // the listener: head, shoulders and ears at 3 kHz, facing ahead (-z), and a line down to the
  // floor; seen through, since from behind it stands in front of the parts at ear level
  const skin = new THREE.MeshLambertMaterial({ color: gear, transparent: true, opacity: 0.55, depthWrite: false });
  const head = new THREE.Mesh(new THREE.SphereGeometry(0.17, 24, 16), skin); head.position.copy(ears); room.add(head);
  const nose = new THREE.Mesh(new THREE.ConeGeometry(0.055, 0.14, 12), skin); nose.rotation.x = -Math.PI / 2; nose.position.set(0, M.EAR_Y, -0.2); room.add(nose);
  const shoulders = new THREE.Mesh(new THREE.SphereGeometry(1, 24, 12), skin); shoulders.scale.set(0.34, 0.12, 0.16);
  shoulders.position.set(0, M.EAR_Y - 0.32, 0); room.add(shoulders);
  const earMat = new THREE.MeshLambertMaterial({ color: accent, emissive: accent, emissiveIntensity: 0.4 });
  for (const s of [-1, 1]) { const e = new THREE.Mesh(new THREE.SphereGeometry(0.05, 14, 10), earMat); e.position.set(s * 0.17, M.EAR_Y, 0); room.add(e); }
  line([new THREE.Vector3(0, 0, 0), new THREE.Vector3(0, M.EAR_Y - 0.44, 0)], grid, 0.8);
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
function labelGuides() { for (const g of guides) setLabel(g.L, esc(g.text()), g.cls); }
// in order of importance: a guide that would overlap one placed before it is left out
guide(() => t("g_ear"), at(M.FLOOR_DEG + 3, M.FLOOR_R, M.EAR_Y), "lbl guide ear");
guide(() => t("g_you"), new THREE.Vector3(0, M.EAR_Y + 0.42, 0));
guide(() => "L 30°", at(-M.SPEAKER_DEG, M.SPEAKER_DIST, M.EAR_Y + 0.5));
guide(() => "R 30°", at(M.SPEAKER_DEG, M.SPEAKER_DIST, M.EAR_Y + 0.5));
// the decades first, then the rest of the scale where there is room for it
for (const hz of DECADES_HZ.concat(M.SCALE_HZ.filter((f) => !DECADES_HZ.includes(f))))
  guide(() => (hz >= 1000 ? `${hz / 1000} kHz` : `${hz} Hz`), at(M.FLOOR_DEG + 3, M.FLOOR_R, M.yOf(hz)));
for (const db of RINGS_DB) guide(() => (db === 0 ? t("g_mix") : `−${-db} dB`), at(M.FLOOR_DEG + 4, M.distOf(db), 0.02));

// ---------- the parts ----------
const sphereGeo = new THREE.SphereGeometry(1, 32, 20);
const footGeo = new THREE.CircleGeometry(1, 32); footGeo.rotateX(-Math.PI / 2); // a part's mark on the floor
const parts = new Map(); // by slot
let loudestRel = 0, mixPart = null, lastScene = null, pendingAck = null, appliedNumber = null, sceneAt = 0;
let tapMix = null; // the mix after the master's processing, from the tap in use (applyScene)
// the mix as the figures show it: as heard after the master's processing when the tap is in use
const mixShown = () => tapMix || mixPart;
let masking = null; // what covers the focus, from the newest scene (applyScene)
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
const H_NAME = 1, H_COLOUR = 2, H_INDEX = 4, S_NAME = 1, S_COLOUR = 2, S_ROLE = 4, S_HIDDEN = 8;
const ROLES = ["part", "bus", "return", "after"];
const labelsOf = new Map();
const hex6 = (v) => "#" + (v & 0xffffff).toString(16).padStart(6, "0");
function greyish(v) {
  const r = (v >> 16) & 255, g = (v >> 8) & 255, b = v & 255, hi = Math.max(r, g, b), lo = Math.min(r, g, b);
  return hi === 0 || (hi - lo) / hi < 0.12;
}
function hostName(p) { const l = labelsOf.get(p.slot); return l && (l.hf & H_NAME) && l.hn ? l.hn : t("node_n", p.slot); }
function nameOf(p) { const l = labelsOf.get(p.slot); return l && (l.f & S_NAME) && l.n ? l.n : hostName(p); }
function hostColour(p) {
  const l = labelsOf.get(p.slot);
  return l && (l.hf & H_COLOUR) && !greyish(l.hc) ? hex6(l.hc) : PALETTE[(p.slot - 1) % PALETTE.length];
}
function colourOf(p) { const l = labelsOf.get(p.slot); return l && (l.f & S_COLOUR) ? hex6(l.c) : hostColour(p); }
function roleOf(p) { const l = labelsOf.get(p.slot); return l && (l.f & S_ROLE) ? ROLES[l.r] || "part" : "part"; }
function hiddenByUser(p) { const l = labelsOf.get(p.slot); return !!(l && (l.f & S_HIDDEN) && l.h); }
// the host's track number, where it gives one (the list's track order)
function trackOf(p) { const l = labelsOf.get(p.slot); return l && (l.hf & H_INDEX) && l.hi > 0 ? l.hi : null; }
// the Node after the master's processing: the tap in use, or one the user set as that
const isAfter = (p) => p.tap || roleOf(p) === "after";
// drawn faint: a part the analysis does not give as sure (buses are drawn as they sound)
const unsure = (p) => !!p.tgt && !p.tgt.isSure && roleOf(p) !== "bus" && !isAfter(p);

function dress(p) {
  const col = colourOf(p), outline = roleOf(p) !== "part";
  if (col !== p.color) {
    p.color = col;
    for (const m of [p.mesh.material, p.foot.material, p.drop.material]) m.color.set(col);
    p.lit = null; // the glow is set again with the new colour
  }
  if (outline !== p.mesh.material.wireframe) { p.mesh.material.wireframe = outline; p.mesh.material.needsUpdate = true; }
  const r = rows.get(p.slot);
  if (r && r.dot) r.dot.style.background = col;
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
  const p = { slot, mesh, foot, drop, L: label("lbl"), color: null, lit: null, cur: null, tgt: null, last: null, fade: 1, sureK: UNSURE, show: false };
  mesh.userData.p = p;
  dress(p);
  return p;
}
function dropPart(p) {
  for (const o of [p.mesh, p.foot, p.drop]) { scene.remove(o); o.material.dispose(); }
  p.drop.geometry.dispose();
  p.L.el.remove();
  if (selected === p) selected = null;
  if (hovered === p) hovered = null;
  if (pointed === p) pointed = null;
}

// A scene from the plug-in: p, [slot, flags, x, y (Hz), z (dB against the mix), width (%), lag,
// lag peak, offset, and the same four Estimated, and the fit; then Hearing's: the centre of the
// part's loudness (Hz, 0 for none), where a quarter and three quarters of it lie below, its
// loudness (sones) and that by octave band, 31.5 Hz to 16 kHz; its confidence, 0 to 1, the
// slot of the part it shares its sound with, -1 for none, why it is not drawn as sure (0 when it
// is, F_SURE; stage_map.reasonsOf) and its sure bands (bit b: the analysis's band b)] for each
// part, slot 0 the mix itself, and the tap (F_TAP) the mix after the master's processing. The Own values when the part is not Estimated (F_EST), the Estimated ones when it is;
// Hearing's at its level in the mix when Estimated, else as its track sends it. m, the masking of
// the focus: [slot (-1 none), flags, heard out (dB), the octave bands' margins (dB), [[slot,
// share, 1 when much of its sound goes with the focus] of the parts covering it most]], NO_VALUE
// where there is none. x: the share of the mix no Node explains, 0 to 1 (-1: none yet); sh: the
// size of the mix's time shift, samples; t: the tap's slot (-1: none); d: the detector's cause
// (stage_map's CAUSE_), ev its evidence; ad: the share of the sound after the master's
// processing its gains do not explain (saturation, noise), ab the same per analysis band, and mv
// how fast the processing moves its gain per band (dB from frame to frame).
// null: no Stage holds the session's stage (a second Stage's window whose first was removed):
// the stage empties and the window waits for one.
function applyScene(s) {
  if (!s) {
    lastScene = null;
    mixPart = null;
    tapMix = null;
    masking = null;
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
  lastScene = s;
  sceneAt = performance.now();
  const seen = new Set();
  mixPart = null;
  tapMix = null;
  for (const a of s.p || []) {
    const [slot, flags, x, hz, z, width, lag, peak, offset, ex, ey, ez, ew, fit, hy, hyLo, hyHi, sone, oct, conf, shares, why, sureBands] = a;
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
    // the tap in use: the mix as heard, its own numbers (its level against the Stage's mix)
    if (p.tap && !quiet) tapMix = { x, hz, z, width, flags, hear };
    if (quiet) {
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
    const isSure = (flags & F_SURE) !== 0, reasons = p.est ? M.reasonsOf(why | 0, s.d) : [];
    const point = M.partPointOf(s.t);
    p.tgt = p.est ? { az: ex, hz: shown, sigHz, heardHz, hear, rel: ez, width: ew, corr: M.corrOfWidth(ew), fading: false, est: true, fit, conf: confidence, with: with_,
        isSure, reasons, sureBands: sureBands | 0, point }
      : { az: x, hz: shown, sigHz, heardHz, hear, rel: z, width, corr: M.corrOfWidth(width), fading: false, est: false, isSure: false, reasons: [], sureBands: 0, point };
    p.last = p.tgt;
  }
  for (const [slot, p] of parts) if (!seen.has(slot)) { dropPart(p); parts.delete(slot); } // its Node was removed
  masking = Array.isArray(s.m) ? { slot: s.m[0], flags: s.m[1], heardOut: s.m[2], margins: s.m[3] || [], covers: s.m[4] || [] } : null;
  loudestRel = -Infinity;
  for (const p of parts.values()) if (p.tgt && !p.tgt.fading && !hiddenByUser(p) && !isAfter(p)) loudestRel = Math.max(loudestRel, p.tgt.rel);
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
const REASON_MARKS = { measuring: "measuring", processing: "lesssure", nonode: "lesssure", unfollowed: "lesssure", shared: "lesssure", unexplained: "lesssure", quiet: "lesssure" };
function marks(p) {
  const tg = p.tgt, m = [];
  if (!tg) return m;
  const add = (id, mark = id) => m.push([id, t(`mk_${mark}`), t(`why_${id}`)]);
  if (roleOf(p) === "bus") add("bus");
  if (roleOf(p) === "return") add("return");
  if (isAfter(p)) add("after");
  if (p.looksAfter && roleOf(p) === "part") add("mixq");
  else if (p.foundBus && roleOf(p) === "part") add("busq");
  if (!tg.est && roleOf(p) !== "bus" && !isAfter(p) && !p.foundBus && !p.looksAfter) add("own");
  if (tg.est && !tg.isSure && !isAfter(p)) for (const r of tg.reasons) if (REASON_MARKS[r]) add(r, REASON_MARKS[r]);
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
  if (spreadFor !== q) { spreadFor = q; spreadLo = lo; spreadHi = hi; spreadMat.color.set(q.color); }
  else { spreadLo = M.ease(spreadLo, lo, dt); spreadHi = M.ease(spreadHi, hi, dt); }
  const pos = q.mesh.position;
  spreadBar.position.set(pos.x, (spreadLo + spreadHi) / 2, pos.z);
  spreadBar.scale.set(1, Math.max(0.002, spreadHi - spreadLo), 1);
  spreadCaps[0].position.set(pos.x, spreadLo, pos.z);
  spreadCaps[1].position.set(pos.x, spreadHi, pos.z);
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
    p.show = p.fade > 0.03 && !M.belowFloor(tg.rel, loudestRel, threshold) && !hiddenByUser(p) && !isAfter(p);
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
    if (lit !== p.lit) { p.lit = lit; p.mesh.material.emissive.copy(lit ? glow.set(p.color).multiplyScalar(0.4) : glow.setRGB(0, 0, 0)); }
    p.foot.position.set(pos.x, 0.008, pos.z);
    p.foot.rotation.set(0, turn, 0);
    p.foot.scale.set(c.across, 1, c.r);
    p.foot.material.opacity = (lit ? 0.45 : 0.1 * w) * p.fade * p.sureK;
    const d = p.drop.geometry.attributes.position;
    d.setXYZ(0, pos.x, 0, pos.z); d.setXYZ(1, pos.x, Math.max(0, pos.y - c.r), pos.z); d.needsUpdate = true;
    p.drop.material.opacity = (lit ? 0.7 : 0.16 * w) * p.fade * p.sureK;
  }
  showSpread(dt);
  const hidden = [...parts.values()].filter((p) => p.tgt && !p.tgt.fading && !p.show && !hiddenByUser(p) && !isAfter(p)).length;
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
// the one mark a label carries; the rest are in the part's details
const LABEL_MARKS = ["bus", "return", "mixq", "busq", "silent", "antiphase", "own", "measuring"];
function labelMark(p) {
  const ms = marks(p);
  for (const id of LABEL_MARKS) { const m = ms.find((x) => x[0] === id); if (m) return m[1]; }
  const less = ms.find((x) => REASON_MARKS[x[0]] === "lesssure");
  return less ? less[1] : "";
}
function labels() {
  const want = [], now = performance.now();
  for (const p of parts.values()) p.L.want = false;
  const shown = [...parts.values()].filter((p) => p.show).sort((a, b) => labelFirst(b) - labelFirst(a) || rank(b) - rank(a)).slice(0, MAX_LABELS);
  for (const p of shown) {
    const L = p.L, mk = labelMark(p), lit = p === selected || p === hovered || p === pointed;
    const html = `<i style="background:${esc(p.color)}"></i><b>${esc(nameOf(p))}</b>` + (mk ? `<span class="mk">${esc(mk)}</span>` : "");
    setLabel(L, html, "lbl" + (p.tgt && p.tgt.fading ? " fading" : "") + (unsure(p) ? " unsure" : "") + (lit ? " sel" : ""));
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
const heardNow = () => [...parts.values()].filter((p) => p.tgt && !p.tgt.fading && !isAfter(p));
// (a part not estimated yet is measured too, unless it waits for the user's answer: a bus or the
// mix after the master's processing, as the analysis finds it)
const measuring = (p) => (p.tgt.est ? p.tgt.reasons.includes("measuring") : !p.foundBus && !p.looksAfter);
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
  fitText(st, whole, brief, meas ? t("measuring_tip") : "");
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
  const pt = M.pointOf(lastScene.t, lastScene.d), ad = lastScene.ad;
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
let noticeShown = null, noticePct = null; // what the notice shows: a detector cause, or "low"
function showNotice(cause, pct) {
  noticeShown = cause !== M.CAUSE_QUIET ? cause : pct !== null ? "low" : null;
  noticePct = pct;
  renderLine();
}
function noticeTexts() {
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
  if (!tg || tg.fading || isAfter(p)) return "-";
  if (!m || !(m.flags & M_READY)) return "…";
  return m.heardOut === NO_VALUE ? t("never") : `${fmtSigned(m.heardOut)} dB`;
}
// the octave strip: ten bands always, empty when the part has no loudness (or none is shown)
function octStrip(p) {
  const tg = p && p.tgt, h = tg && tg.hear && tg.hear.sone > 0 ? tg.hear : null;
  const m = h && !tg.fading && !isAfter(p) ? maskingOf(p) : null, ready = !!(m && (m.flags & M_READY));
  const most = h ? Math.max(...h.oct, 1e-9) : 1;
  return OCTAVE_NAMES.map((name, b) => {
    if (!h) return `<div class="oc"><div class="ob"></div><span>${name}</span><span class="mg"></span></div>`;
    const a = h.oct[b] || 0, g = ready ? m.margins[b] : NO_VALUE, has = ready && g !== NO_VALUE && a > 0;
    const state = !has ? "" : M.coverState(g);
    // an Estimated part's level in the band: less sure where the analysis does not give its band as sure
    const uns = tg.est && a > 0 && !M.octaveSure(tg.sureBands, b);
    const tip = t("oct_tip", fmtOctave(OCTAVE_HZ[b]), a > 0 ? (a >= 0.05 ? fmtSone(a) : null) : undefined, has ? Math.round(Math.abs(g)) : null, g >= 0, uns);
    return `<div class="oc${uns ? " uns" : ""}" title="${esc(tip)}"><div class="ob"><i class="oh${state ? " " + state : ""}" style="height:${(100 * a / most).toFixed(1)}%;background:${esc(p.color)}"></i></div>` +
      `<span>${name}</span><span class="mg${state ? " " + state : ""}">${has ? fmtSigned(g) : ""}</span></div>`;
  }).join("");
}
// where the part is heard from: the point its values were measured at, the listening level, and
// where the middle half of its loudness lies
function hearingNote(p) {
  const tg = p.tgt, h = tg && tg.hear;
  if (!h || !(h.sone > 0)) return "";
  const where = isAfter(p) ? "after_mix" : !tg.est ? "own" : tg.point === "after" ? (tg.isSure ? "after" : "after_less") : "before";
  return `<div class="note">${esc(t("hear_note", where, tg.fading, t(`listen_${listening}`), fmtHz(h.lo), fmtHz(h.hi), tg.est && tg.point !== "after"))}</div>`;
}
// What covers it: heard out, and the parts covering it most
function covering(p) {
  const tg = p.tgt, m = maskingOf(p);
  if (tg.fading || isAfter(p)) return "";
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
  if (tg.est) return t("inmix_est", tg.point === "after" ? (tg.isSure ? "after" : "after_less") : "before");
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
  $("side").classList.toggle("empty", !p && !selected);
  const tg = p ? p.tgt : null;
  $("ddot").style.background = p ? p.color : "";
  setText($("dname"), p ? nameOf(p) : t("d_none"));
  const rc = p && roleOf(p) !== "part" ? roleName(roleOf(p)) : "";
  $("drole").hidden = !rc; setText($("drole"), rc);
  const st = !p ? "" : !tg ? t("st_notyet") : tg.fading ? t("st_last") : unsure(p) ? t(!tg.est ? "mk_own" : measuring(p) ? "mk_measuring" : "mk_lesssure") : "";
  $("dstate").hidden = !st; setText($("dstate"), st);
  // values the analysis does not give as sure are set in a fainter ink (the marks below say why)
  const less = !!(p && tg && unsure(p) && !tg.fading);
  const val = (id, text, uns = false) => { const el = $(id); setText(el, text); if (el.classList.contains("uns") !== uns) el.classList.toggle("uns", uns); };
  const w = tg ? M.widthPct(tg.corr) : null;
  val("v_at", tg ? fmtAz(tg.az) : "-", less);
  val("v_width", w === null ? "-" : `${w} %`, less);
  val("v_level", tg ? `${fmtDb(tg.rel)} dB` : "-", less);
  val("v_heardc", tg && tg.hear && tg.hear.hz > 0 ? fmtHz(tg.hear.hz) : "-");
  val("v_specc", tg && tg.sigHz > 0 ? fmtHz(tg.sigHz) : "-");
  val("v_loud", tg && tg.hear && tg.hear.sone > 0 ? fmtSone(tg.hear.sone) : "-");
  val("v_out", p ? heardOutText(p) : "-");
  val("v_conf", tg && tg.est && tg.conf !== null ? `${Math.round(100 * tg.conf)} %` : "-");
  val("v_expl", tg && tg.est && typeof tg.fit === "number" ? `${dec(100 * tg.fit, 1)} %` : "-");
  const strip = octStrip(p);
  if ($("doct").dataset.html !== strip) { $("doct").innerHTML = strip; $("doct").dataset.html = strip; }
  let text;
  if (!p) text = `<p class="hint">${esc(t("d_hint"))}</p>`;
  else if (!tg) text = `<p class="hint">${esc(t("d_notyet"))}</p>`;
  else {
    const d = p.debug || {};
    text = marks(p).filter(([id]) => !["own", "busq", "mixq", "bus", "return", "after"].includes(id)).map(([, m, why]) => `<div class="why">${esc(m)}: ${esc(why)}</div>`).join("") +
      covering(p) + sharing(p) + hearingNote(p) +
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
  const want = !p || roleOf(p) !== "part" ? null : p.looksAfter ? `after ${p.slot}` : p.foundBus ? `bus ${p.slot}` : null;
  if (want === suggestFor && !force) return;
  suggestFor = want;
  if (want === null) { el.hidden = true; el.innerHTML = ""; return; }
  el.hidden = false;
  el.innerHTML = p.looksAfter
    ? `<div>${esc(t("ask_after"))}</div>
    <div class="row"><button type="button" id="safter" title="${esc(t("ask_after_after_tip"))}">${esc(t("role_after"))}</button>
    <button type="button" id="sbus" title="${esc(t("ask_bus_tip"))}">${esc(t("role_bus"))}</button>
    <button type="button" id="spart" title="${esc(t("ask_part_after_tip"))}">${esc(t("ask_part"))}</button></div>`
    : `<div>${esc(t("ask_bus"))}</div>
    <div class="row"><button type="button" id="sbus" title="${esc(t("ask_bus_tip"))}">${esc(t("ask_mark_bus"))}</button>
    <button type="button" id="spart" title="${esc(t("ask_part_tip"))}">${esc(t("ask_part"))}</button></div>`;
  if (p.looksAfter) $("safter").addEventListener("click", () => setPart(p, { role: 3 }));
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
    const r = p && listOn ? rows.get(p.slot) : null;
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
  $("thcentre").title = t(height === "hearing" ? "col_centre_hearing_tip" : "col_centre_signal_tip");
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

// ---------- the list on the right ----------
// Every part as a row with its numbers, in one of two orders. Track (the first choice): in the
// host's track order (the order the Nodes came in where the host gives none), a row never moving
// while its part plays, falls silent or goes under the floor (it is dimmed, the reason in its
// tooltip); only buses and returns, the Node after the master's processing and parts hidden by
// the user follow under their own headings. Nearest first: by level in the mix, as on the stage;
// once a second the list is sorted again, by each part's sort level (stage_map.sortLevel), which
// follows its level only when that moves more than LIST_GIVE_DB away, so that parts close in level
// do not swap back and forth, and no row stands under one more than 2 x LIST_GIVE_DB louder;
// parts under the floor, silent ones and ones not heard yet follow under their own headings. In
// either, four times a second the numbers change; while the mouse is over the list or a row is
// renamed its order holds still, so a click lands on the row it was aimed at.
const LIST_GIVE_DB = 1.5, SORT_EVERY_MS = 1000;
const listBody = $("listbody");
const rows = new Map(); // by key: a slot, "mix", a heading ("sep-...") or "empty"
const listWorks = []; // the work in each refresh of the list (ms)
// listHeld: the mouse is over the list; renaming: a row's name is being typed in. Either holds
// the order still: a row that moves loses the keyboard, and its field would close half typed.
let listOn = window.innerWidth >= 760, listSeq = "", listHeld = false, renaming = false, sortedAt = -Infinity;
const SECTIONS = ["heard", "buses", "after", "hidden", "silent", "notyet", "yours"];
let listOrder = Object.fromEntries(SECTIONS.map((k) => [k, []]));
{ const v = store.get("mixdome-stage-list"); if (v === "1" || v === "0") listOn = v === "1"; }
const ORDERS = ["track", "level"];
let order = store.get("mixdome-stage-order") === "level" ? "level" : "track";

// left or right as a share of the way to a speaker (100 % is at the speaker, more is beyond it)
function fmtLR(az) {
  const pct = 100 * az / M.SPEAKER_DEG;
  return Math.abs(pct) < 2 ? t("centre") : `${pct < 0 ? "L" : "R"} ${Math.round(Math.abs(pct))} %`;
}
const fmtWide = (corr) => { const w = M.widthPct(corr); return w === null ? "-" : `${w} %`; };
const barOf = (rel) => `${Math.round(100 * Math.max(0, Math.min(1, (rel + 40) / 40)))}%`;
const COLS = 6;

function makeRow(key, kind) {
  const tr = document.createElement("tr");
  const r = { tr, kind, td: [], vals: [], cls: null, title: null, name: null, dot: null, dim: false, uns: false, editing: false, bar: null };
  if (kind === "part" || kind === "mix") {
    for (let i = 0; i < COLS; i++) { const td = document.createElement("td"); tr.appendChild(td); r.td.push(td); }
    r.td[1].className = "nm";
    r.td[3].className = "lv";
    const dot = document.createElement("span");
    dot.className = kind === "mix" ? "dot ring" : "dot";
    if (kind === "part") { dot.style.background = parts.get(key).color; tr.dataset.slot = String(key); }
    r.dot = dot;
    r.name = document.createElement("span");
    r.td[1].append(dot, r.name);
  } else {
    const td = document.createElement("td"); td.colSpan = COLS; tr.appendChild(td); r.td.push(td);
  }
  rows.set(key, r);
  return r;
}
function setCells(r, vals) {
  for (let i = 0; i < vals.length; i++) {
    if (r.vals[i] === vals[i] || (i === 1 && r.editing)) continue;
    (i === 1 && r.name ? r.name : r.td[i]).textContent = vals[i];
    r.vals[i] = vals[i];
  }
}
function setBar(r, w) { if (r.bar !== w) { r.td[3].style.setProperty("--w", w); r.bar = w; } }
function setRow(r, cls, title) {
  if (r.cls !== cls) { r.tr.className = cls; r.cls = cls; }
  if (r.title !== title) { r.tr.title = title; r.title = title; }
}
const rowClass = (p, r) => "part" + (r.dim ? " dim" : "") + (r.uns ? " uns" : "") + (p === selected ? " sel" : "") + (p === hovered || p === pointed ? " hov" : "");
function markRows() {
  for (const [k, r] of rows) if (r.kind === "part") { const p = parts.get(k); if (p) setRow(r, rowClass(p, r), r.title); }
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

// a part's state, and the heading it goes under in each order
const stateOf = (p) => (isAfter(p) ? "after" : hiddenByUser(p) ? "yours" : !p.tgt ? "notyet" : p.tgt.fading ? "silent"
  : M.belowFloor(p.tgt.rel, loudestRel, threshold) ? "hidden" : roleOf(p) !== "part" ? "buses" : "heard");
const sectionOf = (p, st) => (order === "level" ? st : st === "after" || st === "yours" ? st : roleOf(p) !== "part" ? "buses" : "heard");
const heading = (sec) => (sec === "hidden" ? t("head_hidden", threshold) : t(`head_${sec}`));
const whyOf = (st) => (st === "hidden" ? t("why_row_hidden", threshold) : ["after", "silent", "notyet", "yours"].includes(st) ? t(`why_row_${st}`) : "");
function orderTexts() {
  for (const k of ORDERS) $(`o${k}`).setAttribute("aria-pressed", String(k === order));
  $("thnum").title = t(order === "track" ? "col_num_track_tip" : "col_num_level_tip");
}
function renderList() {
  if (!listOn) return;
  const w0 = performance.now();
  const group = Object.fromEntries(SECTIONS.map((k) => [k, []]));
  const now = new Map(); // slot -> its heading now
  for (const p of parts.values()) { const sec = sectionOf(p, stateOf(p)); group[sec].push(p); now.set(p.slot, sec); }
  if (order === "track") listOrder = Object.fromEntries(SECTIONS.map((k) => [k, inTrackOrder(group[k])]));
  else if (listHeld || renaming || w0 - sortedAt < SORT_EVERY_MS) {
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

  const keys = [];
  const note = (key, cls, text) => { const r = rows.get(key) || makeRow(key, "note"); setRow(r, cls, ""); setCells(r, [text]); keys.push(key); };
  if (!lastScene) note("empty", "empty", t("waiting"));
  else {
    const r = rows.get("mix") || makeRow("mix", "mix");
    const mm = mixShown(), m = mm && mm.hz > 0 ? mm : null, mc = mixCentre();
    setRow(r, "mix", t(tapMix ? "mix_row_heard_tip" : "mix_row_tip"));
    setCells(r, ["", t(tapMix ? "mix_row_heard" : "mix_row"), m ? fmtLR(m.x) : "-", m ? dec(0, 1) : "-", m && mc > 0 ? fmtHz(mc) : "-", m ? `${Math.round(m.width)} %` : "-"]);
    setBar(r, m ? "100%" : "0%");
    keys.push("mix");
    let n = 0;
    // each row shows the part's state now, even while the order holds still
    const fill = (slots) => {
      for (const slot of slots) {
        const p = parts.get(slot), tg = p.tgt, st = stateOf(p);
        const row = rows.get(slot) || makeRow(slot, "part");
        row.dim = st !== "heard" && st !== "buses" && !(st === "after" && p.tap);
        // a part not drawn as sure: its row in a fainter ink, its reasons in its tooltip
        row.uns = st === "heard" && unsure(p);
        setRow(row, rowClass(p, row), [whyOf(st), ...marks(p).filter(([id]) => id !== "silent" && id !== "after").map(([, m, why]) => `${m}: ${why}`), t("rename_tip")]
          .filter(Boolean).join("\n"));
        const num = order === "track" ? (trackOf(p) ?? "") : st === "heard" ? ++n : "";
        setCells(row, [String(num), nameOf(p), tg ? fmtLR(tg.az) : "-", tg ? fmtDb(tg.rel) : "-",
                       tg && tg.hz > 0 ? fmtHz(tg.hz) : "-", tg ? fmtWide(tg.corr) : "-"]);
        setBar(row, tg && !row.dim ? barOf(tg.rel) : "0%");
        keys.push(slot);
      }
    };
    fill(listOrder.heard);
    for (const sec of SECTIONS.slice(1)) if (listOrder[sec].length) { note(`sep-${sec}`, "sep", heading(sec)); fill(listOrder[sec]); }
    if (!parts.size) note("empty", "empty", t("list_empty"));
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
const rowPart = (e) => { const tr = e.target.closest && e.target.closest("tr.part"); return tr ? parts.get(Number(tr.dataset.slot)) || null : null; };
listBody.addEventListener("pointerover", (e) => setHover(rowPart(e)));
listBody.addEventListener("pointerleave", () => setHover(null));
$("list").addEventListener("pointerenter", () => { listHeld = true; });
$("list").addEventListener("pointerleave", () => { listHeld = false; renderList(); });
listBody.addEventListener("click", (e) => {
  const p = rowPart(e);
  if (!p || e.detail > 1) return;
  selected = selected === p ? null : p;
  markRows();
  showDetail(detailed());
});
listBody.addEventListener("dblclick", (e) => {
  const p = rowPart(e), r = p && rows.get(p.slot);
  if (!r || r.editing || !e.target.closest("td.nm")) return;
  selected = p; markRows(); showDetail(detailed());
  const l = labelsOf.get(p.slot) || {}, was = (l.f & S_NAME) ? l.n : "";
  const input = document.createElement("input");
  input.type = "text"; input.maxLength = 60; input.spellcheck = false; input.className = "rename";
  input.value = was; input.placeholder = hostName(p);
  r.editing = true; renaming = true; r.name.hidden = true; r.td[1].classList.add("editing"); r.td[1].appendChild(input); input.focus(); input.select();
  let done = false;
  const finish = (keep) => {
    if (done) return; done = true;
    const v = input.value.trim();
    input.remove(); r.td[1].classList.remove("editing"); r.name.hidden = false; r.editing = false; renaming = false; r.vals[1] = null;
    if (keep && v !== was) setPart(p, { name: v ? v : null });
    renderList();
  };
  input.addEventListener("keydown", (k) => { if (k.key === "Enter") finish(true); else if (k.key === "Escape") finish(false); });
  input.addEventListener("blur", () => finish(true));
});
function setList(on) {
  listOn = on;
  document.body.classList.toggle("withlist", on);
  $("listbtn").setAttribute("aria-pressed", String(on));
  if (on) renderList();
}
$("listbtn").addEventListener("click", () => {
  setList(!listOn);
  store.set("mixdome-stage-list", listOn ? "1" : "0");
});
setList(listOn);
setInterval(renderList, 250);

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
      sure: tg.isSure ? 1 : 0, faint: unsure(p) ? 1 : 0, reasons: tg.reasons, bands: tg.sureBands,
      nm: nameOf(p), col: p.color, role: roleOf(p), mine: hiddenByUser(p) ? 1 : 0,
      dist: M.distOf(rel), y: M.yOf(tg.hz > 0 ? tg.hz : 500), r: M.radOf(rel), across: M.acrossOf(M.widthDeg(tg.corr), M.distOf(rel), M.radOf(rel)) });
  }
  call("mixdomeReport", JSON.stringify({ n: appliedNumber, height: appliedHeight, listening, threshold, response, sceneResponse, loudestRel, mixFit: fitShown,
    point: lastScene ? M.pointOf(lastScene.t, lastScene.d) : null, notice: noticeShown,
    work: stat(works), between: stat(times),
    list: listOn ? stat(listWorks) : null, parts: ps }));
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
  parts: () => [...parts.values()].map((p) => ({ slot: p.slot, name: nameOf(p), colour: p.color, role: roleOf(p), hidden: hiddenByUser(p), shown: p.show,
    estimated: !!p.est, foundBus: !!p.foundBus, looksAfter: !!p.looksAfter, after: isAfter(p), faint: unsure(p), target: p.tgt, drawn: p.cur })),
  point: () => (lastScene ? M.pointOf(lastScene.t, lastScene.d) : null),
  notice: () => (noticeShown === null ? null : $("moretext").textContent),
  set: (slot, what) => setPart(parts.get(slot), what),
  select: (slot) => { selected = parts.get(slot) || null; markRows(); showDetail(detailed()); },
  frames: () => ({ between: quantile(times, 0.5), work: quantile(works, 0.5) }),
  list: () => [...listBody.rows].map((tr) => [...tr.cells].map((td) => td.textContent)),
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
