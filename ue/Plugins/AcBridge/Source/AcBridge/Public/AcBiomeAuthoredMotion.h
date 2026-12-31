#pragma once

#include "Containers/UnrealString.h"

/** Opt-in motion for the authored plants; rigid dressing remains still. */
struct FAcBiomeAuthoredMotion
{
	float Strength = 0.0f;
	float RootHeightCm = 40.0f;
	float MaximumOffsetCm = 0.0f;
	bool bShortGrass = false;
	// Existing grass response, firmer herb stems (0.6), delayed fern fronds (1).
	float Archetype = 0.25f;

	static FAcBiomeAuthoredMotion ForSpecies(const FString& Species)
	{
		// Separate weather MID buckets retain each accepted plant palette.
		if (Species == TEXT("species/holtburg-fine-grass")) { return {0.56f,40,0,true}; }
		if (Species == TEXT("species/holtburg-hill-grass")) { return {0.57f,40,0,true}; }
		if (Species == TEXT("species/holtburg-white-flowers")) { return {0.11f,10,.8f,false,.6f}; }
		if (Species == TEXT("species/holtburg-hillside-scrub")) { return {0.14f,15,4,false}; }
		if (Species == TEXT("species/holtburg-hill-fern")) { return {0.02f,40,0,false}; }
		if (Species == TEXT("species/holtburg-dry-grass"))
		{
			return {0.12f, 18.0f, 1.5f, false};
		}
		if (Species == TEXT("species/holtburg-creeping-weed"))
		{
			return {0.10f, 10.0f, 0.8f, false, 0.6f};
		}
		if (Species == TEXT("species/tundra-wind-grass") || Species == TEXT("species/tundra-seed-sedge"))
		{
			// Reuse the existing 50 cm / 6 cm motion bucket within the sphere envelope.
			return {0.22f, 50.0f, 6.0f, false};
		}
		if (Species == TEXT("species/tundra-ribbon-grass"))
		{
			// Let the shorter blades catch the front before the tallest tips do.
			return {1.0f, 35.0f, 18.0f, false, 1.0f};
		}
		if (Species == TEXT("species/tundra-cushion-grass"))
		{
			return {0.22f, 50.0f, 6.0f, false};
		}
		if (Species == TEXT("species/tundra-frost-reed"))
		{
			return {0.20f, 90.0f, 6.0f, false};
		}
		if (Species == TEXT("species/tundra-dwarf-willow"))
		{
			return {0.16f, 60.0f, 4.0f, false};
		}
		if (Species == TEXT("species/tundra-willow-thicket"))
		{
			return {0.21f, 60.0f, 6.0f, false};
		}
		if (Species == TEXT("species/tundra-juniper-mat"))
		{
			// The low mat is only about 22 cm tall before instance scale. Give it a
			// short root mask so the branch tips participate without lifting the base.
			return {0.23f, 22.0f, 4.0f, false};
		}
		if (Species == TEXT("species/desert-saltbush") || Species == TEXT("species/desert-wildflowers"))
		{
			// Bucket 41 stays separate from damiana/myrrh's bucket 46 (65 cm / 5 cm).
			return {0.16f, 60.0f, 4.0f, false};
		}
		if (Species.StartsWith(TEXT("species/desert-cushion-")))
		{
			return {0.18f, 8.0f, 1.1f, false, 0.23f};
		}
		if (Species.StartsWith(TEXT("species/desert-succulent-")))
		{
			return {0.10f, 19.0f, 1.1f, false, 0.23f};
		}
		if (Species == TEXT("species/desert-spear-rosette"))
		{
			return {0.08f, 65.0f, 2.0f, false};
		}
		if (Species == TEXT("species/desert-spreading-grass"))
		{
			return {0.22f, 50.0f, 6.0f, false};
		}
		if (Species == TEXT("species/desert-seedhead-grass") || Species == TEXT("species/herb-wormwood"))
		{
			// A separate strength bucket keeps the taller root mask out of other MIDs.
			return {0.30f, 95.0f, 6.0f, false};
		}
		if (Species == TEXT("species/desert-wind-grass") || Species == TEXT("species/dry-tuft"))
		{
			return {0.71f, 41.0f, 9.0f, false, 0.0f};
		}
		if (Species == TEXT("species/desert-shrub") || Species == TEXT("species/desert-dead-scrub"))
		{
			return {0.28f, 53.0f, 4.0f, false, 0.23f};
		}
		if (Species == TEXT("species/herb-damiana") || Species == TEXT("species/herb-myrrh"))
		{
			// 32 cm geometry plus bounded sway inside 45 cm clearance, scale >= 0.90.
			return {0.18f, 65.0f, 5.0f, false};
		}
		if (Species == TEXT("species/short-grass") ||
			Species == TEXT("species/short-grass-bent") ||
			Species == TEXT("species/short-grass-spreading") ||
			Species == TEXT("species/short-grass-dense"))
		{
			return {0.55f, 40.0f, 0.0f, true};
		}
		if (Species == TEXT("species/forest-tall-fern"))
		{
			// 158.1 cm geometry inside the 174 cm envelope, minimum scale 0.92.
			// The bend mask reaches full influence below the highest tip so the
			// lower fronds participate. This is a flex height, not mesh height.
			return {0.9f, 120.0f, 12.0f, false, 1.0f};
		}
		if (Species == TEXT("species/herb-yarrow") || Species == TEXT("species/herb-comfrey") ||
			Species == TEXT("species/herb-mugwort") || Species == TEXT("species/herb-ginseng") ||
			Species == TEXT("species/herb-shadowroot") || Species == TEXT("species/herb-soulweed"))
		{
			// Largest herb radius is 40.01 cm inside a 50 cm envelope (scale >= 0.92).
			return {0.25f, 85.0f, 7.5f, false, 0.6f};
		}
		return {};
	}
};
