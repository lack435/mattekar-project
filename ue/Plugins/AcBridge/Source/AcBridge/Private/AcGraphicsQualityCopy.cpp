#include "AcGraphicsQualityCopy.h"

TArray<AcGraphicsQualityCopy::FRow> AcGraphicsQualityCopy::Rows()
{
	using FValues = FMattekarEngineSettingsValues;
	// Landscape quality is the ground window (AcGroundWindow, #4714): the engine ships no LandscapeQuality tiers
	// and Mattekar's terrain is not an engine landscape, so DefaultScalability.ini gives the group its meaning.
	// Shading has no row: its tiers switch hair strands and anisotropic materials, which Mattekar does not use; it
	// still follows Overall Quality. The engine's Foliage tiers also set foliage.DensityScale, which only reaches an
	// HISM with bEnableDensityScaling (none of ours), so density stays Biome Dressing's. The two distances lead, side by
	// side: Land Distance (how far the world loads) and Ground Detail Distance (the View Distance group: how far small
	// scenery draws within it).
	return {
		{TEXT("LandscapeQuality"), &FValues::LandscapeQuality,
			NSLOCTEXT("MattekarSettings", "Landscape", "Land Distance"),
			NSLOCTEXT("MattekarSettings", "LandscapeQualityDescription",
				"How far land, buildings and scenery load around you."),
			NSLOCTEXT("MattekarSettings", "LandscapeQualityTooltip",
				"The world loads out to about 1 km ahead at Low, 1.2 km at Medium, 1.4 km at High and 1.6 km at "
				"Ultra. Past that, simpler distant land, with no buildings or trees, reaches 2.4, 3.2, 4.7 and "
				"6.3 km. Each step up costs the buildings and scenery of the land it adds. Ground Detail Distance "
				"sets how far grass and small scenery draw within it."),
			NSLOCTEXT("MattekarSettings", "LandscapeQualitySearchWords", "draw distance far terrain render horizon")},
		{TEXT("ViewDistanceQuality"), &FValues::ViewDistanceQuality,
			NSLOCTEXT("MattekarSettings", "ViewDistance", "Ground Detail Distance"),
			NSLOCTEXT("MattekarSettings", "ViewDistanceQualityDescription",
				"How far away grass, stones, road paving and small scenery keep drawing."),
			NSLOCTEXT("MattekarSettings", "ViewDistanceQualityTooltip",
				"Low draws them to 40% of their full distance, Medium 60%, High 80% and Ultra all of it. "
				"How far the land and buildings reach is Land Distance."),
			NSLOCTEXT("MattekarSettings", "ViewDistanceQualitySearchWords", "draw distance view distance clutter")},
		{TEXT("AntiAliasingQuality"), &FValues::AntiAliasingQuality,
			NSLOCTEXT("MattekarSettings", "AntiAliasing", "Anti-Aliasing"),
			NSLOCTEXT("MattekarSettings", "AntiAliasingQualityDescription",
				"Smooths jagged edges and shimmer when the Upscaler is TSR."),
			NSLOCTEXT("MattekarSettings", "AntiAliasingQualityTooltip",
				"Higher settings keep thin grass, railings and distant edges steadier, at some cost. "
				"DLSS and FSR do their own smoothing, so this has no effect while either one runs."),
			NSLOCTEXT("MattekarSettings", "AntiAliasingQualitySearchWords", "aa taa jaggies jagged")},
		{TEXT("ShadowQuality"), &FValues::ShadowQuality,
			NSLOCTEXT("MattekarSettings", "Shadows", "Shadows"),
			NSLOCTEXT("MattekarSettings", "ShadowQualityDescription",
				"Shadow detail and softness for the sun, the moons, torches and lamps."),
			NSLOCTEXT("MattekarSettings", "ShadowQualityTooltip",
				"Low and Medium turn off volumetric fog, so fog and mist lose the light shafts that trees and "
				"roofs cut through them. Low through High give torches and lamps hard-edged shadows; High keeps "
				"them soft in dungeons on graphics cards with ray tracing and enough video memory. Ultra keeps soft shadows everywhere "
				"and moves sun and moon shadows smoothly rather than in small steps."),
			NSLOCTEXT("MattekarSettings", "ShadowQualitySearchWords", "shadow god rays")},
		{TEXT("GlobalIlluminationQuality"), &FValues::GlobalIlluminationQuality,
			NSLOCTEXT("MattekarSettings", "GlobalIllumination", "Global Illumination"),
			NSLOCTEXT("MattekarSettings", "GlobalIlluminationQualityDescription",
				"Light bouncing off the ground and walls into shade and interiors."),
			NSLOCTEXT("MattekarSettings", "GlobalIlluminationQualityTooltip",
				"Low turns bounced light off, a large saving that leaves shade and rooms looking flatter, and "
				"reflections fall back to a simpler on-screen method. Medium and High look the same. Ultra "
				"refines bounced light further at a higher cost."),
			NSLOCTEXT("MattekarSettings", "GlobalIlluminationQualitySearchWords", "gi lumen ambient occlusion lighting")},
		{TEXT("ReflectionQuality"), &FValues::ReflectionQuality,
			NSLOCTEXT("MattekarSettings", "Reflections", "Reflections"),
			NSLOCTEXT("MattekarSettings", "ReflectionQualityDescription",
				"Reflections on glossy surfaces such as metal, polished floors and wet ground."),
			NSLOCTEXT("MattekarSettings", "ReflectionQualityTooltip",
				"Low, Medium and High share the same reflections. Ultra traces them at full resolution, sharper "
				"and steadier, at a higher cost. With Global Illumination at Low, reflections fall back to a "
				"simpler on-screen method that can only reflect what is in view."),
			NSLOCTEXT("MattekarSettings", "ReflectionQualitySearchWords", "lumen mirror water")},
		{TEXT("PostProcessQuality"), &FValues::PostProcessQuality,
			NSLOCTEXT("MattekarSettings", "PostProcessing", "Post Processing"),
			NSLOCTEXT("MattekarSettings", "PostProcessQualityDescription",
				"Final-image effects such as depth of field and bloom."),
			NSLOCTEXT("MattekarSettings", "PostProcessQualityTooltip",
				"Low turns depth of field off, even with the Depth of field option on, and uses a cheaper bloom "
				"and final color pass. Ultra pushes the distance blur farther out, so more of the far world stays "
				"sharp. With Global Illumination at Low, this also sets the soft shading in corners and creases, "
				"which Low turns off."),
			NSLOCTEXT("MattekarSettings", "PostProcessQualitySearchWords", "bloom blur glow")},
		{TEXT("TextureQuality"), &FValues::TextureQuality,
			NSLOCTEXT("MattekarSettings", "Textures", "Textures"),
			NSLOCTEXT("MattekarSettings", "TextureQualityDescription",
				"Texture sharpness, and how much texture detail stays in video memory."),
			NSLOCTEXT("MattekarSettings", "TextureQualityTooltip",
				"Lower settings blur surfaces seen at a shallow angle, such as roads and floors, and keep less "
				"texture detail to save video memory. Choose Low or Medium on a graphics card with little video "
				"memory."),
			NSLOCTEXT("MattekarSettings", "TextureQualitySearchWords", "vram resolution blurry")},
		{TEXT("EffectsQuality"), &FValues::EffectsQuality,
			NSLOCTEXT("MattekarSettings", "Effects", "Effects"),
			NSLOCTEXT("MattekarSettings", "EffectsQualityDescription",
				"Detail of spell and particle effects, the sky and clouds."),
			NSLOCTEXT("MattekarSettings", "EffectsQualityTooltip",
				"Lower settings use simpler particle effects and materials, a coarser sky and atmosphere, and "
				"lighter volumetric clouds. Low and Medium also turn off light cast by particles and the bending "
				"of light through refractive surfaces. Weather has its own setting, Weather Effects."),
			NSLOCTEXT("MattekarSettings", "EffectsQualitySearchWords", "particles spells vfx")},
		{TEXT("FoliageQuality"), &FValues::FoliageQuality,
			NSLOCTEXT("MattekarSettings", "Foliage", "Foliage"),
			NSLOCTEXT("MattekarSettings", "FoliageQualityDescription",
				"How far trees, bushes and grass keep full detail and sway in the wind."),
			NSLOCTEXT("MattekarSettings", "FoliageQualityTooltip",
				"Low and Medium switch scenery to simpler models sooner (buildings and paving with simpler "
				"models too), and only scenery within 20 m sways. High and Ultra keep the normal detail "
				"distances, and trees sway out to 150 m and grass to 80 m. How much grows is set by Biome "
				"Dressing, not here."),
			NSLOCTEXT("MattekarSettings", "FoliageQualitySearchWords", "grass trees plants vegetation")}};
}
