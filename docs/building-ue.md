# Building the UE engine + project

The commands below build and launch the engine and project; the toolchain gotchas are
the "why it broke" reference. Running the whole stack is [running.md](running.md).

## Toolchain configuration

- **Project scope (checked in):** `ue/Saved/UnrealBuildTool/BuildConfiguration.xml` is
  the one committed file under `ue/Saved/`. It sets
  `<CompilerVersion>Latest</CompilerVersion>` (a UBT channel keyword: the newest
  installed MSVC, preferring the release channel, still excluding the engine's banned
  list in `Engine/Config/Windows/Windows_SDK.json` `BannedVisualCppVersions`),
  and `SourceFileWorkingSet Provider=None` (no `git status` working-set probes over the
  engine tree, which hang). Project scope is the
  highest-precedence XmlConfig layer, so it outranks a stale user-scope `%APPDATA%` pin.
  Do not replace `Latest` with an exact MSVC pin (it breaks every machine without that
  build), and do not pass `-CompilerVersion=` on a PowerShell command line (PS 5.1
  mangles the dotted value into a UBT `RulesError`).
- **Engine scope (machine-local):** `tools/build_engine.py` writes
  `engine/Engine/Saved/UnrealBuildTool/BuildConfiguration.xml` with the same intent
  (adaptive unity off, no working-set provider, `CompilerVersion` `Latest`) so
  engine-only builds get it too. Both targets also set `bUseAdaptiveUnityBuild = false`.

## Build the project

Editor target (used for `-game` too), built **Development**: our plugin code is optimised
there, as in the packaged game, so editor timings are representative. (DebugGame runs the
project modules unoptimised, several times slower; build it only to step through plugin
code in a debugger, and point `MATTEKAR_EDITOR_EXE` at `UnrealEditor-Win64-DebugGame.exe`
to launch it through the tools.) `setup.bat` and `tools/setup_and_refresh.py` build it for
you; to rebuild by hand:

```
py tools\run_ubt.py MattekarEditor Win64 Development ^
  -project="<repo>\ue\Mattekar.uproject" -WaitMutex
```

(The maintainers' unreal-mcp `build_editor` tool wraps the same command.) Targets use
`BuildSettingsVersion.Latest` to match the source engine (shared editor build products
require identical warning-level settings).

How many files include a header does not predict what an edit to it costs, because unity units
compile together: touch it, build, and read the units and time before splitting it (#9570). New private
`UAcWorldStreamer` state that needs no GC rooting goes in `AcWorldStreamerState.h` (about 65 s per
edit), not `AcWorldStreamer.h` (about 151 s).

## Run the UE mirror

The editor is the default for all live UE work (see [running.md](running.md)).

**Once, after `setup.bat`:** run `py tools\setup_and_refresh.py`. It reconciles the
DAT-derived content the editor mounts from `ue/Content` (the accepted cookless Local
set), publishes the world map, and bakes the shipped meshrep and biome tiers. The first
run takes hours; later runs are incremental. Setup registers it as the 03:00 nightly,
which switches a clean checkout to `main` and fast-forwards it first (a checkout with
uncommitted changes is refreshed from its current tree), so machines on the same commit
and DATs converge on the same content. The editor launch below does not build that
content itself (the maintainers' unreal-mcp `launch_editor` runs the reconcile just
before each launch).

**Editor** launch (the default -- prefer this one):

```
engine\Engine\Binaries\Win64\UnrealEditor.exe ue\Mattekar.uproject
```

Start the client from the toolbar's **Start AC** (see [running.md](running.md)), then
press **Play**: the mirror runs in the play session.

**`-game`** launch (pass a map; the tooling uses the engine template map):

```
engine\Engine\Binaries\Win64\UnrealEditor.exe ^
  ue\Mattekar.uproject /Engine/Maps/Templates/Template_Default -game -windowed -ResX=1280 -ResY=720
```

The `LogAcBridge` category logs connect plus a 2 s status line (objects, real-mesh/cube
counts, player).

**Verifying native UI (HUD widgets) on screen:** `ac.Screenshot [viewport|ui|editor]
[filename]` captures **in-process** from the game viewport (PIE's in the editor) -- no
window targeting -- and the PNG lands under `ue/Saved/Screenshots/`.

| mode | captures |
| --- | --- |
| `viewport` | the 3D scene only -- no HUD, no editor chrome |
| `ui` | the scene **plus** the Slate/UMG layer: the only mode that verifies a HUD |
| `editor` | the whole editor window (PIE) |

The capture reads the game viewport itself (`AcScreenshot::CaptureGameViewport`): `ui`
uses Slate to capture the window at the viewport's painted pixel bounds, `editor`
captures the whole window, and `viewport` reads back the scene. It does not queue the
engine's `RequestScreenshot`, which is served by whichever viewport draws first and could be the level
editor's grid instead of PIE (#2252). With no PIE or `-game` world it is refused, and it
waits (ac_ui capture, `ac_screenshot`) while a level viewport has not switched to PIE yet.
Default mode is `ui`.

- **Editor / PIE (prefer this):** press **Play**, open the console (**Shift+backtick**;
  plain backtick is the combat toggle) and run `ac.Screenshot ui`. The file is written
  before the command returns (the log names it). With an MCP client on
  the editor's ModelContextProtocol server: `EditorAppToolset.StartPIE` ->
  `AcBridgeToolset.ExecConsole("ac.Screenshot ui")` -> `EditorAppToolset.StopPIE`
  (`ExecConsole` returns a bare `"ok"`). That server also has
  `EditorAppToolset.CaptureViewport` (its `bShowUI` is editor gizmos, **not** the HUD)
  and `SlateInspectorToolset.Screenshot`, reached through `list_toolsets` /
  `describe_toolset` / `call_tool`.
- **`-game`:** the same console command works, but `viewport` is read in the next drawn frame, so its
  file is written just after the command returns (watch the log). The maintainers' unreal-mcp proxy launches
  it with `launch_game {mcp:true}` and exposes `game_ac_screenshot`, which returns the
  written path.
- **`AC_SCREENSHOT=<mode>`** takes a dev one-shot ~5 s after the mirror populates (into
  `ue/Saved/Screenshots/WindowsEditor/ac_mirror.png`); an unrecognized value such as `1`
  takes a scene-only capture. A `-nullrhi` or minimized window produces none.

Two caveats. `bShowUI` composites Slate only under a **game** viewport: with no PIE
session every mode yields a scene-only capture. And `FScreenshotRequest` is one global
slot with no queue, so overlapping requests replace each other: confirm the file was
written.

## Gotchas

- **Sandboxed builds can spin in UBA session setup with almost no compiler work.** UBT
  may start `UbaStorageServer` even for `[NoUba]` actions; if it cannot create its session
  below `C:\ProgramData\Epic\UnrealBuildAccelerator\sessions` it retries forever and looks
  like a low-CPU compile (the log shows repeated access/create failures). Repository UBT
  runs go through `tools/run_ubt.py` and BuildCookRun through `tools/run_uat.py`: both
  set `UBA_ROOT` and UBT's environment XmlConfig `RootDir` below the checkout (direct UBT
  also gets `-UBARootDir`), serialize around UE's shared generated XmlConfig, and resolve
  a linked worktree's engine from Git's common directory. Do not invoke raw UAT/UBT, wait
  out the loop, or grant a machine-global `ProgramData` path.
- **The editor has its own local cache server** (`Zen/Data_Mattekar` below `%LOCALAPPDATA%\UnrealEngine\Common`,
  port 8559; `[DerivedDataCacheStores]` in `DefaultEngine.ini`). Unreal projects share `Zen/Data` by default, and an
  engine of another version stops the running server to start its own, which froze our editor for 9-16 s (#9388). The new
  folder starts empty and fills as it is used; all checkouts on a machine share it. **No step is needed** where the engine
  checkout already has a filled `engine/Engine/DerivedDataCache`, which supplies what the folder lacks. Where both are
  empty but other Unreal work has filled `Zen/Data`, `py tools\seed_zen_cache.py` can copy that (20-30 GB more disk):
  run it before our editor's first start, as it leaves an existing `Data_Mattekar` alone, and with every Unreal editor
  closed. Never move the cache with `[Zen.AutoLaunch] DataPath`: the engine deletes the old folder, which other
  projects use. An extra `-ddc=(ZenLocal(Sandbox=X))` run needs `-ini:Engine:[Zen.AutoLaunch]:DesiredPort=8578` beside
  it, or it stops the server an open editor is using.
- **A git command that fails partway leaves a half checkout.** A rebase, merge, pull,
  switch/checkout, reset or stash push/pop that stops partway leaves changes that look
  like edits you never made; a build against it proves nothing. Two causes:
  - The editor holds `.uasset` files open (`unable to unlink old '...uasset'`).
  - An LFS download fails (`smudge filter lfs failed`). gh's own checkout
    (`gh pr merge --delete-branch`, `gh pr checkout`, a local `gh repo sync`) runs git
    with `-c credential.helper=`, which also clears this checkout's LFS credential
    helper (`tools/lfs_credential.py`), so any LFS object not already in
    `.git/lfs/objects` fails with "Git credentials ... not found" (`.git/lfs/logs`).
    It happens whenever `main` gained LFS content from another checkout. Merge with
    `gh pr merge <n> --squash` (GitHub deletes the remote branch) and switch or pull
    with plain git; the agent hook (`tools/hooks/prefer_tools.py`) refuses the gh forms.

  A failed rebase, merge or switch leaves refs alone; a failed reset or pull may have
  moved the ref, so check `git reflog`. Recovery: `close_editor` and wait for exit,
  confirm `HEAD`/branch and that no rebase or merge is in progress, `git stash push -u`
  the debris (not `reset --hard` + `clean`), redo the command with plain git (it downloads
  the LFS objects), check `git lfs fsck` and that the stash holds nothing the new tree
  lacks before dropping it, rebuild.
- **One `cl.exe` with the CPU idle means committed memory is high, even with RAM free.**
  UE 5.8 always uses `UBAExecutor` (`bAllowUBAExecutor=false` only disables UBA detouring).
  UBA starts no further compile while committed memory, plus what it predicts for the
  running and next compiles, is above 85% of the commit limit, and kills the newest compile
  above 95%; it always lets one run. The limit is RAM plus the page file's **current** size.
  A page file Windows manages starts small and grows only under pressure, so several open
  editors can pass the 85% line with tens of GB of RAM free. The log still says "Executing up
  to 16 processes": that initial cap follows free physical RAM, not commit.
  - **Fix:** set a larger fixed page file ([setup.md](setup.md#page-file)), or close or
    restart an editor that has grown. Less often a service is leaking (a `svchost`: the DNS
    Client and AppX Deployment services have both been seen).
  - `tools/run_ubt.py` and `tools/run_uat.py` run `tools/commit_charge.py` first. It warns
    when less than 8 GiB is left below the 85% line, and prints a check that lists the top
    processes and the services they host. It never blocks the build.
  - The percentages are `MemStartWaitPercent` and `MemStartKillPercent` in the engine's
    `UbaHost.toml`. Do not turn that watchdog off: when commit really runs out, compiles fail
    or an editor crashes. `bDisableWaitOnMem` does nothing on this engine.
- **PIE hides asset hot-reloads.** Texture/mesh/material edits do NOT hot-reload into a
  running PIE session (only CVars and Live-Coded C++ do), so a live asset edit that
  shows "no change" is **not** a valid negative result: restart PIE before concluding
  (see [re/offsets/particles.md](../re/offsets/particles.md)).
- **Build wedged on "Build.bat is already running, waiting"?** Build.bat takes a
  `%TEMP%\<path>.lock` through an inherited handle. After a force-killed build, a
  surviving child (or a long-lived parent such as the unreal-mcp server that spawned the
  build) keeps the lock. Invoke `RunUBT.bat` directly with the same arguments. Kill stray
  builds by command line (`UnrealBuildTool.dll`, `engine\...\ThirdParty\DotNet`), never
  the 32-bit `acclient.exe`.
- **Engine fork patches.** The fork (`lack435/UnrealEngine`, branch `release`) tracks
  upstream release tags with Mattekar patches merged on top. A patch is cross-reviewed with
  its product PR: pass `companions: ["engine"]` to `cross_model_review` with the patch
  branch checked out in `engine/`, committed and pushed before the final turn, and nothing
  else modified there (`tools/cross-review/README.md`, "Companion repositories"). Never paste engine code into the review instructions instead.
  A product change that only depends on engine code declares `engine` too, with `engine/` on
  `release` and nothing ahead of `origin/release`. After a patch's PR merges, switch `engine/`
  back to `release`: its squash-merged branch still counts as ahead.
  When product content or code starts to need a new patch, raise `MINIMUM_ENGINE_COMMIT` in
  `tools/engine_pin.py` in the same PR. An older engine renders such content wrong with no
  error (#8431). `setup.bat --check`, `setup_and_refresh.py` and the unreal-mcp `build_editor` /
  `launch_editor` results (`engineBehind`) warn when `engine/` lacks the commit.
  `git -C engine diff --stat <tag> origin/release` (the tag `release` last merged) lists
  every patched file and is the source of truth; this list says why each exists:
  - `fix/ban-msvc-14-52-empty-base-layout` -- `Windows_SDK.json` bans MSVC 14.52 (VS2026
    18.12's default "Latest" toolset). It places a lone trailing empty base inside the
    previous base's tail padding (offset 15 of a 16-byte base, not 16), so an editor built
    with it asserts at startup in `MemoryImage.cpp` (`TMobileBasePassVSPolicyParamType::BASE`,
    "Calculated Offset = 496, Real Offset = 495"). With the ban, `Latest` picks the next
    allowed toolset, so install "MSVC Build Tools v14.51 for x64/x86" beside it (VS 18.7's
    default, 14.51.36231, builds a working editor; VS 18.12's v14.50 component installs
    14.50.35717, which Epic's own entry bans). Lift the ban
    when a 14.5x release restores the old layout; an engine built with 14.52 must be rebuilt.
  - `fix/nvtesslib-modern-msvc` -- `nvtesslib` used `<hash_map>` (removed from modern
    MSVC); patched to `<unordered_map>`. Without it the editor fails to link
    `MeshBuilderCommon`.
  - `feature/console-toggle-skip-typing` -- `UConsole` toggles straight between closed and
    the full console, and `FakeGotoState` saves `PreviousFocusedWidget` and focuses the
    game viewport on that transition. The project removes backtick from
    `InputSettings::ConsoleKeys` (it is the AC combat toggle); **Shift+backtick** is the
    console chord (`AcBridgeInput.cpp` `TryHandleShellChord`).
  - `fix/tracelog-control-loopback` -- the Trace control listener binds `127.0.0.1:1985`
    instead of `0.0.0.0` (no firewall prompt per executable); `UE_TRACE_CONTROL_ANY=1`
    restores the any-interface bind.
  - `codex/mattekar-import-performance` -- the Interchange glTF translator releases its
    parsed source once payload tasks join, `GLTF::FAsset::Clear` frees everything, and
    `InterchangeAnimSequenceFactory` fills missing compression defaults. Without it a bulk
    import commandlet keeps every parsed glTF alive.
  - `codex/interchange-generated-asset-data` -- default-off CVars
    `Interchange.Import.Skip<Type>AssetImportData` (`AnimSequence`, `StaticMesh`,
    `Texture`, `Material`, `SkeletalMesh`) skip the editor-only `AssetImportData`
    metadata. `ue/Tools/import_assets_cold.py` and `import_gfx_cold.py` turn the StaticMesh
    and Texture skips on through `-dpcvars` (overridable with
    `AC_IMPORT_SKIP_STATICMESH_IMPORT_DATA` / `AC_IMPORT_SKIP_TEXTURE_IMPORT_DATA`).
  - `codex/fix-motion-vector-cvar` -- `r.MotionVectorSimulation` becomes a
    render-thread-safe `TAutoConsoleVariable<int32>` read with `GetValueOnAnyThread()`,
    silencing the per-PIE "used in the render thread" warning. Upstream's fix (only
    flagging the `FAutoConsoleVariableRef`) leaves game-thread reads of the global stale;
    when a tag touches that declaration, keep the fork's side.
  - `codex/wasapi-fallback-log-severity` -- the WASAPI stream logs
    `AUDCLNT_E_RAW_MODE_UNSUPPORTED` and shared-mode sample-rate conversion at `Display`
    rather than `Warning` (expected fallbacks on ordinary devices).
  - `codex/lit-early-translucency` -- opt-in `MTP_BeforeStandard` lit translucency with
    optional depth writes, so particle clip/alpha/additive surfaces blend and write depth
    in one draw. The four `M_RuntimeParticleClip*` Base masters require it. In
    `BasePassRendering.cpp` the pass's distortion-stencil exemption lives in a static
    `bBeforeStandard` overload of `TranslucentRenderStateNeedsStencilMask`; the exported
    two-argument form forwards `false`.
  - `feature/after-motion-blur-display-composite` -- `r.Translucency.AfterMotionBlur.Display`
    (read-only, default 0; the project sets 1 in `DefaultEngine.ini`) composites the
    `MTP_AfterMotionBlur` pass after the tonemapper, onto the display-encoded image, and
    depth-tests it. Its draws bypass exposure, the tone curve, grading and bloom, as
    retail's framebuffer adds do: `M_RuntimeParticleAdditive` (#8349, fully luminous
    surfaces) and `M_RynthShape` (#8335) use it. Desktop only: the mobile renderer's
    separate translucency never draws this pass. A view whose tonemapper outputs HDR keeps upstream's pre-tonemap
    composite. `engine/AfterMotionBlurDisplayComposite.md` has the detail.
  - `fix/after-motion-blur-occlusion-edges-10565` -- that composite antialiases the edges where
    the scene occludes the pass (`r.Translucency.AfterMotionBlur.OcclusionResolve`, default 1;
    `AfterMotionBlurOcclusionResolve.usf`). Without it they are internal-resolution steps that
    move with the temporal jitter.
  - `feature/raytracing-static-mesh-min-lod` -- `r.RayTracing.Geometry.StaticMeshes.MinLOD`
    (default 0; the project sets 2 in `DefaultEngine.ini`): a static mesh's LODs finer than
    it never get ray tracing geometry, so the geometry manager neither builds nor budgets
    them, and the renderer never picks them for a ray-traced instance. The value is read as
    each mesh's render data initializes (`StaticMesh.cpp`), clamped to its last LOD with
    data; `RayTracing.cpp` also clamps the per-view LOD live, and `StaticMeshUpdate.cpp`
    skips never-initialized geometry when LODs stream. Without it a remastered dungeon's
    LOD0 relief exceeds the 400 MB ray tracing geometry budget.
  - `fix/translucent-dungeon-ambient` -- the Lumen translucent base pass selects flat
    ambient from each receiver's primitive lighting channels, matching the opaque
    default/channel/exact receiver rules. Authored translucent dungeon dressing now
    uses its Remastered ambient instead of always taking the native ambient floor.
    This changes the translucency uniform layout: rebuild Renderer and its base-pass
    shaders. Traced local-light GI and material emission remain independent.
  - `fix/character-dungeon-ambient` -- the flat ambient is one radiance per lighting
    channel set (bits 0-2) instead of a default, a channel mask and one exact set, so
    dungeon occupants take their own floor (#4221). Opaque composite and translucent
    base pass index the same table. This changes both shader parameter layouts:
    rebuild Renderer and its base-pass shaders.
  - `feat/per-channel-indirect-scale` -- `SetPerChannelIndirectScale`: one multiplier per
    lighting channel set on the traced Lumen diffuse and rough-specular indirect (and the
    two-sided foliage backface term), applied in the opaque screen-probe composite. Unlike
    the flat ambient it changes nothing Lumen traces, so the SkyLight keeps its occlusion; the
    `ac.*WorldAmbientScale` cvars use it outside dungeons. Changes the composite's parameter
    layout: rebuild Renderer.
  - `fix/translucent-world-indirect` (optional) -- the translucent base pass reads that same
    scale in `FlatSkylightRadiance.w` for diffuse indirect light and the sky fallback. Direct
    lighting and dungeon fill stay separate. Without the patch, translucent surfaces take
    the full world indirect term. Silk still uses per-pixel shadows in world-lit rooms and
    volume lighting in dungeons. Applying the patch rebuilds Renderer and recompiles
    base-pass material shaders.
  - `feature/cloud-height-fog-toggle` -- `r.VolumetricCloud.HeightFog` (default 1; the project
    sets 0 in `DefaultEngine.ini`): volumetric clouds take no exponential height fog in the cloud
    trace, the high-quality aerial-perspective path or the late composition (local fog volumes
    still apply). The weather fog's cutoff can then stand past the far terrain (#4719) instead of
    stopping at 2.5 km to keep the clouds clear. Renderer only, no shader change.
  - `feature/dof-sky-cutoff` -- two sky/cloud presentation controls for `#8814`:
    `r.DOF.SkyCutoffDistance` (default 0; `AcDepthOfField::ApplySkyTranslucency` holds 20 km in
    gameplay) zeroes Diaphragm DOF CoC and depth blur beyond that world depth so volumetric clouds
    stay as sharp as `MTP_AfterDOF` stars and moons while far terrain keeps its distance blur;
    `r.VolumetricCloud.WindVelocityX` / `WindVelocityY` (default 0; `UAcWeatherDomain` writes its
    smoothed cloud advection cm/s) run a sky-only velocity pass after cloud composition with a 5x5
    foreground-silhouette depth guard so DLSS, TSR, and FSR receive true 2D cloud motion vectors
    in open sky without bleeding wind motion onto foreground trees or roofs.
    Changes `DiaphragmDOF.{h,cpp}`, `DOFCommon.ush`, `VolumetricRenderTarget.{h,cpp,usf}`, and
    `DeferredShadingRenderer.cpp`: rebuild Renderer.
  - `perf/cooling-down-tick-array` (optional) -- tick functions waiting for their `TickInterval`
    are kept in an array instead of a linked list, whose walk cost the game thread 0.4 to 0.7 ms a
    frame with the 1,900 to 3,400 we have waiting (#9532). Who ticks, when and in what order is
    unchanged. If an upstream merge conflicts, taking upstream's list only costs the time back.
    One source file, `TickTaskManager.cpp`, and its test `System.Engine.TickInterval`: rebuild Engine.
  - `perf/vsm-static-transition-light-radius` (optional) -- when a primitive turns static in the
    virtual shadow map cache, only lights whose radius reaches it are told, by the test already used
    when one is added, moved or removed. Told to every light, a town that appears at once cost one 40 to 50 ms
    frame 100 frames later (#9557). What is drawn is unchanged. One source file,
    `VirtualShadowMapCacheManager.cpp`: rebuild Renderer.
  - `perf/vsm-local-light-still-wpo` (optional) -- a local light with `bForceCachedShadowsForMovablePrimitives`
    does not animate the wind (WPO) in its virtual shadow map. Without the patch every such light that reaches
    a tree redraws it each frame. We set the flag on lamps indoors and world portals
    (`ac.LightStillTreeShadows`, #9811); an older engine ignores it. Two files, `ShadowSceneRenderer.cpp` and
    `VirtualShadowMapCacheManager.h`: rebuild Renderer.
  - `perf/streamer-view-reuse` (optional) -- the texture streamer's copy of its instance list reuses the
    memory of the copy before it, and its task is queued at high priority. While a town loads, the workers
    were all busy, so the game thread ran the copy itself and waited on the allocator they share: single
    frames spent 2 to 36 ms there (#9734). Which mips are wanted, and when, is unchanged. Files in
    `Engine/Private/Streaming`: rebuild Engine.
  - `fix/editor-layout-per-project` -- a project whose `EditorPerProjectUserSettings` sets
    `[Slate] bEditorLayoutPerProject` (ours does) keeps the editor's current panel layout in
    `<project>/Saved/Config/EditorLayout.json`, first copied from the
    `%LOCALAPPDATA%/UnrealEngine/Editor/EditorLayout.json` every project shares, which it then
    leaves alone. Without the patch the key does nothing and checkouts keep overwriting each
    other's panels (#9310). One file, `LayoutService.cpp`: rebuild Slate.
  - `feature/compressed-distance-fields` -- `FDistanceFieldVolumeData::CompressStreamableMips()` holds
    the streamed mips of a runtime-built distance field Oodle-compressed (about 8:1); a mip the renderer
    asks for is unpacked on a background task, at most two frames' worth of uploads at a time. Without it
    the AcBridge plugin does not compile. Three files, `DistanceFieldAtlas.h`, `DistanceFieldAtlas.cpp` and
    `DistanceFieldStreaming.cpp`: the header is widely included, so expect a long rebuild (#9608).
  - `fix/runtime-df-memory-resident-streaming` -- non-editor
    `FDistanceFieldSceneData::AsyncUpdate` streams mips from resident bulk data, which
    MattekarMeshRepresentation builds at runtime with in-memory `StreamableMips`. Without
    it a packaged build crashes on the first GPU mip request. Packaged builds need it for
    `ac.RuntimeDistanceFields` / `ac.RuntimeLumenCards` (both default on).
  - `fix/headless-mesh-description-build` -- `UStaticMesh::BuildFromMeshDescriptions`
    calls `InitResources()` only when `FApp::CanEverRender()`, so runtime fast-built
    meshes work under `-nullrhi` (the [packaging.md](packaging.md) no-GPU smoke test).
    CPU render data and collision cooking still happen.
  - `codex/vsm-marking-queue-experiment` -- `MARKING_JOB_QUEUE_SIZE` in
    `VirtualShadowMapBuildPerPageDrawCommands.usf` is 8x (512 jobs) instead of 2x, keeping
    overflow detection and the serial fallback; dense conventional-mesh VSM page overlaps
    overflowed the old queue. Shader-only.
  - `feature/splash-text-layout` -- the Windows splash reads a
    `[WindowsSplashLayout.<SplashImage>]` section from the game ini (per-text rect,
    colour, alignment, or hidden). `DefaultGame.ini`'s `EdSplash` section uses it.
  - `perf/9944-cloud-shadow-loop-earlyout` -- `VolumetricCloud.usf` skips shadow-ray samples
    whose altitude lies outside the cloud layer before calling `UpdateMaterialCloudParam`.
    Shader-only (`VolumetricCloud.usf`); recompiles cloud shaders.
  - `feature/instance-culling-lod-fade` -- stateless GPU-scene instanced dithered LOD cross-fade
    (`#9873`), off in the engine (`r.InstanceCulling.LODFadeRange 0`,
    `r.InstanceCulling.LODFadeMaxWorldWidth 400`, `r.InstanceCulling.LODFadeLargeScreenSize 0`;
    the game turns it on at startup through `ac.Foliage.LodFade`, default 1).
    Computes one signed fade factor per instance in `BuildInstanceDrawCommands.usf` (main-view
    non-shadow passes only; shadows stay hard cut), carries it in `InstanceLODFadeBuffer`, and
    applies `ClipLODTransition` in `LocalVertexFactory.ush` only on boundaries where all sections
    of both neighbouring LODs have `DitheredLODTransition`. Changes `SceneManagement.h`,
    `MeshBatch.h`, `StaticMeshBatch.h`, `MeshPassProcessor.h`, `InstanceCullingContext.h`,
    `BuildInstanceDrawCommands.usf`, `InstanceCullingCommon.ush`, `LocalVertexFactory.ush`,
    `NaniteCullingCommon.ush`, and `SceneData.ush`: rebuild Engine + Renderer + Editor (wide
    header change) and recompile material/instance-culling shaders.
  - `fix/9954-scaled-ism-cpu-lod` -- `FInstanceDataSceneProxy` tracks conservative
    `(MinRadius, MaxRadius)` across world-scaled instances (`r.InstanceCulling.UseScaledGpuLodRadius`,
    default 1) and feeds them into `ComputeLODForMeshes` and `ComputeInstancedLODFadeRangeForMeshes`
    so scaled-up trees are not pinned at coarser LODs and scaled-down foliage receives both sides
    of its fade band (`#9954`). Changes `InstanceDataSceneProxy.h/cpp`, `SceneManagement.h/cpp`,
    `PrimitiveSceneInfo.h/cpp`, `SceneVisibility.cpp`, and `SceneCullingRenderer.cpp`: rebuild
    Engine + Renderer + Editor.
  - `fix/uht-referenced-flag-race` -- UHT re-propagates a header's same-module
    `Referenced` export flag after parsing (`UhtHeaderFile.Resolve`, `InvalidCheck`), not
    only when reading its input cache. Headers parse concurrently and each `Read()`
    resets its own flags, so a type-less header such as NetCore's `PushModel.h` dropped in
    and out of the package's bodies hash. Every flip rewrote `NetCore.init.gen.cpp`,
    relinked `UnrealEditor-NetCore.dll` during a project build and minted a new engine
    BuildId, orphaning every other checkout's module manifests.
  - `feature/editor-launch-minimized`, `feature/editor-launch-background` -- when
    `bLaunchEditorInBackground` is set in `[/Script/AcBridgeEditor.AcEditorStartupSettings]`
    of the per-user editor ini, `LaunchEngineLoop.cpp` sets `WindowsApplication.ShowSplash`
    off (covering every later splash show too) and `MainFrameModule.cpp` creates the main
    frame with `EWindowActivationPolicy::Never`, so its first show neither activates it nor
    brings it to the front, except for PIE, immersive and startup-dialog starts.
    `WindowsWindow.cpp` makes a non-activating first show of a maximized window maximize it
    without activating (`SW_MAXIMIZE` always activates): it sets `WS_MAXIMIZE` on the hidden
    window, sizes it to the monitor and shows it with `SW_SHOWNA`. The settings class lives
    in AcBridgeEditor and the engine reads the key by name, because the splash shows before
    plugins load; renaming the class, module or property breaks it. `.cpp`-only, so it
    rebuilds three engine modules (`Launch`, `MainFrame`, `ApplicationCore`).
  - `mattekar/world-offset-df-lumen` -- `FScene::ApplyWorldOffset_RenderThread` also
    queues every primitive's distance-field and Lumen scene update, as a transform update
    does. Stock UE moved the proxies and left both scenes at the pre-shift coordinates, so
    after each world-origin rebase (`MaybeRebaseWorldOrigin`: a teleport, or 2 km of
    travel) every mesh field and Lumen card already registered stayed behind: a landblock
    missing from the Lumen scene, framed by its neighbours' slab skirts (#4119).
    `.cpp`-only (`Renderer`).
  - `mattekar/lumen-streaming-origins-same-world` -- a view family takes texture-streaming
    view origins (which Lumen adds when it sizes surface cache cards by distance) only from
    its own world, or from views with no world. Stock UE took every one: in PIE the level
    editor viewport and asset editor previews submit their cameras for their own worlds each
    tick, so their locations became Lumen card origins in the PIE world, and surface cache
    demand at a fixed camera varied by session (#4100: 9.96M texels, or 13.63M with the
    editor viewport's location as a second origin). `.cpp`-only (`Renderer`).
  - `fix/vsm-culled-instance-buffer-buckets` -- the non-Nanite VSM culling buffers
    (`Shadow.Virtual.VisibleInstances`, `InstanceIdsBuffer`, `PageInfoBuffer`), sized as
    instances x shadow views x clip levels, round up to one of four sizes per power of two
    (`VirtualShadowMapArray.cpp`, `QuantizeCulledInstanceAllocation`). The estimate moves
    every frame of a camera turn, and the RDG buffer pool reuses only an exact size and holds a
    released buffer 30 frames, so with world art on the GPU scene (dense ground cover, road
    paving) about 30 copies of a 350-430 MB buffer stayed resident, VRAM overflowed and frames
    stalled for up to 1.3 s (#4568). `.cpp`-only (`Renderer`).
  - `fix/vsm-culled-instance-floor` -- a default-off floor for the same buffers,
    `r.Shadow.Virtual.NonNanite.MinCulledInstanceAllocationSize`: after
    `CulledInstanceAllocationFactor` scales the worst-case estimate, the buffer holds at least the smaller
    of the floor and the unscaled estimate. The share culling really writes runs from 0.03% outdoors to 8%
    in a dungeon with shadowed local lights, so no single factor fits both; `DefaultEngine.ini` sets the
    factor to 2% and the floor to 1M entries (#4613). `.cpp`-only (`Renderer`).
  - `fix/python-closure-weakref-offset` -- a bound engine method
    (`builtin_function_or_method_with_closure`, PythonScriptPlugin `PyMethodWithClosure`)
    derives from `PyCFunction_Type`, so `PyType_Ready` gave it `PyCFunctionObject`'s weak list
    offset, which lay past the end of the smaller object. When such a method sat in a cycle,
    Python's GC read leftover allocator bytes as its weak references and the editor crashed in
    `OnPreGarbageCollect` (#4428). The object now carries its own weak list.
    `Mattekar.Editor.Python.BoundMethodWeakRefs` checks the layout and runs the crash.
  - `fix/pixelstreaming2-empty-composite` -- the editor stream's window compositor
    (PixelStreaming2Editor `VideoProducerBackBufferComposited.cpp`, `CompositeWindows`) sizes
    its frame only from windows it draws, and produces no frame when it draws none. Stock UE
    skipped a window with no area on either axis when drawing but still counted it in the
    frame's bounds, so two or more such windows (a minimized main window drops out of the
    list, while windows still opening stay) made a non-empty texture that no pass wrote, and
    queueing its extraction asserted on the render thread (#4333). It runs whenever
    the editor streams. `.cpp`-only (`PixelStreaming2Editor`).
  - `fix/skin-cache-respects-rt-visibility` -- `USkinnedMeshComponent::IsSkinCacheAllowed`
    forces the GPU skin cache on for any mesh that supports ray tracing while ray tracing is
    enabled, before reading the component's `SkinCacheUsage`. It now does so only when the
    component is visible in ray tracing, so a component outside the ray tracing scene honours
    its own and its asset's `SkinCacheUsage`. The ambient scenery rigs opt out this way
    (`UAcDefaultAnimatedSceneryComponent::OptOutOfSkinCache`): thousands of two-quad birds
    each held three 64 KB placed skin cache buffers, about 750 MB of video memory at Shoushi
    (#4807). `.cpp`-only (`Engine`).
  - `fix/pak-proxy-null-mapped-region` -- `FMappedFilePakProxy::MapRegion`
    (`IPlatformFilePak.cpp`) returns `nullptr` when the lower level cannot map, as the
    `IMappedFileHandle::MapRegion` contract allows. Stock UE built the region proxy from it and
    dereferenced the null, so a failed `MapViewOfFile` inside a pak crashed the process before
    a caller such as the music sample bank could fall back to a copy (#4877).
    `System.Core.PakFile.MappedFilePakProxy.LowerLevelMapFailure` runs a failing lower level
    through the proxy. `.cpp`-only (`PakFile`).
  - `fix/df-brick-atlas-linear-growth` -- the mesh distance field brick atlas
    (`DistanceFieldStreaming.cpp`, `ResizeBrickAtlasIfNeeded`) grows in steps of 4 Z layers
    (32 MB) past 4 layers, below `r.DistanceFields.BrickAtlasMaxSizeZ` as well as above it.
    Stock UE rounded the depth up to a power of two below the max, so Shoushi's 159 MB of bricks
    took a 256 MB atlas; it now takes 160 MB. Lowering the max instead would drop the
    full-resolution mips of nearby meshes once the atlas passes it. `.cpp`-only (`Renderer`).
  - `fix/editor-pso-precaching-9327` -- `r.PSOPrecaching.Editor` (off in the engine, on in
    `DefaultEngine.ini`) lets an editor build compile pipeline states in the background, as a
    packaged game does. Stock UE never does in the editor, so PIE froze for 5-15 s when a region's
    terrain was first drawn (#9327). `r.PSOPrecache.ProxyCreationStrategy` picks, live, what an
    object does while its pipelines compile: 0 draws and the frame waits, 1 stays out until they are
    ready, 2 wears the fallback material. Procedural meshes never ask for their own pipelines; ask
    ahead for them as `AcRegionalScenery.cpp` does. All inside `WITH_EDITOR`, `.cpp`-only
    (`RHI`, `Engine`).
  - `keep-amd-pipelines-10379` -- AMD keeps prepared pipelines in memory while a loaded material
    uses them, as NVIDIA and Qualcomm do in stock UE. Its driver cache can miss at the first draw
    and compile all over again, up to 1.7 s (#10366). A render-state recreate, such as the first
    frame with FSR, holds the old pipelines for 30 s so that the same ones are not compiled twice.
    The same branch (#10109) gives a custom render pass a velocity target of its own, because the
    prepared pipelines have one, and prepares the pipeline that lays an after-motion-blur effect
    over the finished picture. Not measured: 8 GB AMD, NVIDIA, Intel. `.cpp`-only (`RHI`,
    `Engine`, `Renderer`).
  - `fix/preprocessor-edit-distance-10527` -- an unknown directive in a custom material expression
    reports an error instead of closing the editor: the shader preprocessor's search for the closest
    known directive failed its own assertion (#10527). Epic's `ue5-main` still has it (2026-12). One
    `.c` file (`ShaderPreprocessor`, editor only).

  **Upgrading to a new upstream tag:** in `engine/` (Git Bash), with `release` checked
  out and fast-forwarded, fetch the tag and take the patched files from git. `<cur>` is
  the tag `release` last merged, `<new>` the new tag:
  ```
  git fetch upstream tag <new>
  comm -12 <(git diff --name-only <cur> release | sort) <(git diff --name-only <cur> <new> | sort)
  git merge-tree --write-tree --name-only release <new>
  ```
  `comm` prints the patched files upstream also changed; `merge-tree` prints a tree id,
  then any conflicted files and messages (exit 1). Merge the tag on a branch cut from
  `release` (`git switch -c merge/<new>`, `git merge <new>`), hand-merging conflicts to
  keep each patch's intent, and re-read every overlapping file even when it merged
  cleanly (git does not catch a semantic clash). PR it into `release` with a merge
  commit, never a squash: a squash drops the tag parent, so the next upgrade would see
  upstream's changes as fork patches. A patch-version bump rewrites
  `Engine/Build/Build.version` and `Commit.gitdeps.xml`, so follow it with a **full**
  `build_engine` (GitDependencies + regenerate + rebuild), not an incremental
  `build_editor`.
- **Work in the machine's main checkout; a git worktree is the exception.** Use one only
  for a second worker on the same machine, while the main checkout is reserved (a
  release), or when the main checkout is the user's. A worktree starts with a cold project
  build, costs about 32 GB of build output, and has no `engine/`, `dat/` or export
  products, since git ignores all three.
- **A worktree borrows the main checkout's `dat/` and export products.** `launch_editor`,
  `run_commandlet` and `tools/ue_content_gate.py` link each one the worktree lacks to
  the main checkout's copy (`tools/worktree_data.py`): `dat/` and `ue/Content/AcAssets`
  by directory junction, and the music bank's recordings by hard link (their folder holds a
  tracked manifest). Native login then finds the DATs at the usual `<checkout>/dat`, and
  the headless tests find the exports. A write
  through a junction lands in the main checkout: a worktree that changes an export step
  deletes that junction and exports into a real folder of its own. `py tools\worktree_data.py`
  makes the links by hand.
- **Building from a git worktree -- do NOT junction `engine/`.** `engine/` is gitignored,
  so a worktree lacks it. A junction (`<worktree>/engine` -> `<repo>\engine`) **poisons
  the shared engine build cache**: UBT keys its cache on the engine path string, so it
  recompiles engine PCHs into the shared intermediates and every checkout then rebuilds.
  Leave the worktree without `engine/` and point the real engine at the worktree project.
  The AMD FSR signed DLLs and the Intel XeSS SDK are gitignored too: `run_ubt.py` (so
  `build_editor`) fetches the pinned files into the checkout it builds (from the shared
  download cache when it has them), and when that fails it stops before UBT and names the
  `third_party_plugins.py` command to run:
  ```
  py <worktree>\tools\run_ubt.py MattekarEditor Win64 Development ^
    -project="<worktree>\ue\Mattekar.uproject" -WaitMutex
  ```
  Engine modules stay keyed to their real path and only the worktree's project modules
  compile; the engine's `UnrealEditor.modules` BuildId survives, so the main checkout's
  editor still launches. (The worktree's `EngineAssociation` may dangle; the explicit
  engine wins.) Anything that does relink a shared engine module -- an engine update, or
  an engine without the fork's `fix/uht-referenced-flag-race` -- mints a new BuildId, and
  UE then treats every other checkout's module whose manifest carries the old one as
  missing (`Plugin 'AcBridge' failed to load because module '...' could not be found`).
  `launch_editor` checks for this and refuses; a `build_editor` in that checkout, even one
  that is otherwise up to date, rewrites the manifests and fixes it.
- **The Python harness needs a full checkout.** Its tests read tracked payloads, content
  and scripts across `ue/` and `tools/`, so a sparse worktree that leaves them out cannot
  run it: `python -B -m tools.harness.parallel` names the absent tracked inputs and stops
  before discovery (`git sparse-checkout disable` restores them). `--allow-absent-inputs`
  runs anyway, but the tests that read the absent files still fail: report the harness
  as not run on that tree rather than sorting those failures from real ones.
