'use strict';

const assert = require('assert');
const state = require('../../re/tools/frida/cursor_state_p0_probe.js');
const fence = require('../../re/tools/frida/cursor_fence_p0_probe.js');
const combat = require('../../re/tools/frida/cursor_combat_p0_probe.js');
const recall = require('../../re/tools/frida/cursor_recall_p0_probe.js');

const dids = {
  arrow: 0x06004d68,
  action: 0x06004d69,
  spell: 0x06004d6c,
  spellAction: 0x06004d6d,
  busy: 0x06004d74,
  busyAction: 0x06004d75
};
const scenarios = [
  {scenario: 'accepted_cast', after: {busy: 1, did: dids.busy, foundObject: 0}},
  {scenario: 'refused_cast', after: {busy: 1, did: dids.busy, foundObject: 0}}
];
const updates = [
  {busy: 0, did: 0x06004d6c, foundObject: 0},
  {busy: 0, did: 0x06004d68, foundObject: 0}
];
const useDone = [
  {busyAfter: 0, updateCountBefore: 0, updateCountAfter: 1,
    didAfter: 0x06004d6c},
  {busyAfter: 0, updateCountBefore: 1, updateCountAfter: 2,
    didAfter: 0x06004d68}
];
const setCursorSamples = [
  {scenario: 'enter_noncombat_before', before: {busy: 0, did: dids.spell},
    after: {busy: 0, did: dids.arrow}},
  {scenario: 'enter_magic', before: {busy: 0, did: dids.arrow},
    after: {busy: 0, did: dids.spell}},
  {scenario: 'accepted_cast', before: {busy: 1, did: 0x06004d6c},
    after: {busy: 1, did: dids.busy}},
  {scenario: 'accepted_cast', before: {busy: 0, did: dids.busy},
    after: {busy: 0, did: 0x06004d6c}},
  {scenario: 'refused_cast', before: {busy: 1, did: 0x06004d68},
    after: {busy: 1, did: dids.busy}},
  {scenario: 'refused_cast', before: {busy: 0, did: dids.busy},
    after: {busy: 0, did: 0x06004d68}}
];
assert.strictEqual(
  state.summarize(updates, useDone, scenarios, dids, setCursorSamples).ok,
  true);
assert.strictEqual(state.summarize(updates, [], scenarios, dids).ok, false);

const combatResult = {
  cursorDids: {
    arrow: 0x06004d68,
    action: 0x06004d69,
    combat: 0x06004d6a,
    combatAction: 0x06004d6b
  },
  initialState: {combatMode: 2, pendingCombatMode: 0, busy: 0},
  finalState: {combatMode: 2, pendingCombatMode: 0, busy: 0},
  setCursorSamples: [
    {scenario: 'enter_noncombat', insideUpdate: true,
      after: {did: 0x06004d68, busy: 0}},
    {scenario: 'enter_melee', insideUpdate: true,
      after: {did: 0x06004d6a, busy: 0}}
  ],
  scenarios: [
    {scenario: 'enter_noncombat', after: {combatMode: 1}},
    {scenario: 'enter_melee', after: {combatMode: 2}}
  ]
};
assert.strictEqual(combat.evaluateCombatCursorResult(combatResult).ok, true);
assert.strictEqual(combat.evaluateCombatCursorResult({
  ...combatResult,
  setCursorSamples: combatResult.setCursorSamples.slice(0, 1)
}).ok, false);

const recallResult = {
  cursorDids: {busy: 0x06004d74, busyAction: 0x06004d75},
  castIssued: true,
  initialState: {combatMode: 8, pendingCombatMode: 0, busy: 0},
  finalState: {combatMode: 8, pendingCombatMode: 0, busy: 0},
  setCursorSamples: [
    {insideUpdate: true,
      before: {did: 0x06004d6c, busy: 1},
      after: {did: 0x06004d74, busy: 1, tickMs: 10}},
    {insideUpdate: true,
      before: {did: 0x06004d74, busy: 0},
      after: {did: 0x06004d6c, busy: 0, tickMs: 20}},
    {insideUpdate: true,
      before: {did: 0x06004d6c, busy: 1},
      after: {did: 0x06004d74, busy: 1, tickMs: 30}},
    {insideUpdate: true,
      before: {did: 0x06004d74, busy: 0},
      after: {did: 0x06004d6c, busy: 0, tickMs: 40}}
  ]
};
assert.strictEqual(recall.evaluateRecallCursorResult(recallResult).ok, true);
assert.strictEqual(recall.evaluateRecallCursorResult({
  ...recallResult,
  setCursorSamples: recallResult.setCursorSamples.slice(0, 2)
}).ok, false);

const goodFence = {
  batchDepth: 3,
  batchWriteSeq: 1,
  readSeq: 1,
  stationaryStable: true,
  resultDrain: {ok: true},
  points: [{x: 10, y: 10}, {x: 20, y: 20}, {x: 30, y: 30}],
  dispatched: [{sequence: 0xffffffff}, {sequence: 0}, {sequence: 1}],
  commits: [
    {fence: 0xffffffff, insideUpdate: false, insideHitTest: false,
      cause: 'unattributed', point: null},
    {fence: 1, insideUpdate: false, insideHitTest: true,
      cause: 'mouse_hit_test', point: {sequence: 1, x: 30, y: 30}}
  ],
  updates: []
};
const noGo = fence.evaluate(goodFence);
assert.strictEqual(noGo.ok, true);
assert.strictEqual(noGo.noGoCounterexample, true);
assert.strictEqual(noGo.originalBoundaryReachedFence, false);
assert.strictEqual(noGo.directFinalApplicationObserved, true);
assert.strictEqual(noGo.causalFinalApplicationObserved, true);
assert.strictEqual(noGo.causalFenceReached, true);
assert.strictEqual(noGo.causalPointMatched, true);
assert.strictEqual(noGo.revisedBoundaryGoCandidate, true);
const originalBoundary = fence.evaluate({
  ...goodFence,
  commits: [{fence: 1, insideUpdate: true, insideHitTest: false,
    cause: 'global_update', point: null}],
  updates: [{fence: 1}]
});
assert.strictEqual(originalBoundary.originalBoundaryReachedFence, true);
assert.strictEqual(originalBoundary.directFinalApplicationObserved, false);
assert.strictEqual(originalBoundary.causalFinalApplicationObserved, false);
assert.strictEqual(originalBoundary.revisedBoundaryGoCandidate, false);
assert.strictEqual(originalBoundary.noGoCounterexample, false);
assert.strictEqual(fence.evaluate({...goodFence, commits: []}).ok, false);
assert.strictEqual(fence.evaluate({...goodFence, stationaryStable: false}).ok, false);
assert.strictEqual(fence.sequenceAfterOrEqual(1, 0xffffffff), true);
assert.strictEqual(fence.sequenceAfterOrEqual(0xffffffff, 1), false);

console.log('cursor P0 policy: PASS');
