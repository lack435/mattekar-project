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
flakes. Sprites are Unlit: rain, snow and ash are emissive-boosted and divided by eye
adaptation so they hold constant on-screen brightness under auto-exposure, while dust
applies a display-referred filmic/sRGB curve divided by `View.PreExposure` for its
post-tonemap pass. Rain has its own responsive-AA material (`M_AcWeatherRainSprite`) and wider, shorter streaks
for stable TSR coverage. Snow uses `M_AcWeatherSnowSprite` (responsive AA plus translucent
velocity). Dust uses its own display-referred `M_AcWeatherDustSprite` in `MTP_AfterMotionBlur`
(`r.Translucency.AfterMotionBlur.Display=1`, depth-tested with `DepthFade` and composited after
TSR/DLSS/FSR and tonemap), so wide low-alpha sheets sweeping across the sky never corrupt
temporal upscaler history for clouds behind them (#8959). Rain, snow and ash spawn as
one infinite-duration loop (LoopBehavior Once + Infinite duration), which the engine runs
as one coalesced GPU spawn info -- a finite looping duration overflows the eight-slot
stateless limit when the field resets during fast travel. Every start of a layer takes a new Niagara
instance (`StartPrecipitationLayer`): a stopped one keeps its spawn, and the next start would add
another beside it (#9502). The amount that falls is the `SpawnRate` in the generator's `Specs`
table; splashes, wetness and sound follow the weather's intensity, not the particle count. A snow
rate change needs the inverse change to `SceneSnowCrowding`, or character select's snowfall
changes too. That holds its visible flakes to within a few percent, not exactly, because each flake
fades over a fixed band of density. Dust uses two-second loops to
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
and teleports outside the window clear and re-anchor it. Ultra adds persistent
animated-foot and client-authored creature tracks and coverage-aware snow on upward-facing
non-terrain surfaces. Its local 3x3-landblock buffer resolves at 0.20 m/texel and
updates every frame only while snow is active, then goes dormant after melt and
compaction. There is no vertical snow surface: the old Ultra snow shell hid buried ground
cover and drew a seam at the window edge, so it was removed (#8187); Winter drifts are
the raised snow.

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
- **Thunder:** matched to strike kind and distance (`AcWeatherAudio::ShapeThunder`,
  `AcWeatherAudio::PickThunderTake`, #8958) across three CC0 recording tiers in `manifest.json`:
  - `thunder_close` (`< 520 m`, explosive very-close cracks; index 1+ reserved for rare ultra-close
    bolts `< 385 m`),
  - `thunder_near` (`520-960 m`, crisp mid-distance cracks with restrained tails), and
  - `thunder_far` (`>= 960 m` and intracloud sheets, rolling distant rumbles; only the farthest
    horizon sheets occasionally flash silently).
  - Arrival delay follows a perceptual quadratic curve (`AcLightningBolt::ThunderArrivalDelaySeconds`,
    ~0.12-0.65 s close CG, ~0.72-2.07 s far CG, ~0.40-1.85 s sheets) so bolts feel connected to
    their boom. Volume (`ac.weather.ThunderVolume`, default `0.65`) and air-absorption low-pass
    scale with distance; reduced flashes lower volume (`0.56x`), and shelter caps the low-pass the
    same way it caps the rain bed's.
  - Takes run 4.5-11 s so rolls do not pile up at the 8-22 s storm cadence. Close and near takes
    strip quiet leading padding on load (`AcWeatherAudio::TrimThunderLeadIn`) while distant rumbles
    keep their natural swell.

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

Clouds use Mattekar's own dual-layer volumetric material `/Game/Mattekar/Rendition/Sky/M_AcVolumetricCloud`
(generated by `AcBridgeCommandlets.AcStarSkyAssetGen`, backed by `Shaders/Private/AcCloudField.ush`
and UE's cooked 3D Perlin-Worley shape/erosion volumes). One raymarch evaluates a lower
cumulus/stratocumulus/nimbostratus/cumulonimbus deck and an independent upper wispy cirrus veil
(within a tightened 6.2-7.8 km shell and 8 km shadow trace, well inside the 15 km moon-sprite
budget), using conservative 2D macro coverage for empty-space skipping. `DefaultEngine.ini` pins
`r.VolumetricRenderTarget.Mode=1` (direct half-resolution tracing with no quarter-res temporal
checkerboard reconstruction) and `r.VolumetricCloud.DistanceToSampleMaxCount=10`, and
`UAcWeatherDomain` feeds its smoothed cloud wind velocity into `r.VolumetricCloud.WindVelocityX/Y`
so DLSS, TSR, and FSR receive true sky-pixel cloud motion vectors with no zero-velocity pulsing.

Cloud travel integrates Weather's smoothed prevailing XY wind on one smooth curve: still at 0,
`ac.weather.CalmCloudSpeed` (73.5 m/s) at the 0.35 breeze and 200 m/s at full strength (heavy
storm). It compensates world-origin rebases cleanly. The wind squared drives a subtle boiling/shear
phase (`DetailPhase`), which settles as the wind eases to zero (`ForceWindStrength 0` eases it over
about three seconds). Cloud motion does not sample the faster local foliage/rain gusts. Distant
horizon clouds trace out to ~165 km with progressive 3D shape mip pre-filtering (`14-82 km`) so
storm and rain decks sweep naturally down to distant ridges instead of leaving a clear horizon gap.

### Horizon rain curtains / virga

During rain and thunderstorms (`UAcRainCurtains`, `AcRainCurtains.{h,cpp}`, `AcRainCurtain.ush`,
#8998), far-to-near sorted vertical billboard rain-curtain sheets populate a 3.6-15.2 km
distant-shower band on a cloud-advected world grid in one procedural mesh draw call:

- **Cloud-locked & sea-level seated (`M_AcRainCurtain`):** each sheet evaluates `AcCloudSampleMacro`
  directly above its world position so isolated distant showers hang only beneath dense `StormCell`
  / `LowerMacro` cores and drift in lockstep with the clouds. Bottom edges seat cleanly at sea level
  (`Z = 0`, never extending underwater over translucent ocean waves) while tops tuck into the cloud
  underside (`LayerBottomKm + 260 m`) with soft four-edge feathering.
- **Shimmer-free downward rain veils:** rendered in `MTP_AfterMotionBlur` (display-referred, matching
  #8959) so distant showers depth-test behind closer terrain and trees with zero TSR/DLSS volumetric
  cloud shimmer. Monotonically integrated `FallPhase` drives smooth downward-scrolling misty rain
  veils and fine striations slanted by each sheet's projected storm wind, with mid-air virga
  evaporation on weaker outer flanks and subtle flash illumination during nearby lightning strikes.

### Rainbows

During low-to-mid sun passing showers and the ~120 s clearing tail after warm rain (`UAcRainbow`,
`AcRainbow.{h,cpp}`, `AcRainbow.ush`, `AcWeatherMath.h`, #9068), `UAcWeatherDomain` aims a single
inward-facing `34-56 deg` spherical-annulus dome (`3.2 km` radius, built once with zero per-frame
vertex rebuilds) strictly along the antisolar axis (`-SunDirection`):

- **Physical optics (`M_AcRainbow`):** evaluates the primary `40-42 deg` dispersion cone (red outside,
  violet inside), subtle physical inner-sky brightening (`< 40.5 deg`, creating Alexander's dark band
  contrast between `42.5` and `50 deg`), and a fainter reversed-order `50-53 deg` secondary bow when
  conditions are strong, warmed by live client `SunColor` near sunrise/sunset.
- **Earned weather & sun-break gating:** hidden in enclosed interiors/dungeons
  (`bSuppressOverworld`, matching volumetric clouds and rain curtains while open `SeenOutside`
  surface-building doorways keep the outdoor sky intact behind hardware depth occlusion), at night,
  at high noon (`> 42 deg` sun), in Original View, and in snow/dust/ash climates. Evaluates
  `AcCloudSampleMacro` in both the sunward direction (blooming as cloud gaps let sunlight hit the
  scene) and the antisolar direction (brightening over distant rain clouds/curtains and fading
  organically into dry sky gaps).
- **Shimmer-free compositing:** rendered additive in `MTP_AfterMotionBlur` (display-referred,
  matching #8959 and #8998) so the spectral arc never destabilizes TSR/DLSS cloud history while
  depth-testing cleanly behind closer hills, trees, and buildings. Tunable via `ac.weather.Rainbow`,
  `ac.weather.ForceRainbow` (`-1` auto, `0..1` force), and `ac.weather.RainbowOpacity`.

### Ambient wind soundscape and ground-hugging wind weather

The Weather bus and ground presentation now pair real CC0 1.0 wind recordings with low terrain-hugging
wind wisps (`#8997`), both driven by the same travelling `AcWindGust::AirVelocity` fronts that sway
foliage and grass (`MF_AcBiomeMotion`):

- **CC0 wind soundscape (`FAcWeatherSoundBank`, `UAcWeatherAudioRenderer`):** three curated looping
  beds (`wind_breeze.wav` open hillside breeze, `wind_storm.wav` blustery storm/blizzard gale, and
  `wind_desert.wav` dry desert wind) prepared via `mattekar-art-lab/scripts/audio/prepare_weather_audio.py`
  and shipped in `ue/SourceArt/Mattekar/Audio/Weather/`. `AcWeatherAudio::ShapeWind` crossfades the
  three beds by wind strength, live gust speed, precipitation/storm state, and terrain climate,
  modulates low-pass brightness and subtle pitch (`0.94-1.07x`) with each passing gust, muffles under
  roofs via `ShelterAmount`, ducks the light breeze bed when `UAcWinterAudio` already owns Winter
  ambience (while retaining the blizzard gale bed), ducks dry desert wind when rain falls in the
  desert, and stops cleanly indoors, in Original View, or when weather audio is off. Tunable via
  `ac.weather.WindVolume` (default `0.75`).
- **Ground-hugging snow spindrift and desert sand wisps (`UAcGroundWindWisps`, `AcGroundWindWisp.ush`,
  `M_AcGroundWindWisp`):** up to 64 wind-aligned, 9-station terrain-smoothed ribbons across a
  `3.5-62 m` ring around the player in one fixed-topology `UProceduralMeshComponent` draw call,
  drifting downwind and surging on live `AcWindGust` peaks over snowfields/blizzards and desert
  dunes/dust storms. Each ribbon queries its own terrain vertices via `SampleTerrainWord` (snow-only
  or sand-only, skipping all water, oasis grass, and stone town roads), smooths across sharp 24 m
  terrain creases without clipping underground, suppresses dry wisps during rain or freshly
  rain-drenched ground, and fades out ahead of roofs and walls via baked `SkyExposure` plus
  broadphase-culled `WeatherBlocker` wall traces. Rendered display-referred in `MTP_AfterMotionBlur`
  with seamless power-of-two X-periodic flow noise (zero TSR/DLSS cloud shimmer). Tunable via
  `ac.weather.WindGround` and `ac.weather.WindGroundOpacity`.

### Storm lightning

During thunderstorms (`AcPrecipitationCycle` heavy squalls -- 6 of every 30 rainy minutes -- or
forced Storm state), `UAcWeatherDomain` generates deterministic branching lightning strikes
(`AcLightningBoltMesh.{h,cpp}`, `AcWeatherDomainLightning.cpp`, #8958):

- **Procedural bolts (`M_AcLightningBolt`):** additive unlit camera-facing ribbons rendered via a
  single `UProceduralMeshComponent` in `MTP_AfterDOF` (no DoF smear, no fog/cloud-fog washing,
  partial `EyeAdaptationInverse` scaling). Strikes mix ~65% cloud-to-ground forked bolts
  (2-3 branch tiers + terrain touchdown flare via `UAcWorldStreamer::GetTerrainHeightAtAcCm`, framed
  at 4.5-12.5 km so bolts visibly burst out of the ~2.2 km storm cloud underside) and ~35%
  intracloud spider channels crawling horizontally across the storm belly (7.5-13 km). Each strike
  plays a stepped-leader reveal, bright return stroke, 1-3 trunk restrikes, and ionized afterglow
  (or one non-strobing unimodal bell when Reduce Lightning Flashes is on).
- **Localized two-scale volumetric cloud illumination (`AcCloudField.ush`):** pushes
  `LightningFlashPosKm`, `LightningFlashIntensity`, `LightningFlashAxis`, and `LightningFlashCore`
  to `M_AcVolumetricCloud` (auto-exposure compensated at dusk/night via `NightBlend`), lighting a
  tight channel core pocket plus localized storm-cell scatter with dark foreground belly
  silhouetting rather than flooding the upper sky.
- **Directional world flash (`LightningLight`):** a transient, shadowless `UDirectionalLightComponent`
  (`bAtmosphereSunLight = false`, zeroed when idle or inside enclosed dungeons) aimed downward from
  each strike's azimuth so wet terrain, grass, ocean ripples, trees, buildings, and distant ridges
  catch cool blue-white directional light (`ac.weather.LightningSceneIntensity`, physical lux,
  scaled by `NightBlend`, distance, strike kind, shelter, and `0.2x` for reduced flashes).
- **Audition controls:** `ac.LightingMenu` ("Fog and weather") includes one-click **Lightning**,
  **Fork (CG)**, and **Sheet (Cloud)** triggers beside the weather presets, backed by
  `ac.weather.TriggerLightning [cg|sheet]`.

Biome foliage and the temperate conifer consume the same Wetness history with ACCV roof
exposure: bark absorbs more light and leaves get restrained wet highlights on upward
faces, with the dry shading and normal/motion graphs preserved.

### Sky character and weather phases

The client's day groups carry only four cloud coverages (Sunny 0.2, Clear 0.35, Cloudy 0.7, Rainy
0.9) and drive nothing else, so `AcSkyCharacter.h` (`ResolveCloudProfile`) assigns each weather
phase its own silhouette, altitude envelope, dual-layer cirrus share, underside albedo/AO, and
multi-scattering balance:

- **Sunny / Clear:** drifts across empty blue skies to scattered fair-weather cumulus, paired with
  a sweeping high-altitude wispy cirrus veil driven by `ac.weather.SkyTypeAmount` and the game
  clock (`Drift` 22 min to 1 h 52 periods; `Character` 1 h 07 and 2 h 12 periods).
- **Cloudy (dry overcast):** holds a moodier cloud floor (`>= 0.36`) with cooler silver-grey
  stratocumulus undersides so Cloudy days stay distinct from Sunny days; dry Rainy day groups still
  open wider between showers (`>= 0.14`).
- **Ordinary rain vs. thunderstorm:** rain builds low broken steel-grey nimbostratus banks
  (1.9 km base, no cirrus) with distant horizon breaks; thunderstorms build taller, denser, darker
  brooding cumulonimbus decks with convective anvil flare, sunlit horizon rifts, and localized
  sheet lightning.
- **Snow / blizzard, desert dust, volcanic ash:** light snow carries broken cold-blue winter clouds,
  blizzards drop to a low bright diffuse snow-squall ceiling with distant horizon glow, desert dust
  warms cloud undersides and forward scatter, and volcanic ash darkens clouds into charcoal-umber
  plumes.

### Simulated cloud shadows

`UAcLightingController::UpdateCloudShadows` attaches `/Game/Mattekar/Rendition/Sky/M_AcCloudShadows`
(`MD_LightFunction`, generated by `AcStarSkyAssetGen`) to the overworld geometry directional sun
light(s). It calls `AcCloudEvaluateShadow` in `Shaders/Private/AcCloudField.ush`, projecting each
world point along the live sun vector onto the lower cloud deck's optical core (+650 m above
`LayerBottomKm`) and sampling the exact same 1:1 2D macro cloud field (`MacroTravelUV`,
`MacroScaleCm`, `Coverage`, `CloudType`, `WindDir`, `LayerBottomKm`) that drives
`M_AcVolumetricCloud`. Single-plane projection keeps shadow edges crisp (~150-250 m penumbra
instead of multi-km oblique ray smear) and matching `M_AcVolumetricCloud`'s silhouette onset
(`LowerMacro` 0.04..0.24) eliminates lag when a visible cloud edge crosses the sun (~0.055 ms GPU). Shadows also modulate volumetric fog god rays automatically, fade smoothly near
horizon grazing angles, soften to 45% under moonlight, and disable indoors, on clear skies, and in
Original View. Tuning CVars: `ac.weather.CloudShadows` (default `1`),
`ac.weather.CloudShadowStrength` (`1.0`), `ac.weather.CloudShadowMin` (`0.12`), and
`ac.weather.CloudShadowFadeKm` (`8.0`).

All fields ease through `ac.weather.TransitionSeconds` and keep the cloud top inside 14.5 km
(below the 15 km moon-sprite budget). `ac.weather.CloudPerSampleTransmittance` (default `1`)
enables per-sample atmospheric light transmittance for richer dawn/dusk gradients.
`ac.weather.ResetOverrides` restores the defaults. To sweep dry-sky clouds by eye use
`ac.LightingMenu`: its "Sun, sky and ambient" section has the amplitudes, and "Test overrides" has
the forces and "Sweep clouds", which walks drift and type through their range (the client-clock
phase override does not move the game clock the clouds read). Unticking or closing the menu hands
both forces back to the clock.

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
| `ac.weather.CalmCloudSpeed` | Speed of the clouds and their shadows in calm weather, in m/s (`73.5`; 24.5 to 115). A full storm keeps 200 m/s, with one smooth curve between |
| `ac.weather.CloudPerSampleTransmittance` | `1` (default) evaluates atmospheric light transmittance per cloud sample for richer dawn/dusk gradients |
| `ac.weather.FogDensityScale` | Weather fog density multiplier |
| `ac.weather.RainFogDensity`, `OvercastFogDensity` | Weather fog density floors at full rain intensity / full cloud cover (`0` off) |
| `ac.weather.WeatherFogBrightness` | Weather fog inscattering as a multiple of the client fog color (`1`) |
| `ac.weather.FogHeightFalloff` | Weather fog height falloff (`0.15`; lower fills the air) |
| `ac.weather.DayFogDensity`, `DayFogStartM`, `DayFogBrightness` | Day haze anchor: density (`0.008`; `0` off), clear distance (`700` m), inscattering x fog color (`1`) |
| `ac.weather.NightFogDensity`, `NightFogStartM` | Night haze anchor: density (`0.1`; `0` off), clear distance (`500` m) |
| `ac.weather.NightMistBrightness`, `NightMistTintR/G/B` | Night haze glow in the mist tint (`0` absorbs to black; tint defaults to the moonlight tint) |
| `ac.weather.NightFogAlbedo` | Volumetric fog albedo at night (`0.3`, `1` by day), so night rain and overcast fog absorbs rather than glowing over distant trees and roofs (#5352) |
| `ac.weather.CloudShadows`, `CloudShadowMin` | Rolling directional-light cloud shadows (`M_AcCloudShadows`, #8815): `EffectsQuality` enables on Medium+ and detaches the light function when off, indoors, clear or night (`0.00 ms`); `CloudShadowMin` (`0.28`) sets the deepest shadow transmittance |
| `ac.weather.CloudShadowOnSun`, `CloudShadowOnMoon` | Share of the weather's cloud shadow taken off the sun by day and the moon at night (`1` = all, `0` = none); applied after the weather's easing, so a change shows at once |
| `ac.weather.ExposureScale`, `ExposureScaleNight`, `GradeScale`, `GradeScaleNight` | Multipliers on the weather's exposure offset and color grade weight, by day and at night (`1`) |
| `ac.weather.HazeHeightFalloff` | Day/night haze height falloff (`0.045`; `0.001` is uniform, higher settles into valleys) |
| `ac.weather.HorizonFill` | `1` (default) fills the view below the horizon past the streamed ground (see Fog); `0` shows the atmosphere's planet ground |
| `ac.weather.FogFollowPlayer`, `FogHeightOffsetM` | `1` (default) anchors the fog height to the player's feet plus the offset (`0` m); `0` world zero |
| `ac.weather.FogForwardScatter` | Volumetric fog scattering anisotropy (`0.4`; `0.2` engine default, higher concentrates the light toward the sun) |
| `ac.weather.ForcePrecipitation` | Test only: `-1` authored, `0` none, `1` rain, `2` snow, `3` dust, `4` ash |
| `ac.weather.ForceState` | Complete test state: `-1` authored, `0` clear, `1` cloudy, `2` rain, `3` storm |
| `ac.weather.ForceIntensity` | Test only: `-1` authored or `0..1` intensity |
| `ac.weather.ForceWindHeading` | Test only: `-1` authored; otherwise travel direction in UE XY degrees (`0 = +X`, `90 = +Y`), not a FROM bearing |
| `ac.weather.ForceWindStrength` | Test only: `-1` authored or `0..1` normalized strength (`0.35` light breeze, `0.9` windy day, `1` heavy storm); not metres/sec |
| `ac.weather.DebugWind` | Log the resolved vector and target strength once per second |
| `ac.weather.ForceLightning` | Test only: set `0->1` for one event, then `0` to re-arm |
| `ac.weather.TriggerLightning` | Console command: trigger one forward-framed strike immediately (`cg`/`fork`/`0`, `sheet`/`spider`/`1`, or auto mix) |
| `ac.weather.ForceLightningType` | Test only: `-1` auto mix, `0` cloud-to-ground fork, `1` intracloud spider sheet |
| `ac.weather.LightningBoltBrightness` | HDR emissive brightness multiplier for procedural lightning bolt ribbons (`12.0` default) |
| `ac.weather.LightningCloudGlow` | Multiplier for localized in-cloud volumetric lightning illumination (`1.0` default) |
| `ac.weather.LightningSceneIntensity` | Peak directional world-flash illuminance in lux (`180.0` daytime default; scaled at night and by distance/kind/shelter) |
| `ac.weather.RainCurtains` | Enable distant horizon rain curtains / virga beneath storm and rain cloud cores (`1` on, `0` off) |
| `ac.weather.RainCurtainOpacity` | Opacity multiplier for distant horizon rain curtains / virga (`1.0` default) |
| `ac.weather.ThunderVolume` | Master thunder gain multiplier on the Weather bus (`0.65` default) |
| `ac.weather.DebugThunder` | Log each thunder trigger tier, take, gain, and low-pass decision on `LogAcAudio` (`0` off, `1` on) |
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

### Settled winter drifts

While Winter is effective, the streamer builds nearby ground drifts from terrain
triangles, cover and placement footprints. The material follows the eased
`SeasonWinter` weight for height and cover. The roof snow pass supplies the
pillows on rails and posts. Ground patches have no collision, navigation or
camera effect. Open snow stays ankle deep. Only a narrow band along sampled
walls and rails gets a higher crest. Bounds-only fallbacks stay shallow.

Where Winter's climate shelter (`Util/AcWinterShelter.h`) leaves the ground bare,
roof caps, roof snow, drifts and crown dusting stay bare too: every placement
reads its load through that one field. The field covers warm regions, palm
groves, the desert's aridity and the Northern Direlands canyon around Fort
Tethana, whose Remastered ground reads dry in Winter.

A piece that should stay bare in Winter carries the `MattekarShedsSnow` component
tag, as the smithy's painted front sign does (`bShedsSnow` in
`AcBuildingPictureComponent.cpp`). The roof snow pass still reads it, so no snow
is laid on the shell behind it. Its mesh therefore needs CPU access.

Drift height uses the local snow load before it is clamped to a cover fraction.
Latitude and elevation can fill a bank without raising its height limit. The
material samples the terrain thaw field at ground elevation to lower vertices
and expose bare patches smaller than the mesh grid. The terrain draws the
partially thawed rim. Holtburg keeps its full cover and reference bank height.

High and Ultra add rolling relief and can bind the surface snow window. Ultra
writes foot contacts. The drift material reads the same green compaction channel
as the ground tracks, pressing and tinting the snow until the trail fades over
45 seconds. Without a window the drifts keep their resting shape.

The ground mesh budget is 96,000 resident triangles. Enable verbose logging for
`LogAcWorldStream` to see per-cell additions and the running total. To rebuild
`M_WinterDrift`, stop PIE and run `ue/Tools/winter_drift_material.py` in the editor.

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

The fog's height anchor follows the player (at their feet by default, `FogHeightOffsetM = 0`).
At the old world-zero anchor the weather layer's 0.15 falloff thinned it to almost nothing on high
ground, while the old 40 m offset with 0.25 falloff multiplied haze exponentially in deep valleys
and canyons. The daytime haze layer caps its opacity at 0.78 (0.98 at night) so distant peaks
keep readable aerial perspective. All fog and cloud phase presets are in `ac.LightingMenu` ("Fog
and weather").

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
native 24 m heightfield tiles from the authored heights and AC split diagonals out to the
Landscape tier's far radius (12-32 landblocks, #4719, #8816): 128 triangles a landblock with
residency cutouts, per-tile 65x65 baked normal/canopy/valley-cavity and albedo/road/water maps,
procedural alpine rock/snow shading, and distance-faded silhouette cragging on steep mountain peaks
(`M_AcFarTerrain`, `AcFarTerrain.ush`, `ac.FarTerrain.Albedo` / `Saturation`), with no objects,
shadows or Lumen; `ac.FarTerrain 0` turns it off. From the window's edge to its own far edge it
applies height-aware haze reconciled with active weather fog (`ac.FarTerrain.Haze` /
`HazeDesaturation`, 0.5 each). Past the far terrain a view down a valley would show the SkyAtmosphere's own planet ground:
near-black in every weather. `UAcHorizonFill` keeps an open ring on the view about 178 m past the
farthest ground, from eye level 800 m down (outside every drawn landblock, inside the fog cutoff).
`M_AcHorizonFill` draws the atmosphere's luminance just above the horizon in each compass
direction, so the fog and haze cover the ring like the distant ground. It is translucent at
full opacity, not opaque: an opaque edge left a dark line at the horizon where the
reduced-resolution volumetric clouds reconstruct against scene depth. `ac.weather.HorizonFill 0`
turns it off for comparison.
