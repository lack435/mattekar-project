# Radar

The retail `gmRadarUI` object is the semantic radar source
(`bridge/src/radar_capture.cpp`). It owns a live list of radar-eligible objects and
caches the client-resolved color and relationship shape for each. The hosted client
keeps this list current even when its window is hidden and the retail radar draw
path is not running. VAs below assume the fixed `0x400000` image base; the bridge
uses RVAs.

Publish this state; do not infer contacts from mirrored object flags. Apply the
client's visual-range test and call the client's own player-space conversion on the
render thread. Before that call, mirror retail `DrawObjects`: reacquire the contact
physics object by iid through `CObjectMaint::GetObjectA`, then require a non-null
cell and nonzero Position cell id. If validation fails, publish radar INVALID; never
manufacture contacts.

## Bootstrap and lifetime

There is no known `gmRadarUI*` global, and hooking `DrawObjects` is not a reliable
bootstrap (it does not fire in the hidden hosted client while the list keeps
updating). Bootstrap with an exact writable-heap scan for the three final vtable
pointers installed by the constructor, then strict layout validation:

| Field | Object offset | Expected value |
|---|---:|---:|
| primary vtable | `0x000` | VA `0x7BED30`, RVA `0x3BED30` |
| `gmNoticeHandler` vtable | `0x5F8` | VA `0x7BEA88`, RVA `0x3BEA88` |
| `QualityChangeHandler` vtable | `0x5FC` | VA `0x7BEA7C`, RVA `0x3BEA7C` |
| radar range | `0x600` | finite, 25 indoors or 75 outdoors |
| radar info array | `0x604` | readable `SmartArray<RadarInfo>` |

The scan finds exactly one object; its address is per-process. Scan at
injection/reinjection, cache only a validated pointer, revalidate the full
signature and array before every capture, and discard/rescan on failure.
Destruction frees the radar array before replacing the secondary vtables; capture
runs on the same render thread as the UI, so it cannot interleave inside that
window, and the next capture sees the changed notice-handler vtable and rejects the
stale object. Hot reload and UI recreation are therefore independent of constructor
timing.

`gmRadarUI` is 1664 bytes (`0x680`):

```text
+0x600 float                  m_fRadarRange
+0x604 RadarInfo*             m_aRadarInfos.m_data
+0x608 uint32                 m_aRadarInfos.m_sizeAndDeallocate
+0x60C uint32                 m_aRadarInfos.m_num
+0x610 uint32                 m_iidObjectUnderMouse
+0x614 float                  m_fPlayerHeading
+0x618 float[2]               m_vecCenterPoint
+0x620 int32                  m_nRadarRadius
```

The high bit of `m_sizeAndDeallocate` is the ownership bit; the remaining bits
encode capacity (e.g. `0x80000020` for 29 entries).

## Contact layout and membership

`RadarInfo` is 24 bytes:

```text
+0x00 ACCWeenieObject*        object
+0x04 float[4]                resolved RGBA
+0x14 int32                   RadarBlipShape
```

The client populates the list on radar initialization/object creation, removes
entries on deletion, and refreshes cached look when relevant qualities change.
`ACCWeenieObject::InqShowableOnRadar` (VA `0x58D080`, RVA `0x18D080`) requires a
non-null physics object and accepts radar behaviors 2, 3, and 4:

| Value | Retail name | Membership |
|---:|---|---|
| 0 | Undef | hidden |
| 1 | ShowNever | hidden |
| 2 | ShowMovement | shown |
| 3 | ShowAttacking | shown |
| 4 | ShowAlways | shown |

Despite the names, this build does no local moving/attacking-state test: values 2
and 3 pass directly. Keep the raw behavior for diagnostics but trust list
membership.

`ACCWeenieObject` (size `0x150`) fields:

```text
+0x008 uint32                 iid
+0x094 CPhysicsObj*           _phys_obj
+0x100 uint32                 pwd._bitfield
+0x104 uint32                 pwd._blip_color
+0x108 int32                  pwd._radar_enum
```

The color in `RadarInfo` is already semantic RGBA; the raw `_blip_color` alone is
insufficient (raw 0 resolves to purple, orange, or cyan for different objects).
Publish the cached RGBA without recreating the color rules in UE.

Shape values and precedence (`gmRadarUI::GetBlipShape`):

| Value | Shape | Semantic use |
|---:|---|---|
| 2 | box | allegiance member |
| 3 | X | PK or PKLite threat |
| 4 | plus | default |
| 5 | triangle | fellowship leader |
| 6 | inverted triangle | fellowship member |

Fellowship wins over allegiance, which wins over threat, which wins over the
default. The allegiance test compares matching nonzero monarch IDs and returns
2 immediately (VA `0x4D8838`). The following threat branches return 3 (VA
`0x4D886E`) when both the contact and player are PK, or both PKLite. A contact
with both relationships therefore has a box, with the PK or PKLite colour
resolved separately. Shape 7 (X-box) is supported by `DrawBlip` and the wire
enum. The 2015 `GetBlipShape` classifier does not emit it.

## Nameplate roster (protocol v128, #2340)

The bridge's nameplate roster (`bridge/src/nameplate_capture.cpp`) reaches past the radar's
circle using the world walk's own object table. Live-verified 2026-10-03 (Holtburg and Glenden
Wood, +Rethree) with
[`re/tools/frida/nameplate_relation_probe.js`](../tools/frida/nameplate_relation_probe.js), on
the render thread:

| Function | RVA | Prologue (first bytes) | Notes |
|---|---|---|---|
| `ClientCombatSystem::GetCombatSystem` | `0x16B210` | `a1 6c 16 87 00 c3` | `cdecl`; `mov eax,[0x87166c]; ret` |
| `ClientCombatSystem::ObjectIsAttackable` | `0x16B340` | `8b 4c 24 04 85 c9 74 17 a1 58 da 83 00 85 c0 74` | `thiscall bool(this, iid)`, both exits `ret 4`; `this` is unused; returns true for iid 0 and for the player's own iid |
| `ACCWeenieObject::IsPlayer` | `0x18D6C0` | `8b 81 00 01 00 00 c1 e8 03 83 e0 01 c3` | `mov eax,[ecx+0x100]; shr 3; and 1` -- the bridge reads `pwd._bitfield` bit 3 directly |
| `SmartBox::convert_to_player_space` | `0x052DE0` | `8b 89 f8 00 00 00 83 ec 18 85 c9 74 12 8b 44 24` | the distance; also the radar's conversion |
| `ACCWeenieObject::GetObjectName` | `0x18F510` | see "World-object names" in ui-semantic-events.md | `(0, 0)` display name |

- Classes seen: a spawned Drudge Skulker, a Pumpkin Buffer, a Cow and The Chicken are
  attackable; every vendor and town NPC is neither; the Life Stone, Bind Stone and portals are
  not creatures. Forges, Bottle and Exploration Marker are creature-typed with radar behavior 0
  (`InqShowableOnRadar` false), so the roster drops them. The PLAYER class was not observable
  (no second player on the server); `IsPlayer` agreed with the bitfield on every object.
- Stable: 10 samples a second apart, 30 tracked iids, no iid changed class.
- How far the client keeps creatures is ACE's choice: outdoors an object up to four landcells
  (24 m each) away is kept, so everything within ~96 m is loaded and objects to ~110-120 m often
  are; a drudge 5 landcells away (~118 m) was dropped. Farthest creature seen: 110.1 m.

## Coordinates, range, and rendering

### Player coordinate readout

- `CPlayerSystem::InqPlayerCoords` is VA `0x560E00`, RVA `0x160E00`,
  `bool __thiscall(CPlayerSystem*, double* east_west, double* north_south)`
  ([world-map.md](world-map.md) has the landcell quantization).
- `PlayerModule::CoordinatesOnRadar` is VA `0x5D40C0`, RVA `0x1D40C0`,
  `bool __thiscall(PlayerModule*)`; the `PlayerModule` base is at
  `CPlayerSystem + 0x34`, and the option is bit `0x00400000`.
- Retail formats north/south first, then east/west, as `%.1f%s, %.1f%s`; positive
  values use `N`/`E`, negative `S`/`W`, magnitudes absolute.

Both are called on the same render thread as the radar capture, under the SEH
boundary.

`SmartBox::convert_to_player_space` (VA `0x452DE0`, RVA `0x052DE0`) takes the
contact `CPhysicsObj*` and writes relative XYZ via `Position::localtolocal` (VA
`0x452830`, RVA `0x052830`), so landblock and EnvCell transforms are handled. Call
it only on the `EndScene` render thread, never from a worker/publisher thread.

Retail reacquires contact physics through `CObjectMaint::GetObjectA` (VA
`0x508890`, RVA `0x108890`) from the global `CObjectMaint*` at RVA `0x442ADC`. Live
heading comes from `CPhysicsObj::get_heading` (VA `0x512010`, RVA `0x112010`) on
`SmartBox.player`'s physics object.

The list includes eligible loaded objects outside the displayed circle (list
membership is not display membership). Apply the same strict test as
`DrawObjects`:

```text
relative_x^2 + relative_y^2 < (range - 1.0)^2
```

`gmRadarUI::DrawObjects` (VA `0x4D9FE0`, RVA `0x0D9FE0`) maps to the screen with
two x87 `ftol2` conversions:

```text
scale   = radius / range
pixel_x = ftol2(center_x + relative_x * scale)
pixel_y = ftol2(center_y - relative_y * scale)
```

Positive player-space X is screen-right and positive Y is screen-up. UE need not
reproduce retail pixel quantization (its radar is DPI-scaled) but must preserve the
axes and heading-up orientation. `m_fPlayerHeading` is in **degrees**
(`UpdateCompassTokens` multiplies `get_heading` by pi/180 before `sin`/`cos`). The
cached UI field depends on retail `UseTime` and may be stale while the hosted UI is
hidden, so the bridge reads the live player physics heading and publishes
`heading_degrees`.

The client passes alpha 1.0 when `abs(relative_z) < 5.0` and 0.65 otherwise.
Selection is the contact iid equal to the selected-iid global at RVA `0x471E54`.
Hover chooses the nearest contact at a squared distance of 36 pixels or less.
`gmRadarUI::DrawObjects` (VA `0x4D9FE0`) calls `GetObjectNameWide(2, 0)` for
that contact. `gmRadarUI::DrawBlip` is VA `0x4D9690`, RVA `0x0D9690`.

`ClientUISystem::GetUISystem` (VA `0x564D30`) loads its singleton from RVA
`0x471354`. In a generated client, the environment handler
(`CPlayerSystem::Handle_Admin_Environs`, VA `0x55EB40`) set the byte at
`ClientUISystem+0x41` to 1 for black fog (mode 6) and cleared it for normal
fog (mode 5) or no fog (mode 0). The bridge reads the byte as a radar flag and
retains the underlying list of contacts.

Capacity: the protocol holds 512 contacts, publishes loaded and displayed counts,
and marks truncation explicitly. A deliberately dense spawn reached 83 sources / 77
displayed without truncation; no natural retail maximum is known.

## Input contract

- Left-click and right-click on a contact both select it; double-click adds nothing.
- Clicking empty radar consumes the click and leaves selection unchanged.
- Middle, Mouse 4, and Mouse 5 do nothing.
- All pointer presses inside the radar bounds are consumed so they cannot reach
  world selection, mouse-look, or Decal.

Mattekar routes contact selection through `UAcUiModel::Select` and uses larger
DPI-scaled hit targets (a modern presentation over retail semantics).

## Probe

`re/tools/frida/radar_probe.js` (via `run_frida_probe`) performs the validated heap
bootstrap, resolves `EndScene` at run time, samples client-relative coordinates on
the render thread, reports strict-range visibility and projection inputs, and
unloads cleanly. Aggregates cover up to 1024 entries; per-contact detail is capped
at 128. It never hardcodes a system `d3d9.dll` RVA.
