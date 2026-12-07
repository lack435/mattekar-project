# ObjDesc: character customization + equipped armor

Per-character visuals come from the server-sent **ObjDesc**; the bridge reads the
*applied* result directly off the part walk (`bridge/src/object_walk.cpp`), so no
hook re-fire is needed for objects already in view:

- **skin tone / hair / face color** = palette swaps (`PaletteID` + `SubPalettes`)
- **equipped armor / clothing / chargen body variants** = part (mesh) swaps + their
  textures (`AnimPartChanges` + `TextureChanges`), produced by the ClothingTable per
  worn item
- **runtime texture retints** (shop signs, dyes) = `TextureChanges`

## ObjDesc structure (ground truth: ACE.Entity/ObjDesc.cs)

```
ObjDesc {
  uint32 PaletteID;                       // base palette (0x04) for the whole object
  PropertiesPalette   SubPalettes[];       // { SubPaletteId(0x04), Offset, NumColors } -- recolor ranges
  PropertiesTextureMap TextureChanges[];   // { PartIndex, OldTexture(0x05), NewTexture(0x05) }
  PropertiesAnimPart   AnimPartChanges[];  // { Index (part slot), AnimationId == GfxObj 0x01 DID } -- the mesh swap
}
```

Armor rendering = apply `AnimPartChanges` (swap part slot i's GfxObj) THEN
`TextureChanges`/`SubPalettes` on the swapped parts; `ClothingTable.BuildObjDesc`
assembles exactly this from a worn item's ClothingBase for the wearer's body type
and palette.

## Client functions (VA = 0x400000 + RVA)

| Function | VA | Notes |
|---|---|---|
| `CPhysicsObj::DoObjDescChanges(ObjDesc*)` | 0x510500 | apply an ObjDesc to a live object |
| `CPhysicsObj::DoObjDescChangesFromDefault(ObjDesc*)` | 0x510480 | apply over the default (login/spawn) |
| `CPartArray::DoObjDescChanges` | 0x519D40 | part-array level apply; thiscall (ecx = `CPartArray`, stack `ObjDesc*`), `CPartArray+4` = owner `CPhysicsObj`. Every world-object apply reaches it (creation and `SmartBox::UpdateVisualDesc` 0x451F80 -> `SetVisualDesc` -> from-default). Live-verified 2026-11-02 with `re/tools/frida/objdesc_apply_probe.js`: an equip applied for the player (owner id 0x50000034) with 34 part changes and 4 texture maps; the paper-doll copy applies the same with owner id 0. Hooked by `bridge/src/texmap_hook.cpp` to reset that object's captured remaps |
| `CPhysicsPart::InitObjDescChanges` | 0x50EE80 | per-part |
| `ClothingTable::BuildObjDesc const` | 0x5A89B0 | build ObjDesc from a worn ClothingTable |
| `ObjDesc::AddSubpalette` | 0x5ACA20 | builder |
| `ObjDesc::AddTextureMapChange` | 0x5ACAC0 | builder |
| `ObjDesc::AddAnimPartChange` | 0x5ACB30 | builder |
| `CPlayerSystem.player_objdesc` | field | the LOCAL player's current ObjDesc* |
| `SmartBox::HandleObjDescEvent` | 0x453380 | net event -> apply |
| `CPhysicsPart::SetTextureMap` | 0x50E900 | hooked by `bridge/src/texmap_hook.cpp` as a backstop |

`re/tools/frida/ac_objdesc_probe.py` hooks the builders and the apply;
`ac_partarray_probe.py` reads the composed part state. **Capture gotchas:** objects
already in view when an apply-hook probe attaches never re-fire the apply (clothed
NPCs must stream in after attach, or re-equip). Attach only after a FULL login:
attaching mid-login collides with `ac_login.py`'s Frida session and crashes the
client.

## Part layout

Object walk: see [bridge-hot-path.md](bridge-hot-path.md). `CPhysicsObj+16` =
`CPartArray`: `+84` setup, `+88` num_parts, `+92` parts (`CPhysicsPart**`). A
humanoid body setup (`0x0200004E`) has 34 parts.

`CPhysicsPart` (no vtable, `sizeof(Position) = 72`), reconciled from the Chorizite
field table (`re/chorizite/physics-objects.md`) and live anchors:

```
+0   CYpt (float)         +4..15  viewer_heading (Vector3)
+16  degrades             +20     deg_level        +24 deg_mode   +28 draw_state
+32  gfxobj (CGfxObj**, per-degrade array; index with deg_level)
+36..47 gfxobj_scale (Vector3)
+48..119  pos (Position, 72 bytes)
+120..191 draw_pos (Position)
+192 material   +196 surfaces   +200 original_palette_id
+204 curTranslucency +208 curDiffuse +212 curLuminosity +216 shiftPal
```

`draw_state` `NODRAW_DS = 1`; `curTranslucency` is the value a TransparentPart hook
ramps before the part is parked at NODRAW.

A weenie's steady translucency (`PropertyFloat.Translucency`) lives on the object too:
`CPhysicsObj+180 translucency`, `+184 translucencyOriginal` (struct-layouts.md). Live-verified
2026-10-24 with a Frida read (issue #3462): a wielded Hollow Bow (weenie 0.5) reads 0.5 at +180,
+184 and on every part's `curTranslucency`; the player and an opaque sword read 0. The bridge caps
the local player's rig at `+184`, which acclient's near-camera self-fade does not touch.

CGfxObj and CSetup are DBObj-derived (header: {vfptr, m_dataCategory, m_bLoaded,
m_timeStamp (double, 8-aligned), m_pNext, m_pLast, m_pMaintainer, m_numLinks,
m_DID}), so the DID sits after the header:

- **CGfxObj+40 = m_DID** (0x01 GfxObj DID); **+52 = num_surfaces**, **+56 = surfaces**
  (`CSurface**`, dat defaults).
- **CSetup+40 = m_DID**, **+56 = num_parts**, **+60 = parts** (u32 array of the setup's
  DEFAULT gfxobj DIDs per slot).

Read chain: `CPhysicsObj+16 -> CPartArray+92 -> parts[i] -> +32 gfxobj ->
[deg_level@+20] -> CGfxObj+40 = live part DID`. That slot is the client's distance LOD, not
the part's identity (#4601). The array holds one CGfxObj per band of the applied GfxObj's
degrade table: `CPhysicsPart+16 degrades` (GfxObjDegradeInfo: `+40 m_DID`, `+56 num_degrades`,
`+60 degrades`, GfxObjInfo stride 20 with `+0 gfxobj_id`, `+16 max_dist`), and the applied
GfxObj is the slot whose `CGfxObj+0xB0 m_didDegrade` equals that table's DID (a LOD mesh has
no table). Layouts from the acclient.pdb types; verified live 2026-11-22 by the bridge
publishing no LOD-of-default swap among 681 in Shoushi (bridge/src/part_identity.h).

## Part swaps (AnimPartChanges)

The bridge diffs each live part DID against the live CSetup default and publishes
only differing slots as `AcPartSwap` entries (~17 per humanoid, 0 for most objects).
The diff base is the same CSetup the client uses, so the emitted set IS the applied
AnimPartChange set. Even a "naked" player differs in all 17 body slots (0-16):
character creation itself applies AnimPartChanges (body/face variants). Slots 17-33
read `0x10001EC` on every humanoid (shared placeholder parts, no shiftPal). A slot
with no `AcPartSwap` renders UE's imported default part for that setup.

## Composed palette (SubPalettes)

The applied SubPalettes live on a per-character Palette CLONE at
**CPhysicsPart+216 (shiftPal)**, null on unrecolored parts. The clone is a normal
Palette (DBObj-derived) whose colors are already composed:

- **Palette+40 = m_DID** (the clone keeps the base 0x04 DID it derives from)
- **Palette+56 = num_colors** (skin base ramp = 2048)
- **Palette+64 = colors** (heap ARGB array, A high byte)

`original_palette_id` (+200) is the part's base 0x04 DID (e.g. `0x0400007E` on
humanoid parts 0-16, `0x04000DE7` on 17-33). The bridge dedups clones by pointer per
frame and publishes each distinct composed palette (`AcPalette`) plus (object, part)
refs (`AcPalShift`); one clone is shared across a character's ~17 skin parts.

Palette mechanics (ACE.DatLoader):

- **Palette (0x04)** = ARGB color list (skin base `0x0400007E` is a 2048-color ramp).
- **PaletteSet (0x0F)** = palettes indexed by character-creation HUE in [0,1]
  (`PalSet::GetPaletteID`: idx = floor((count - eps) * hue)).
- **SubPalette override** (`SubPalette.Unpack`): { SubID (0x04), Offset = stored_byte
  * 8, NumColors = stored_byte * 8 (0 -> 256*8) }. OVERWRITE NumColors entries of the
  target palette starting at Offset with SubID's colors. AC palettes are addressed in
  8-color blocks.
- `datpipe inspect-palette <0x04|0x0F> [+sub <0x04> <off> <num>]` decodes palettes and
  sets (with hue samples) and previews an overwrite, offline.

UE renders with a palette-LUT material, not per-character baked textures: body part
textures stay palette indices, and each character's composed palette becomes an
ARGB LUT the material indexes.

## Composed texture state (TextureChanges)

- **CPhysicsPart+196 = composed surfaces (`CSurface**`)** -- runtime CLONES when
  customized; a clone's DBObj m_DID (+40) reads 0 (resolved-handle hazard), BUT
- **CSurface+104 = current SurfaceTexture DID (0x05......)**, valid on clones AND dat
  surfaces. Diffing composed[s]+104 against default (`CGfxObj+56`)[s]+104 at the same
  index yields exactly the applied TextureChanges {old = dat OrigTextureId, new =
  current}.

The bridge synthesizes `AcTextureOverride` entries from this diff each frame and
merges them ahead of the `SetTextureMap` hook-captured set, so pre-injection
clothing/sign customizations publish without any re-fire.
