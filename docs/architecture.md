# Architecture

## Two backends

Mattekar runs on one of two backends (ADR 0059).

**Native** is the default in the editor and the only backend in player builds. The UE5
process (64-bit) is the AC client: it speaks the game's UDP protocol to an ACE server (GDLE is untested),
decodes every message into its own object, qualities and inventory model, and runs the
player's and remote objects' physics and motion, ported to match retail. That core is engine-free
C++ (the `AcClientCore` module, also built outside the engine for differential tests); the
`AcClientNative` module adapts it to Unreal, and the presentation domains below draw it. The
server stays the authority: the core sends only messages a retail client could send and never
invents state the server did not send. Retail behaviour is the default; a modern option
(ADR 0060) changes only what is drawn.

**Retail** is the original arrangement, kept for side-by-side comparisons with the stock
client and for bridge work:

| Process | Bitness | Owns |
|---|---|---|
| `acclient.exe` + injected `acbridge.dll` | 32-bit | Simulation, physics, prediction, networking, game logic. The bridge publishes world/semantic state and applies validated input/operations through client-owned paths. |
| Unreal Engine 5 | 64-bit | Rendering, modern UI, input capture, and presentation workflows. Reads authoritative state and writes bounded requests. |
| MCP debug server | 64-bit | Passive shared-memory diagnostics plus opt-in development actions through the live client. |

The next two sections describe the retail path only; the domains, asset pipeline and engine
fork serve both backends.

## Why inter-process (not in-process)

`acclient.exe` is 32-bit (MSVC 7.0-era PE, D3D9 + DirectInput8). UE5 is 64-bit
only -- UnrealBuildTool dropped 32-bit platforms. A 32-bit module and a 64-bit
module cannot share an address space, so the bridge **must** cross a process
boundary. We use a named Win32 shared-memory region.

> Note: UE5's own `MapNamedSharedMemoryRegion` is known-broken on Windows; the UE
> side calls `CreateFileMapping`/`MapViewOfFile` directly.

## The bridge data path

1. `acbridge.dll` is injected into `acclient.exe` (`acinject.exe`) and
   MinHooks the client's `Device::DoFrameSleep` -- giving it a callback once per
   client frame, off the render path (ADR 0044). It also inline-hooks D3D9
   `EndScene` (the client uses per-instance vtables, so vtable swaps fail), which
   keeps only render-bound work; the client's own functions for input and semantic
   write-back are in [re/offsets/client-functions.md](../re/offsets/client-functions.md).
2. Each frame it walks the client's world object table
   (`ClientObjMaintSystem` -> `CObjectMaint` -> `LongHash<CPhysicsObj>`), reading
   each object's `Position` (origin + cell) and `Frame` (orientation), plus the
   local player (`CPlayerSystem`) and the camera (`SmartBox.viewer`).
3. It publishes those into the shared region using **double-buffering** (see
   `shared/include/ac_bridge_protocol.h`): fill the back buffer, then atomically
   flip `control.active_index`. A per-buffer seqlock guards the rare lapped-reader
   case. The `AcBridge_*` helpers carry the memory barriers.
4. UE5 reads the active buffer and independently seqlocked semantic extensions
   on its game thread. Ordered `UAcDomain`s update the world mirror, camera,
   weather/surface response, lighting, Decal surfaces, native UI, inventory,
   character state, and portal transition from one coherent copy.
5. Input and operations flow back through bounded control channels and the action
   and pre-world mailboxes. The bridge
   calls client-owned paths for movement, heading, jump, object interaction,
   magic and combat, chat, item/container/vendor operations, Give/Drop, and
   character advancement. It does not manufacture gameplay packets or
   optimistically mutate authoritative state.

The contract is `shared/include/ac_bridge_protocol.h` -- fixed-width, explicitly
packed, size-asserted, ABI-identical across the 32/64-bit boundary. Changing it
means bumping `AC_BRIDGE_PROTOCOL_VERSION` and rechecking every consumer.

## UE domain ownership

`UAcBridgeSubsystem` is a composition root and frame pump, not the feature
monolith (ADR 0010). Its `Domains.Add(...)` registration list in
`AcBridgeSubsystem.cpp` is the dependency and tick-order contract: runtime content
caches and the asset library, presentation frame and pre-world, object mirror and
character presentation, effects, world streaming, camera, weather, environment and
surface response, biome dressing, water, audio, lighting, overlay, Original View,
cursor, markers, the UI model and window manager, the gameplay UI domains, map, and
the teleport gate. Add behavior to its owning domain (or introduce a new ordered
domain); do not add another feature loop to the subsystem tick.

## Asset pipeline ("SyncMap" analog)

The client's models, textures and landblocks live in the player's `.dat` files.
`datpipe/` (with its own DAT reader) exports them into runtime corpora, which setup
assembles into the player's Local content set; UE builds each object's mesh, textures
and rig on demand, keyed by its AC `setup_id` and data ids. Authored providers can
replace a family per rendition (Classic, Restored, Remastered). This is the equivalent
of Oblivion Remastered's `SyncMap.ini` (FormID -> UE asset). Details:
[asset-pipeline.md](asset-pipeline.md).

## Engine fork relationship

The UE5 source lives in the project-exclusive fork
[lack435/UnrealEngine](https://github.com/lack435/UnrealEngine), which
**may be modified** when a project plugin can't reach what's needed. It is *not*
vendored into this repo (100+ GB): `engine/` is a gitignored local clone of the
fork, provisioned per machine. The `ue/` `.uproject` targets that engine.
Prefer implementing UE-side bridge code as a **project plugin**; touch the engine
fork only when necessary, and record every such change in the fork.
