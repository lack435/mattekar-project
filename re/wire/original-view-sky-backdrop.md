# Original View sky backdrop

This note covers the dome and moving cloud in the 2015 retail client's base
sky pass. The [outdoor rendering notes](original-view-rendering.md) describe
sky object realization, positioning and scroll updates.

## Retail draw checkpoints

`GameSky::Draw(0)` (0x507A50) draws the sky before the landscape. It sets the
far distance to four times the current value for the duration of the pass.
For the held clear weather group, fog is disabled. Depth comparison always
passes and depth writes are disabled. The pass restores the far distance,
depth state and prior fog enable on return.

The draw walks the realized root slots from zero upward. For each eligible
root, the call at 0x507B22 submits it through `CPhysicsObj::DrawRecursive`
(0x511760). The return at 0x507B27 occurs after that root's parts and attached
children. Use this return site to take per-root D3D9 colour readbacks.

| Checkpoint | Colour target contents |
| --- | --- |
| After slot zero | Opaque landblock-anchored dome, stage zero clamped |
| After the visible star root | Dome plus the star texture, composited by source alpha |
| After the moving cloud root | Dome plus one source-alpha cloud contribution, stage zero wrapped |
| On return from `GameSky::Draw(0)` | Complete before-landscape sky, including any admitted sky cards |

## Backdrop texture inputs

At the elevated clear fixture the dome is slot 0 (0x010015EE) and the
moving cloud is slot 4 (0x01004C36). The D3D9 vertex declaration on both
draws carries stage-zero UVs as two 32-bit floats. The cloud adds its
texture-matrix translation before wrap addressing. Keep the authored float
coordinates through interpolation. Rounding them to half precision in the
mesh cache shifts the visible clouds by a fraction of a texel.

At clear phase 0.0625 the client draws the star layer (0x010015EF) in slot 1,
after the dome and ahead of the clouds. Its black texels cover the bright
dome across much of the visible night sky. The retail draw uses source alpha
and inverse source alpha, clockwise culling, and wrap on both axes. Original
View uses the live celestial pose and transparency, with zero UV offset on
the star mesh. The sky archive includes this layer alongside the dome and
cloud textures.

The star material is lit. At the held Shoushi night phase the retail draw
had vertex lighting enabled, ambient and diffuse material terms of one,
zero emissive and packed scene ambient 0xFF663F82. That packed ambient
predicts the star colour on the upper-right samples with no later cloud
or weather contribution. Use scene lighting for the star draw while
preserving the sky pass's depth, fog, sampling and blend state.

The bound backdrop textures are single-level A8R8G8B8 at this fixture, even
though the stage requests linear mip filtering. Stage zero samples in the
encoded colour space with linear magnification and anisotropic minification.
The cloud image (0x06003896) stores straight RGB and alpha. Its source-alpha
blend uses the texture colour itself, including colour filtered across low
alpha texels. Preserve those source channels when making the one-level sky
archive texture.

Cloud compositing on the held RTX fixture uses an 8-bit source alpha. Given
the captured dome as the destination, evaluating the straight cloud source
with its filtered alpha rounded to the nearest byte predicts the captured
composite substantially more closely than blending with the unrounded alpha.
The encoded colour is blended by source alpha and inverse source alpha.

The moving cloud takes its material brightness from the active day group.
Select the moving cloud's default slot and find that slot's replacement in
each sky-time key. DayGroup::GetTimeOfDay (0x501530) brackets the day fraction
with the last key at or before it and the next key. The final key approaches
the first at phase 1. Interpolate Luminosity and MaxBright in that interval.
GameSky::UseTime (0x508010) applies positive values as percentages to the
realized cloud's emissive and diffuse material terms, respectively.

The fixed-function vertex lighting combines those terms with the packed
scene ambient and the installed directional light. At the held night
phase, cloud 0x01004C36 had ambient 0xFF663F82 and emissive 0.17199. Its
contribution over black sky was multiplied by approximately (0.572, 0.419,
0.682) in encoded RGB. The shaded cloud retains its source-alpha weighting.

The installed sky archive, `runtime-original-view-sky.accontent`, carries the
single-level backdrop textures. The cookless export writes it with
`export-original-view-sky`.

The sky-card-suppressed elevated Shoushi fixture checks the 120 by 120 crop
starting at (640, 374) in a 1400 by 868 target. Hold the camera at absolute UE
centimetres (4193578, -1641898, 4522), rotation (30, 0, 0), horizontal FOV 80,
weather group zero, lighting phase 0.5625 and cloud UV offset (0.25, -0.375).
The exterior control uses (4195812, -1649950, 2365) and rotation (0, 90, 0).
Keep the D3D9 readbacks and render captures local.

## Moving cloud in rain

At the Shoushi static camera, weather group 3 and phase 0.5625 realize
dome 0x010015F0 and moving cloud 0x01004C35. The cloud's authored surface
0x08000023 specifies additive blending with source alpha and 25 percent
translucency. In `GameSky::Draw(0)`, the realized draw uses source alpha
and inverse source alpha with material diffuse alpha 1.0. The day schedule
specifies zero transparency for this cloud at the held phase.

`GameSky::UseTime` applies nonnegative scheduled transparency to the
realized object. For a moving cloud with this value, composite over the
dome and use `1 - transparency / 100` as the material opacity. Keep the
texture's alpha in the blend. When the schedule leaves transparency
unspecified, use the surface's own blend and opacity.

Fog was disabled during both backdrop draws. Terrain used linear fog
from 150 to 1500 metres with RGB (195, 200, 220). The post-landscape
`GameSky::Draw(1)` left the upper 217 rows unchanged in the sampled
frame. Compare the output after the dome and after the moving cloud to
isolate the blend from foreground geometry and precipitation.
