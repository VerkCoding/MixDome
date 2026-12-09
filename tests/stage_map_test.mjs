// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 VerkCoding
//
// The page's axes (ui/web/stage_map.js) on values with known answers, without a browser:
//   node tests/stage_map_test.mjs

import assert from "node:assert/strict";
import * as M from "../ui/web/stage_map.js";

const near = (a, b, eps = 1e-9) => assert.ok(Math.abs(a - b) <= eps, `${a} != ${b}`);

// Y: 20 Hz at the floor, 20 kHz at the top (the range of hearing), log in between, clamped outside
near(M.yOf(20), M.BASE);
near(M.yOf(20000), M.BASE + M.HEIGHT);
near(M.yOf(Math.sqrt(20 * 20000)), M.BASE + M.HEIGHT / 2);
near(M.yOf(10), M.BASE);
near(M.yOf(50000), M.BASE + M.HEIGHT);
// the wall's scale: the 1, 2, 5 series from the floor to the top, rising
assert.deepEqual(M.SCALE_HZ, [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000]);
for (let i = 1; i < M.SCALE_HZ.length; i++) assert.ok(M.yOf(M.SCALE_HZ[i]) > M.yOf(M.SCALE_HZ[i - 1]));

// ear level: 3 kHz, nearly three quarters of the way up the scale
near(M.EAR_Y, M.yOf(3000));
near(M.EAR_Y, M.BASE + M.HEIGHT * Math.log2(3000 / 20) / Math.log2(20000 / 20));
assert.ok(M.EAR_Y > M.yOf(2000) && M.EAR_Y < M.yOf(4000));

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
assert.deepEqual(M.reasonsOf(M.WHY_QUIET | M.WHY_CONFIDENCE | M.WHY_MEASURING | M.WHY_DETECTOR, M.CAUSE_PROCESSING), ["processing", "measuring", "shared", "quiet"]);
assert.deepEqual(M.reasonsOf(M.WHY_DETECTOR, M.CAUSE_NO_NODE), ["nonode"]);
assert.deepEqual(M.reasonsOf(M.WHY_DETECTOR, M.CAUSE_QUIET), ["unfollowed"]);
assert.deepEqual(M.reasonsOf(M.WHY_UNEXPLAINED, M.CAUSE_QUIET), ["unexplained"]);
assert.deepEqual(M.reasonsOf(M.WHY_QUIET | M.WHY_UNEXPLAINED | M.WHY_CONFIDENCE, M.CAUSE_QUIET), ["shared", "unexplained", "quiet"]);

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
