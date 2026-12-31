# datpipe/ -- DAT exporter

An offline .NET (`net10.0-windows`) console tool that reads the player's own Asheron's Call
`.dat` files and exports what Mattekar builds its content from: meshes, textures, terrain,
dungeons (EnvCells), animations and rigs, sounds, particles, icons, cursors, pre-world art,
weather and sky data, and the runtime `.accontent` archives the Local content set is
assembled from. It also builds the `setup_id` -> asset manifests that let UE spawn the right
mesh for each object the bridge reports. It runs offline, never per frame, and as a separate
process from the game.

## Inputs

The player's own `client_portal.dat`, `client_cell_1.dat`, `client_highres.dat` and
`client_local_English.dat` (never distributed -- see [../NOTICE.md](../NOTICE.md)). The
language DAT supplies the client-authored pre-world art and lore; localized clients are not
supported.

## Build and run

datpipe reads the DATs with its own reader in `Dat/`, written from the retail client and the DAT
bytes (ADR 0004); it has no dependency on a server emulator. Warnings are errors.
`dat-reader-self-test` runs the reader on synthetic data, and `tools/datpipe_parity.py`
compares the cookless export of two datpipe builds byte for byte, which is how a change to the
reader proves it changed nothing else.

```
dotnet run --project datpipe -c Release -- stats
dotnet run --project datpipe -c Release -- inspect 0x0200004E
# DAT dir defaults to "C:\Turbine\Asheron's Call"; override with --dat <dir>:
dotnet run --project datpipe -c Release -- --dat "D:\AC" stats
```

Run `datpipe` with no arguments for the full command list; `Program.cs` `Usage()` is the
authoritative reference. Common options: `--dat <dir>`, `--out <dir>` (default `./out`),
`--limit <n>`, `--workers <n>` (parallel corpus exporters). Ids are decimal or `0x`-hex.

Command families:

- **Inspection:** `stats`, `inspect <id>` (a Setup's placement frames per part, and each
  part's GfxObj), `inspect-surface`, `inspect-cell`, `inspect-landblock`, `terrain-stats`,
  `envcell-stats`, `dump-layout`, `dump-string-table`, `find-string`, `dump-chargen`,
  `find-static <id>` (where a Setup or GfxObj is placed in dungeons and interiors) and
  `find-surface <id>` (every GfxObj and Setup that draws a surface, image or texture, their
  static placements with one `@teleloc` to visit, and the rooms whose own surfaces draw it: an
  inventory for a remaster that keys on what is drawn, #4977).
- **Scene export:** `export <id>` (`--retexture old=new,...` draws a Setup in a weenie's texture
  changes, an armour material: #4293), `export-all` (every Setup to glTF 2.0 plus
  `manifest.json`), `export-terrain-world`, `export-envcells`, `export-objects`,
  `export-region`, `export-landblock`.
- **Runtime archives:** the `export-runtime-*` commands write the editorless `.accontent`
  records (ACTX textures, ACSM meshes, ACMB material bindings, ACRG rigs with ACAN
  animation, ACWV sounds, cursors, icons, pre-world and celestial art) that the cookless
  content workflow installs. Records are LZ4 blocks where that saves space (`Lz4Block`,
  ADR 0033 section 5).
- **Data manifests:** `export-weather`, `export-sky-objects`, `export-surface-response`,
  `export-sounds`, `export-sound-tables`, `export-ambient`, `export-particle-programs`
  ([format](particle-programs-v1.md)), `export-preworld-art`, `export-character-definitions`,
  `export-title-catalog`, the biome and water source exports, `map-source-identity`.
- **Loot palettes:** `item-palette <palette_base> <clothing_base> <palette_template> <shade> <setup>`
  prints an item's composed loot palette as JSON, with the texture changes the clothing base makes
  on the Setup; `item-texture-changes <clothing_base> <setup>` prints those changes alone (the item
  studio's `palette` and `wcid` options, through `tools/items/loot_palette.py`, which looks the
  weenie's ids up in the ACE world database). `item-palette-ranges <clothing_base> <setup>` prints the
  texels per palette index of every surface the clothing base's parts draw, with its templates'
  sub-palette ranges (`tools/garments/survey.py ranges`, a garment's palette zones). `item-palette-shades
  <clothing_base> <offset> <count>` prints the colours each template's palettes hold in one range
  (`tools/garments/looks.py`, which items a garment is for). `setup-frames
  <setup>` prints each part's GfxObj and canonical-frame origin in Unreal cm, the joints the runtime
  rig binds (`tools/garments/fit_report.py`).
- **DAT-independent self-tests** (run in CI): `*-self-test`, e.g. `geometry-self-test`,
  `sound-self-test`, `ambient-self-test`, `surface-response-self-test`,
  `particle-program-self-test`, `preworld-lore-self-test`, `player-setup-seed-self-test`,
  `runtime-content-archive-self-test`, `item-palette-self-test`, `retexture-self-test`.

Materials resolve `Surface (0x08)` -> `SurfaceTexture (0x05)` -> `Texture (0x06)` and are
decoded to PNG by `Dat/ImageDecode.cs` (DXT1/3/5, paletted, ARGB); solid-colour surfaces use
`baseColorFactor`. Exported coordinates are AC-native (right-handed, Z-up, metres); axis
conversion happens on import. The sound manifests reproduce byte-identically across runs
(sorted enumeration, `SortedDictionary`, culture-invariant JSON); keep new manifests
deterministic the same way.

The UE side of the pipeline is [docs/asset-pipeline.md](../docs/asset-pipeline.md). The
cookless skeletal corpus is written by `export-runtime-rig-corpus` (from the repo root:
`--dat dat --map re/tools/data/setup_motiontable.world.json --out out/static`); see
[docs/skeletal-import.md](../docs/skeletal-import.md).

## Conventions and gotchas

- **Bake the Resting (101) placement frame, not Default (0).** A Setup's parts are posed by
  a frame in `SetupModel.PlacementFrames`; AC poses an at-rest object with
  `Placement.Resting`, falling back to `Default`. Baking Default sinks any object whose
  Resting frame lifts its parts (the Holtburg banner, Setup `0x020006EF`, sank about 4.66 m).
  `Exporter.AddSetupMerged` selects `Resting ?? Default ?? first`; `inspect <setup>` prints
  every frame, and a Resting-vs-Default Z delta is the sink signature. The client picks the
  frame per object state (`CPartArray::SetPlacementFrame`), so a wielded weapon uses its
  wield frame: `export-all` also bakes `setup_0x.._p<key>.gltf` variants for every
  placement that differs and writes `setup_placements.json`
  (`setup -> { placement key -> mesh-key suffix }`); the runtime resolves the mesh by the
  object's live `placement_id`.
- **UVs are raw (U,V); never add a V-flip.** AC UVs are already top-left origin, as are
  glTF and UE. A `1 - V` flip mirrors every texture (obvious on bark and banner text).
- **Surfaces export `doubleSided`, matching ACViewer, and that is correct.** AC models
  two-sided cloth as two depth-offset quads with mirrored UVs, so single-siding is not
  needed and would break real single-quad billboards. If a banner looks mirrored in UE,
  check the setup was imported at all (an un-imported setup mirrors as the placeholder
  cube) before suspecting the export.
- **A running client can lock the DATs** (`export-landblock`, `export-region` and
  `export-objects` need it closed). Keep a private copy instead: `re/tools/copy_dats.py`
  copies them to `dat/` at the repo root; pass `--dat dat`.

## License

datpipe is under the repository's [MIT License](../LICENSE), like the rest of Mattekar's own
code. Until #3982 it compiled ACEmulator/ACE's `ACE.DatLoader` (AGPLv3) and was conveyed under
the AGPLv3; datpipe's own reader replaced it, written under a clean-room rule from the retail
client and the DAT bytes (ADR 0004 "Own DAT reader"), and no ACE code remains. Builds published
before that change stay under the AGPLv3 they were released with. Do not copy ACE source into
datpipe or reference it again: it would make datpipe a combined work under the AGPLv3 once more.
