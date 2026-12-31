#pragma once

#include "AcMusicParameters.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/Function.h"
#include "Util/AcSpringAridity.h"

#include "AcSeasonCover.ush"

class UAcWorldStreamer;

// #8155: Winter's climate shelter. Zero takes Winter in full. One suppresses Winter except for the local
// grass and orchard response on watered desert ground (AcSpringMeadow.ush). Each landblock's
// value comes from the warm regions the world data names (the named-region table, Resources/Music/named_regions_v1.json,
// built from the cell DAT) and the tropical palm scenery encoded in the terrain words (#8266): the share of warm land
// among all land in a Gaussian window of its neighbours, so the sea between islands is neutral and a warm island's
// coast is as sheltered as its interior, while land beside a warm biome blends smoothly. The field lives on the
// landblock-corner lattice of AcSpringAridity (its Sample and BlockCorners), so the near terrain, the far tiles and
// every point sample agree, with no seam at a landblock edge.
// #8138: the desert's aridity (AcSpringAridity) is the second term, joined block by block in Combine.
namespace AcWinterShelter
{
	inline constexpr int32 Radius = 3;
	inline constexpr float Sigma = 1.5f;
	/** Where an on-or-off Winter decision (the weather's snow climate, the snow gates, footstep crunch) turns. */
	inline constexpr float ShelteredAt = 0.5f;

	// Use the named land components so neighbouring islands keep their own climate.
	EAcMusicNamedRegion RegionAt(uint32 LandblockWord);

	FLinearColor ShelterCorners(const UAcWorldStreamer& Streamer, uint32 Word);

	// The flower planner and leaf beds share a local ground classification.
	// One Marae block can span the boundary between meadow and swamp.
	inline uint8 MaraeDressingType(uint8 Type, const FLinearColor& Corners, float U, float V)
	{
		if (FMath::BiLerp(Corners.R, Corners.G, Corners.B, Corners.A, U, V) >= ShelteredAt)
		{
			return 0xff;
		}
		return Type == 14 ? 1 : Type;
	}

	inline bool IsTropicalIsland(EAcMusicNamedRegion Region)
	{
		return Region == EAcMusicNamedRegion::AphusLassel || Region == EAcMusicNamedRegion::VesayenIsles ||
			Region == EAcMusicNamedRegion::Vissidal || Region == EAcMusicNamedRegion::DarkIsle;
	}

	/**
	 * #8907: a named region whose land Winter leaves bare, counted as warm land below. The tropical islands, and the
	 * Northern Direlands: the Remastered canyon and wash biome around Fort Tethana, whose ground reads dry in Winter.
	 * Its roofs, wall tops, crowns, footsteps and weather follow that ground through this one shelter field.
	 */
	inline bool IsSnowlessRegion(EAcMusicNamedRegion Region)
	{
		return IsTropicalIsland(Region) || Region == EAcMusicNamedRegion::NorthernDirelands;
	}

	// Marae Lassel uses SemiBarrenRock (14) even in the upland meadow.
	// The Region's scenery slots distinguish broadleaves (2), firs (10)
	// and ferns (19) from lowland scrub (22/23) and swamp trees (30).
	// On moss and dark moss, keep the mixed fir scenes temperate.
	inline bool IsMaraeGrove(uint8 Type, uint8 Slot)
	{
		return Type == 4 || Type == 5 || (Type == 8 && Slot == 0) ||
			(Type == 14 && (Slot == 22 || Slot == 23 || Slot == 30)) ||
			(Type == 28 && Slot != 18) || (Type == 29 && Slot != 12 && Slot != 20);
	}

	/**
	 * #8266: whether a raw AC terrain word selects one of the Region DAT's tropical palm scene types (SceneTypes
	 * 31..38 in 0x13000000, which place the beach and oasis palms 0x020004B1/0x020004B2/0x020004BB/0x020004BC).
	 * Checked against both TerrainType (bits 2-6) and SceneSlot (bits 11-15) so snowy pine slots on Snow/Ice are never
	 * mistaken for palms.
	 */
	inline bool IsPalmScene(uint16 TerrainWord)
	{
		const uint8 Type = static_cast<uint8>((TerrainWord >> 2) & 0x1fu);
		const uint8 Slot = static_cast<uint8>(TerrainWord >> 11);
		if (Slot >= 25 && Slot <= 30)
		{
			// Grassland, LushGrass, MarshSparseSwamp, PackedDirt, PatchyDirt, PatchyGrassland,
			// sand-yellow, sand-grey, sand-rockStrewn, forestfloor, DarkMoss -> SceneTypes 31..38.
			return Type == 1 || Type == 3 || Type == 4 || (Type >= 7 && Type <= 12) || Type == 21 || Type == 29;
		}
		// Oasis palm slots on yellow and grey sand (slots 9..12 -> SceneTypes 34..36).
		return (Type == 10 || Type == 11) && Slot >= 9 && Slot <= 12;
	}

	/**
	 * A landblock's ground as fractions of its own vertices: land (not water), warm land (in a snowless region or carrying
	 * a tropical grove), and grove land alone. Arid desert shelter stays exclusively in AcSpringAridity.
	 */
	struct FBlockClimate
	{
		float WarmLand = 0.0f;
		float Land = 0.0f;
		float GroveLand = 0.0f;
	};

	/** Count a landblock's own vertices from its raw terrain words, indexed X * Dimension + Y. */
	inline FBlockClimate CountBlock(TConstArrayView<uint16> Terrain, int32 Dimension, EAcMusicNamedRegion Region)
	{
		FBlockClimate Climate;
		const int32 Own = Dimension - 1;
		if (Own <= 0 || Terrain.Num() != Dimension * Dimension)
		{
			return Climate;
		}
		int32 Warm = 0;
		int32 Grove = 0;
		int32 Land = 0;
		for (int32 X = 0; X < Own; ++X)
		{
			for (int32 Y = 0; Y < Own; ++Y)
			{
				const uint16 Word = Terrain[X * Dimension + Y];
				const uint8 Type = static_cast<uint8>((Word >> 2) & 0x1fu);
				if (AcSpringAridity::IsWaterType(Type))
				{
					continue;
				}
				++Land;
				const bool bGrove = IsPalmScene(Word) || (Region == EAcMusicNamedRegion::MaraeLassel &&
					IsMaraeGrove(Type, static_cast<uint8>(Word >> 11)));
				if (bGrove)
				{
					++Grove;
				}
				if (IsSnowlessRegion(Region) || bGrove)
				{
					++Warm;
				}
			}
		}
		const float Count = static_cast<float>(Own * Own);
		Climate.WarmLand = Warm / Count;
		Climate.Land = Land / Count;
		Climate.GroveLand = Grove / Count;
		return Climate;
	}

	/** A block's ground; a missing or out-of-world block is no land. */
	using FClimateLookup = TFunctionRef<FBlockClimate(int32 BlockX, int32 BlockY)>;

	/** The shelter of block (BlockX, BlockY), 0..1: its window's warm share of land, eased so warm islands and palm groves read whole. */
	inline float BlockValue(int32 BlockX, int32 BlockY, FClimateLookup Ground)
	{
		float WarmLand = 0.0f;
		float GroveLand = 0.0f;
		float Land = 0.0f;
		for (int32 DX = -Radius; DX <= Radius; ++DX)
		{
			for (int32 DY = -Radius; DY <= Radius; ++DY)
			{
				const float W = FMath::Exp(-static_cast<float>(DX * DX + DY * DY) / (2.0f * Sigma * Sigma));
				const FBlockClimate Block = Ground(BlockX + DX, BlockY + DY);
				WarmLand += W * Block.WarmLand;
				GroveLand += W * Block.GroveLand;
				Land += W * Block.Land;
			}
		}
		if (Land <= 0.0f)
		{
			return 0.0f;
		}
		const float WarmShelter = AcSeasonSmoothStep(0.15f, 0.85f, WarmLand / Land);
		// Narrow palm groves and Marae's jungle and swamp reach full shelter in their interiors while
		// still easing smoothly across several landblocks (steepest single-block step < 0.6).
		const float GroveShelter = AcSeasonSmoothStep(0.05f, 0.55f, GroveLand / Land);
		return FMath::Max(WarmShelter, GroveShelter);
	}

	/**
	 * #8138: a block's shelter from its warm-region value and its Spring aridity (AcSpringAridity::BlockValue). A desert,
	 * including its grass towns, retains the sheltered weather climate. Either term alone shelters a place.
	 */
	inline float Combine(float Warm, float Arid)
	{
		return FMath::Max(AcSeasonClamp01(Warm), AcSeasonClamp01(Arid));
	}

	/** Winter's terrain affinity, cover or load at a place with shelter Shelter: reduced to nothing as it reaches 1. */
	inline float Apply(float Value, float Shelter)
	{
		return Value * (1.0f - AcSeasonClamp01(Shelter));
	}
}
