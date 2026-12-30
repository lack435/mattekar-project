#pragma once

// Accepted vegetation surface shaders, shared by fresh generation and live updates.
//
// No absolute world position reaches this node (#3975): at AC's ~49 km a float resolves only to
// about half a centimetre. The coverage lookup gets CoverageUv, computed at large-world precision
// (AcPrecisionField::AddWorldAnchoredUv); the beads, glints and ripples run on FieldCm, the object
// frame (AddObjectFrameCm), and hash with AcPrecisionField.ush.
namespace AcVegetationWeatherCode
{
	inline const TCHAR* GrassHead = TEXT(R"ACVEG(float Leaf = 1.0;

// Same ACCV v3 two-roof exposure rule used by the shared surface graph.
float4 Layers = Texture2DSample(CoverageTexture, CoverageTextureSampler, CoverageUv);
// The UE origin rebases in X and Y only, so origin-relative height is absolute height.
float SurfaceM = Position.z * 0.01;
float Lower = smoothstep(0.35, 0.65, Layers.r) * step(SurfaceM + 0.05, CoverageRoofBaseM + Layers.g * CoverageRoofRangeM);
float Upper = smoothstep(0.35, 0.65, Layers.b) * step(SurfaceM + 0.05, CoverageRoofBaseM + Layers.a * CoverageRoofRangeM);
float SkyOpen = lerp(1.0, 1.0 - saturate(max(Lower, Upper)), saturate(CoverageHasHeight));
float Hydration = saturate(Wetness) * saturate(SurfaceResponseStrength) * SkyOpen;
float Upward = smoothstep(0.15, 0.8, abs(normalize(Normal).z));
float Film = saturate(Hydration * 1.25) * lerp(0.825, 1.0, Upward);
)ACVEG");
	// Stones and bark (ComposeDressingWeather) keep the accepted glossy wet lobe.
	inline const TCHAR* GrassWetDressing = TEXT(R"ACVEG(WetRoughness = lerp(DryRoughness, lerp(0.12, 0.13, Leaf), Film);
WetSpecular = lerp(DrySpecular, 0.75, Film);
)ACVEG");
	// #3816: grass foliage stays just rough enough that Lumen never traces it (0.4 is the Epic
	// foliage cutoff). At 0.13 every wet blade traced its own reflection: about 1.8 ms in rain.
	// MATTEKAR-T: a sheen on every blade (specular 0.5) greyed wet grass against an overcast, dusk
	// or night sky, because a dark blade is dimmer than the sky it reflects. Grass takes the tree
	// leaves' rule: sky-facing blades keep their dry finish and only side-facing blades take a
	// water-film sheen, which reflects the darker surroundings. As with leaves, a blade glossier
	// than the floor stops tracing as soon as it is wet at all, wet-up and dry-down included.
	inline const TCHAR* GrassWetFoliage = TEXT(R"ACVEG(float SideSheen = Film * (1.0 - Upward);
WetRoughness = lerp(Film > 0.0 ? max(DryRoughness, 0.45) : DryRoughness, 0.45, SideSheen);
WetSpecular = lerp(DrySpecular, 0.35, SideSheen);
)ACVEG");
	inline const TCHAR* GrassTail = TEXT(R"ACVEG(
// Sparse, individually offset beads instead of continuous crossed wave bands.
// Retain the previous primary downward travel speed: 11.2 / 0.175 = 64 cm/s.
float3 P = float3(FieldCm.xy / 24.0, (FieldCm.z + Time * 64.0) / 90.0);
float3 Cell = floor(P);
float Seed = AcHash13(Cell);
float3 Random = AcHash33(Cell + 19.19);
float3 Center = 0.25 + Random * 0.5;
float3 D = (frac(P) - Center) / float3(0.16, 0.16, 0.12);
float Bead = pow(saturate(1.0 - dot(D,D)), 2.0) * step(0.45, Seed);
// Each bead is contained within its cell, so cell boundaries remain flat.
float Footprint = max(length(ddx(P) / float3(0.16,0.16,0.12)), length(ddy(P) / float3(0.16,0.16,0.12)));
float Filter = 1.0 - smoothstep(0.5, 2.0, Footprint);
float Height = Bead * 0.675;
float3 N = normalize(Normal);
float3 Dx = ddx(Position), Dy = ddy(Position);
float3 Sx = cross(Dy, N), Sy = cross(N, Dx);
float Det = dot(Dx, Sx);
float3 Gradient = (Sx * ddx(Height) + Sy * ddy(Height)) * sign(Det) / max(abs(Det), 0.0001);
FilmNormalDelta = -Gradient * Film * Filter;
)ACVEG");
	inline const TCHAR* GrassDressingColor = TEXT(R"ACVEG(return DryColor * lerp(1.0, lerp(0.68, 0.84, Leaf), Hydration);
)ACVEG");
	// Wet grass reads darker and slightly more saturated, as wet leaves do (Tree).
	inline const TCHAR* GrassFoliageColor = TEXT(R"ACVEG(float3 GrassWet = DryColor * lerp(1.0, 0.68, Hydration);
return lerp(dot(GrassWet, float3(0.3, 0.59, 0.11)).xxx, GrassWet, 1.0 + 0.3 * Hydration);
)ACVEG");
	// A tree tells leaf from bark by its vertex colour: leaf texels are greener than red.
	inline const TCHAR* TreeLeafFromColor = TEXT(R"ACVEG(float Leaf = step(Color.r + 0.001, Color.g);
)ACVEG");
	// A bark-less plant (fern, rosette, flower, a canopy-only master) whose vertex colour is a pigment
	// or white, not a leaf mask: read as bark, its fronds took the glossy bark film and went grey under
	// a dusk or night sky.
	inline const TCHAR* TreeAllLeaf = TEXT(R"ACVEG(float Leaf = 1.0; // AllLeaf: no bark in this master.
)ACVEG");
	inline const TCHAR* Tree = TEXT(R"ACVEG(
// BarkWet: the tree film, also used by all-leaf masters.
float4 Layers = Texture2DSample(CoverageTexture, CoverageTextureSampler, CoverageUv);
return AcTreeRainFilm(DryColor, DryRoughness, DrySpecular, Leaf, RainExposure,
    Normal, Parameters.TangentToWorld[1].z, Position, LocalPosition, FieldCm,
    Time, Wetness, SurfaceResponseStrength, Layers, CoverageRoofBaseM, CoverageRoofRangeM,
    CoverageHasHeight, WetRoughness, WetSpecular, FilmNormalDelta);
)ACVEG");
}
