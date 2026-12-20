// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The page's axes (ui/web/stage_map.js) on values with known answers, without a browser:
//   node tests/stage_map_test.mjs

import assert from "node:assert/strict";
import * as M from "../ui/web/stage_map.js";

const near = (a, b, eps = 1e-9) => assert.ok(Math.abs(a - b) <= eps, `${a} != ${b}`);

// Y: 20 Hz at the floor, 20 kHz at the top (the range of hearing), on the ERB-number scale in
// between (Glasberg and Moore 1990), clamped outside
const cam = (f) => 21.366 * Math.log10(1 + 0.004368 * f);
near(M.camOf(1000), cam(1000));
near(M.camOf(1000), 15.59, 0.01); // the published value: about 15.6 Cams at 1 kHz
near(M.yOf(20), M.BASE);
near(M.yOf(20000), M.BASE + M.HEIGHT);
near(M.yOf(10), M.BASE);
near(M.yOf(50000), M.BASE + M.HEIGHT);
near(M.yOf(1000), M.BASE + M.HEIGHT * (cam(1000) - cam(20)) / (cam(20000) - cam(20)));
// against a log scale, the middle of the range takes more of the wall: 200 Hz to 5 kHz over half
assert.ok((M.yOf(5000) - M.yOf(200)) / M.HEIGHT > 0.55);
assert.ok((M.yOf(5000) - M.yOf(200)) / M.HEIGHT > Math.log2(5000 / 200) / Math.log2(20000 / 20));
// the wall's scale: the 1, 2, 5 series from the floor to the top, rising
assert.deepEqual(M.SCALE_HZ, [20, 100, 200, 500, 1000, 2000, 5000, 10000, 20000]);
for (let i = 1; i < M.SCALE_HZ.length; i++) assert.ok(M.yOf(M.SCALE_HZ[i]) > M.yOf(M.SCALE_HZ[i - 1]));

// ear level: 2 kHz, half way up the wall on this scale; the band where hearing listens closest
// from 1 to 3.5 kHz around it
near(M.EAR_Y, M.yOf(2000));
assert.ok(Math.abs((M.EAR_Y - M.BASE) / M.HEIGHT - 0.5) < 0.03);
assert.ok(M.BAND_LO < M.EAR_HZ && M.EAR_HZ < M.BAND_HI);
assert.equal(M.BAND_LO, 1000);
assert.equal(M.BAND_HI, 3500);

// the kind of reason a part is drawn faint for, by its first reason, and its sign
assert.equal(M.kindOf([]), null);
assert.equal(M.kindOf(undefined), null);
for (const r of ["nolast", "busstart", "noplace", "twice", "nonode"]) assert.equal(M.kindOf([r]), "setup");
for (const r of ["busend", "busmoves", "processing", "unfollowed"]) assert.equal(M.kindOf([r]), "effect");
for (const r of ["following", "measuring", "behind"]) assert.equal(M.kindOf([r]), "settle");
for (const r of ["shared", "unexplained"]) assert.equal(M.kindOf([r]), "overlap");
assert.equal(M.kindOf(["busend", "nolast"]), "effect"); // the first reason decides
assert.equal(M.kindOf(["something new"]), "settle");
assert.deepEqual(Object.keys(M.KIND_SIGNS).sort(), ["effect", "overlap", "settle", "setup"]);
assert.equal(new Set(Object.values(M.KIND_SIGNS)).size, 4); // four signs, each its own
// every reason reasonsOf can give has a kind
for (const way of [M.WAY_ESTIMATE, M.WAY_DECIDES]) for (const cause of [0, 1, 2, 3])
  for (const r of M.reasonsOf(0xffff, cause, way)) assert.ok(M.REASON_KINDS[r], r);

// drawn as sure only after SURE_HOLD_S of sure scenes on end, faint at once
assert.equal(M.SURE_HOLD_S, 2);
let since = null;
since = M.sureSince(since, false, 0); assert.equal(since, null);
since = M.sureSince(since, true, 1); assert.equal(since, 1);
since = M.sureSince(since, true, 2.5); assert.equal(since, 1); // the run goes on
assert.equal(M.heldSure(since, 2.9), false);
assert.equal(M.heldSure(since, 3), true);
since = M.sureSince(since, false, 3.1); assert.equal(since, null); // one unsure scene ends it
assert.equal(M.heldSure(since, 10), false);
assert.equal(M.heldSure(undefined, 10), false);

// an octave band against what the rest of the mix covers: over, at the edge, under
assert.equal(M.coverState(14), "over");
assert.equal(M.coverState(3), "over");
assert.equal(M.coverState(2.9), "edge");
assert.equal(M.coverState(0), "edge");
assert.equal(M.coverState(-2.9), "edge");
assert.equal(M.coverState(-3), "under");
assert.equal(M.coverState(-22), "under");

// how strongly a part is drawn: full for the loudest, 0.3 from 21 dB under it
near(M.weightOf(-6, -6), 1);
near(M.weightOf(-21, -6), 0.5);
near(M.weightOf(-40, -6), 0.3);
near(M.weightOf(0, -6), 1);

// how much of the mix the Nodes explain: one less the share no Node explains; none before the
// estimate's first solve
near(M.explainedOf(0.03), 0.97);
near(M.explainedOf(0), 1);
near(M.explainedOf(1.2), 0);
assert.equal(M.explainedOf(-1), null);
assert.equal(M.explainedOf(undefined), null);
assert.equal(M.explainedOf(NaN), null);

// Z, the level in the mix: 0 dB nearest, -30 dB and below furthest
near(M.distOf(0), M.NEAR);
near(M.distOf(-15), M.NEAR + M.DEPTH / 2);
near(M.distOf(-60), M.NEAR + M.DEPTH);
near(M.distOf(6), M.NEAR);
near(M.radOf(0), 0.31);
near(M.radOf(-30), 0.07);

// width: the scene's per cent back to correlation, and the breadth along the arc
near(M.corrOfWidth(0), 1);
near(M.corrOfWidth(100), 0);
near(M.corrOfWidth(200), -1);
assert.equal(M.corrOfWidth(null), null);
near(M.widthDeg(1), 0);
near(M.widthDeg(0), 30);
near(M.widthDeg(-1), 60);
near(M.widthPct(0.25), 75);

// a place on the floor: + is right, -z is ahead
const p = M.posOf(30, 2, 1);
near(p.x, 1); near(p.y, 1); near(p.z, -Math.sqrt(3));
near(M.acrossOf(30, 2, 0.1), 1);
near(M.acrossOf(0, 2, 0.1), 0.1);

// the "hide under" threshold
assert.equal(M.belowFloor(-45, 0, 40), true);
assert.equal(M.belowFloor(-35, 0, 40), false);

// the list's order: a sort level moves only past `give`
assert.equal(M.sortLevel(undefined, -12, 1), -12);
assert.equal(M.sortLevel(-12, -12.9, 1), -12);
assert.equal(M.sortLevel(-12, -13.1, 1), -13.1);
assert.equal(M.sortLevel(-12, -10.5, 1), -10.5);
{
  // 40 parts on random walks (some steady, some jittering, some moving), sorted each step by
  // their sort levels: no row is ever under one more than 2 x give dB louder, and parts that
  // only jitter by less than give around fixed levels never change places
  let seed = 12345;
  const rnd = () => ((seed = (seed * 1103515245 + 12345) % 2147483648) / 2147483648);
  const give = 1, n = 40;
  const level = Array.from({ length: n }, () => -40 * rnd()), key = new Array(n);
  const order = () => [...key.keys()].sort((a, b) => key[b] - key[a] || a - b);
  let worst = 0;
  for (let step = 0; step < 4000; step++) {
    for (let i = 0; i < n; i++) {
      level[i] += i % 3 === 0 ? 0 : i % 3 === 1 ? (rnd() - 0.5) * 0.6 : (rnd() - 0.5) * 3;
      key[i] = M.sortLevel(key[i], level[i], give);
    }
    const o = order();
    for (let a = 0; a < n; a++) for (let b = a + 1; b < n; b++) worst = Math.max(worst, level[o[b]] - level[o[a]]);
  }
  assert.ok(worst <= 2 * give + 1e-9, `a row under one ${worst} dB louder`);
  const base = Array.from({ length: n }, (_, i) => -i * 0.7), k2 = new Array(n);
  let first = null, swaps = 0;
  for (let step = 0; step < 2000; step++) {
    for (let i = 0; i < n; i++) k2[i] = M.sortLevel(k2[i], base[i] + (rnd() - 0.5) * 0.9 * give, give);
    const o = [...k2.keys()].sort((a, b) => k2[b] - k2[a] || a - b).join(",");
    if (first === null) first = o; else if (o !== first) swaps++;
  }
  assert.equal(swaps, 0, "parts that only jitter changed places");
}

// why a part is drawn faint, most telling first; the detector named by its cause
assert.deepEqual(M.reasonsOf(0, M.CAUSE_QUIET), []);
assert.deepEqual(M.reasonsOf(M.WHY_MEASURING, M.CAUSE_QUIET), ["measuring"]);
assert.deepEqual(M.reasonsOf(M.WHY_CONFIDENCE | M.WHY_MEASURING | M.WHY_DETECTOR, M.CAUSE_PROCESSING), ["processing", "measuring", "shared"]);
assert.deepEqual(M.reasonsOf(8, M.CAUSE_QUIET), []); // a word no longer in use
// how far off a level can be, as the details say it
assert.equal(M.doubtOf(0.43), 0.43);
assert.equal(M.doubtOf(0), 0.1);
assert.equal(M.doubtOf(99), null);
assert.equal(M.doubtOf(undefined), null);
assert.deepEqual(M.reasonsOf(M.WHY_DETECTOR, M.CAUSE_NO_NODE), ["nonode"]);
assert.deepEqual(M.reasonsOf(M.WHY_DETECTOR, M.CAUSE_QUIET), ["unfollowed"]);
assert.deepEqual(M.reasonsOf(M.WHY_UNEXPLAINED, M.CAUSE_QUIET), ["unexplained"]);
assert.deepEqual(M.reasonsOf(M.WHY_MEASURING, M.CAUSE_QUIET, M.WAY_ADDS), ["measuring"]);
assert.deepEqual(M.reasonsOf(M.WHY_MEASURING, M.CAUSE_PROCESSING, M.WAY_DECIDES), ["following"]);
assert.deepEqual(M.reasonsOf(M.WHY_NO_PLACE | M.WHY_NO_LAST | M.WHY_BUS_START | M.WHY_BUS_END | M.WHY_BEHIND | M.WHY_TWICE, M.CAUSE_QUIET, M.WAY_DECIDES), ["nolast", "busstart", "noplace", "twice", "busend", "behind"]);
{
  // Drums (4, 5) into Band (2, 3), which has nothing after it; Keys' end (9) alone; the master from 7
  const buses = M.busesOf([[7, 0, -1, M.BUS_MASTER | M.BUS_OPEN, 0.2, 0, 3], [2, 3, -1, M.BUS_HEARD | M.BUS_LOST, 0, 0, 1], [4, 5, 2, M.BUS_HEARD, 0, 0, 6], [6, -1, -1, M.BUS_NO_LAST, 0, 0, 0], [-1, 9, 7, M.BUS_NO_FIRST, 0, 0, 0]]);
  assert.deepEqual(M.issuesOf(buses).map((i) => i.key), ["nolast 6 -1", "nofirst -1 9", "lost 2 3", "open 7 0"]);
  assert.deepEqual(M.issuesAt(buses[0]), ["open"]);
  // a bus whose end moves the sound in time: said after what is missing, and with it
  const moved = M.busesOf([[4, 5, 2, M.BUS_HEARD | M.BUS_MOVES, 0, 0, 6], [2, 3, -1, M.BUS_HEARD | M.BUS_OPEN | M.BUS_MOVES, 0, 0, 1]]);
  assert.deepEqual(M.issuesOf(moved).map((i) => i.key), ["open 2 3", "moves 4 5", "moves 2 3"]);
  assert.deepEqual(M.issuesAt(moved[1]), ["open", "moves"]);
  assert.deepEqual(M.pathOf(4, buses), [4, 2]);
  assert.deepEqual(M.pathOf(7, buses), [7]);
  assert.deepEqual(M.pathOf(0, buses), [0]);
  assert.deepEqual(M.pathOf(-1, buses), []);
  buses[1].into = 4; // never round and round
  assert.deepEqual(M.pathOf(4, buses), [4, 2]);
  assert.deepEqual(M.busesOf(undefined), []);
}
assert.equal(M.pointOf(-1, M.CAUSE_PROCESSING, M.WAY_DECIDES), "stage");
assert.equal(M.pointOf(-1, M.CAUSE_QUIET, M.WAY_ADDS), "before");
assert.deepEqual(M.reasonsOf(M.WHY_UNEXPLAINED | M.WHY_CONFIDENCE, M.CAUSE_QUIET), ["shared", "unexplained"]);

// where the figures are measured: processing the Stage cannot follow wins over the tap
assert.equal(M.pointOf(-1, M.CAUSE_QUIET), "before");
assert.equal(M.pointOf(undefined, M.CAUSE_QUIET), "before");
assert.equal(M.pointOf(7, M.CAUSE_QUIET), "after");
assert.equal(M.pointOf(0, M.CAUSE_NO_NODE), "after");
assert.equal(M.pointOf(-1, M.CAUSE_NO_NODE), "before");
assert.equal(M.pointOf(7, M.CAUSE_PROCESSING), "unfollowed");
assert.equal(M.pointOf(-1, M.CAUSE_PROCESSING), "unfollowed");
// a part's values: through the tap whenever it is in use, the detector on or not
assert.equal(M.partPointOf(7), "after");
assert.equal(M.partPointOf(0), "after");
assert.equal(M.partPointOf(-1), "before");
assert.equal(M.partPointOf(undefined), "before");

// the analysis band of each of Hearing's octave bands: 31.5 and 63 Hz in the first (20 to 80 Hz),
// 8 and 16 kHz in the last (5.12 to 20 kHz), one each between
assert.deepEqual(M.OCTAVE_CENTRES_HZ.map((hz) => M.bandOfHz(hz)), [0, 0, 1, 2, 3, 4, 5, 6, 7, 7]);
assert.equal(M.bandOfHz(10), 0);
assert.equal(M.bandOfHz(80), 1);
assert.equal(M.bandOfHz(79.9), 0);
assert.equal(M.bandOfHz(30000), 7);
// sure bands 1 to 6 (80 Hz to 5.12 kHz): the octaves 125 Hz to 4 kHz are sure, the rest not
assert.deepEqual(M.OCTAVE_CENTRES_HZ.map((_, i) => M.octaveSure(0b01111110, i)), [false, false, true, true, true, true, true, true, false, false]);
assert.deepEqual(M.OCTAVE_CENTRES_HZ.map((_, i) => M.octaveSure(0xff, i)), M.OCTAVE_CENTRES_HZ.map(() => true));
assert.deepEqual(M.OCTAVE_CENTRES_HZ.map((_, i) => M.octaveSure(0, i)), M.OCTAVE_CENTRES_HZ.map(() => false));

// what the master's processing adds, by band, from 1 %
assert.deepEqual(M.addedBands([0, 0.002, 0, 0, 0, 0, 0.043, 0.156]), [[2560, 5120, 0.043], [5120, 20000, 0.156]]);
assert.deepEqual(M.addedBands(undefined), []);
assert.deepEqual(M.addedBands([0.5, 0.01], 0.2), [[20, 80, 0.5]]);

console.log("stage_map: all checks passed");
