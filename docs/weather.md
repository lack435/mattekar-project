# Weather

Weather is a presentation-only mirror of client-authored state. ADR 0015 defines the
architecture and ADR 0016 the surface response; `re/offsets/weather.md` records the
client evidence.

## Runtime flow

1. acclient selects a `SkyDesc.present_day_group` and owns the weather-enabled gate.
2. acbridge publishes the validated semantic `AcWeather` tail.
3. `UAcAssetLibrary` resolves that index through generated `weather_profiles.json`; the
   live bridge kind/intensity then gates the profile's active precipitation.
4. `UAcWeatherDomain` blends volumetric clouds and fog, publishes a small lighting
   overlay, and presents bounded player-relative continuous Niagara precipitation,
   shelter attenuation, and lightning. Weather **audio** (rain and thunder) is rendered by
   `UAcAudioDomain` on the Weather bus (ADR 0025): the weather domain exposes the rain seam
   and shelter and schedules thunder through a bounded trigger queue. The recordings are
   in `ue/SourceArt/Mattekar/Audio/Weather` (see "Weather audio" below).
5. `UAcSurfaceResponseDomain` consumes the weather seam to drive durable wetness, shared
   rain impacts, and the absolute-world terrain snow-accumulation window.
6. `UAcLightingController` composes the weather overlay after the authoritative
   day/night baseline in the same frame; weather never writes lighting components
   directly.
7. `UAcWorldStreamer` supplies the nearest terrain type. Ice, Snow and BlueIce select
   local snow; Yellow Sand selects dust; Volcano1/2 select ash.

Global weather and local terrain climate are separate. Portal storms are not part of
ambient weather.

Generate profiles with:

```text
dotnet run --project datpipe -- export-weather --dat dat --out datpipe/out
```

`tools/rendition/cookless_content_pack_v1.py` runs that step in the shared editor/player
DAT export graph, plus `export-coverage --all` for the ACCV v3 world-wide roof SDF/height
data used by terrain and non-terrain surface response. Centered coverage exports are only
for local iteration; nightly and packaged builds never depend on a harvested region.

## Precipitation

The four stateless precipitation-family Niagara systems regenerate in a running editor
with `ue/Tools/create_weather_niagara.py` (an idempotent script over the project-owned
C++ generator; the assets contain no retail content). Rain uses fast velocity-aligned
streaks, snow slow turbulent flakes, dust sparse lateral sheets, and ash dark drifting
flakes. Sprites are Unlit but emissive-boosted and divided by eye adaptation, so they
hold constant on-screen brightness under auto-exposure. Rain has its own responsive-AA
material and wider, shorter streaks for stable TSR coverage. Rain, snow and ash spawn as
one infinite-duration loop (LoopBehavior Once + Infinite duration), which the engine runs
as one coalesced GPU spawn info -- a finite looping duration overflows the eight-slot
stateless limit when the field resets during fast travel. Dust uses two-second loops to
refresh wind-bound spawn rates; its five-second maximum lifetime keeps live generations
below that limit.

Rain also owns the committed `NS_AcWeatherRainCollision` classic CPU system: a bounded
pool launches one visible streak toward each pre-traced `WeatherBlocker` landing, and each
flight publishes the material ring at its derived landing time, so drops and rings
correspond. Those streaks are shorter, wider and lower-alpha than the area field so they
do not become subpixel trails at steep camera angles (asset-authored values, not a
contract). New starts are sampled inside an inset ground projection of the follow-camera
frustum, then stay fixed in world space. The stateless family supplies cheap dense area
rain and smooth A/B recycling but no impact events.

Wet terrain and object runoff use interpolated world normals for slope and downhill
gates. Do not use screen-space `ddx`/`ddy` normal reconstruction there: it exposes moving
triangle-edge networks under steep cameras and TSR. Authored terrain collection masks are
the primary gate; a wider fallback slope band compensates for smooth vertex normals. Roof
runoff uses an object-anchored geometric tangent frame: projected gravity gives the
downhill axis on each flat roof face, and deterministic per-lane variation keeps a roof
from reading as parallel bands. Character wetness uses per-material mapping (porous cloth
darkens more; metal carries stronger specular response).

Snow: a renderer-synthesized global snowfall rate drives a fixed-step, absolute-world
accumulation window. Snow settles per texel only where the streamed terrain climate and
baked roof coverage permit it; terrain samples the buffer with rebase-stable coordinates,
and teleports outside the window clear and re-anchor it. Ultra adds wind-shaped vertical
depth through a separate masked snow shell, persistent animated-foot and client-authored
creature tracks, camera-only snow collision, and coverage-aware snow on upward-facing
non-terrain surfaces. Its local 3x3-landblock buffer resolves at 0.20 m/texel and
updates every frame only while snow is active, then goes dormant after melt and
compaction; dense shell sections exist only inside that window.

Intensity and quality use one to three independently activated continuous layers plus
bounded player-relative volume scaling. Active components stay at fixed world anchors, so
camera turns cannot move them. Each logical layer owns an A/B component pair: after
meaningful travel it warms a fresh component to full at the new anchor (per-system
WarmupTime) and cross-fades `LayerOpacity` 0->1 while the retiring one fades 1->0, so
density is conserved with no gap or pulse. A new recenter waits until the previous
retiring twin has faded out; the retiring component keeps its particles falling
(InactiveResponse Complete). Teleports and world-origin rebases hard-clear both slots.

Rain binds `User.RainVelocity` to Weather's smoothed prevailing wind plus the shared
foliage gust field: downward 2400 cm/s, a 1200 cm/s lateral baseline at strength 1 that
varies with gusts. The broad field's material reconstructs each drop's launch
position/time, samples the local gust, and adjusts its path and streak angle (this relies
on a fixed 0.6 s lifetime and zero drag). Salient CPU drops sample at launch and freeze
that velocity for their flights and landings. A rain-aligned depth view handles
broad-field roof shelter; its four neighboring depth samples are compared before
blending, so roof/background interpolation cannot invent a sloped blocker at an eave.
Dust (two heights, wind-scaled 120 particles/s at full strength) and ash (240
particles/s) follow prevailing wind and travelling gusts, with lifetime and depth fades.
Terrain puddle fill uses covered hydration (independent of visible sheen), needs a
collection area and a low slope, and broad downhill runoff carries finer animated
normal detail within 50 m, fading at 130-170 m.

## Shelter and occlusion

Imported terrain, buildings, statics and EnvCell geometry block the project
`WeatherBlocker` trace channel with complex collision. Shelter samples a 3x3 grid over a
3 m x 3 m player footprint at 5/10/15 Hz for Low/High/Ultra, blends inward over 0.15 s
and outward over 0.5 s, and falls back to complex Visibility traces (with a one-time
warning) if the channel is unavailable. Any confirmed roof suppresses the listener's
exterior audio and flash exposure.

Visual occlusion is per-particle: a 96x96 orthographic scene-depth capture from above a
snapped 48 m square (recentered after 6 m of travel) lets the Niagara sprite material
reject pixels below the local rendered roof. Awnings and interiors stay dry while
exterior weather stays visible through openings, even for architecture whose roof has
missing, one-sided, or unsuitable query collision.

## Weather audio

`UAcWeatherAudioRenderer` (owned by `UAcAudioDomain`, on the Weather bus) plays prepared
recordings from `ue/SourceArt/Mattekar/Audio/Weather`. A packaged build reads the staged copy in
`Content/Mattekar/Audio/Weather`. They load on the thread pool at world start. A missing or
invalid bank logs a warning and leaves weather silent, and it never holds back audio readiness.

- **Rain bed:** one open-air light-rain loop. Retail rain is always the 0.95 storm profile, but
  a gentle bed tires the ear less over long sessions. Its volume follows the rain seam (about
  0.3 at 0.95), and shelter low-passes it from 20 kHz down to 1.4 kHz, which is how "under a
  roof" is produced. A source recording with a roof or surface in it would sound sheltered
  everywhere.
- **Thunder:** rare and exciting rather than constant (listener direction). Each strike is
  shaped deterministically from its (epoch, seq) (`AcWeatherAudio::ShapeThunder`):
  - 67.5% are too far away to hear: a flash only.
  - 25% are a faint, dull rumble: a far take at 0.10-0.22 volume, low-passed to 0.9-1.8 kHz.
  - 7.5% are the real thing. A bolt under 750 m plays a near take (a crack), a farther one a
    far take (a roll). Volume is 0.48 at the nearest bolt, falling to 0.45x of that at
    1400 m, and an air-absorption low-pass sweeps from 16 kHz to 2.5 kHz.
  - Takes run 11-16 s, so rolls do not pile up at the 8-22 s storm cadence. Reduced flashes
    make thunder quieter, and shelter caps the low-pass the same way it caps the rain bed's.

Retail plays its own rain and thunder from the storm-sky PhysicsScripts (rain Wave
`0x0A00038B` every 2.8 s, thunder `0x0A0004D0`-`D2`). In Remastered those client dispatches are
mode-scoped (ADR 0025 section 10, `AcWeatherAudio::IsReplacedRetailWeather`), so weather is
never voiced twice; Original View still replays them.

The originals and the preparation recipe live in the art repository
(`scripts/audio/prepare_weather_audio.py`, `manifests/audio/weather-sources.json`). Its
`--promote` writes this folder's WAVs, `manifest.json`, `provenance.json` and `CREDITS.md`.

## Player settings

`UMattekarPlayerSettings` persists these in `MattekarUser.ini`; `UAcWeatherUserSettings`
is the typed weather-domain adapter with Blueprint getters/setters:

- Weather Effects: Off, Low, High, Ultra
- Reduce Lightning Flashes: Off, On

Off keeps the ordinary sky and visibility lighting and disables precipitation, local
climate particles, lightning, and weather audio. Reduced flashes use one short,
luminance-clamped pulse and keep delayed thunder.

## Clouds

Cloud travel integrates Weather's smoothed prevailing XY wind: 400 m/s at full strength
(heavy storm), on a quadratic curve (49 m/s at strength 0.35). Storm coverage is a
smoothed 0.45 visible-coverage reduction weighted by storm rain, on top of the normal
`ac.CloudCoverage -0.3` bias. The stock cloud material's shared placement offset moves
layout and detail together (independent noise drift disabled); integrated displacement
avoids heading-change jumps and compensates world-origin changes. Cloud motion does not
sample the faster local foliage/rain gusts.

Biome foliage and the temperate conifer consume the same Wetness history with ACCV roof
exposure: bark absorbs more light and leaves get restrained wet highlights on upward
faces, with the dry shading and normal/motion graphs preserved.

### Sky character

The client's day groups carry only four cloud coverages (Sunny 0.2, Clear 0.35, Cloudy
0.7, Rainy 0.9) and drive nothing else, so `AcSkyCharacter.h` adds two slow signals from
the client's game clock (real-time rate; the same moment shows the same sky across
restarts, travel and machines):

- **Coverage drift** (sums of sines, 22 min to 1 h 52 periods,
  `ac.weather.SkyDriftAmplitude`, 0.5) on non-precipitating groups (a forced clear/cloudy
  state still drifts; forced rain/storm does not). The clouding side adds up to the
  amplitude; the clearing side lerps every group toward one clear-sky coverage (-0.2
  authored, -0.5 after the bias), so any dry day can reach an empty sky. The raw sum is
  saturated (x1.5, clamped) so each end holds for real stretches (at least an hour of
  each per day).
- **Cloud type** (1 h 07 and 2 h 12 periods, `ac.weather.SkyTypeAmount`) moves the field
  between low broken cumulus (density 0.012, erosion 1.0, layers 3 km + 12 km) and a high
  thin sheet (0.004, 0.6, 7 km + 8 km); the stock look (0.008, 0.8, 5 km + 10 km) is the
  midpoint. The type fades out with rain intensity, and the cloud top stays within the
  15 km moon-sprite budget.

Both ride the ordinary transition smoothing. `ac.weather.ResetOverrides` restores the
defaults. To sweep the clouds by eye use `ac.LightingMenu`: its "Sun, sky and ambient"
section has the amplitudes, and "Test overrides" has the forces and "Sweep clouds", which
walks drift and type through their range (the client-clock phase override does not move
the game clock the clouds read). Unticking
or closing the menu hands both forces back to the clock.

### Sky rendering traps

- UE's `Is Sky` material flag disables the full-screen SkyAtmosphere pass. Moon sprites
  therefore sit beyond the cloud layer (`ac.MoonSkyDistanceCm`, 200 km) with per-pixel
  "Apply Cloud Fogging".
- That path gets the clouds' fog glow only with
  `r.VolumetricCloud.ApplyFogLate.CloudOnTranslucent=1` (`DefaultEngine.ini`). Without it
  the cloud buffer translucency samples has no height fog, so a moon behind dense cloud draws
  as a black disc against the lit cloud around it (#1964). Test it with
  `ac.MoonEmissiveBoost 0`: a correct disc vanishes into the cloud.
- A `CaptureViewport` pose override renders without the sky.
- The editor reads the accepted Local set, not `ue/Content/AcAssets`, so a re-exported
  corpus needs a Local reconcile before it shows.

## Developer CVars

| CVar | Purpose |
|---|---|
| `ac.weather.Enabled` | Master presentation gate |
| `ac.weather.Quality` | `-1` player setting, then `0..3` Off..Ultra |
| `ac.weather.ReduceFlashes` | `-1` player setting, `0` full, `1` reduced |
| `ac.weather.Precipitation` | Toggle Niagara precipitation |
| `ac.weather.Lightning` | Toggle lightning and thunder sequencing |
| `ac.weather.Audio` | Toggle rain and thunder audio |
| `ac.weather.TransitionSeconds` | Cloud/fog transition smoothing |
| `ac.weather.SkyDriftAmplitude` | Sky character coverage drift on non-precipitating groups (`0.5` default; `0` = authored only) |
| `ac.weather.SkyTypeAmount` | Sky character: `0..1` how far the cloud type departs from the stock look; faded out by rain (`1` default; `0` = stock clouds) |
| `ac.weather.ForceSkyCharacter` | Test only: `-1` game clock, else `0..1` cloud type (`0` low broken cumulus, `1` high thin sheet) |
| `ac.weather.ForceSkyDrift` | Test only: `-2` game clock, else `-1..1` coverage drift (scaled by `SkyDriftAmplitude`) |
| `ac.weather.FogDensityScale` | Weather fog density multiplier |
| `ac.weather.RainFogDensity`, `OvercastFogDensity` | Weather fog density floors at full rain intensity / full cloud cover (`0` off) |
| `ac.weather.WeatherFogBrightness` | Weather fog inscattering as a multiple of the client fog color (`1`) |
| `ac.weather.FogHeightFalloff` | Weather fog height falloff (`0.15`; lower fills the air) |
| `ac.weather.DayFogDensity`, `DayFogStartM`, `DayFogBrightness` | Day haze anchor: density (`0.015`; `0` off), clear distance (`700` m), inscattering x fog color (`1`) |
| `ac.weather.NightFogDensity`, `NightFogStartM` | Night haze anchor: density (`0.1`; `0` off), clear distance (`500` m) |
| `ac.weather.NightMistBrightness`, `NightMistTintR/G/B` | Night haze glow in the mist tint (`0` absorbs to black; tint defaults to the moonlight tint) |
| `ac.weather.NightFogAlbedo` | Volumetric fog albedo at night (`0.3`, `1` by day), so night rain and overcast fog absorbs rather than glowing over distant trees and roofs (#5352) |
| `ac.weather.CloudShadowOnSun`, `CloudShadowOnMoon` | Share of the weather's cloud shadow taken off the sun by day and the moon at night (`1` = all, `0` = none); applied after the weather's easing, so a change shows at once |
| `ac.weather.ExposureScale`, `ExposureScaleNight`, `GradeScale`, `GradeScaleNight` | Multipliers on the weather's exposure offset and color grade weight, by day and at night (`1`) |
| `ac.weather.HazeHeightFalloff` | Day/night haze height falloff (`0.25`; `0.001` is uniform, higher settles into valleys) |
| `ac.weather.HorizonFill` | `1` (default) fills the view below the horizon past the streamed ground (see Fog); `0` shows the atmosphere's planet ground |
| `ac.weather.FogFollowPlayer`, `FogHeightOffsetM` | `1` (default) anchors the fog height to the player's feet plus the offset (`40` m); `0` world zero |
| `ac.weather.FogForwardScatter` | Volumetric fog scattering anisotropy (`0.4`; `0.2` engine default, higher concentrates the light toward the sun) |
| `ac.weather.ForcePrecipitation` | Test only: `-1` authored, `0` none, `1` rain, `2` snow, `3` dust, `4` ash |
| `ac.weather.ForceState` | Complete test state: `-1` authored, `0` clear, `1` cloudy, `2` rain, `3` storm |
| `ac.weather.ForceIntensity` | Test only: `-1` authored or `0..1` intensity |
| `ac.weather.ForceWindHeading` | Test only: `-1` authored; otherwise travel direction in UE XY degrees (`0 = +X`, `90 = +Y`), not a FROM bearing |
| `ac.weather.ForceWindStrength` | Test only: `-1` authored or `0..1` normalized strength (`0.35` light breeze, `0.9` windy day, `1` heavy storm); not metres/sec |
| `ac.weather.DebugWind` | Log the resolved vector and target strength once per second |
| `ac.weather.ForceLightning` | Test only: set `0->1` for one event, then `0` to re-arm |
| `ac.weather.CaptureNextLightning` | Test only: capture the next full or reduced lightning frame under `Saved/Screenshots` |
| `ac.weather.CaptureMotionFrames` | Test only: capture 16 in-process frames at 4 Hz |
| `ac.weather.DebugShelter` | Draw the 3x3 rays/hits and log coverage, smoothing, collision path, and exposure |
| `ac.weather.surface.Enabled` | Master surface-response gate; `0` keeps surfaces at the dry baseline |
| `ac.weather.surface.ForceWetness` | Test only: `-1` authored or `0..1` durable surface wetness |
| `ac.weather.surface.ForceSnow` | Test only: `-1` authored or `0..1` global snowfall rate; spatial gates stay authored |
| `ac.weather.surface.ForceSnowClimate` | Test only: `-1` authored or `0..1` world snow-climate gate; road and shelter gates stay authored |
| `ac.weather.surface.DebugResponse` | Diagnostic: `0` off, `1` identity, `2` wet gate, `3` snow gate, terrain-only `4` puddle affinity, `5` collection, `6` slope, `7` final puddle, `8` terrain/building runoff |
| `ac.weather.surface.DebugOpenObjects` | Diagnostic: ignore baked roof coverage on non-terrain wrappers |
| `ac.weather.surface.WetPresentationScale` | Wet-material calibration: `0` dry, `1` authored, `2` strong A/B, clamped to `0..3` |
| `ac.weather.surface.ResetSnowHistory` | Destructive reset of accumulated snow history |
| `ac.weather.ResetOverrides` | Clear the console's value on every weather and surface CVar, handing each back to its authored default (or a project setting or the player's night mode), keeping snow history |
| `ac.weather.TestRain` | Apply the Ultra/high-contrast rain test bundle and clear snow history |
| `ac.weather.TestSnow` | Apply the Ultra snow test bundle and clear snow history; opens world climate while road and shelter gates remain |
| `ac.terrain.InspectSlope` | Trace terrain under the cursor (camera centre fallback) and log the source triangle, height, slope, collection, and runoff diagnostics |

`ac.Clouds` and `ac.CloudCoverage` remain available; coverage is a developer bias on the
selected client profile. The test presets first restore the complete authored-default
table, then apply their overrides, so no diagnostic or prior force leaks between checks.

### Forcing the client's weather

`ac.weather.ForceState` changes only Mattekar's presentation: the client keeps its own sky,
so retail's storm-sky objects and their PhysicsScripts (rain Wave `0x0A00038B` every 2.8 s,
thunder `0x0A0004D0`-`D2`) never run. To put the client itself into a weather, pin its day
group through the bridge (protocol v137 `SET_WEATHER_DAY_GROUP`):

- MCP: `set_client_weather(kind="clear"|"cloudy"|"rain")` (groups 0, 12, 3) or
  `set_client_weather(day_group=N)` for any of the 20; `restore=true` releases it.
- Editor: `ac.LightingMenu` -> "Client weather override (via bridge)": Clear / Cloudy /
  Rain / Restore. Closing the menu restores it, as it does the clock.

`read_weather` then reports the pinned group with a new `weather_epoch`, and Mattekar's
weather follows it like any client-chosen day. A storm-capable group rains only at the
times of day its sky authors rain rows; combine with `set_client_lighting_phase` when the
current hour is dry. The pin survives teleports and holds until restore or a bridge eject,
which releases it. How the bridge holds it: `re/offsets/weather.md`.

## Surface-response seam

ADR 0016 consumes the domain's smoothed rain intensity and wind without changing weather
authority, plus `GetSnowfallRate()`, the renderer-owned global accumulation driver;
per-texel terrain climate and roof coverage still decide where snow settles. Terrain and
non-terrain wetness, puddles, drop-aligned ripples, water response, runoff, snow
accumulation, snow height and tracks, material-aware response, foliage/scenery coverage,
and persisted snow/track history are implemented. Dynamic-occluder shelter is out of
scope.

## Fog

One Weather-owned exponential height fog carries two layers. The **weather layer** is the
client-authored fog (density 27 / fog_far, `FogDensityScale`), floored by `RainFogDensity` x
rain intensity and `OvercastFogDensity` x cloud cover, lit by the client fog color x
`WeatherFogBrightness`. The **haze layer** blends a day and a night anchor by the lighting
night blend; it applies only where it exceeds the weather layer and starts at its clear
distance. Both layers are normally cut off just past the horizon ring around the farthest ground,
the far terrain included (`AcGroundWindow::SkyFogCutoffCm`: about 3.8-9.2 km by Landscape tier), so
the sky and moons stay clear while every visible ridge stays fogged. The clouds stay clear because
they take no height fog at all (`r.VolumetricCloud.HeightFog=0`, an engine fork switch, #4719), not
because of the cutoff, so high ground no longer fogs the cloud base (#4723); cutting the weather layer
off at fog_far instead left ridges beyond it sharp behind fogged foreground. A fog_far past
2.5 km (the volcanic atmosphere's 3 km) keeps its own farther cutoff, and snow-storm, dust and
ash haze use no cutoff so they cover the sky too. Night haze with
`NightMistBrightness` 0 absorbs distant land to black; above 0 it glows in the mist tint as
moonlit mist. The rain/overcast floors and the mist default off.

The fog's height anchor follows the player (40 m above their feet by default). At the old
world-zero anchor the weather layer's 0.15 falloff thinned it to almost nothing on high
ground, which is why client weather fog barely showed in most of the world.
All fog controls are in `ac.LightingMenu` ("Fog and weather").

**God rays.** The near 60 m of fog is volumetric, and the lighting controller lights it with
the shadowed geometry sun only (`ac.GodRayScatter`); the unshadowed atmosphere sun is held out
(`ac.GodRayAtmosphereScatter` `0`), since its in-scatter filled every tree and roof shadow back
in. Forward scattering (`ac.weather.FogForwardScatter`) makes the sunlit air glow on the sun
side. Distinct beams need hazy air: in clear weather the effect is a cleaner near view plus a
warm sun-side glow. Two things were tried and dropped: the engine's screen-space light-shaft
bloom drew a blocky square around the sun disc, and a longer volumetric range (100-200 m)
turned blocky around trees and pulled the far haze in as a veil, because volumetric fog
ignores the haze's clear distance. These knobs sit in `ac.LightingMenu` under "Bloom, god rays
and depth of field".

**Far terrain and horizon fill.** The streamed ground window ends ~1.7-2.4 km out at its corners
(the Landscape quality sets its radius, `AcGroundWindow`). Past it `UAcFarTerrainDomain` draws
coarse ground from the authored heights out to the Landscape tier's far radius (12-32 landblocks,
#4719): eight triangles a landblock in the terrain types' toned flat colours (`M_AcFarTerrain`,
`ac.FarTerrain.Albedo` / `Saturation`), with no objects, shadows or Lumen; `ac.FarTerrain 0` turns
it off. From the window's edge to its own far edge it fades toward the horizon sky and loses colour
(`ac.FarTerrain.Haze` / `HazeDesaturation`, 0.5 each), so the coarse ground reads as distance
rather than low detail whatever the depth of field settings. Past the far terrain a view down a valley would show the SkyAtmosphere's own planet ground:
near-black in every weather. `UAcHorizonFill` keeps an open ring on the view about 178 m past the
farthest ground, from eye level 800 m down (outside every drawn landblock, inside the fog cutoff).
`M_AcHorizonFill` draws the atmosphere's luminance just above the horizon in each compass
direction, so the fog and haze cover the ring like the distant ground. It is translucent at
full opacity, not opaque: an opaque edge left a dark line at the horizon where the
reduced-resolution volumetric clouds reconstruct against scene depth. `ac.weather.HorizonFill 0`
turns it off for comparison.
