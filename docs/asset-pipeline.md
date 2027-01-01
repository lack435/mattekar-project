# DAT export and the UE import tools

How the player's DATs become runtime content, and the developer import tools for
authored work. For running the live stack, see [running.md](running.md).

## How DAT content reaches the game

DAT-derived Classic content is **runtime-only in every session kind**. `datpipe` exports
runtime corpora (terrain, placements, envcell shapes, static and bound meshes, rigs and
animation, textures, icons, cursors, particles, sounds, pre-world art) and
`tools/rendition/cookless_content_pack_v1.py` assembles them into the accepted
zero-container Local set. UE builds meshes, textures and skeletons from that set on
demand. The editor reads the same set from `ue/Content` (the nightly and
`launch_editor` keep it current, see [setup.md](setup.md)); the player's setup builds it
from their own DATs ([packaging.md](packaging.md)). No imported Classic `.uasset` or
`setup_meshes.json`-style manifest is loaded at runtime. After changing an exporter,
re-export and reconcile the Local set: re-exporting into `out/` alone changes nothing the
game reads.

Runtime meshes and glTF preserve polygon sides explicitly: type 0 emits the positive
side, type 1 also emits its reverse with the same surface/UVs, and type 2 emits the
independent negative surface/UVs. Backface-culling materials consume that geometry,
including character parts and particle Gfx meshes. Cell aperture streams remain absent;
objects retain solid-colour sides with missing UV streams (including throwing darts).
After a side-policy change regenerate the bound-mesh, rig, EnvCell and particle corpora
and reconcile Local together with the runtime master materials.

Every part mesh is drawn the way retail `CPhysicsPart` does. This covers a Setup's static
mesh, the rig corpus, the restored part joints, and the standalone GfxObj records that serve
part swaps and clothing followers. A part with a degrade chain draws the band the live
client selects near the viewer, with that band's own surfaces, not its base GfxObj
(`DegradeVisibility.ClosestDrawnGfxObj`). Under the published bias 1 and 50 m offset,
that is the first band with a positive max distance. 229 retail GfxObjs select another
GfxObj there:
- The retail tree family `0x020002F1`-`F6` draws six crossed tree cards, not the base
  mesh's leaf clumps (#3413).
- Human bodies draw finer limbs, hands and feet, roughly doubling their polygons (#3414).

A setup whose DefaultScript fires a `TextureVelocity` hook scrolls its texture, as retail's
`CPhysics::UpdateTexVelocity` does. In the retail DATs that is 11 setups: the "Mag-Ma!" lava
floor `0x02000DA8` (and the portal tiles on the same setup), the acid sheet `0x02000DA9`, and
a few placed lava and acid floors (`datpipe texture-velocity-census` lists them). `export-scripts-all`
writes each script's rate under `texture_velocity` in `script_particles.json`. The object mirror and
the placement streamer write a setup's rate into custom primitive data 8 and 9 on its meshes
(`AcTextureScroll`), and the runtime content masters offset retail's UVs by `frac(Time x rate)`
before their V flip. No shared material instance is written; a mesh with no rate stays still.

A part whose close-range band is null draws nothing, as in retail (#3416). This covers
ten collision-only marker GfxObjs, whose boxes otherwise drew outdoors as grates. A Setup
left with no geometry bakes as empty by design, and the streamer still attaches its lights
and default particle script through a mesh-less holder. Only the particle corpus bakes raw
GfxObjs, because its runtime selects each degrade level by its own record.

## datpipe

`datpipe` is an offline .NET 10 tool with its own retail-derived DAT reader
(`datpipe/Dat/`, ADR 0004). It runs as a separate process. Point it at a permanent DAT copy (`--dat <repo>\dat`, see the
gotcha below). Useful commands:

```
dotnet run --project datpipe -c Release -- stats              # type histogram
dotnet run --project datpipe -c Release -- inspect 0x0200004E # dump a Setup/GfxObj
dotnet run --project datpipe -c Release -- inspect-cell <cell id>
dotnet run --project datpipe -c Release -- export 0x0200004E --out out      # one glTF
dotnet run --project datpipe -c Release -- export-all --out out [--limit N]  # all + manifest.json
dotnet run --project datpipe -c Release -- geometry-self-test
```

### Terrain openings and ground cover

`export-envcells` writes `landblock_terrain_cut.bin` from real `SeenOutside` cells. The
cut combines coplanar floors with intersections between the terrain triangles and the
interior cell volume; portal faces close that volume using the placed cell's
portal-side flags. This cuts descending entrances without cutting above buried rooms (a
floor-height tolerance alone misses ramps). A portal onto the landscape is an opening,
not a surface: it never counts as a coplanar floor, and one facing up into its cell leaves
the volume open below. The arch passages under the B370 fort walkway have such a portal for a
floor, so the terrain stays their ground (#3780); a portal into another cell of the building
still counts. The biome runtime also rejects Micro-layer
placements (sparse, compact and family) whose footprint disc leaves the retained terrain
triangles, so baked grass follows a regenerated cutout and no tuft rooted beside a wall
leans through it (#3082). The disc is the species' horizontal mesh reach (the widest of its
own mesh, its short-grass stand variants and resident lawn clumps) at the placement's scale
and field scale; a Meso shrub or stone goes only when its root stands off the ground.
A disc that crosses a block edge is tested against the neighbouring landblock's cut too
(#3111), as road paving does, so an edge tuft cannot overhang a building across it.

A floor standing just above the terrain (about 650 buildings; 10 cm in the halls of
0x31D6) has no cut: the ground under it is still drawn, and grass would come up through it
(#9369). The streamer finds those floors when it plans a block, from the planar faces of
the rooms seen from outside (`landblock_envcell_portals.bin`, ACEP v5) against each
terrain triangle's plane. `FindOpenGround` is the rendered ground without the parts 0 to
0.8 m under such a floor; ground cover, regional scenery, road paving and the seasonal
drifts follow it, while Original View and the terrain itself use `FindTerrainGround`. The
limit is about the height of ordinary grass, and stays below the window sills of some
2,500 cottages (0.85 m), whose grass outside it would clear.
`AcBridge.Terrain.RaisedFloors` covers it.

`export-envcells --all --no-shapes` is enough for a cutout-only iteration.
`geometry-self-test` covers the intersection and portal-side rules; `AcBridge.Terrain.GroundCoverCutout` covers runtime ground coverage.

### Icons

`export-spell-icons` reads SpellTable `0x0E00000E` and decodes each unique 0x06 icon;
`export-item-icons` enumerates the whole portal/highres 0x06 namespace so any base,
underlay or overlay DID published for an owned item resolves without runtime DAT access
(decode failures are recorded in `item_icons.json`). For retail 32x32 item art, exact
white is the client's replaceable state contour: the export keeps its RGB key with zero
alpha. Item-type backgrounds and UI-effect chrome export separately without that
transform. Inventory composition puts the type background beneath the art and the lowest
active UI effect between them. Missing optional layers stay transparent; a missing base
layer uses a visible diagnostic fallback and logs once.

### Pre-world art

`export-preworld-art` emits the ADR 0020 pre-world set: the character-creation map of
Dereth with each start town's marker centre in map pixels, per-heritage and
per-profession illustrations, the client's six-page creation taxonomy, and the
client-authored lore prose. It joins the character-generation UI layouts
(`0x21000039/46/47/4A`) and string table `0x23000002` from `client_local_English.dat` to
`CharGen` `0x0E000002`, so `--dat` must include the language DAT
(`re/tools/copy_dats.py` copies it). It exits non-zero if required art is missing, a join
is unresolved, or a passage is **ambiguous** -- it never ships a guess. Lore that is
merely **absent** is not a failure: a passage is assigned only when the option is one of
its subjects (its whole name in retail's subject capitals, first or conjoined by "and"),
or names its people in capitals and the option itself in full (the TUMEROK, for Aun Tumerok);
the rest are listed in `options_without_lore`. `datpipe preworld-lore-self-test` pins
these rules. The pre-world screens join the art to the client's published catalog by
heritage key, template index and start-area index, and fall back to client text when the
art is absent.

## Interface typefaces

The interface faces (ADR 0046) are plain OFL TTFs under `ue/Content/Slate/Fonts/Mattekar`
-- IM Fell English SC for display, EB Garamond for prose, Fira Sans as the default
functional face (the engine's Roboto stays selectable) -- staged loose by the engine's
Slate rule for `Content/Slate` and assembled into composite fonts at runtime
(`AcUiThemeFonts`); the theme's `face` group picks the face for each role. There are no
font assets to import. `assets/fonts` holds the licences (recorded in NOTICE.md) and the
canonical IM Fell and Fira files, which `tools/make_brand_assets.py` copies into place
(`tools/brand_fonts.py` lists every shipped face; EB Garamond lives only in the runtime
directory). A missing file renders in Roboto. An authoritative identity (a character
name) is never set in the small-caps display face, because the delete guard requires the
user to type the exact name.

## The glTF import tools (developer, authored work)

`ue/Tools/import_assets.py` imports datpipe glTF into UE StaticMeshes under
`/Game/AcAssets/` (gitignored, regenerated per developer) and builds the shared masters,
MPCs and terrain/weather/water materials that authored Base content uses. Each Setup
exports as **one merged glTF mesh** keyed by `setup_id`. The commandlet is configured by
**environment variables, not argv** (it ignores script argv):

```
py ue\Tools\gen_shared_materials.py            (once per datpipe export: harvest glTFs)
set AC_IMPORT_SRC=<repo>\datpipe\out
set AC_IMPORT_IDS=0x0200004E,0x02000001      (optional; empty = all)
set AC_IMPORT_LIMIT=0                          (optional cap; 0 = no cap)
UnrealEditor-Cmd.exe ue\Mattekar.uproject -run=pythonscript ^
  -script="ue\Tools\import_assets.py" -unattended -nullrhi -stdout
```

Other switches: `AC_IMPORT_FORCE=1` (re-import everything), `AC_IMPORT_FLAG_ONLY=1`,
`AC_IMPORT_SHARED=0` (stock per-asset materials), `AC_IMPORT_HARVEST_ONLY=1`,
`AC_IMPORT_SURFACE_ONLY=1` (only the surface-response assets), and
`AC_IMPORT_SKIP_SETUPS` / `AC_IMPORT_SKIP_TERRAIN` / `AC_IMPORT_SKIP_OVERRIDES` (the
override pass is not hash-gated, so skip it when iterating on models).

**Texture encoding.** The cook encodes textures with Oodle rate-distortion, lambda 30 (`DefaultEngine.ini`, #10448):
about a third smaller once compressed. The interface's texture group (`DefaultDeviceProfiles.ini`) and the payload maps
of creatures and items (`AcPayloadTextureBake`) stay out. The editor uses a cooked encoding only where this PC has cached
one. A texture that looks worse for it sets its own Lossy Compression Amount to None.

**Shared materials.** Materials and textures are deduplicated across imports:
`gen_shared_materials.py` synthesizes `shared_materials_*.gltf` (every distinct surface,
keyed by its globally unique id), `import_assets.py` harvests them once into
`/Game/AcAssets/Shared/`, and every model import runs `AcSharedMaterialsPipeline`
(AcBridgeEditor) so each mesh references the shared MICs instead of its own copies.

**Luminous surfaces.** AC luminosity keeps its display-referred D3D9 meaning under
Mattekar's fixed EV -4 exposure: datpipe emits it as glTF `emissiveFactor` plus
`KHR_materials_emissive_strength=16` (the inverse `2^4` gain), and
`gen_shared_materials.py` preserves every material extension. Existing shared MICs are
not recreated: `fix_material_emissive.py` updates their `EmissiveStrength` in place,
content-hash gated, in the solo harvest process, so imported meshes keep valid hard
references and sharded workers never race those saves.

**Incremental.** Each glTF's hash is recorded in `<map>.hashes.json`; a re-run skips any
asset whose bytes are unchanged and whose mesh is still on disk. Hash-skipped assets do
not rerun material-usage setup: after a change to instancing/material flags run
`AC_IMPORT_FLAG_ONLY=1` once, or `AC_IMPORT_FORCE=1`.

**Full rebuild without the delete tax.** A forced full reimport re-deletes every
directory, and in-editor `delete_directory` reference-gathering is slow at scale. Launch
through `ue/Tools/import_assets_cold.py` (system Python, editor closed): it
filesystem-clears the target directories, then runs the commandlet cold.

```
py ue/Tools/import_assets_cold.py --preclear --all             # rm ALL static dirs, then cold import
py ue/Tools/import_assets_cold.py --preclear --all --dry-run   # preview, delete nothing
set AC_IMPORT_IDS=0x02000001,0x02000003
py ue/Tools/import_assets_cold.py --preclear                   # clear just those setup dirs
```

`--preclear` is opt-in and destructive; a full wipe requires `--all`. It never touches
legacy `skel_*` directories or any `.json` manifest, and refuses while an editor has
`Mattekar.uproject` open. `import_gfx_cold.py` is the same for GfxObj imports.

**Warm-editor import.** For small incremental iterations, ship the same script to a
running editor over UE Python remote execution instead of booting the commandlet:

```
py ue/Tools/import_warm.py          # same AC_IMPORT_* env; targets the running MattekarEditor
```

It finds the Mattekar editor by project name, forwards the `AC_IMPORT_*` env, and blocks
until done (progress in `ue/Saved/Logs/AC.log`). Remote execution is enabled in
`Config/DefaultEngine.ini` (`bRemoteExecution=True`, read at startup). The warm editor
runs with a full RHI, so bulk imports are much slower there than in the `-nullrhi`
commandlet; use the commandlet for cold or bulk work.

**Surface regeneration.** Regenerate surface assets on a fresh editor with no PIE
(`AC_IMPORT_SURFACE_ONLY=1`); confirm the `.uasset` mtime moved rather than trusting an
"ok", and require zero `Failed to compile Material` lines in the log. Commit the whole
re-serialised `RuntimeContent` set, never one `.uasset`: a master committed against a
fresh `MF_AcSurfaceWeather` while the function is restored loses its inputs (a grey
world). The exception is a regen whose only change is a master that does not call the
function. After a live `recompile_material`, wait about 30 s before judging a frame.

## Ambient channel audit

Outside dungeons each primitive takes a share of the traced ambient by its lighting
channels (`AcDungeonAmbientChannels`): channels 0+2 (mask 5) is the prop receiver,
scaled by `ac.RemasteredPropWorldAmbientScale`; channel 1 is Remastered architecture;
channel 0 alone is native, sized for retail's textures. Remastered scenery, statics,
regional scenery and biome ground cover take the prop receiver; retail art does not.
Volcanic walls and terrain outcrops wear the terrain's material and keep its native share
(they are not audited). To check an area, enter the world
in PIE (native backend), stand in it, and run in the console:

```
ac.SceneryAmbientAudit radius=150
```

It lists every generated scenery batch, landblock and cell static, presentation
piece, biome ground-cover batch and regional scenery batch within the radius. Each entry
includes a `dungeon` flag, setup, component class, mesh, channel mask, receiver and each material
slot (and the asset the slot's runtime instance was made from). JSON goes to
`ue/Saved/SceneryAmbientAudit/` (or `out=<file>`); the console prints a count per receiver
and the flagged groups. Flags:

- `remastered_not_prop`: Mattekar art off the prop receiver (a placed static may instead
  take architecture). A dungeon presentation piece must match its source model's indoor
  receiver unless it dresses a shell or explicitly takes architecture, like a door frame.
  Outdoors the round shop sign (`0x020005C5`) shows here on purpose: `AcWallArtAmbient`
  gives it the native share. A crest banner hung in the open is on the native receiver too and
  is not flagged: its material keeps `ac.OutdoorBannerAmbientScale` of that share, and the entry
  carries a `note`.
- `retail_on_prop`: retail art (a DAT mesh, or one in the `MI_AcSurfaceRuntime*` /
  `M_RuntimeContent*` masters that carry DAT textures) on the prop receiver.
- `retail_material`: a slot of a Mattekar mesh wearing a retail master.
- `season_winter_channel`, `season_winter_retail_material`, `season_winter_missing`: what
  the Winter bare-tree swap would put on the component does not fit its channels (a swap
  keeps the component), wears a retail slot, or does not load.

Unlit and translucent pieces (fire, smoke, particles) are listed but not judged. In Winter a
snow roof and its generated caps take the native share on purpose, to match the snow cover
(#7986); they carry a `note`. To audit another season, force it first (`ac.Seasons.ForceWinter
1`, `ac.Seasons.ForceAutumn 1`, or `ac.Seasons.ForceWinter 0` for none) and let it ease in.

## Gotchas / lessons

- **Every lit world master either gets wet or says why not (#2770).** A lit opaque/masked
  Material under `/Game/Mattekar/Rendition` or `/Game/Mattekar/RuntimeContent` composes the
  weather stage with its tier gates (`surface_weather_graph.compose_wet_only`, or
  `compose_vegetation_weather` for foliage), or declares an exemption on the asset with
  `material_weather_intent.exempt(material, "<reason>")` before it is promoted or saved
  (`MattekarWeather=Exempt:interior`, `sheltered`, `liquid`, ...). `PromoteHoltburgMaterial`
  refuses a material with neither, the editor's data validation flags one on save, and the
  `Mattekar.SurfaceResponse.WorldMaterialWeather` automation test sweeps all content.
  `Exempt:pending-backfill` marks the exteriors that predate the rule and still need their
  stage composed. Declaring the intent in the importer is enough: promoting over an existing
  asset replaces its old tag with the candidate's declaration (or clears it).

- **An exemption says where every placement sits, not what the asset is called (#4591, #4596).**
  `interior` is only for an env cell's own room geometry (a dungeon shell, a cell's wall
  kit), and `sheltered` only for faces the finish's own model covers wherever it stands (a
  bridge's soffit). A finish a placed Setup or model wears -- a door, wall, sign, fixture or
  prop -- can stand anywhere, indoors in every town you looked at and still outdoors as
  another static placement or the same Setup spawned by the server, so it composes the gated
  weather stage (`material_weather_intent.exterior(material, authored_roof_weather.IRON)`); the
  placement's coverage keeps it dry when roofed or indoors, and an unbound slot stays dry. A
  finish that takes no weather anywhere says why: `emissive` (flames, embers), `liquid`,
  `hidden`. A lookdev note, a folder name or the room an asset was first studied in ("the
  dungeon door") is not evidence. The editor checks what it draws (`FAcWeatherExemptionAudit`):
  once per master per play session it reports a placement (indoors or out) wearing an
  `interior` master (`weather exemption: ...`), and an outdoor placement wearing a gated
  finish no owner bound (`weather binding: ...`: the owner that drew the part must call
  `UAcWorldStreamer::BindPlacedPartsWeather`). Each finding goes to the PIE page of the
  Message Log (when the session ends the editor raises "Errors/warnings reported while
  playing in editor" with a Show Message Log link), with the master as a link to the asset, and to `LogAcWeather` for agents (`read_editor_log` with pattern
  `weather (exemption|binding):`). It fires only where someone visits in PIE; a cooked build
  does not check.

- **An authored kit or prop gets wet through its own source object.** Compose its exterior finishes
  with `material(..., exterior_weather={'response': authored_roof_weather.STONE})` (or
  `PLASTER`/`OAK`/`IRON`; `'walls': False` for a roof skin), or `authored_roof_weather.compose_exterior`
  for a hand-built graph (it fills unconnected dry channels with the engine defaults). A placed prop's finish
  also passes `'allow_snow': True` unless `prop_snow.shows` leaves its kind out (lamps and fires, liquid painted
  into the model, hanging cloth): it then draws its placement's settled snow, and in Winter it rests under the
  season's cover instead of a snow slab when its mesh keeps no CPU access. Unbound, the finish
  stays dry, which is what its interior reuse needs; bound, it takes the source's landblock coverage, so
  roofed porches and inner faces stay dry too. The owners bind for themselves:
  - `UAcHoltburgPresentationComponent::AddMesh` (and `ReplaceSource`) binds every addition to its source's
    weather wrapper when the source wears one, so an outdoor placement's kit pieces get wet and an
    env-cell's stay dry. Slot swaps bind when installed (`BindPresentationSurfaceWeather`, falling back to
    the hidden shell's wrapper); the tavern binds its instanced pieces at attach.
  - Authored props bind their parts to a placed source's wrapper in `LoadParts`; a mirrored object
    (shop signs, crafting stations, the tapped keg, the estate sign) needs nothing, because the mirror's
    weather pass covers skeletal and static mirrors alike, re-wraps an actor whose mesh components (or a
    static's mesh) change, and a coverage-bound wrapper opens the exterior gate itself.
  - An owner whose own MID carries per-instance parameters (the founding banner, the life stone's
    supports) cannot sit under a wrapper; it calls `BindOwnedExteriorWeather` on that MID instead. A MID
    outered to a component is that component's: weather passes never wrap it or write its response.
  - A heat-animated part (forge coal, salvaging charge) is never bound and is declared `emissive`.

- **Saving a tier-gated master authors its tier set (#4591).** Whenever a running editor saves
  a tier-gated master under the content roots -- an importer, a promote, a hand edit -- the
  `AcBridgeCommandlets` save hook (`AcSurfaceTierSaveHook.cpp`) runs
  `authored_surface_tiers.refresh_saved` at the end of that frame: it writes the master's
  `SurfaceTiers/` MICs, refreshes their compiled permutation and publishes
  `authored_surface_tiers.json`. Importers do not call `authored_surface_tiers.py`. A `py`
  command sent through the editor console (ExecConsole) runs the refresh before it returns and
  fails with it; a failure elsewhere logs `[surface-tiers] FAILED` and raises a notification. A
  commandlet cannot pass the script's shader-map guard, so a master it saves logs a
  `[surface-tiers] PENDING` line with the command to run in an editor. Run
  `py "<repo>/ue/Tools/authored_surface_tiers.py"` by hand after that, or to rebuild every set
  (master paths as arguments, or `AC_SURFACE_TIER_MASTERS=<master path>`, limit it).
  The hook covers opaque and masked masters. An importer that saves a translucent tier-gated master
  calls `refresh_saved` itself (`import_silk.py`, #9185); the sweep below reports one without a set.

- **World content runs the SurfaceResponse tests before it is pushed (#4591).** The
  `Mattekar.SurfaceResponse.*` editor tests (the `WorldMaterialWeather` sweep among them) are
  the only check of tier sets and weather intent, and CI has no engine. The pre-push hook
  (`python tools/install_hooks.py` once) runs them headless through `tools/ue_content_gate.py`
  when a pushed tip changes paths relative to its merge base with `origin/main` (or `origin/HEAD`
  if `origin/main` is absent). The gated paths are `ue/Content/Mattekar/Rendition`,
  `ue/Content/Mattekar/RuntimeContent`, `ue/Tools` and engine-facing `ue/Plugins/AcBridge/Source`,
  and any other package under `ue/Content`
  (build the editor first, since the tests run the last-built binaries). The hook refuses the push
  while a test fails. The same editor measures how large the changed meshes and textures will cook,
  and the hook also refuses a package over the release's 32 MiB budget that
  `tools/release_budget_exceptions.json` does not list (#10444). The tests take about a minute beside an open editor. Run
  `py tools/ue_content_gate.py` before opening a content PR and fix any failures before pushing.

- Measure room GPU cost with saved meshes. Transient previews lack baked mesh distance fields and can understate deferred lighting cost.

- **Build a material graph inside `material_graph_edit.batch(mat)`.** A notified
  `set_editor_property` on an expression recompiles the half-built material and rebuilds
  the render state of every component in every world, a live PIE scene included (#2522).
  Inside a batch each edit keeps its notify, so the expression still derives its own state,
  but the material compiles once when the outermost batch ends. The `surface_weather_graph`
  helpers batch themselves. Set the material's own flags with `quiet()` inside a batch:
  an edit to the material itself still compiles.

- **Fades and translucency.** Every dither dissolve master (`M_RuntimeContentSurfaceDissolve`,
  `M_AcBodyDissolve`, `M_AcPaletteLutDissolve`, `M_CreaturePilotPbrDissolve`) has a front-surface
  translucent twin saved beside it as `<master>Front` (#4750). A portal or script ramp draws the
  masked dither; a close-camera fade and an object's steady translucency (Hollow weapons, Shadow
  creatures: the client's own part translucency) draw the twin, `UAcEffectsDomain::WantsFrontSurface`
  choosing. The twin's opacity is the dither's coverage, kept to the object's nearest surface: every
  component of the object writes custom depth with one stencil value (`r.CustomDepth=3`,
  DefaultEngine.ini), so a body, its armour and held items hide each other's inner faces, while another
  object never hides it. Its shadow is the dither of `ShadowDissolve` (the object's own translucency),
  so a faded character keeps its full shadow. A twin copies its saved master, so rebuilding a dither
  master rebuilds its twin (`ue/Tools/front_surface_twin.py`; each master's builder calls it; run the
  script alone to rebuild all four). It also authors the twin's surface tier set: the save hook skips a
  translucent master, so nothing else would. Each fading object holds its own stencil value
  (`AcquireFrontSurfaceStencil`) until its fade ends. A master without a twin keeps the dither, which is also what an
  authored masked surface that fades itself (a door) does. The first fade of a session in the editor
  can show nothing for a moment while its skeletal-mesh shaders compile; a cooked build has them.

- **Never hand a float absolute world position to fine detail.** `WorldPosition` is small because
  the origin rebases, and a pattern built on it would jump at every rebase; adding
  `MPC_AcWorld.WorldOriginCm` back fixes that, but AC coordinates reach ~49 km and in float the sum
  is good only to about half a centimetre, so fine noise and sin hashes on it degrade into blocks
  (#3953, #3975). Generators reach world-anchored detail only through the helpers
  (`AcPrecisionFieldGraph.h` in C++, `ue/Tools/precision_field.py` in Python), which keep the sum in
  the large-world type. `AddObjectFrameCm` gives a bounded frame for detail that belongs to an
  object (in a pixel shader `ObjectPositionWS` is the primitive's bounds, so an instanced
  component's pieces share one field); `AddWorldAnchoredUv` gives data-map and metre-scale texture
  UVs; `add_world_position_cm` gives the absolute position itself. A custom node fed that position
  gets both a float `<Name>` (fine for metre-scale waves) and an exact `LWC<Name>`: centimetre
  detail and hashes use the latter through `AcPrecisionField.ush` (`AcWorldValueNoise2`,
  `AcHash13`/`AcHash33`), never a sin hash. Anything floored, fracted or hashed takes the exact
  form. Smooth waves of half a metre or longer (the wind fronts, canvas and fur flutter) may read
  the float; so may the shared wind's front index (`ceil` of that phase, then hashed), which the
  float moves by about a centimetre of its 36 m spacing. The source-hygiene guard (Rule 9) flags
  any other file that names `WorldOriginCm`; the reviewed uses are listed with their reasons and
  approved counts in `ABSOLUTE_POSITION_REVIEWED`.

- **Imports record your local paths.** Unreal stores each asset's import source (and for
  Interchange a factory node id such as `Factory_C:/<your checkout>/...`) inside the
  `.uasset`, and the export guard fails on a checkout or user-folder path. The editor
  strips them from every import or re-import into committed content (`/Game/Mattekar/`),
  whatever the importer, before the importer saves, logging
  `LogAcImportPathScrub: scrubbed import paths of ...`. Generated `/Game/AcAssets/` keeps
  real paths so Reimport works. For assets saved another way, use the
  `AcBridgeEditor.AcScrubImportPaths` commandlet (`-List=<file>`, one `/Game/...` or
  `ue/Content/....uasset` per line; `-DryRun`) or editor Python
  `unreal.AcImportPathScrub.scrub_import_paths(packages, dry_run)`. Each source is
  re-pointed at a checkout-relative location and the saved import pipelines are cleared,
  so a later Reimport runs as a fresh import with default pipelines. A package whose import
  data records no source is reported `FAIL`, since nothing was scrubbed.
- **DAT files get locked by the running client.** `acclient.exe` holds `client_*.dat`
  open. The DATs never change, so run `re/tools/copy_dats.py` once (copies portal,
  highres, cell and the English language DAT into `dat/` at the repo root) and pass
  `--dat <repo>\dat` to every datpipe command; datpipe and the live bridge can then run
  together.
- **Interchange splits a multi-node glTF into one StaticMesh per node**, which is why
  datpipe exports each Setup as a single merged mesh.
- **`SpawnActor` with an explicit `AcObj_<hex>` name crashes** ("cannot generate unique
  name"): FName treats trailing-zero hex as a numeric suffix. Let UE auto-name; the
  subsystem tracks actors by `object_id`.
- **Coordinates -- one convention `C = (x, -y, z)`.** AC is right-handed Z-up (m); UE is
  left-handed Z-up (cm). datpipe bakes geometry `(x,y,z)->(x,z,-y)` and UE's glTF importer
  then applies `(x,y,z)->(x,z,y)` (Interchange `GLTF::ConvertVec3` = `{X, Z, Y}` on the
  vertex path; `glTFToUE5Matrix` in `InterchangeGltfTranslator` is sockets-only), which
  composes exactly to `C`. World placement is `(acx, -acy, acz) * 100` and rotation
  `FQuat(x,-y,z,-w)` (the AC quaternion conjugated by `C`, `(w,x,y,z)->(w,-x,y,-z)`, and
  its `q == -q` twin). AC yaw `-43 deg` mirrors to UE yaw `+43 deg`. `C` is a reflection,
  so the UE world is a left-right mirror of AC -- expected and harmless.
