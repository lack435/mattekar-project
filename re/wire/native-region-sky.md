# Native region sky

The native world frame publishes the realized sky (`AcSky`) from the installed
`client_portal.dat` region record `0x13000000`, using the same calendar, day group
and keyframe interval as [native region lighting](native-region-lighting.md).
Retail realizes these rows in `CRegionDesc::GetSky` (`0x4FF4B0`), which calls the
day-group row sampler at `0x502A10` once per frame from `GameSky::UseTime`. The
sampler writes one 44-byte row per sky object of the active day group, in sky-object
order, into the array the retail bridge reads (`bridge/src/weather_capture.h`,
`AcClientCelestialPosition`).

## Rows

A sky object (36 bytes, [layout](native-region-lighting.md#fog-and-moving-cloud-schedule))
has a begin and end time, a begin and end angle, a texture velocity, a default
GfxObj, a default PhysicsScript and properties. For each object at phase `p`:

- **Window.** The object is in its window when `begin == end` or
  `begin < p < end`. In the window the row's GfxObj is the default GfxObj;
  outside it the GfxObj is the null sentinel 0. The PhysicsScript, properties,
  texture velocity and arc are written either way.
- **Arc.** `begin angle` when the two times are equal, else
  `begin angle + (end angle - begin angle) * (p - begin) / (end - begin)`, in
  degrees.
- **Heading, transparency, luminosity, maximum brightness.** Heading starts at
  0. The other three start at -1.
- **Current key.** The sampler takes the keyframe interval (last key at or before
  `p`, wrapping at phase 1) and walks the current key's replacements. A
  replacement whose object index is this slot substitutes its GfxObj when that is
  nonzero, even outside the window, and sets the heading to its rotation when the
  rotation is nonzero.
- **Next key.** It then searches the next key's replacements for the same slot.
  With a match, transparency interpolates between the two keys' values when both
  are at least 0. Luminosity and maximum brightness each interpolate when both
  are greater than 0. All three use the interval's fraction and are stored as
  float32. Without a match, or when the condition fails, the value stays -1.

## Publication

`AcSky.bodies` keeps the retail bridge's filter and order: rows with a nonzero
GfxObj, no PhysicsScript and the weather bit (`0x4`) clear, with finite heading,
arc and transparency, at most `AC_BRIDGE_MAX_CELESTIAL_BODIES`. Each body
publishes the GfxObj, heading, arc (`arc_angle`) and transparency. `AC_SKY_VALID`
is set whenever the region loaded and the clock gives a day group and phase.
`sky_epoch` increments, skipping 0, when the order-independent signature
`sum(gfx_id * 2654435761)` over the visible bodies changes, where visible means a
transparency of -1 or in `[0, 99)`. The previous epoch is kept across a frame
without a sample. Enclosed cells publish the same cast; the Remastered consumers
suppress it indoors.

## Comparison

Hold a day group and phase on retail with `set_client_weather` and
`set_client_lighting_phase`. Read the retail `AcSky` with `read_weather`, then
compare it with the native sample at the same group and phase: body ids, order,
arc, heading and transparency. Use a daylight phase, a moon rise (phase 0.04 to
0.06, Rez'arel's window opening) and a dark night.

## Original View backdrop

On the native backend Original View builds its clear-sky backdrop
(`AcOriginalViewSky`) from the same rows. The retail bridge reads the realized
array (`bridge/src/weather_capture.cpp`, `ReadOriginalViewSky`):

- **Dome.** Row 0, when its GfxObj is a `0x01` id and properties bits `0x1` and
  `0x4` are clear. The bridge also skips the dome while a client byte at
  `0x4427A9` is set; the native backend has no such state and keeps the dome.
- **Moving cloud.** The first row whose properties have `0x2` in the low three
  bits, whose GfxObj is a `0x01` id, whose transparency is below 100 and whose
  texture velocity is nonzero.
- **Cloud UV.** Retail scrolls each sky object's texture per physics tick: an
  offset at or above 1 first loses 1, then gains `rate * elapsed seconds`
  ([outdoor rendering](original-view-rendering.md)). The phase depends on when
  the object was created, so it is not reproducible across sessions. The native
  scroll starts at 0 when the cloud GfxObj changes and advances with the
  synchronized clock's elapsed seconds, skipping steps over one second.
- **Sky particles.** See below.

## Sky particles

Retail realizes a physics object for each sky row. Its before-landscape pass
(`ReadOriginalViewSky`) collects the particles of every realized object whose
properties have bits `0x1` and `0x4` clear. Region `0x13000000` has one such
scripted row in every day group: Setup `0x02000714`, always in window
(begin equal to end), whose default script `0x330007DB` starts emitters
`0x32000455` to `0x32000457`. The row's script field holds that same script.
The other scripted rows (lightning and rain Setups `0x02000588`, `0x02000589`,
`0x02000BA6`) carry properties `0xD` and belong to the after-landscape pass
described below.

The native backend selects, from the sampled rows, each row that is in window
(nonzero GfxId) and whose GfxId is a Setup with a default script in the installed
particle program catalog. The row index is its slot. Each such row runs that
script on the same static program the placed world fixtures use, turned by the
row's heading and arc. Ordinary sky roots stand at the camera landblock's
origin, as the dome does. Retail measured the Shoushi emitter children at
(0, 0, 250) m in the held landblock. Weather roots and their draw pass follow
the rules below.

Each program runs as an examination: retail's sky pass refreshes the roots'
viewer distances and draws them wherever the viewer stands, so no cell or
distance gate applies, and there is no airborne wind. It is never presented in
the UE scene. Original View draws the before-landscape roots after the dome and
cloud, in slot order, through the world particles' facing and degrade policy,
with meshes from the installed sky archive. A row that leaves its window or
changes Setup retires its program. Leaving the emulated scene, or the retail
backend, clears them all.

Retail does not show this row's cards between login and the first rebuild of the sky objects. A
card takes its cell id from the sky cell when it is emitted (`0x5118D0`, called by `0x51DB40`), and
`GameSky::UpdatePosition` (`0x507830`) has not given that cell its id yet at login, so the cards
keep cell 0 and the view check culls them. A teleport, or a day group whose rows stand in another
order, makes the objects again with the current cell, and all nine cards draw. Traced on the live
client. Native always draws them: a comparison shot of the sky needs a teleport first.

## Weather and after-landscape particles

`GameSky::MakeObject` (`0x507940`) assigns a row to the after-sky cell when
property `0x1` is set, otherwise to the before-sky cell. A row with weather bit
`0x4` is not created while `SmartBox_EnableWeather` is false. Native uses
`AC_WEATHER_ENABLED` for that same gate, including Character option 4. Non-weather
roots remain present when the option disables weather.

`GameSky::UpdatePosition` (`0x507830`) places weather roots at the viewer's
position, rather than the block origin. When `0x4` is set and `0x8` is clear,
the root height is -120 metres. The shipped rain/lightning rows have `0x8` set
and retain the viewer height. Heading and arc still come from the sampled row.
`GameSky::UseTime` (`0x508010`) also applies nonnegative row transparency as a
percentage. Native retains the running program while a row is fully transparent
and multiplies its emitted cards' opacity by the sampled visible fraction.

`LScape::draw` (`0x506D90`) draws sky pass 0, then the landscape blocks, then
sky pass 1. `GameSky::Draw` (`0x507A50`) draws pass 1 only when weather is
enabled and the player is outside. Each pass uses full sky ambient, depth
comparison Always, no depth writes and no ordinary scene fog. The server's
fog is the exception ([admin-environs.md](admin-environs.md)). The outdoor
deferred-alpha flush in `SmartBox::RenderNormalMode` (`0x453B40`) follows the
landscape, including its second sky pass. Native preserves this insertion order
inside its existing deferred queues; after-landscape cards are not moved into
the before-landscape sky pass. They do not appear through an indoor viewer's
outdoor portal windows.

The Original View sky archive includes the particle meshes reached by both
passes' default scripts and sampled replacement Setups, including degrade
meshes and their retail particle textures. The shared particle program catalog
already carries every scripted Setup; no new player-side generation step is
required.

Weather also has scrolling GfxObj layers: the sampled rainy day group contains
`0x01004C42` before landscape and `0x01004C44` after it. These use the same
weather gate, viewer-relative root and scheduled opacity as the scripted rows.
Their texture offsets follow the ordinary per-object scroll rule above. They
belong in the existing sky archive as ordinary bound meshes and textures. The
sampled translucency replaces the authored surface value while retaining its
blend mode: the rain surface `0x080000C5` is additive over a black texture, not
the moving clouds' source-alpha blend.
