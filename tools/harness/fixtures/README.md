# Harness fixtures

This directory is for sanitized AC1Bridge frame fixtures.

Rules:

- Fixtures must be ASCII JSON written by `tools/harness/capture_frame.py` or
  equivalent harness code.
- Fixtures must not contain account names, character names, server addresses,
  credentials, private machine paths, or launch configuration.
- Fixtures are tied to `AC_BRIDGE_PROTOCOL_VERSION`. A protocol bump must update
  or remove incompatible fixtures.
- Committed fixtures use `mattekar.ac1bridge.frames.v2`; schema v2 includes
  frame side tables and optional independent channel captures.
- Review overlay payload size before committing a `--channels` capture; pixels
  are stored as base64.
- Prefer small synthetic fixtures for CI. Live captures need review before commit.
- ADR 0017 graph/operation recipe fixtures use `v41-inventory-cases.json` and
  expand deterministically in `tools/harness/inventory_v41.py`; keep them free
  of live object IDs and assert both valid and fail-closed cases.
- ADR 0017 external-session recipes use
  `v43-external-container-cases.json` and expand deterministically in
  `tools/harness/external_v43.py`; cover idle, opening, active, nested, terminal,
  capacity, and malformed graph states without live object IDs.
- `v43-external-open-trace.json` preserves the sanitized live two-object callback
  order: server notice receiver -> external UI setter commit -> close.
- `synthetic-original-view.json` is the full synthetic mirror fixture. Its
  publisher adds a complete character snapshot with six primaries, three
  vitals, 54 bounded skill ids, exact +1/+10 costs, and an acquired
  augmentation. Its publisher also adds a complete three-identity pre-world
  roster and a complete character-creation catalog/state. The publisher also
  adds the complete 18-slot item shortcut channel; capacity and malformed cases
  are constructed in `test_harness_inventory_contracts.py`.
- `journal_pages.json` is not a frame fixture: it is the Journal page store's pages (schema 1,
  synthetic text only) that the UI gallery stages in the synthetic player's local page store
  for its Journal page-tab captures (`tools/harness/ui_gallery_fixtures.py`, which fills in the
  player GID the store checks). Keep each page within the store's bounds
  (`FAcJournalPageStore::ValidatePages`), or the store loads read-only.
- `lighting-baseline.json` is the committed lighting calibration band
  (`lighting_probe.py --record-baseline`); re-record it when fixture lighting
  values change intentionally.
- `cursor-cert/` holds the ADR 0024 cursor-certification journal fixtures
  (pass/fail pairs per scenario) that the cursor-cert tests replay.

Example (name a capture after the protocol version it was taken against):

```
python tools/harness/capture_frame.py --out tools/harness/fixtures/v<N>-smoke.json --frames 2 --purpose smoke
python tools/harness/capture_frame.py --out tools/harness/fixtures/v<N>-channels.json --frames 2 --purpose channels --channels
```
