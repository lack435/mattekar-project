# Terrain Known-Good Conformance v1 (ADR 0003)

Pins representative landblock neighbourhoods as deterministic contracts so terrain regressions are
caught mechanically instead of by eye. Coverage spans the whole pipeline:

1. **DAT export + staged blobs** -- artifact identity (full SHA-256) + a fail-closed staging gate.
2. **Runtime mesh/control generation** -- vertices, 128-tri topology, diagonal splits, UVs, seam-aware
   normals, ACTC v1/v2/v3 control decode, padded control + 8 neighbour gutters, ControlScale/Offset/Texel.
3. **Cross-landblock seams + world-origin rebasing** -- shared edge equality; placement shift-invariance.
4. **Controlled visual output** -- a deterministic UE capture/compare harness (record command below).

## The baseline rule (why these contracts are trustworthy)

Expected structural values are **independently re-derived** -- never produced by hashing the runtime
output under test:

- Geometry/seam expectations come from **raw `CellLandblock` records** parsed straight out of the cell
  DAT ([`tools/terrain_conformance/datfile.py`](../../tools/terrain_conformance/datfile.py)) plus the
  region height table -- a path independent of both datpipe's export and the UE runtime. The DAT
  reader is cross-validated against the staged export across a broad landblock sample, so it is a
  trustworthy oracle *and* guards the export at the same time.
- The runtime math is re-implemented from the documented algorithm in
  [`terrain_model.py`](../../tools/terrain_conformance/terrain_model.py); the runtime
  (`AcWorldStreamer` + the shared `AcTerrainMath.h`) and datpipe must MATCH it.
- Control-plane hashes are decoded from the staged blob (an accepted source-of-truth for testing the
  *runtime*); the blob itself is guarded by the raw-DAT record-identity check.

No decoded retail textures, raw DAT-derived terrain records, or textured beauty captures are committed
-- only hashes, numeric invariants, and non-retail synthetic fixtures.

## Known areas

[`known_areas.json`](known_areas.json) pins 8 neighbourhoods. Holtburg centre `0xA9B4` (radius 1) is
the anchor; the rest were **discovered mechanically** from DAT +
control-blob characteristics (uniform kind-0, mixed kind-1, road-boundary crossing, max height
variance, coast/water, distant-for-rebasing, world-edge clamp) -- IDs are frozen, never guessed. Each
entry carries the source DAT fingerprint, the source commit, format versions, dims, and a `baseline`
block of structural hashes/invariants.

## Running

Portable (no retail data, stdlib `unittest` -- no pip, matching the dep-free self-hosted runner):

```
python -m unittest discover -s tests/terrain -p 'test_*.py'
```

The asset-backed tests in the same command self-skip without the retail DATs + a staged `datpipe/out`
(set `AC_DAT_DIR` / `AC_TERRAIN_OUT` to run them). Direct proof:

```
python -m tools.terrain_conformance.terrain_proof --check            # verify vs frozen baseline
python -m tools.terrain_conformance.terrain_proof --check --json -    # + machine-readable report
```

`--dat` / `--out` (or `AC_DAT_DIR` / `AC_TERRAIN_OUT`) override the input locations.

### Re-recording the baseline (explicit, never in CI)

Only when the terrain data or the documented math changes ON PURPOSE. Review the diff before commit:

```
python -m tools.terrain_conformance.terrain_proof --record
git diff tests/terrain/known_areas.json        # inspect every changed hash/invariant
```

### C++ helper parity

The runtime's diagonal-split + heightmesh helpers live in the pure header
`ue/Plugins/AcBridge/Source/AcBridge/Private/Util/AcTerrainMath.h`, shared by production and tested
standalone against Python-generated golden vectors:

```
python tests/terrain/cpp/gen_split_golden.py                 # regenerate golden (review diff)
pwsh tests/terrain/cpp/build_cpp_test.ps1                    # MSVC build + run (Windows)
```

### Visual oracle (record command)

The capture harness ([`ue/Tools/terrain_visual_capture.py`](../../ue/Tools/terrain_visual_capture.py))
spawns a known neighbourhood OFFLINE (no live server) via the `ac.TerrainProofSpawn` console command
and captures three passes per view in [`visual/views.json`](visual/views.json): a height/wireframe
diagnostic, a flat terrain-type/control diagnostic, and a lit beauty render. Diagnostic passes compare
byte-exactly; the beauty pass compares against a private baseline within a perceptual threshold.

One-time record on a GPU + asset-equipped runner (**human-confirm the beauty render is known-good
before trusting it** -- do not bless a capture from `main` unreviewed):

```
set AC_TERRAIN_VIS_MODE=record
set AC_TERRAIN_VIS_OUT=<out-dir>
set AC_TERRAIN_VIS_BASELINE=<private-baseline-dir>   # retail-derived; NOT committed
engine\Engine\Binaries\Win64\UnrealEditor.exe ue\Mattekar.uproject ^
  /Engine/Maps/Templates/Template_Default -game -windowed -ResX=1280 -ResY=720 ^
  -ExecCmds="py <repo>/ue/Tools/terrain_visual_capture.py" -ABSLOG=<log>
```

Only the non-retail diagnostic references may be committed; the beauty baseline stays in the
`AC_TERRAIN_VIS_BASELINE` store on a private/self-hosted runner.

## Mutation proof

The suite is proven to catch representative regressions (all as passing tests):

| Regression | Test (`file` -> method) |
|---|---|
| Middle-of-file, same-size blob mutation | `test_artifact_gate.py` MiddleByteHoleTests.test_middle_byte_same_size_mutation_changes_fingerprint |
| One changed height sample | `test_model_synthetic.py` NormalTests.test_mutation_one_changed_height... + `test_known_areas_dat.py` (end-to-end) |
| Swapped/incorrect diagonal split | `test_model_synthetic.py` TopologyTests.test_mutation_swapped_diagonal_split_changes_topology |
| Incorrect Y sign / landblock origin | `test_model_synthetic.py` VertexPlacementTests.test_mutation_wrong_y_sign... / ...wrong_landblock_origin... |
| Corrupted neighbour gutter direction | `test_model_synthetic.py` GutterTests.test_mutation_corrupted_gutter_direction_detected |
| Removed world-origin compensation | `test_model_synthetic.py` VertexPlacementTests.test_world_origin_rebase_invariance_and_removal |
| Stale / mismatched staged blob | `test_artifact_gate.py` DestinationVerifyTests.test_detects_stale_and_partial |

## Gating + governance

The development repository's CI:

- **portable** -- synthetic + schema + gate + C++-golden-parity tests, run as steps of the `linux`
  job on every PR/push. Always-on gate.
- **terrain-cpp-parity** -- a separate Windows job that runs only when the selector sees a terrain
  surface change (`datpipe/Terrain*.cs`, terrain exporter, `import_assets.py` terrain code,
  `AcWorldStreamer.{cpp,h}`, `AcFrameMath.h`, `AcTerrainMath.h`, and this tooling's code, fixtures and
  golden vectors -- not this README).

**The asset-backed proof is manual.** CI does not run `terrain-proof --check`: on a runner it read a
nightly-staged `datpipe/out`, not an export of the commit under test, so it could not catch an exporter
regression in the PR that made it. A PR that changes the terrain exporter or this proof re-exports and
runs it on a box with the retail DATs before merging:

```
dotnet run --project datpipe\datpipe.csproj -c Release -- export-terrain-world --dat <dat dir> --out <out dir>
python -m tools.terrain_conformance.terrain_proof --check --dat <dat dir> --out <out dir>
python -B -m unittest discover -s tests/terrain -p "test_*.py"   # with AC_DAT_DIR / AC_TERRAIN_OUT set
```

It fails on: a missing baseline, an unknown schema/version, a changed structural value, a seam
break, stale/mismatched staged terrain, or a baseline changed without an explicit `--record`.
