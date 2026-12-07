# Weather and sky state offsets (2015 retail client)

Offsets, layouts, and function behavior for the non-ASLR `acclient.exe`, used by
`bridge/src/object_walk_environment.cpp` and `weather_capture.cpp` (weather and the realized
sky array) and the UE sky layers (`AcLightingControllerMoons.cpp`, `AcSkyStars.cpp`).

## Current RegionDesc and selected day group

| Item | RVA / offset | Notes |
|---|---:|---|
| current `CRegionDesc*` global | `0x44247C` | VA `0x84247C` |
| `CRegionDesc.sky_info` | `+0x50` | `CRegionDesc_CalcDayGroup` and `GetLighting` |
| `SkyDesc.present_day_group` | `+0x00` | constructor and `SkyDesc_GetLighting` |
| `SkyDesc.day_groups.m_data` | `+0x18` | `SkyDesc_GetLighting` |
| `SkyDesc.day_groups.m_size` | `+0x1C` | SmartArray layout |
| `SkyDesc.day_groups.m_num` | `+0x20` | `SkyDesc_CalcPresentDayGroup` |

Dereth has 20 day groups; indices map to the deterministic `datpipe export-weather`
profiles (e.g. group 12 is `Cloudy`). The bridge accepts the semantic Dereth
profile only when `m_num == 20` and the selected index is below that count; any
other layout publishes weather INVALID.

### What recomputes the day group

`GameSky::UseTime` (VA `0x508010`) calls `CRegionDesc::CalcDayGroup` (VA `0x4FF420`) at the
top of every frame, which calls `SkyDesc::CalcPresentDayGroup` (VA `0x501990`, RVA
`0x101990`; thiscall, no stack args, a leaf apart from `floor`) on the current region's
`sky_info`, before `CRegionDesc::GetSky` reads the group. The group is a hash of three
`CGameTime` ints (`+0x64 * +0x10 + +0x68`, i.e. the absolute day), scaled into
`[0, m_num)`, so it is fixed for a game day and rewritten every frame: a plain write to
`present_day_group` is overwritten before `GetSky` sees it.

The v137 weather pin (`bridge/src/client_weather.cpp`) hooks `CalcPresentDayGroup`: the
original runs, then a pinned group replaces its result when the sky has 20 groups. Prologue
`51 A1 C8 E9 8E 00 85 C0 56 57 8B F1` (`push ecx; mov eax,[0x8EE9C8]; ...`). Live-verified
2026-10-09: ~200 calls/s on the main thread only; a pinned 12 dropped the rain PhysicsScript
rows (`0x33000428` / `0x3300042C` / `0x33000453`) from the realized array within a frame,
and releasing the pin restored them and the client's own group.

## Weather effects gate

| Item | RVA | Notes |
|---|---:|---|
| weather-enabled byte | `0x41DBF9` | VA `0x81DBF9` |
| `SmartBox::EnableWeather` | `0x051E10` | VA `0x451E10`; stores `param_2 != 0` to the byte |

Do not invoke `SmartBox::EnableWeather` from the bridge: it is a member-call path,
and an incorrect cdecl prototype places the wrong value on the stack. The bridge
only reads the validated byte.

Retail `GameSky` uses this gate for sky objects carrying property bit `0x4`. The
player option `DisableMostWeatherEffects` is bit `0x10000`; it drives this gate
but does not disable the ordinary sky.

## Bridge contract

The bridge publishes the selected day-group index, the weather gate, and a stable
epoch that increments when the group, gate, or realized rain state changes. The
normalized profile values keep the capability classification emitted by
`weather_profiles.json`, with kind/intensity narrowed by the realized retail sky;
retail texture, particle, setup, and sound DIDs do not cross shared memory.

The selected group is storm *capability*, not continuous precipitation. Retail
calls `CRegionDesc::GetSky` (RVA `0x0FF4B0`) each frame and writes a 44-byte
`CelestialPosition` array to the active `GameSky` (`GameSky::UseTime` uses the
`0x2c` stride):

| Offset | Field | Notes |
|---:|---|---|
| `+0x00` | `gfx_id` (u32) | `0x01..` GfxObj for celestials |
| `+0x04` | `pes_id` (u32) | `0x33..` PhysicsScript, set on cloud/weather rows only |
| `+0x08` | float | heading-ish angle (0 for most; `270` on the slot-0 sky dome, its keyframe `rotate_deg`) |
| `+0x0C` | float | rotate / sky-arc angle -- the celestial's position along its arc |
| `+0x10` | float | `TexVelocityX` (cloud/rain layers) |
| `+0x14` | float | `TexVelocityY` |
| `+0x18` | float | 0 in all observed rows |
| `+0x1C` | float | `Transparent` (`-1` opaque, `[0,99)` translucent, `100` hidden) |
| `+0x20` | float | `Luminosity` |
| `+0x24` | float | `MaxBright` |
| `+0x28` | `properties` (u32) | weather gate bit `0x4` |

`+0x1C..+0x24` are the dat `SkyObjectReplace` record's adjacent `Transparent`,
`Luminosity`, `MaxBright` fields, in that order: the group-0 keyframe for
`object_index 0` (`{Transparent -1, Luminosity 11, MaxBright 11}` in
`export-sky-objects`) reads `+0x1C=-1`, `+0x20=11`, `+0x24=11` live. `+0x1C` is
`Transparent`, not `+0x20`.

| Item | RVA / offset | Notes |
|---|---:|---|
| active `LScape*` global | `0x4456F0` | VA `0x8456F0`; the `LScape::UseTime` receiver |
| `LScape.sky` | `+0x20` | the `GameSky::UseTime` receiver |
| `GameSky.sky_obj_pos` | `+0x00` | SmartArray `{data, m_size, m_num}` of `CelestialPosition` |

`GameSky::UseTime` calls `CPhysicsObj::SetTranslucency(transparent * 0.01)` only
when `transparent >= 0`; the DAT sentinel `-1` leaves the object's default opaque
state intact, and `100` is fully transparent. The bridge treats exactly `-1`, or a
finite value in `[0, 99)`, as materially visible.

Every storm-capable Dereth group (3, 7, 9, and 15-19) has the same five rain GFX
sources (`datpipe export-weather`): `0x01004C42`, `0x01004C44`, `0x02000588`,
`0x02000589`, and `0x02000BA6`; a raining sky carries some of them with property
bit `0x4` in the realized array.

The bridge reads the realized array during its end-of-frame gather (no retail
hook). A malformed array fails closed on the first sample. A transient missing
array for an unchanged group/gate preserves the last coherent rain state, avoiding
a false dry/rain epoch pair during a portal transition.

## Celestial bodies: the sun, the two moons and the stars

Auberean has two moons: `Rez'arel` (reddish) and `Alb'arel` (light). Both are
authored `SkyObject`s in the same `RegionDesc` (`0x13000000`)
`SkyInfo.DayGroups[].SkyObjects[]` list as the weather objects.
`datpipe export-sky-objects` (read-only) dumps the full celestial cast to
`sky_objects.json`. The celestial bodies are the non-weather (`Properties & 0x4 ==
0`) sky objects. The sun and moons are the three that sweep an elevation angle
(`BeginAngle != EndAngle`). The non-swept rest are, per group:

- slot 0: a sky-colour dome, `0x010015EE` / `F0` / `F1` / `F2` (by group);
- slot 1: the single star layer `0x010015EF` (below);
- a cloud layer with scrolling UVs and properties `0x2`: `0x010015B6` or one of
  `0x01004C35`-`0x01004C3A`;
- the Setup `0x02000714` with PhysicsScript `0x330007DB` (not published).

At most six non-weather rows are realized at once (dawn overlap: dome, stars, both
moons, cloud layer, sun).

| Body | GfxObj | Surface(s) | Texture(s) | Day window | Notes |
|---|---|---|---|---|---|
| Sun | `0x01001348` | `0x080000D1` | `0x0600388D` | 0.16 .. 0.94 | additive disc, daytime |
| Rez'arel (reddish) | `0x01001F67` | `0x080000D2` | `0x06003894` | 0.04 .. 0.21 | 256px INDEX16 clip-map disc; warm cratered red/gold |
| Alb'arel (light) | `0x01001F6A` | `0x080000D6`, `0x080000D7` | `0x06003898` + `0x06003899` | 0.00 .. 0.23 | paler green-gold disc (INDEX16 clip-map) + 128px additive glow layer |

These `DefaultGFXObjectId`s are exactly the `gfx_id`s the client writes into the
`CelestialPosition` array, so the bridge publishes each body keyed by them
(`AcCelestialBody`: `gfx_id` + arc angle `+0x0C` + `Transparent` `+0x1C`). The array
is **time-of-day filtered**: a body outside its window is not in it at all (by day
the sun and no moons; at night both moons and no sun). Both moons are opaque at
night (`Transparent = -1`). Cloud rows carry `TexVelocityX/Y` (e.g. `0.02, -1.7`)
and `pes_id`.

Arc sweep across each window (`BeginAngle .. EndAngle`, degrees; identical in
every day group). The arc is linear in the client day fraction across the window;
live samples sit within ~1-2 deg of that line:

| Body | Day window | Arc sweep | Live check |
|---|---|---|---|
| Sun | 0.16 .. 0.94 | -23 .. 203 | -- (not in the live array at night) |
| Rez'arel | 0.04 .. 0.21 | -20 .. 190 | phase 0.0625 -> 7.8 deg predicted, 8.8-10.4 sampled |
| Alb'arel | 0.00 .. 0.23 | -20 .. 190 | phase 0.0625 -> 37.1 deg predicted, 38.0-39.0 sampled |

The day fraction the sky uses is `GameTime.present_time_of_day` (`GameTime +0x48`,
the float `GameSky_UseTime` (VA `0x508010`) passes to `CRegionDesc_GetSky`). The
`CGameTime*` global is RVA `0x4EE9C8` (the one `client_lighting_phase.cpp` drives;
`dayLength` at `+0x0C` reads 7620 s). Live-verified 2026-09-28: `+0x48` read
0.06250 right after `set_client_lighting_phase 0.0625`. Since protocol v103 the
bridge publishes it as `AcSky.day_fraction` (flag `AC_SKY_DAY_FRACTION_VALID`), and
the Remastered sky turns once per game day from it (issue #1832). The
`SkyDesc_GetSky` body was not recovered statically, so the linear arc is inferred
from the keyframes and samples, not read from code. `AcLightingControllerMoons.cpp`
still recovers the fraction from a visible moon's arc through these keyframes and
continues the sun's line under the world (from 203 deg at 0.94 to -23 + 360 deg at
1.16).

**Disc placement.** `GameSky_UseTime` (VA `0x508010`, RVA `0x108010`) ->
`GameSky_CalcFrame` (VA `0x5079E0`, RVA `0x1079E0`): `Frame_set_heading(heading)`,
then `Frame_grotate(axis (0, -arc_rad, 0))`. The disc sits at its GfxObj
`SortCenter`, which lies in the AC horizontal plane (east `sx`, north `sy`, up 0),
so the AC-space direction is `(sx*cos(arc), sy, sx*sin(arc))`; convert AC to UE by
mirroring Y. The sun's SortCenter is `(1050, 0, 0)`, so it rises due east at arc 0.

### The star layer

`0x010015EF` is the only star object, slot 1 of every day group (Sunny, Clear,
Cloudy and Rainy alike); overcast nights cover it with the cloud layer listed after
it rather than removing it. It has no weather flag, no PhysicsScript, no sweep and no
rotation, so the stars keep a fixed orientation all night. Its GfxObj is a bottomless
half-box (`datpipe export 0x010015EF`): four walls from the horizon to 1050.8 plus a
lid, +/-1050.8 across, 10 triangles, one surface `0x0800004D` (`Base1Image | Alpha`)
on texture `0x060037DA`, 128x128 A8R8G8B8 with alpha 255 everywhere: 294 white/grey
pinpoints (108 single pixels) on black. The UVs tile it 4.2x across each face and 2.1x
up each wall, with seams between faces. Retail therefore draws an opaque black box
with dots; `AcSkyStars.cpp` draws it additively over the shared physical sky.

The fade is authored `Transparent` keyframes, the same in every group
(`Luminosity` and `MaxBright` stay 0):

| Day fraction | `Transparent` | Stars |
|---|---:|---|
| 0.00 - 0.16 | 0 | fully visible |
| 0.21 | 70 | fading out |
| 0.27 - 0.84 | 100 | hidden |
| 0.90 | 30 | fading in |
| 0.96 - 1.00 | 0 | fully visible |

`re/tools/frida/ac_celestial_probe.js` walks the live array (active `LScape*`
`0x4456F0` -> `.sky` `+0x20` -> `sky_obj_pos` at `+0x00`, stride 44 bytes); use
`set_client_lighting_phase 0.0625` to get a night sample.
