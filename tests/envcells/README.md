# Envcell (dungeon) conformance

Guards the dungeon-tileset regression class: interior EnvCell geometry rendering with the wrong
textures ("random textures instead of the authored ones").

## The invariant

datpipe exports one mesh per interior **shape**, with one material slot per surface-equivalence class,
each slot named `surface_0x{repId:X8}`. `envcell_shapes.json` maps, per shape,
`{ material-slot-name -> surface index into a cell's Surfaces list }`. At spawn,
`AcWorldStreamer::ApplyEnvCellSurfaces` finds each mesh slot **by name** (`GetMaterialIndex`) and
retextures it to the shared MIC for `cell.Surfaces[index]`.

**Retexturing must be keyed by slot NAME, never by slot position.** UE Interchange does not preserve
glTF primitive order when it imports a StaticMesh -- it sorts the `StaticMaterials` array
alphabetically by material name. A positional slot map (slot `j` == glTF primitive `j`) mistextures
every shape whose representative ids are not already ascending, which is most world shapes. Keying
by name is invariant under any slot ordering the importer picks, as in the scene/skeletal override
path (`AcObjectMirror`).

**Every surface a cell references must have a shared MIC.** Shape meshes bake only each shape's
canonical representative surface per slot, but each cell carries its own `Surfaces` list (its
tileset variant). datpipe emits every referenced surface into the harvest carrier
`envcell_surfaces.gltf`; a missing one makes the runtime keep the baked canonical texture (the
wrong tileset).

## Tests

- **`test_slot_mapping.py`** (portable; always-on merge gate). Models both the name-keyed and a
  positional mapping in Python against a committed fixture, and proves (a) the name-keyed map yields the
  authored surface under every importer ordering -- primitive, alphabetical, reversed, rotated -- and
  (b) the positional map diverges under alphabetical ordering for the reorder shapes, so the suite
  has teeth. Keep the mapping logic in lockstep with `AcWorldStreamerEnvCells.cpp`.
- **`test_manifest_export.py`** (asset-gated; self-skips without an export). Against a real
  `datpipe/out` it checks the manifest is the name-keyed format (not a positional array), slot
  names are well-formed and unique, and each shape's manifest slot-name set equals its glTF material
  set.
- **`test_surface_coverage.py`** (asset-gated). Every surface id any cell references in
  `landblock_envcells.bin` is defined in `envcell_surfaces.gltf`.

The asset-gated tests read `datpipe/out` unless `AC_ENVCELL_OUT` points at a staged export. Run all
with `python -B -m unittest discover -s tests/envcells -p 'test_*.py'`.

## Fixture provenance

`slot_fixture.json` is a curated subset (reorder + ascending + many-slot cases) of a whole-world
`datpipe export-envcells` in the name-keyed format. Regenerate if the export format or
material-naming scheme changes.
