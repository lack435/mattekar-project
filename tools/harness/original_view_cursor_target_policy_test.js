'use strict';

const assert = require('assert');
const path = require('path');
const policy = require(path.join(
  __dirname, '..', '..', 're', 'tools', 'frida',
  'original_view_cursor_target_probe.js'));

const cursorDids = {
  noTarget: 0x06004d73,
  compatible: 0x06005e6b,
  incompatible: 0x06005e6a
};

function sample(overrides) {
  const result = Object.assign({
    x: 8,
    y: 8,
    targetMode: policy.TARGET_MODE_USE_TARGET,
    targetingObject: 0x800008d7,
    foundObject: 0,
    compatible: null,
    compatibilityTarget: 0,
    compatibilityTargetingObject: 0,
    cursorDid: cursorDids.noTarget,
    cursorHotX: 0,
    cursorHotY: 0,
    setCursorObserved: true
  }, overrides || {});
  result.setCursorDid = overrides &&
    Object.prototype.hasOwnProperty.call(overrides, 'setCursorDid') ?
    overrides.setCursorDid : result.cursorDid;
  return result;
}

function passingSamples() {
  return [
    sample(),
    sample({
      foundObject: 0x80000813,
      compatible: true,
      compatibilityTarget: 0x80000813,
      compatibilityTargetingObject: 0x800008d7,
      cursorDid: cursorDids.compatible
    }),
    sample({
      foundObject: 0x50000013,
      compatible: false,
      compatibilityTarget: 0x50000013,
      compatibilityTargetingObject: 0x800008d7,
      cursorDid: cursorDids.incompatible
    })
  ];
}

function evaluate(samples, beforeMode, afterMode, forcedFailure) {
  return policy.evaluateTargetCursorResult(
    samples, cursorDids,
    beforeMode === undefined ? policy.TARGET_MODE_USE_TARGET : beforeMode,
    afterMode === undefined ? policy.TARGET_MODE_NONE : afterMode,
    forcedFailure || null);
}

const positive = evaluate(passingSamples());
assert.strictEqual(positive.ok, true);
assert.strictEqual(positive.blocker, null);
assert.strictEqual(positive.sampleCount, 3);
assert.strictEqual(positive.noTargetCount, 1);
assert.strictEqual(positive.compatibleCount, 1);
assert.strictEqual(positive.incompatibleCount, 1);
assert.strictEqual(positive.correlationsExact, true);
assert.strictEqual(positive.cleanupComplete, true);

const oldPoint = {index: 1};
const cleanupPoint = {cleanup: true};
assert.strictEqual(policy.releaseOwnedPoint(oldPoint, oldPoint), null);
assert.strictEqual(
  policy.releaseOwnedPoint(cleanupPoint, oldPoint), cleanupPoint);

const missingNoTarget = passingSamples().slice(1);
assert.strictEqual(evaluate(missingNoTarget).ok, false);
assert.strictEqual(
  evaluate(missingNoTarget).blocker, 'no_target_transition_missing');

const missingCompatible = passingSamples();
missingCompatible.splice(1, 1);
assert.strictEqual(
  evaluate(missingCompatible).blocker, 'compatible_transition_missing');

const missingIncompatible = passingSamples().slice(0, 2);
assert.strictEqual(
  evaluate(missingIncompatible).blocker, 'incompatible_transition_missing');

const wrongDid = passingSamples();
wrongDid[2].cursorDid = cursorDids.compatible;
assert.strictEqual(evaluate(wrongDid).correlationsExact, false);
assert.strictEqual(
  evaluate(wrongDid).blocker, 'cursor_compatibility_mismatch');

const missingFinalBoundary = passingSamples();
missingFinalBoundary[1].setCursorObserved = false;
assert.strictEqual(evaluate(missingFinalBoundary).correlationsExact, false);
assert.strictEqual(
  evaluate(missingFinalBoundary).blocker, 'cursor_compatibility_mismatch');

const stalePickedObject = passingSamples();
stalePickedObject[1].compatibilityTarget = 0x50000013;
assert.strictEqual(evaluate(stalePickedObject).correlationsExact, false);
assert.strictEqual(
  evaluate(stalePickedObject).blocker, 'cursor_compatibility_mismatch');

const staleTargetingObject = passingSamples();
staleTargetingObject[1].compatibilityTargetingObject = 0x800008d8;
assert.strictEqual(evaluate(staleTargetingObject).correlationsExact, false);
assert.strictEqual(
  evaluate(staleTargetingObject).blocker, 'cursor_compatibility_mismatch');

const unobservedPredicate = passingSamples();
unobservedPredicate[1].compatible = 'unobserved';
assert.strictEqual(evaluate(unobservedPredicate).correlationsExact, false);
assert.strictEqual(
  evaluate(unobservedPredicate).blocker, 'compatible_transition_missing');

const staleNoTargetDid = passingSamples();
staleNoTargetDid[0].cursorDid = cursorDids.compatible;
assert.strictEqual(evaluate(staleNoTargetDid).correlationsExact, false);
assert.strictEqual(
  evaluate(staleNoTargetDid).blocker, 'cursor_compatibility_mismatch');

const empty = evaluate([]);
assert.strictEqual(empty.ok, false);
assert.strictEqual(empty.correlationsExact, false);
assert.strictEqual(empty.blocker, 'no_target_transition_missing');

const cleanupFailure = evaluate(
  passingSamples(), policy.TARGET_MODE_USE_TARGET,
  policy.TARGET_MODE_USE_TARGET);
assert.strictEqual(cleanupFailure.cleanupComplete, false);
assert.strictEqual(cleanupFailure.blocker, 'target_mode_cleanup_failed');

const forcedFailure = evaluate(
  passingSamples(), policy.TARGET_MODE_USE_TARGET,
  policy.TARGET_MODE_NONE, 'scan PostMessageW failed');
assert.strictEqual(forcedFailure.ok, false);
assert.strictEqual(forcedFailure.blocker, 'scan PostMessageW failed');

console.log('original-view targeted-cursor policy tests passed');
