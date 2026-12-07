# Chorizite RE reference

Reverse-engineering facts for the original 32-bit `acclient.exe`, distilled from the
open-source **[Chorizite](https://github.com/Chorizite/Chorizite)** project (MIT).
Chorizite is an AC plugin framework whose `Chorizite.NativeClientBootstrapper` carries
auto-generated C# bindings over the retail client: struct layouts, function addresses
with calling conventions + demangled signatures, globals, and game enums.

**These notes exist so you never have to open the Chorizite source.** Upstream (if
you do need it): https://github.com/Chorizite/Chorizite. We ship none of their code -- only extracted facts
(addresses, layouts, names), which are RE observations of a third-party binary.

> This is a *secondary* reference. Our own **live-verified** offsets/globals in
> [`re/offsets/`](../offsets/) are the source of truth where they overlap; Chorizite
> fills in everything we haven't independently verified. When the two disagree, trust
> `re/offsets/` and note the conflict.

---

## (!) The one rule that matters: which address is real

Chorizite binding lines look like:

```csharp
public void SetMotion(UInt32 motion, bool fOn) =>
  ((delegate* unmanaged[Thiscall]<ref ACCmdInterp, UInt32, bool, void>)0x0058C140)(ref this, motion, fOn);
  // .text:0058C140 ; void __thiscall ACCmdInterp::SetMotion(ACCmdInterp *this, unsigned int motion, bool fOn) ?SetMotion@ACCmdInterp@@IAEXK_N@Z
```

- **The operative address is the `delegate*` cast value** (`0x0058C140` above). This is the
  one Chorizite actually calls, verified against the **same 2015 build we target**.
- **The trailing `.text:` / `.data:` comment address is from a *different* analysis database and
  is frequently shifted** (by varying amounts -- `0x1000`, `0xA0`, `0xE30`, ...). **Never use the
  comment as an address.** Use it only for the **demangled C++ signature** and the **mangled name**.
- **`0xDEADBEEF`** as the cast value means **unverified** -- Chorizite couldn't pin a single
  address (often multiple candidates). Treat such functions as "name + signature known, address
  unknown -- must be located before use." Many `CameraSet::*` controls are like this.

Worked proof of the rule (delegate vs. comment vs. our live value):

| Symbol | delegate (real) | `.text:` comment | our live `re/offsets` | verdict |
|---|---|---|---|---|
| `ACCmdInterp::SetMotion` | `0x0058C140` | `0058C140` | RVA `0x18C140` [x] | all agree |
| `ACCmdInterp::DoJump` | `0x0058BFF0` | `0058B1C0` [no] | -- | trust delegate |
| `SmartBox::smartbox` (global) | `0x0083DA58` | `.data:0083CA58` [no] | RVA `0x43DA58` [x] | trust delegate |

The `symbols/entrypoints.tsv` table (below) was generated from Chorizite's `enum_Entrypoint`,
whose values are the **operative** addresses -- it agrees with the delegate casts and is the
fastest way to look an address up.

## Address convention

`acclient.exe` has **no ASLR** (fixed image base `0x400000`), so module-relative RVAs are stable.

```
VA (what Chorizite writes) = 0x400000 + RVA
RVA (what our code uses)   = VA - 0x400000
```

Every note gives both. Our bridge/RE code uses RVAs (e.g. `re/offsets/`, `object_walk.cpp`).

## Build identity

Chorizite targets the **2015-06-12 retail `acclient.exe`** -- the same binary the bridge injects.
Confirmed by independent cross-checks: `SetMotion` VA `0x58C140` (= our RVA `0x18C140`),
`CObjectMaint` global RVA `0x442adc`, `SmartBox::smartbox` global RVA `0x43DA58`, and struct
field orders matching our `acclient.pdb` cvdump dump (`CObjectMaint.object_table@132`,
`CPhysicsObj.part_array@16 / m_position@72 / m_scale@276`, `CPlayerSystem.playerID@488`). Addresses
here are directly usable, but **spot-verify live before trusting one in a hot path** -- the bindings
are machine-generated and a minority of entries are wrong or `0xDEADBEEF`.

---

## Symbol tables (`symbols/`)

Generated verbatim from Chorizite's address enums (deterministic, complete). TSV: `name<TAB>VA<TAB>RVA`.

| File | Rows | What it is |
|---|--:|---|
| [`symbols/entrypoints.tsv`](symbols/entrypoints.tsv) | 18,817 | **Function entry points** -- the full symbol table (name -> address). Your primary address lookup. |
| [`symbols/jumps.tsv`](symbols/jumps.tsv) | 528 | JMP-thunk targets. |
| [`symbols/callsites.tsv`](symbols/callsites.tsv) | 30,173 | Individual `CALL` instruction sites (Chorizite's call-site-patch hook targets). Name = callee; address = the call site. |

Look up an address:

```bash
grep -i setmotion re/chorizite/symbols/entrypoints.tsv
# ACCmdInterp__SetMotion	0x0058C140	0x18C140
```

(Regenerate with [`symbols/gen_symbols.py`](symbols/gen_symbols.py) if the clone updates -- it reads a local Chorizite clone (`CHORIZITE_DIR`) and rewrites the TSVs next to itself.)

---

## Subsystem notes

| Note | Covers |
|---|---|
| [core-types.md](core-types.md) | Position, Frame, Vector3, Quaternion, Plane, BBox, property-value types -- the primitives everything builds on |
| [containers.md](containers.md) | HashBase/LongHash (the `CObjectMaint` object table), List, SmartArray, PStringBase |
| [physics-objects.md](physics-objects.md) | **CPhysicsObj, CObjectMaint**, AFrame, part-array/setup chain, physics & animation state -- the read-path core |
| [smartbox-camera.md](smartbox-camera.md) | **SmartBox** (viewer/camera source), CameraManager, CameraSet controls |
| [portal-space-render.md](portal-space-render.md) | **How portal space renders** -- the teleport wormhole is a `CreatureMode`/viewport UI scene, not the world path (ADR 0012 P2); dumped tunnel mesh + swirl textures |
| [movement.md](movement.md) | **ACCmdInterp** (SetMotion, DoJump), MotionTableManager, MovementManager -- the input-write-back core |
| [input.md](input.md) | Native client input handlers, action callbacks, key/mouse processing |
| [player-client.md](player-client.md) | CPlayerSystem, ClientMain/Client, CM (client manager) |
| [net.md](net.md) | NetBlob, packet/message dispatch, connection objects |
| [db-dat.md](db-dat.md) | DAT/database access -- Setup/GfxObj/Surface/texture/cell loading (asset pipeline) |
| [render.md](render.md) | Client render device wrappers, draw calls, render state |
| [weenie-properties.md](weenie-properties.md) | ACCWeenieObject, the STypeInt/Bool/Float/... property system, attribute/skill tables |
| [inventory-trade.md](inventory-trade.md) | Inventory, trade, vendor |
| [magic-combat.md](magic-combat.md) | Spell system, combat system |
| [social.md](social.md) | Fellowship, allegiance hierarchy, chat interface |
| [chargen.md](chargen.md) | Character generation / select |
| [ui.md](ui.md) | Keystone legacy UI: UIElement ids, UIRegion hierarchy, UI flow (future native-UE-UI phase) |
| [enums.md](enums.md) | Game enums (UIElement_ID and gameplay/type enums) |
| [hooking-infra.md](hooking-infra.md) | **Technique**: Chorizite's call-site/vtable patching, signature scanning, and which functions each `Hooks/*` file hooks (contrast with our MinHook inline EndScene hook) |

## Relationship to `re/offsets/`

| `re/offsets/` (ours, live-verified) | Chorizite notes (broader, secondary) |
|---|---|
| [globals.md](../offsets/globals.md) -- verified singleton RVAs | `symbols/entrypoints.tsv` globals + per-note Globals tables |
| [struct-layouts.md](../offsets/struct-layouts.md) -- cvdump offsets (cryptic type ids) | per-note struct tables with **readable C++ types** |
| [client-functions.md](../offsets/client-functions.md) -- the handful we call | `symbols/entrypoints.tsv` (18k functions) + per-note function tables |
| [bridge-hot-path.md](../offsets/bridge-hot-path.md) -- verified hot-path chain | physics-objects.md / movement.md / smartbox-camera.md |

The cvdump struct dump and Chorizite agree on field order; Chorizite supplies the human-readable
type names cvdump reduced to numeric type-ids, plus the function addresses cvdump never had.
