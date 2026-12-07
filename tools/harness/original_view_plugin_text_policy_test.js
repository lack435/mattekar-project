'use strict';

const assert = require('assert');
const path = require('path');
const policy = require(path.join(
  __dirname, '..', '..', 're', 'tools', 'frida',
  'original_view_plugin_text_probe.js'));

function event(label, overrides) {
  return Object.assign({
    label: label,
    keyHitCalls: 0,
    actionCalls: 0,
    deviceWndProcReached: false,
    dhsWindowMessageCalls: 1,
    dhsConsumedBeforeRaw: 0,
    dhsConsumedAfterRaw: 0,
    editTextAfter: null
  }, overrides || {});
}

function passingResults() {
  const rows = [
    event('prepare_plugin_edit', {
      viewValidated: true,
      editCaptureHr: 0,
      keyHitTotalAfterPrepare: 0,
      actionTotalAfterPrepare: 0,
      editTextAfter: ''
    }),
    event('plugin_g_char', {editTextAfter: 'g'}),
    event('plugin_upper_g_char', {editTextAfter: 'gG'}),
    event('plugin_repeat_g_char', {editTextAfter: 'gGg'}),
    event('plugin_shift_down', {editTextAfter: 'gGg'}),
    event('plugin_shift_up', {
      deviceWndProcReached: true,
      editTextAfter: 'gGg'
    }),
    event('plugin_captured_g_down', {editTextAfter: 'gGg'}),
    event('plugin_captured_g_up', {
      deviceWndProcReached: true,
      editTextAfter: 'gGgg'
    }),
    event('plugin_ime_start', {
      deviceWndProcReached: true,
      editTextAfter: 'gGgg'
    }),
    event('plugin_ime_composition', {
      deviceWndProcReached: true,
      editTextAfter: 'gGgg'
    }),
    event('plugin_ime_end', {
      deviceWndProcReached: true,
      editTextAfter: 'gGgg'
    }),
    event('restore_plugin_edit', {
      editTextBeforeRestore: 'gGgg',
      editTextAfterRestore: '',
      keyHitTotalBeforeRestore: 0,
      actionTotalBeforeRestore: 0,
      viewStateRestored: true
    })
  ];
  assert.strictEqual(rows.length, 12);
  return rows;
}

function evaluate(rows, dhsImports, controlImports) {
  return policy.evaluatePluginTextResult(
    rows, dhsImports || [], controlImports || []);
}

const positive = evaluate(passingResults());
assert.strictEqual(positive.ok, true);
assert.strictEqual(positive.pluginCapturePrepared, true);
assert.strictEqual(positive.unscopedGameplaySuppressed, true);
assert.strictEqual(positive.keyedTextOwned, true);
assert.strictEqual(positive.releasePassThroughObserved, true);
assert.strictEqual(positive.keyedTextMutated, true);
assert.strictEqual(positive.imeGameplaySuppressed, true);
assert.strictEqual(positive.imeDhsObserved, true);
assert.strictEqual(positive.imeDhsPassThrough, true);
assert.strictEqual(positive.imeRetailForwardingObserved, true);
assert.strictEqual(positive.imeTextUnchanged, true);
assert.strictEqual(positive.imeCompositionPayloadCertified, false);
assert.strictEqual(positive.imeImportTableEmpty, true);
assert.strictEqual(positive.restored, true);

const missingCapture = passingResults();
missingCapture[0].editCaptureHr = 1;
assert.strictEqual(evaluate(missingCapture).ok, false);
assert.strictEqual(evaluate(missingCapture).blocker, 'plugin_edit_capture_failed');

const missingMutation = passingResults();
missingMutation.find(row => row.label === 'plugin_g_char').editTextAfter = '';
assert.strictEqual(evaluate(missingMutation).keyedTextMutated, false);
assert.strictEqual(evaluate(missingMutation).blocker, 'plugin_keyed_text_not_mutated');

const gameplayLeak = passingResults();
gameplayLeak.find(row => row.label === 'plugin_captured_g_down').actionCalls = 1;
assert.strictEqual(evaluate(gameplayLeak).keyedTextOwned, false);
assert.strictEqual(evaluate(gameplayLeak).blocker, 'plugin_keyed_text_not_owned');

const unscopedGameplayLeak = passingResults();
unscopedGameplayLeak[11].actionTotalBeforeRestore = 1;
assert.strictEqual(evaluate(unscopedGameplayLeak).unscopedGameplaySuppressed, false);
assert.strictEqual(
  evaluate(unscopedGameplayLeak).blocker, 'plugin_unscoped_gameplay_action');

const missingCounterEndpoint = passingResults();
missingCounterEndpoint[0].keyHitTotalAfterPrepare = null;
assert.strictEqual(evaluate(missingCounterEndpoint).keyHitTotalDelta, null);
assert.strictEqual(
  evaluate(missingCounterEndpoint).blocker, 'plugin_unscoped_gameplay_action');

const capturedPressLeak = passingResults();
capturedPressLeak.find(row =>
  row.label === 'plugin_g_char').deviceWndProcReached = true;
assert.strictEqual(evaluate(capturedPressLeak).capturedPressesOwned, false);
assert.strictEqual(
  evaluate(capturedPressLeak).blocker, 'plugin_keyed_text_not_owned');

const changedRelease = passingResults();
changedRelease.find(row =>
  row.label === 'plugin_shift_up').deviceWndProcReached = false;
assert.strictEqual(evaluate(changedRelease).releasePassThroughObserved, false);
assert.strictEqual(
  evaluate(changedRelease).blocker, 'plugin_release_forwarding_changed');

const imeGameplayLeak = passingResults();
imeGameplayLeak.find(row => row.label === 'plugin_ime_start').actionCalls = 1;
assert.strictEqual(evaluate(imeGameplayLeak).imeGameplaySuppressed, false);
assert.strictEqual(evaluate(imeGameplayLeak).blocker, 'plugin_ime_reached_gameplay');

const missingDhsCall = passingResults();
missingDhsCall.find(row => row.label === 'plugin_ime_start').dhsWindowMessageCalls = 0;
assert.strictEqual(evaluate(missingDhsCall).imeDhsObserved, false);
assert.strictEqual(evaluate(missingDhsCall).blocker, 'plugin_ime_dispatch_unobserved');

const changedBaseline = passingResults();
changedBaseline.find(row => row.label === 'plugin_ime_composition').dhsConsumedAfterRaw = -1;
assert.strictEqual(evaluate(changedBaseline).imeDhsPassThrough, false);
assert.strictEqual(evaluate(changedBaseline).blocker, 'plugin_ime_baseline_changed');

const missingImeForward = passingResults();
missingImeForward.find(row =>
  row.label === 'plugin_ime_composition').deviceWndProcReached = false;
assert.strictEqual(evaluate(missingImeForward).imeRetailForwardingObserved, false);
assert.strictEqual(
  evaluate(missingImeForward).blocker, 'plugin_ime_forwarding_changed');

const unexpectedImeText = passingResults();
unexpectedImeText.find(row =>
  row.label === 'plugin_ime_composition').editTextAfter = 'gGggX';
assert.strictEqual(evaluate(unexpectedImeText).imeTextUnchanged, false);
assert.strictEqual(
  evaluate(unexpectedImeText).blocker,
  'plugin_ime_text_changed_without_payload');

const cleanupFailure = passingResults();
cleanupFailure[11].viewStateRestored = false;
assert.strictEqual(evaluate(cleanupFailure).restored, false);
assert.strictEqual(evaluate(cleanupFailure).blocker, 'plugin_text_cleanup_failed');

const dynamicImeUnknown = evaluate(
  passingResults(), ['DHS.dll!ImmGetContext'], []);
assert.strictEqual(dynamicImeUnknown.imeImportTableEmpty, false);
assert.strictEqual(dynamicImeUnknown.ok, true);

const shortMatrix = evaluate(passingResults().slice(0, 11));
assert.strictEqual(shortMatrix.ok, false);
assert.strictEqual(shortMatrix.blocker, 'plugin_text_event_matrix_incomplete');

console.log('original-view plugin text policy tests passed');
