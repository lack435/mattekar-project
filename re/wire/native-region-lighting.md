# Native region lighting

The native world frame publishes the outdoor region's `AcLighting` from the
installed `client_portal.dat`, record `0x13000000` (version 3). The region
prefix contains land definitions and height samples, then `GameTime` and the
parts mask. Bit `0x10` enables `SkyDesc`. `GameTime` supplies the zero-time
offset, zero year, seconds per day, and days per year. The sky contains counted
day groups with counted 36-byte sky objects and 44-byte lighting keyframes;
each keyframe ends with a counted array of 24-byte object replacements.

## Clock and day group

`GameTime::CalcDayBegin` (`0x5A7510`) adds the region's zero-time offset to the
clock, divides by the day and year lengths, and starts numbering years at
the authored zero year. `GameTime::UseTime` (`0x5A7800`) expresses the elapsed
fraction of the current day. Use the native transport's synchronized clock
and the region calendar. A frame before the first valid clock sample has no
lighting snapshot.

`SkyDesc::CalcPresentDayGroup` (`0x501990`) combines the global `GameTime`'s
current year (`+0x64`), days per year (`+0x10`) and zero-based day of year
(`+0x68`) into `day = year * daysPerYear + dayOfYear`. It hashes that value
in unsigned 32-bit arithmetic as `day * 0x6A42FDB2 - 0x7541E9AE` and takes the
floor of `hash * groupCount / 2^32`. This chooses a group by array index. The
year there is absolute: `CalcDayBegin` adds the zero year to the year index.
The year length is exactly the day length times the days per year, so the value
is `zeroYear * daysPerYear + floor((t + zeroTime) / dayLength)`. That is what
the core's `FDatRegionLighting::FindDayPhase` hashes. Dereth's sky has 20 day
groups.

## Lighting sample

`SkyDesc::GetLighting` (`0x501600`) uses the same keyframe interval helper
as fog and cloud lighting (`0x501530`). The active key is the last one at or
before the phase, with the first interval used before the first key. The
last key wraps to the first at phase 1. Interpolate the directional intensity,
heading, pitch and ambient intensity. Interpolate RGB in its encoded byte
space. The live lighting routine has x87 precision control set to 53 bits.
Its channel expression stays in the x87 registers through the final
truncation (`0x5DF4C4`). Rounding that expression to float32 first can
advance a channel by one byte just before a keyframe. Heading and pitch are
in degrees.
The scaled direction is `intensity * (sin(heading) * cos(pitch),
cos(heading) * cos(pitch), sin(pitch))` in AC axes.

`LScape::UseTime` (`0x506387`) floors the authored ambient intensity at 0.2.
`LScape::SetDayLight` (`0x50602B`) adds 0.2 times the length of the scaled sun
direction for object ambient. `SmartBox::SetWorldAmbientLight` (`0x4530E0`)
multiplies the source RGB by that level. Publish the source color and level
as well as the final color, rounded to the nearest byte as the bridge does.
The indoor transition (`0x455BFF`) resets enclosed EnvCells to neutral white
at 0.2. On a fresh stock login in the enclosed dungeon, both held poses
(`0x019E0114`, `0x019E014D`) published a sun direction of (0, 0, -1),
white sun and ambient source (`0xFFFFFFFF`), and composed ambient
`0xFF333333`. After a visit outside, the stock frame at `0x019E0114`
retained the last outside sun direction (0.4189, 0, 0.0983) and color
`0xFFFFEA98` while restoring the same neutral ambient. It retained those
values as the clock advanced and across two indoor `/day` toggles. A stock
logoff to character select and re-entry to an enclosed cell also retained
the previously installed sun. The lighting state and ambient valid bits
were set on the settled frames.
Native keeps the last installed sun in the session's region lighting sampler.
A new session starts at the device default. The enclosure gate comes from the
movement cell's `SeenOutside` flag. Before movement resolves an EnvCell, treat
the published EnvCell pose as enclosed to keep the installed sun during
startup. An enclosed sample still advances the published clock,
weather and sky rows.
Remastered suppresses direct sun in enclosed cells.

Retail `/day` toggles the current day group's phase-0.5 lighting sample
(`0x5714C0`, noon sample at `0x505F66`). The clock and sky continue on the
live schedule. Both the retail and native clients use `PersistentAtDay`
(secondary PlayerModule option bit 0) and its normal deferred `0x01A1` save.
The command itself sends no immediate action. Native Original View and
Remastered consume the same lighting sample.

For comparisons at the actual schedule phase, hold the phase explicitly via
the bridge, which invokes the immediate `SetDayLight` route. Use the same day
group and phase when comparing the native sample with the retail frame.

## Fog and moving-cloud schedule

Original View samples its fog and moving-cloud light from the same `SkyDesc`
records. In the standard Dereth region it reads the published
`AcWeather.day_group_index` and `AcSky.day_fraction` on either backend, so the
sky agrees with the lighting and weather inputs even during a capture hold.
Native regions without a standard weather snapshot sample at
`AcLighting.game_time`. The retail bridge's `game_time` is the client's
`Timer::cur_time`, which follows the server's clock
([game-time](game-time.md)). Live, across a day boundary at game time
310252320 (day 44315 to 44316), the client's group went from 0 to 8 as
`FindDayPhase` predicted. Its fraction matched to six digits.

Development builds can hold native Dereth presentation with
`ac.Native.CaptureDayGroup` (0 to 19) and `ac.Native.CaptureDayPhase` (0 up to
1, exclusive). Both default to -1 for live sampling. Native uses the held
values through the same schedule for exterior lighting, weather, and sky rows.
The published game clock stays synchronized. Use -1 on each to restore live
sampling. The native controls are absent in Shipping.

The cloud offset continues to scroll with synchronized time. To compare sky
pixels at the same offset as a stock capture, use
`ac.Native.CaptureCloudOffset 0.25 -0.375` on native Original View. The offset
only affects the drawn cloud layer. Invoke `ac.Native.CaptureCloudOffset`
without arguments to resume the continuously accumulated scroll. Development
Original View status reports the drawn cloud model, UV offset and clock.

For a sweep that visits Shoushi before an enclosed dungeon, carry the outdoor
hold through the portal and release it after the destination finishes staging.
Stock entering torch cell `0x019E0114` with group 0 at phase 0.5625 retained
`0xFFFAD797` sunlight and direction (0.1335, 0, 0.7746) before and after the
hold release. Enclosed ambient was `0xFF333333` at level 0.2. Releasing the
controls while still outside can make the clients install different samples
before entry, since stock's release and regional lighting ticks are separate.
An indoor-only sweep starts with live controls and the existing device defaults.

A sky object (36 bytes): begin time, end time, begin angle, end angle, texture
velocity X and Y (floats), default GfxObj id, default PhysicsScript id,
properties (u32).

The 16 bytes after a keyframe's ambient color are its fog: near distance and far
distance in meters (floats), ARGB color (u32), and an enable word (i32, nonzero
enables). Interpolate near and far linearly. Original View interpolates each RGB
byte in float32 before truncating, as its earlier sampler did; whether retail's
fog keeps the x87 precision that lighting does is unverified. An interval where either end has fog disabled has no sample, and
the renderer keeps the fog it last drew.

A replacement (24 bytes): sky object index, GfxObj id (u32), then rotation,
transparency, luminosity and maximum brightness (floats). Luminosity and maximum
brightness are percentages.

The moving-cloud layer of a day group is the first sky object whose properties'
low three bits are `0x2`, whose texture velocity is nonzero, and whose default
GfxObj is a `0x01` id. Its schedule uses the keyframes that carry any
replacement. Each of those keyframes must replace that slot with GfxObj 0 or the
cloud's own GfxObj, with positive luminosity and maximum brightness. If any
keyframe breaks this, the group has no cloud schedule. Emissive light is
luminosity / 100 and diffuse light is maximum brightness / 100, interpolated
linearly. The interval rule is the lighting rule: the last key at or before the
phase, wrapping from the last key to the first at phase 1.

## Weather frame and day fraction

`CRegionDesc::GetSky` (`0x4FF4B0`) calls the region's sky sampler
(`0x502A10`). A sky object's default GfxObj is present when begin equals
end, or when the phase lies strictly between begin and end. Otherwise its
default GfxObj is absent. The current key can replace that GfxObj with a
nonzero ID even outside the default window. The sampler uses the same
keyframe interval as lighting. Transparency starts at -1. It is interpolated
as a percentage only when both keys replace the same slot and both
transparency values are nonnegative.

The native weather frame samples properties bit `0x4` on these slots.
It uses the same five visible rain GfxObj/Setup IDs and transparency
cutoff as the bridge's realized-sky reader. See
[weather offsets](../offsets/weather.md#bridge-contract). Both weather
producers use the Dereth profile only for a 20-group region and increment
the weather epoch when group, weather enablement or active rain changes.
The native gate is the inverse of player option index 4, the primary word's
`0x10000` bit. This is the option that drives the retail weather gate.

The native frame publishes its day fraction independently of celestial validity.
The fog values in `AcWeather` are the shared representative Remastered
profile. Original View samples the authored fog schedule above.

The schedule is regional indoors too. A fresh retail login into an enclosed
cell can have an empty realized GameSky array until it visits the landscape.
The native sampler still publishes the current regional state so windows,
exterior precipitation, and snow accumulation keep the same weather across
room transitions. The renderer applies its own enclosure and shelter rules.
