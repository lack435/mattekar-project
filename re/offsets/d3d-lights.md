# How retail lights a room

Room shells (EnvCells) are not lit by the D3D lights. `RenderDeviceD3D::DrawEnvCell` calls
`D3DPolyRender::SetStaticLightingVertexColors` (RVA 0x19E0F0), which colours the mesh's vertices on
the CPU, and those colours are drawn as the material's emissive term
(`D3DRS_EMISSIVEMATERIALSOURCE = COLOR1`, `Material.Emissive = (1,1,1)`, FVF 0x252). Verified by
disassembly of 0x19E0F0 and 0x19D900 and a device probe of every draw
(`re/tools/frida/retail_lights_probe.js`) in `0x7F66018E`, 2026-11-06.

## Vertex colour

`calc_point_light` (RVA 0x19D900), for each static light in the list at 0x86B748 (count 0x8683B4),
with colour, intensity and falloff from its LIGHTINFO (+0x50, +0x5C, +0x60):

```text
range = falloff * 1.3                      ; [0x821E34] = 1.3; no contribution at d >= range
wrap  = (N dot Ldir + 0.5) / 1.5           ; [0x7E6518] = 0.75; no contribution at wrap <= 0
atten = wrap / d^2  (d > 1)   or   wrap    ; d in metres
v     = intensity * (1 - d / range) * atten
vertex.rgb += colour.rgb * min(v, 1)       ; caps at the light's COLOUR, not at white
```

The summed vertex colour is clamped to 0..1. A saturated light therefore draws its own colour: a
(200,100,100) light is red, as retail shows. Lit by retail's MODULATE, this happens in display space:
`pixel = texel * light`, with no tone curve.

## Viewer light

The one light that does reach the shell through D3D, at the same draws as the vertex colours:
`SmartBox.ViewerLightIntensity` 2.25 and `SmartBox.ViewerLightFalloff` 10 (0x83DC10, 0x819610),
white, point, `Attenuation = (0,1,0)`, `Range = 15`, 2 m above the character. D3D gives it
`2.25 * NdotL / d`. Mattekar does not reproduce it: an unshadowed light that follows the player
erases the scene's cast shadows (#3873).

Original View reproduces this viewer light; that shadow policy applies to
Remastered lighting, not retail emulation.

`D3DRS_AMBIENT` was 0xFF333333 at these draws, the client's ambient level 0.2. A light's D3D Range
is falloff * 1.5, not the 1.3 above.

## D3D lights on other draws

The same setup lights are also sent to D3D with `Diffuse = colour * intensity` and `1/d`, so the
values reach (98, 84, 61). Those clamp to white at the surface, but they apply to draws that take
their reflectance from the vertex colour (`D3DRS_DIFFUSEMATERIALSOURCE = COLOR1`), not to the shell's
static vertex colours. Which meshes those are has not been established.

## Deferred static alpha cards

The indoor web GfxObj 0x0100093B in cell 0x019E0114 draws through the deferred
mesh-subset path with clockwise culling, source-alpha/inverse-source-alpha
blending, and the installed directional sun light, not the room's selected
local lights. Its FVF is 0x252; opposite authored windings carry opposite
normals and diffuse vertex ARGB 0xBFFFFFFF. Material diffuse and ambient are
white, emissive is zero. Drawing both windings therefore adds a second,
differently lit alpha contribution. CPU room-light colours must not replace
the directional pass on these static source-alpha cards.

Verified read-only on the installed retail client using
`re/tools/frida/torch_web_draw_lighting.js`, which scopes device state to mesh
buffers observed on the web's CPhysicsPart::Draw and samples their actual
deferred DrawIndexedPrimitive calls. No executable bytes or frames are stored
in this repository.
