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
//   - the top bar shows how much of the mix the parts explain (stage_map.mixFit), and a notice
//     when it stays low, the usual sign of processing after the Stage.
// In a plain browser (no plug-in) the page waits; window.mixdome.scene can be called by hand.

import * as THREE from "./vendor/three/three.module.min.js";
import * as M from "./stage_map.js";

const $ = (id) => document.getElementById(id);
const css = (v) => getComputedStyle(document.documentElement).getPropertyValue(v).trim();
// colours for parts the host gives none, and the editor's swatches: colours of Sanzo Wada's
// 配色總鑑, light ones on the dark ground (空色, 柑子色, 紅梅色, 水浅葱, 若草色, 鬱金色, 鳩羽紫,
// 鴇色, 青磁色, 銀鼠) and deep ones on the light ground (浅縹, 銀煤竹, 長春色, 納戸鼠, 麹塵,
// 臙脂色, 半色, 梅紫, 緑色, 藍鼠); the page's own colours are set in index.html
const PALETTES = {
  dark: ["#8eabd7", "#ff9705", "#de668b", "#60bec1", "#b9ca31", "#ffd505", "#ad7bcf", "#ffc2dd", "#8ac6ac", "#bec8cb"],
  light: ["#5376d1", "#af6a14", "#c6606f", "#0f919b", "#7f8312", "#e31119", "#9a5fc7", "#be47ab", "#1d875c", "#4b646b"],
};
let PALETTE = document.documentElement.dataset.theme === "light" ? PALETTES.light : PALETTES.dark;
const F_STAGE = 1, F_RUNNING = 2, F_SILENT = 4, F_LAG = 8, F_FREE = 16, F_EST = 32, F_FOUNDBUS = 64, F_INSOLVE = 128, F_OFFLINE = 256;
const M_READY = 1, M_NOPLACE = 2, NO_VALUE = -1000; // the masking's flags, and a value it does not have
const FADE_DB = 18;  // how far back a silent part moves while it fades
const FADE_TAU = 0.45; // seconds: how fast it fades
const call = (name, ...args) => { const f = window[name]; if (typeof f === "function") try { f(...args); } catch (e) {} };
const store = {
  get: (k) => { try { return localStorage.getItem(k); } catch (e) { return null; } },
  set: (k, v) => { try { localStorage.setItem(k, v); } catch (e) {} },
};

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
// label placed before it (the nearest parts first); at most MAX_LABELS parts are labelled.
const MAX_LABELS = 80;
const labelsEl = $("labels");
function label(cls) {
  const el = document.createElement("div");
  el.className = cls; el.style.display = "none";
  labelsEl.appendChild(el);
  return { el, cls, html: "", w: null, h: null, x: 0, y: 0, want: false, place: false, shown: false, tx: null, ty: null, part: false };
}
function setLabel(L, html, cls) {
  if (html !== L.html) { L.el.innerHTML = html; L.html = html; L.w = null; }
  if (cls !== L.cls) { L.el.className = cls; L.cls = cls; }
}
const guides = [];
function guide(text, pos, cls = "lbl guide") { const L = label(cls); setLabel(L, esc(text), cls); guides.push({ L, pos }); }
// in order of importance: a guide that would overlap one placed before it is left out
guide("3 kHz, ear level", at(M.FLOOR_DEG + 3, M.FLOOR_R, M.EAR_Y), "lbl guide ear");
guide("you", new THREE.Vector3(0, M.EAR_Y + 0.42, 0));
guide("L 30°", at(-M.SPEAKER_DEG, M.SPEAKER_DIST, M.EAR_Y + 0.5));
guide("R 30°", at(M.SPEAKER_DEG, M.SPEAKER_DIST, M.EAR_Y + 0.5));
// the decades first, then the rest of the scale where there is room for it
for (const hz of DECADES_HZ.concat(M.SCALE_HZ.filter((f) => !DECADES_HZ.includes(f))))
  guide(hz >= 1000 ? `${hz / 1000} kHz` : `${hz} Hz`, at(M.FLOOR_DEG + 3, M.FLOOR_R, M.yOf(hz)));
for (const db of RINGS_DB) guide(db === 0 ? "0 dB, the mix" : `−${-db} dB`, at(M.FLOOR_DEG + 4, M.distOf(db), 0.02));

// ---------- the parts ----------
const sphereGeo = new THREE.SphereGeometry(1, 32, 20);
const footGeo = new THREE.CircleGeometry(1, 32); footGeo.rotateX(-Math.PI / 2); // a part's mark on the floor
const parts = new Map(); // by slot
let loudestRel = 0, mixPart = null, lastScene = null, pendingAck = null, appliedNumber = null, sceneAt = 0;
let masking = null; // what covers the focus, from the newest scene (applyScene)
let threshold = 40;
{ const v = Number(store.get("mixdome-stage-floor")); if (v >= 20 && v <= 60) threshold = v; }
// the response setting: the analysis's windows (X and width over 0.25, 0.5 or 1 s; height and
// level over 0.5, 1 or 2 s); sceneResponse is the one the newest scene was worked out with
const RESPONSES = ["normal", "fast", "slow"]; // as the link numbers them
let response = "normal", sceneResponse = null;
{ const v = store.get("mixdome-stage-response"); if (RESPONSES.includes(v)) response = v; }
// the height (above): Hearing or Signal; appliedHeight is the one the newest scene was drawn by
const HEIGHTS = ["hearing", "signal"];
let height = "hearing", appliedHeight = null;
{ const v = store.get("mixdome-stage-height"); if (HEIGHTS.includes(v)) height = v; }
// the listening level for Hearing: pink noise at -20 dBFS in one channel heard at 73, 83 or 93 dB SPL
const LISTENINGS = ["normal", "quiet", "loud"]; // as the link numbers them
let listening = "normal";
{ const v = store.get("mixdome-stage-listening"); if (LISTENINGS.includes(v)) listening = v; }
// the analysis details (its cost, each part's lag): shown only on request, from About
let dev = store.get("mixdome-stage-dev") === "1";
const allLabels = () => guides.map((g) => g.L).concat([...parts.values()].map((p) => p.L));

// ---------- names, colours, roles ----------
// Per slot, from the link: hf hc hi hn what the host says (flags, colour, index, name), f c r h n
// what the user set (flags, colour, role, hidden, name). A user's setting wins; else the host's;
// else "Node N" and the palette. A host colour that is a plain grey (Cubase gives its mixer's
// grey to a track with no colour) counts as none.
const H_NAME = 1, H_COLOUR = 2, S_NAME = 1, S_COLOUR = 2, S_ROLE = 4, S_HIDDEN = 8;
const ROLES = ["part", "bus", "return"];
const labelsOf = new Map();
const hex6 = (v) => "#" + (v & 0xffffff).toString(16).padStart(6, "0");
function greyish(v) {
  const r = (v >> 16) & 255, g = (v >> 8) & 255, b = v & 255, hi = Math.max(r, g, b), lo = Math.min(r, g, b);
  return hi === 0 || (hi - lo) / hi < 0.12;
}
function hostName(p) { const l = labelsOf.get(p.slot); return l && (l.hf & H_NAME) && l.hn ? l.hn : `Node ${p.slot}`; }
function nameOf(p) { const l = labelsOf.get(p.slot); return l && (l.f & S_NAME) && l.n ? l.n : hostName(p); }
function hostColour(p) {
  const l = labelsOf.get(p.slot);
  return l && (l.hf & H_COLOUR) && !greyish(l.hc) ? hex6(l.hc) : PALETTE[(p.slot - 1) % PALETTE.length];
}
function colourOf(p) { const l = labelsOf.get(p.slot); return l && (l.f & S_COLOUR) ? hex6(l.c) : hostColour(p); }
function roleOf(p) { const l = labelsOf.get(p.slot); return l && (l.f & S_ROLE) ? ROLES[l.r] || "part" : "part"; }
function hiddenByUser(p) { const l = labelsOf.get(p.slot); return !!(l && (l.f & S_HIDDEN) && l.h); }
// a part's look follows its labels: colour, and an outline for a bus or a return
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
  const p = { slot, mesh, foot, drop, L: label("lbl"), color: null, lit: null, cur: null, tgt: null, last: null, fade: 1, show: false };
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
// loudness (sones) and that by octave band, 31.5 Hz to 16 kHz] for each part, slot 0 the mix
// itself. The Own values when the part is not Estimated (F_EST), the Estimated ones when it is;
// Hearing's at its level in the mix when Estimated, else as its track sends it. m, the masking of
// the focus: [slot (-1 none), flags, heard out (dB), the octave bands' margins (dB), [[slot,
// share, 1 when much of its sound goes with the focus] of the parts covering it most]], NO_VALUE
// where there is none.
// null: no Stage holds the session's stage (a second Stage's window whose first was removed):
// the stage empties and the window waits for one.
function applyScene(s) {
  if (!s) {
    lastScene = null;
    mixPart = null;
    masking = null;
    for (const p of parts.values()) dropPart(p);
    parts.clear();
    appliedNumber = null;
    pendingAck = null;
    renderList();
    renderState();
    showMix();
    showMatch();
    showCost();
    return;
  }
  lastScene = s;
  sceneAt = performance.now();
  const seen = new Set();
  mixPart = null;
  for (const a of s.p || []) {
    const [slot, flags, x, hz, z, width, lag, peak, offset, ex, ey, ez, ew, fit, hy, hyLo, hyHi, sone, oct] = a;
    const hear = typeof hy === "number" ? { hz: hy, lo: hyLo, hi: hyHi, sone, oct: oct || [], inMix: (flags & F_EST) !== 0 } : null;
    if (flags & F_STAGE) { mixPart = { x, hz, width, flags, hear }; continue; }
    seen.add(slot);
    let p = parts.get(slot);
    if (!p) { p = newPart(slot); parts.set(slot, p); }
    const quiet = (flags & F_SILENT) !== 0 || (flags & F_RUNNING) === 0;
    p.debug = { flags, lag, peak, offset, fit, own: { x, hz, z, width } };
    p.est = (flags & F_EST) !== 0;
    p.foundBus = (flags & F_FOUNDBUS) !== 0;
    if (quiet) {
      // silent, or its Node no longer runs: it moves back from where it was last heard and fades
      p.tgt = p.last ? Object.assign({}, p.last, { fading: true, hz: height === "hearing" ? p.last.heardHz : p.last.sigHz }) : null;
      continue;
    }
    // the height by the switch: Hearing's centre, or (before its first, or with nothing of it
    // heard) the last it had, else Signal's; the fit kept with the values: a part gone silent
    // keeps the one it had when last heard (the scene's own is 0 then, with nothing of it in the window)
    const sigHz = p.est ? ey : hz;
    if (hear && hear.hz > 0) p.lastHeardHz = hear.hz;
    const heardHz = p.lastHeardHz || sigHz;
    const shown = height === "hearing" ? heardHz : sigHz;
    p.tgt = p.est ? { az: ex, hz: shown, sigHz, heardHz, hear, rel: ez, width: ew, corr: M.corrOfWidth(ew), fading: false, est: true, fit }
      : { az: x, hz: shown, sigHz, heardHz, hear, rel: z, width, corr: M.corrOfWidth(width), fading: false, est: false };
    p.last = p.tgt;
  }
  for (const [slot, p] of parts) if (!seen.has(slot)) { dropPart(p); parts.delete(slot); } // its Node was removed
  masking = Array.isArray(s.m) ? { slot: s.m[0], flags: s.m[1], heardOut: s.m[2], margins: s.m[3] || [], covers: s.m[4] || [] } : null;
  loudestRel = -Infinity;
  for (const p of parts.values()) if (p.tgt && !p.tgt.fading && !hiddenByUser(p)) loudestRel = Math.max(loudestRel, p.tgt.rel);
  if (loudestRel === -Infinity) loudestRel = 0;
  appliedNumber = s.n;
  appliedHeight = height;
  sceneResponse = RESPONSES[s.r] || null;
  pendingAck = s.n; // answered after the next screen frame is drawn
  renderState();
  showMix();
  showMatch();
  showCost();
  if (detailed()) showDetail(detailed());
  else if (focusSent !== -1) showDetail(null); // its part has gone
}

// What a part's look does not say by itself: [short mark, why]
function marks(p) {
  const t = p.tgt, m = [];
  if (!t) return m;
  if (roleOf(p) === "bus") m.push(["bus", "marked as a bus: it carries other parts, drawn as an outline"]);
  if (roleOf(p) === "return") m.push(["return", "marked as a return (an effect's return): drawn as an outline"]);
  if (p.foundBus && roleOf(p) === "part") m.push(["bus?", "other parts explain all of it: it seems to carry them. Click it to say which it is"]);
  if (!t.est && roleOf(p) !== "bus" && !p.foundBus) m.push(["own", "not estimated yet: drawn as it sounds on its own track, before its fader and pan"]);
  if (t.fading) m.push(["silent", "nothing heard from it now: it moves back and fades away"]);
  if (t.corr !== null && t.corr < 0) m.push(["anti-phase", "its left and right are out of phase: heard wider than the speakers, and they cancel in mono"]);
  if (p.debug && (p.debug.flags & F_FREE)) m.push(["own clock", "its host's play position does not follow the audio (a play rate other than 1): it counts on its own, and is left out of lining up with the mix"]);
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
  const at = q.mesh.position;
  spreadBar.position.set(at.x, (spreadLo + spreadHi) / 2, at.z);
  spreadBar.scale.set(1, Math.max(0.002, spreadHi - spreadLo), 1);
  spreadCaps[0].position.set(at.x, spreadLo, at.z);
  spreadCaps[1].position.set(at.x, spreadHi, at.z);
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
    const t = p.tgt;
    if (!t) { p.mesh.visible = p.foot.visible = p.drop.visible = false; p.show = false; continue; }
    const rel = t.fading ? t.rel - FADE_DB : t.rel;
    const dist = M.distOf(rel), r = M.radOf(rel), y = M.yOf(t.hz > 0 ? t.hz : 500);
    const across = M.acrossOf(M.widthDeg(t.corr), dist, r);
    if (!p.cur) p.cur = { az: t.az, dist, y, r, across };
    const c = p.cur;
    c.az = k(c.az, t.az); c.dist = k(c.dist, dist); c.y = k(c.y, y); c.r = k(c.r, r); c.across = k(c.across, across);
    p.fade = t.fading ? p.fade * Math.exp(-dt / FADE_TAU) : Math.min(1, p.fade + dt / FADE_TAU);
    p.show = p.fade > 0.03 && !M.belowFloor(t.rel, loudestRel, threshold) && !hiddenByUser(p);
    p.mesh.visible = p.foot.visible = p.drop.visible = p.show;
    if (!p.show) continue;
    const pos = at(c.az, c.dist, c.y), turn = -c.az * Math.PI / 180;
    const lit = p === selected || p === hovered || p === pointed;
    const w = lit ? 1 : M.weightOf(t.rel, loudestRel);
    p.mesh.position.copy(pos);
    p.mesh.scale.set(c.across, c.r, c.r);
    p.mesh.rotation.set(0, turn, 0);
    // a wide part is drawn thinner, like a veil, so that it does not cover the parts inside it
    const veil = lit ? 1 : Math.min(1, Math.max(0.45, Math.sqrt(c.r / c.across)));
    p.mesh.material.opacity = (0.3 + 0.62 * w) * veil * p.fade;
    if (lit !== p.lit) { p.lit = lit; p.mesh.material.emissive.copy(lit ? glow.set(p.color).multiplyScalar(0.4) : glow.setRGB(0, 0, 0)); }
    p.foot.position.set(pos.x, 0.008, pos.z);
    p.foot.rotation.set(0, turn, 0);
    p.foot.scale.set(c.across, 1, c.r);
    p.foot.material.opacity = (lit ? 0.45 : 0.1 * w) * p.fade;
    const d = p.drop.geometry.attributes.position;
    d.setXYZ(0, pos.x, 0, pos.z); d.setXYZ(1, pos.x, Math.max(0, pos.y - c.r), pos.z); d.needsUpdate = true;
    p.drop.material.opacity = (lit ? 0.7 : 0.16 * w) * p.fade;
  }
  showSpread(dt);
  const hidden = [...parts.values()].filter((p) => p.tgt && !p.tgt.fading && !p.show && !hiddenByUser(p)).length;
  if (hidden !== hiddenShown) {
    hiddenShown = hidden;
    $("floorn").textContent = hidden ? `Now ${hidden} part${hidden === 1 ? " is" : "s are"} not drawn.` : "";
    renderState();
  }
}

const tmp = new THREE.Vector3(), probe = new THREE.Vector3();
function onScreen(v) {
  if (!canvas.clientWidth || !canvas.clientHeight) return null;
  tmp.copy(v).project(camera);
  if (tmp.z > 1) return null;
  return { x: (tmp.x + 1) / 2 * canvas.clientWidth, y: (1 - tmp.y) / 2 * canvas.clientHeight };
}
const overlaps = (r, list) => list.some((q) => r.x0 < q.x1 + 2 && r.x1 > q.x0 - 2 && r.y0 < q.y1 + 1 && r.y1 > q.y0 - 1);
function rank(p) { return p === selected ? 1e9 : p === hovered || p === pointed ? 1e8 : (p.tgt && p.tgt.fading ? -50 : 0) + (p.tgt ? p.tgt.rel : -999); }
// the one mark a label carries; the rest are in the part's details
function labelMark(p) {
  const m = marks(p).map(([s]) => s);
  for (const s of ["bus", "return", "bus?", "silent", "anti-phase", "own"]) if (m.includes(s)) return s;
  return "";
}
function labels() {
  const want = [];
  for (const p of parts.values()) p.L.want = false;
  const shown = [...parts.values()].filter((p) => p.show).sort((a, b) => rank(b) - rank(a)).slice(0, MAX_LABELS);
  for (const p of shown) {
    const L = p.L, mk = labelMark(p), lit = p === selected || p === hovered || p === pointed;
    const html = `<i style="background:${esc(p.color)}"></i><b>${esc(nameOf(p))}</b>` + (mk ? `<span class="mk">${esc(mk)}</span>` : "");
    setLabel(L, html, "lbl" + (p.tgt && p.tgt.fading ? " fading" : "") + (lit ? " sel" : ""));
    // a quieter part's label is fainter, as its shape is (in steps, so the style is seldom written)
    const op = lit ? 1 : Math.round(10 * (0.45 + 0.55 * M.weightOf(p.tgt.rel, loudestRel))) / 10;
    if (op !== L.op) { L.el.style.opacity = String(op); L.op = op; }
    const c = onScreen(p.mesh.position);
    if (!c) continue;
    // how far the shape reaches on the screen: up to its top, and along its width
    probe.copy(p.mesh.position); probe.y += p.mesh.scale.y;
    const t = onScreen(probe);
    const a = p.cur.az * Math.PI / 180;
    probe.copy(p.mesh.position); probe.x += p.mesh.scale.x * Math.cos(a); probe.z += p.mesh.scale.x * Math.sin(a);
    const s = onScreen(probe);
    L.ry = t ? Math.abs(c.y - t.y) : 6;
    L.rx = s ? Math.hypot(s.x - c.x, s.y - c.y) : L.ry;
    L.cx = c.x; L.cy = c.y; L.want = true; L.part = true;
    want.push(L);
  }
  for (const g of guides) {
    const s = onScreen(g.pos);
    g.L.want = !!s;
    if (s) { g.L.x = s.x; g.L.y = s.y; g.L.part = false; want.push(g.L); }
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
    for (const [x0, y0] of spots) {
      const r = { x0, x1: x0 + L.w, y0, y1: y0 + L.h };
      if (!overlaps(r, placed)) { placed.push(r); L.place = true; L.px = x0; L.py = y0; break; }
    }
  }
  for (const L of allLabels()) {
    const on = L.want && L.place;
    if (on) {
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

// ---------- the top bar, the notice, the details ----------
const fmtAz = (az) => Math.abs(az) < 0.5 ? "centre" : `${Math.abs(az).toFixed(1)}° ${az < 0 ? "L" : "R"}`;
const fmtHz = (hz) => hz >= 1000 ? `${(hz / 1000).toFixed(2)} kHz` : `${Math.round(hz)} Hz`;
const fmtDb = (v) => { const t = Math.abs(v).toFixed(1); return t === "0.0" ? t : `${v < 0 ? "−" : "+"}${t}`; };
// what the host is doing, read from the mix's own flags: rendering (its records passed over),
// or playing at a rate other than 1 (its position does not follow the audio)
const rendering = () => mixPart !== null && (mixPart.flags & F_OFFLINE) !== 0;
const ownClock = () => mixPart !== null && (mixPart.flags & F_FREE) !== 0 && !rendering();
function setText(el, text) { if (el.textContent !== text) el.textContent = text; }
function setClass(el, cls) { if (el.className !== cls) el.className = cls; }
function renderState() {
  const st = $("state");
  if (!lastScene) { setClass(st, "pill waiting"); setText(st, "Waiting for the Stage…"); return; }
  if (rendering()) { setClass(st, "pill idle"); setText(st, "The host is rendering"); return; }
  const live = [...parts.values()].filter((p) => p.tgt && !p.tgt.fading).length;
  setClass(st, `pill ${live ? "running" : "idle"}`);
  setText(st, live ? `${live} part${live === 1 ? "" : "s"} heard` + (hiddenShown ? `, ${hiddenShown} not drawn` : "")
    : parts.size ? "Nothing heard now" : "No Node yet");
}
// The line beside the status: what the host is doing when that matters, else the mix's own
// numbers (class "nums": not shown beside the list, whose first row gives them)
function showMix() {
  const el = $("mix");
  if (rendering()) { setClass(el, "muted"); setText(el, "The stage comes back when the host plays again"); return; }
  if (ownClock()) { setClass(el, "muted"); setText(el, "The host plays at another rate: the mix cannot be lined up, parts shown as on their own tracks"); return; }
  setClass(el, "muted nums");
  const c = mixCentre();
  setText(el, mixPart && mixPart.hz > 0 ? `Mix: ${fmtAz(mixPart.x) === "centre" ? "centred" : fmtAz(mixPart.x)}, ${Math.round(mixPart.width)} % wide, ` +
    `${height === "hearing" ? "heard" : "spectral"} centre ${c > 0 ? fmtHz(c) : "-"}` : "");
}
// the mix's centre by the switch (0: none yet)
function mixCentre() {
  if (!mixPart) return 0;
  return height === "hearing" ? (mixPart.hear && mixPart.hear.hz > 0 ? mixPart.hear.hz : 0) : mixPart.hz;
}
// How much of the mix the parts explain (stage_map.mixFit), eased over about a second; a notice
// when it stays under 60 % for 6 s. Hidden is hidden until it has been back over 75 %.
let fitShown = null, lowSince = null, noticeOff = false;
function showMatch() {
  const chip = $("match");
  const list = [];
  for (const p of parts.values()) {
    const t = p.tgt;
    if (t && !t.fading && t.est && typeof t.fit === "number" && roleOf(p) !== "bus" && !hiddenByUser(p)) list.push({ rel: t.rel, fit: t.fit });
  }
  const f = !lastScene || rendering() || ownClock() ? null : M.mixFit(list);
  if (f === null) { chip.hidden = true; fitShown = null; lowSince = null; showNotice(null); return; }
  fitShown = fitShown === null ? f : fitShown + (f - fitShown) * 0.05;
  const pct = Math.round(100 * fitShown);
  chip.hidden = false;
  setText(chip, `${pct} % explained`);
  setClass(chip, `chip ${pct >= 85 ? "ok" : pct >= 60 ? "warn" : "bad"}`);
  const now = performance.now();
  if (fitShown < 0.6) { if (lowSince === null) lowSince = now; }
  else { lowSince = null; if (fitShown > 0.75) noticeOff = false; }
  showNotice(lowSince !== null && now - lowSince > 6000 && !noticeOff ? pct : null);
}
function showNotice(pct) {
  const el = $("banner");
  if (pct === null) { el.hidden = true; return; }
  setText($("bannertext"), `The parts explain only ${pct} % of the mix. If a compressor, limiter or tape effect comes after the Stage, move the Stage before it. Tracks without a Node lower this figure too.`);
  el.hidden = false;
}
$("bannerx").addEventListener("click", () => { noticeOff = true; $("banner").hidden = true; });
function quantile(v, q) { const s = v.slice().sort((a, b) => a - b); return s.length ? s[Math.min(s.length - 1, Math.floor(s.length * q))] : 0; }
function showCost() {
  const el = $("cost");
  if (!lastScene || !dev) { el.hidden = true; return; }
  el.hidden = false;
  setText(el, `analysis ${Math.round(lastScene.us || 0)} µs a step · page ${quantile(works, 0.5).toFixed(1)} ms a frame`);
}
function setDev(on) {
  dev = on;
  store.set("mixdome-stage-dev", on ? "1" : "0");
  $("devbtn").textContent = on ? "Hide analysis details" : "Show analysis details";
  showCost();
  showDetail(detailed(), true);
}
const roleChip = (p) => roleOf(p) === "part" ? "" : `<span class="role">${roleOf(p)}</span>`;
// What the ear makes of the part (Hearing): its loudness and where the middle half of it lies, and
// its loudness by octave band; and, for the part whose details are shown, what covers it
// (masking): each band in its colour where it stands over the threshold the rest of the mix sets,
// faint near it, grey under it, with the margin in dB beneath.
const OCTAVE_NAMES = ["31", "63", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"];
const OCTAVE_HZ = ["31.5 Hz", "63 Hz", "125 Hz", "250 Hz", "500 Hz", "1 kHz", "2 kHz", "4 kHz", "8 kHz", "16 kHz"];
const fmtSone = (v) => `${v >= 10 ? v.toFixed(0) : v.toFixed(1)} sone`;
const fmtSigned = (v) => `${v > 0.05 ? "+" : v < -0.05 ? "\u2212" : ""}${Math.abs(v).toFixed(0)}`;
// the focus's masking when it is this part's
const maskingOf = (p) => masking && masking.slot === p.slot ? masking : null;
function heardOutText(p) {
  const m = maskingOf(p), t = p.tgt;
  if (!t || t.fading) return "-";
  if (!m || !(m.flags & M_READY)) return "\u2026";
  return m.heardOut === NO_VALUE ? "never" : `${fmtSigned(m.heardOut)} dB`;
}
function hearing(p) {
  const t = p.tgt, h = t && t.hear;
  if (!h || !(h.sone > 0)) return "";
  const then = t.fading ? " when last heard" : "";
  const m = !t.fading ? maskingOf(p) : null, ready = !!(m && (m.flags & M_READY));
  const most = Math.max(...h.oct, 1e-9);
  const cols = OCTAVE_NAMES.map((name, b) => {
    const a = h.oct[b] || 0, g = ready ? m.margins[b] : NO_VALUE, has = ready && g !== NO_VALUE && a > 0;
    const state = !has ? "" : M.coverState(g);
    const tip = (a > 0 ? `${OCTAVE_HZ[b]} band: ${a >= 0.05 ? fmtSone(a) : "under 0.05 sone"}` : `${OCTAVE_HZ[b]} band: nothing`) +
      (has ? `, ${Math.abs(g).toFixed(0)} dB ${g >= 0 ? "over" : "under"} the threshold the rest of the mix sets` : "");
    return `<div class="oc" title="${esc(tip)}"><div class="ob"><i class="oh${state ? " " + state : ""}" style="height:${(100 * a / most).toFixed(1)}%;background:${esc(p.color)}"></i></div>` +
      `<span>${name}</span>${ready ? `<span class="mg${state ? " " + state : ""}">${has ? fmtSigned(g) : ""}</span>` : ""}</div>`;
  }).join("");
  const where = `Loudness ${fmtSone(h.sone)}${t.est ? " at its level in the mix" : ", as on its own track"}${then}. Half of it lies between ${fmtHz(h.lo)} and ${fmtHz(h.hi)}.`;
  return `<div class="hear"><div class="note">${esc(where)}</div>` +
    `<div class="oct" aria-label="Loudness by octave band${ready ? ", and how far each stands over or under what the rest of the mix covers (dB)" : ""}">${cols}</div>` +
    covering(p, m) + `</div>`;
}
// What covers it: heard out, and the parts covering it most
function covering(p, m) {
  const t = p.tgt;
  if (t.fading) return "";
  if (m && (m.flags & M_NOPLACE)) return `<div class="note">What covers it cannot be worked out: its frames are not like the mix's.</div>`;
  if (!m || !(m.flags & M_READY)) return `<div class="note">Working out what covers it (about a second of its sound).</div>`;
  const out = m.heardOut === NO_VALUE ? "The rest of the mix covers all of it, at any level near its own."
    : m.heardOut >= 0 ? `Heard out: ${fmtSigned(m.heardOut)} dB over where the average listener stops picking an instrument out of a mix.`
    : `Heard out: ${fmtSigned(m.heardOut)} dB, under where the average listener picks an instrument out of a mix: most would not hear it as a part of its own.`;
  const names = m.covers.map(([slot, share, withIt]) => { const q = parts.get(slot); return q ? `${nameOf(q)} ${Math.round(100 * share)} %${withIt ? " (partly the same sound)" : ""}` : null; }).filter(Boolean);
  const by = names.length ? `Covered most by ${names.join(", ")}.` : "No single part covers much of it: what does is spread over many.";
  return `<div class="note" title="From a test of 656 listeners (Hake and others 2023, the musical scene analysis test): 0 dB is where the average one stops picking an instrument out of a mix; people differ from it by several dB either way">${esc(out)}</div>` +
    `<div class="note" title="Of what covers it where the rest of the mix takes most of its loudness, the share each part makes. What goes with it in the mix (its other microphones, its doubles, the buses it goes through) is heard with it, never as covering it; a part that is partly the same sound (another microphone of the same instrument, or one its bleed fills) covers it only with the rest of its sound">${esc(by)}</div>`;
}
// the part whose details are shown: a row of the list under the mouse, else a part under it on the
// stage, else the selected one; the analysis works out what covers that one (mixdomeFocus)
const detailed = () => hovered || pointed || selected;
let focusSent;
function showDetail(p, labelsChanged = false) {
  const slot = p ? p.slot : -1;
  if (slot !== focusSent) { focusSent = slot; call("mixdomeFocus", slot); }
  const num = $("dnum");
  $("detail").classList.toggle("empty", !p);
  if (!p) {
    num.innerHTML = `<p class="hint">Click a part on the stage or in the list for its numbers, and to name it, colour it, mark it as a bus or a return, or hide it.</p>`;
  } else {
    const head = `<div class="dhead"><span class="dot" style="background:${esc(p.color)}"></span><span class="nm">${esc(nameOf(p))}</span>${roleChip(p)}</div>`;
    if (!p.tgt) num.innerHTML = head + `<p class="hint" style="margin-top:6px">Not heard yet.</p>`;
    else {
      const t = p.tgt, w = M.widthPct(t.corr), d = p.debug || {}, then = t.fading ? ` <small>last heard</small>` : "";
      num.innerHTML = head + `<dl class="facts">
        <div><dt>Heard at</dt><dd>${fmtAz(t.az)}${then}</dd></div>
        <div><dt>Width</dt><dd>${w === null ? "-" : `${w} %`}</dd></div>
        <div><dt>Level in the mix</dt><dd>${fmtDb(t.rel)} dB${then}</dd></div>
        <div title="How far its level stands over where the average listener stops picking an instrument out of a mix"><dt>Heard out</dt><dd>${heardOutText(p)}</dd></div>
        <div><dt>Heard centre</dt><dd>${t.hear && t.hear.hz > 0 ? fmtHz(t.hear.hz) : "-"}</dd></div>
        <div><dt>Spectral centre</dt><dd>${t.sigHz > 0 ? fmtHz(t.sigHz) : "-"}</dd></div></dl>` +
        hearing(p) +
        `<div class="note">${t.est ? "In the mix: after its fader, pan and width and the buses it goes through, as estimated from the mix."
          : roleOf(p) === "bus" ? "A bus: drawn as it sounds on its own track (the estimate leaves buses out)."
          : p.foundBus ? "Own: as it sounds on its own track, until you say what it is (below)."
          : "Own: not estimated yet, so drawn as it sounds on its own track, before its fader and pan."}</div>` +
        (t.est && typeof t.fit === "number" ? `<div class="note">The parts explain ${(100 * t.fit).toFixed(1)} % of the mix where this one sounds${t.fading ? ", when last heard" : ""}.</div>` : "") +
        marks(p).filter(([m]) => m !== "own" && m !== "bus?" && m !== "bus" && m !== "return").map(([m, why]) => `<div class="why">${esc(m)}: ${esc(why)}</div>`).join("") +
        (dev ? `<div class="dbg">lag against the mix ${typeof d.lag === "number" ? d.lag.toFixed(2) : "-"} samples` +
          `${d.flags & F_LAG ? "" : " (not known)"}, peak ${typeof d.peak === "number" ? d.peak.toFixed(0) : "-"}, offset ${d.offset ?? 0}</div>` : "");
    }
  }
  showEditor(selected && (!hovered || hovered === selected) ? selected : null, labelsChanged);
  showSuggestion(selected && (!hovered || hovered === selected) ? selected : null);
}

// A part the analysis finds to be a bus: the page asks, the user answers; nothing is
// set until then. "Mark as bus" sets its role; "It is a part" says so for good (the analysis then
// never takes it for a bus), both undone in the editor's role buttons.
let suggestFor = null;
function showSuggestion(p) {
  const el = $("dbus");
  const want = p && p.foundBus && roleOf(p) === "part" ? p.slot : null;
  if (want === suggestFor) return;
  suggestFor = want;
  if (want === null) { el.hidden = true; el.innerHTML = ""; return; }
  el.hidden = false;
  el.innerHTML = `<div>This looks like a bus: other parts explain all of it. Until you answer, it is kept out of the estimate.</div>
    <div class="row"><button type="button" id="sbus" title="Mark it as a bus: it carries other parts">Mark as bus</button>
    <button type="button" id="spart" title="It is an instrument or voice of its own: the analysis will not take it for a bus">It is a part</button></div>`;
  $("sbus").addEventListener("click", () => setPart(p, { role: 1 }));
  $("spart").addEventListener("click", () => setPart(p, { role: 0 }));
}

// The editor of the selected part: built when the selection or its labels change,
// never while its name field is being typed in.
let editFor = null;
function showEditor(p, labelsChanged) {
  const ed = $("dedit");
  const typing = ed.contains(document.activeElement) && document.activeElement.tagName === "INPUT";
  if (typing && editFor) return; // kept, not hidden or changed, while its name is typed (the mouse may pass over other parts)
  if (!p) { ed.hidden = true; editFor = null; return; }
  ed.hidden = false;
  if (editFor === p && !labelsChanged) return;
  editFor = p;
  const l = labelsOf.get(p.slot) || {}, role = roleOf(p), userColour = (l.f & S_COLOUR) ? hex6(l.c) : null;
  ed.innerHTML = `<div class="row"><input id="ename" type="text" maxlength="60" spellcheck="false" aria-label="Name"
      placeholder="${esc(hostName(p))}" value="${esc((l.f & S_NAME) ? l.n : "")}"
      title="The part's name. Empty: the track's name, as the host gives it"></div>
    <div class="row sw" title="The part's colour">
      <button type="button" data-c="" class="track${userColour ? "" : " on"}" style="--sw:${hostColour(p)}" title="The track's colour">track</button>` +
    PALETTE.map((c) => `<button type="button" data-c="${c}" class="${userColour === c ? "on" : ""}" style="--sw:${c}" title="${c}"></button>`).join("") +
    `</div>
    <div class="row"><span class="seg">` + ROLES.map((r, i) =>
      `<button type="button" data-r="${i}" aria-pressed="${role === r}" title="${["An instrument or voice of its own", "A bus: it carries other parts", "A return: an effect's return"][i]}">${["Part", "Bus", "Return"][i]}</button>`).join("") +
    `</span><span class="grow"></span><button type="button" id="ehide" aria-pressed="${hiddenByUser(p)}" title="Hidden parts leave the stage and wait in the list">${hiddenByUser(p) ? "Show" : "Hide"}</button></div>`;
  const name = $("ename");
  // each name sent once: Enter commits and leaves the field, and leaving it fires "change" too
  // (seen in Chromium: Enter, then change), which would send the same name again
  let sent = (l.f & S_NAME) ? l.n : "";
  const commit = () => { const v = name.value.trim(); if (v !== sent) { sent = v; setPart(p, { name: v ? v : null }); } };
  name.addEventListener("keydown", (e) => {
    if (e.key === "Enter") { commit(); name.blur(); }
    else if (e.key === "Escape") { name.value = sent; name.blur(); }
  });
  name.addEventListener("change", commit);
  for (const b of ed.querySelectorAll("[data-c]")) b.addEventListener("click", () => setPart(p, { colour: b.dataset.c ? parseInt(b.dataset.c.slice(1), 16) : null }));
  for (const b of ed.querySelectorAll("[data-r]")) b.addEventListener("click", () => setPart(p, { role: b.dataset.r === "0" ? null : Number(b.dataset.r) }));
  $("ehide").addEventListener("click", () => setPart(p, { hidden: hiddenByUser(p) ? null : true }));
}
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
function setHeight(h) {
  height = h;
  for (const k of HEIGHTS) $(`h${k}`).setAttribute("aria-pressed", String(k === h));
  setText($("keyheight"), h === "hearing" ? "Height: where you hear it. Your ears are at 3 kHz." : "Height: spectral centre. Your ears are at 3 kHz.");
  $("thcentre").title = h === "hearing" ? "Heard centre: where the ear hears it, the centre of its loudness at its level in the mix, and so how high it is drawn"
    : "Spectral centre: where its sound sits in frequency, and so how high it is drawn";
  if (lastScene) applyScene(lastScene); // drawn by the new height at once
  showMix();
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
// the theme: dark, light, or as Windows is set for apps (WebView2 follows it); the plug-in is
// told, so that its window is painted in the same colour before the page has loaded
const THEMES = ["dark", "light", "system"];
const lightQuery = window.matchMedia ? window.matchMedia("(prefers-color-scheme: light)") : null;
let theme = "dark";
{ const v = store.get("mixdome-stage-theme"); if (THEMES.includes(v)) theme = v; }
function applyTheme() {
  const light = theme === "light" || (theme === "system" && !!lightQuery && lightQuery.matches);
  if (light) document.documentElement.dataset.theme = "light"; else delete document.documentElement.dataset.theme;
  for (const k of THEMES) $(`t${k}`).setAttribute("aria-pressed", String(k === theme));
  PALETTE = light ? PALETTES.light : PALETTES.dark;
  buildRoom();
  for (const p of parts.values()) dress(p);
  renderList();
  showDetail(detailed(), true);
  call("mixdomeTheme", light);
}
for (const k of THEMES) $(`t${k}`).addEventListener("click", () => {
  theme = k;
  store.set("mixdome-stage-theme", k);
  applyTheme();
});
if (lightQuery) lightQuery.addEventListener("change", () => { if (theme === "system") applyTheme(); });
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
// Every part as a row with its numbers, nearest first: by level in the mix, as on the stage.
// Four times a second the numbers change; once a second the list is sorted again, by each
// part's sort level (stage_map.sortLevel), which follows its level only when that moves more
// than LIST_GIVE_DB away: parts close in level do not swap back and forth, and no row stands
// under one more than 2 x LIST_GIVE_DB louder. While the mouse is over the list its order holds
// still, so a click lands on the row it was aimed at. Parts under the floor, silent ones, ones
// not heard yet and ones hidden by the user follow under their own headings.
const LIST_GIVE_DB = 1.5, SORT_EVERY_MS = 1000;
const listBody = $("listbody");
const rows = new Map(); // by key: a slot, "mix", a heading ("sep-...") or "empty"
const listWorks = []; // the work in each refresh of the list (ms)
// listHeld: the mouse is over the list; renaming: a row's name is being typed in. Either holds
// the order still: a row that moves loses the keyboard, and its field would close half typed.
let listOn = window.innerWidth >= 760, listSeq = "", listHeld = false, renaming = false, sortedAt = -Infinity;
const SECTIONS = ["heard", "buses", "hidden", "silent", "notyet", "yours"];
let listOrder = Object.fromEntries(SECTIONS.map((k) => [k, []]));
{ const v = store.get("mixdome-stage-list"); if (v === "1" || v === "0") listOn = v === "1"; }

// left or right as a share of the way to a speaker (100 % is at the speaker, more is beyond it)
function fmtLR(az) {
  const pct = 100 * az / M.SPEAKER_DEG;
  return Math.abs(pct) < 2 ? "centre" : `${pct < 0 ? "L" : "R"} ${Math.round(Math.abs(pct))} %`;
}
const fmtWide = (corr) => { const w = M.widthPct(corr); return w === null ? "-" : `${w} %`; };
const barOf = (rel) => `${Math.round(100 * Math.max(0, Math.min(1, (rel + 40) / 40)))}%`;
const COLS = 6;

function makeRow(key, kind) {
  const tr = document.createElement("tr");
  const r = { tr, kind, td: [], vals: [], cls: null, title: null, name: null, dot: null, dim: false, editing: false, bar: null };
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
const rowClass = (p, dim) => "part" + (dim ? " dim" : "") + (p === selected ? " sel" : "") + (p === hovered || p === pointed ? " hov" : "");
function markRows() {
  for (const [k, r] of rows) if (r.kind === "part") { const p = parts.get(k); if (p) setRow(r, rowClass(p, r.dim), r.title); }
}

// A group of parts, nearest first by their sort levels (each brought up to date here).
function sorted(group) {
  for (const p of group) p.sortRel = M.sortLevel(p.sortRel, p.tgt ? p.tgt.rel : -999, LIST_GIVE_DB);
  return group.sort((a, b) => b.sortRel - a.sortRel || a.slot - b.slot).map((p) => p.slot);
}

const stateOf = (p) => (hiddenByUser(p) ? "yours" : !p.tgt ? "notyet" : p.tgt.fading ? "silent"
  : M.belowFloor(p.tgt.rel, loudestRel, threshold) ? "hidden" : roleOf(p) !== "part" ? "buses" : "heard");
const HEADINGS = {
  buses: () => "Buses and returns: they carry other parts",
  hidden: () => `Not drawn: more than ${threshold} dB under the loudest`,
  silent: () => "Silent now: as last heard",
  notyet: () => "Not heard yet",
  yours: () => "Hidden by you",
};
const WHY = {
  hidden: () => `Not drawn: more than ${threshold} dB under the loudest part`,
  silent: () => "Silent now: its numbers when last heard",
  notyet: () => "Not heard since this window opened",
  yours: () => "Hidden by you: click it, then Show, to put it back on the stage",
};
function renderList() {
  if (!listOn) return;
  const w0 = performance.now();
  const group = Object.fromEntries(SECTIONS.map((k) => [k, []]));
  const now = new Map(); // slot -> its heading now
  for (const p of parts.values()) { const st = stateOf(p); group[st].push(p); now.set(p.slot, st); }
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

  const keys = [];
  const note = (key, cls, text) => { const r = rows.get(key) || makeRow(key, "note"); setRow(r, cls, ""); setCells(r, [text]); keys.push(key); };
  if (!lastScene) note("empty", "empty", "Waiting for the Stage…");
  else {
    const r = rows.get("mix") || makeRow("mix", "mix");
    const m = mixPart && mixPart.hz > 0 ? mixPart : null, mc = mixCentre();
    setRow(r, "mix", "The whole mix, for comparison: the levels below are against it");
    setCells(r, ["", "The mix", m ? fmtLR(m.x) : "-", m ? "0.0" : "-", m && mc > 0 ? fmtHz(mc) : "-", m ? `${Math.round(m.width)} %` : "-"]);
    setBar(r, m ? "100%" : "0%");
    keys.push("mix");
    let n = 0;
    // each row shows the part's state now, even while the order holds still
    const fill = (slots) => {
      for (const slot of slots) {
        const p = parts.get(slot), t = p.tgt, st = stateOf(p);
        const row = rows.get(slot) || makeRow(slot, "part");
        row.dim = st !== "heard" && st !== "buses";
        const why = WHY[st] ? WHY[st]() : "";
        setRow(row, rowClass(p, row.dim), [why, ...marks(p).filter(([w]) => w !== "silent").map(([w, s]) => `${w}: ${s}`), "Double-click the name to rename it"]
          .filter(Boolean).join("\n"));
        setCells(row, [st === "heard" ? String(++n) : "", nameOf(p), t ? fmtLR(t.az) : "-", t ? fmtDb(t.rel) : "-",
                       t && t.hz > 0 ? fmtHz(t.hz) : "-", t ? fmtWide(t.corr) : "-"]);
        setBar(row, t ? barOf(t.rel) : "0%");
        keys.push(slot);
      }
    };
    fill(listOrder.heard);
    for (const sec of SECTIONS.slice(1)) if (listOrder[sec].length) { note(`sep-${sec}`, "sep", HEADINGS[sec]()); fill(listOrder[sec]); }
    if (!parts.size) note("empty", "empty", "No Node yet: put MixDome Node on the tracks to list them here.");
  }

  const seq = keys.join(",");
  if (seq !== listSeq) {
    const want = new Set(keys);
    for (const [k, r] of rows) if (!want.has(k)) { r.tr.remove(); rows.delete(k); }
    // in this order, moving only the rows out of place (a row moved loses the keyboard)
    let at = listBody.firstChild;
    for (const k of keys) {
      const tr = rows.get(k).tr;
      if (tr === at) at = at.nextSibling;
      else listBody.insertBefore(tr, at);
    }
    listSeq = seq;
  }
  listWorks.push(performance.now() - w0); if (listWorks.length > 240) listWorks.shift();
}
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
    const t = p.tgt;
    if (!t) { ps.push({ s: p.slot, none: 1, nm: nameOf(p), col: p.color, role: roleOf(p), mine: hiddenByUser(p) ? 1 : 0 }); continue; }
    const rel = t.fading ? t.rel - FADE_DB : t.rel;
    ps.push({ s: p.slot, x: t.az, hz: t.hz, sh: t.sigHz, hh: t.hear ? t.hear.hz : null, z: t.rel, w: t.width, fading: t.fading ? 1 : 0, shown: p.show ? 1 : 0, est: t.est ? 1 : 0,
      found: p.foundBus ? 1 : 0, fit: p.debug ? p.debug.fit : null,
      nm: nameOf(p), col: p.color, role: roleOf(p), mine: hiddenByUser(p) ? 1 : 0,
      dist: M.distOf(rel), y: M.yOf(t.hz > 0 ? t.hz : 500), r: M.radOf(rel), across: M.acrossOf(M.widthDeg(t.corr), M.distOf(rel), M.radOf(rel)) });
  }
  call("mixdomeReport", JSON.stringify({ n: appliedNumber, height: appliedHeight, listening, threshold, response, sceneResponse, loudestRel, mixFit: fitShown,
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
    estimated: !!p.est, foundBus: !!p.foundBus, target: p.tgt, drawn: p.cur })),
  set: (slot, what) => setPart(parts.get(slot), what),
  frames: () => ({ between: quantile(times, 0.5), work: quantile(works, 0.5) }),
  list: () => [...listBody.rows].map((tr) => [...tr.cells].map((td) => td.textContent)),
  listCost: () => ({ n: listWorks.length, median: quantile(listWorks, 0.5), p95: quantile(listWorks, 0.95) }),
  mixFit: () => fitShown,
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
setDev(dev);
showDetail(null);
renderState();
requestAnimationFrame((t) => { last = t; animate(t); });
setResponse(response);
setListening(listening);
setHeight(height);
call("mixdomeReady");
