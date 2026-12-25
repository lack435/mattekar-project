#pragma once

#include "CoreMinimal.h"

// ACBD-HISM material ABI. P1B initializes the ADR 0016 snow slots; ADR 0030 P3 owns their
// reactive updates and material consumption. The block builder (UAcBiomeDressingDomain) allocates
// the shared prefix plus its material's extension per HISM group, and the surface-response
// presentation resolver writes
// the snow-history slots each tick; the two live in separate translation units, so the layout is
// defined once here to keep the contract from drifting apart.
static constexpr int32 SurfaceSnowHistoryCustomData = 0;
static constexpr int32 SurfaceSnowHistoryModeCustomData = 1;
static constexpr int32 VariationCustomData = 2;
/** The shared prefix every dressing HISM carries and surface response registers. */
static constexpr int32 BiomeCustomDataFloats = 3;
// ACBD-HISM-v2 appends material-specific floats after the shared prefix. Dressing groups (the
// M_BiomeFoliage family and everything else that is not the volcanic wall) carry the ADR 0049
// ground-cover tint at 3, a signed shade offset (0: unchanged); the volcanic wall keeps its own
// extension (AcVolcanicWall::CustomDataFloats).
static constexpr int32 FieldTintCustomData = 3;
// ACBD-HISM-v3 (ADR 0062, #7915) appends the winter load at 4, computed once at the instance root as the block
// streams (UAcWorldStreamer::SampleWinterLoad). Excess over one buries grass. M_BiomeFoliage multiplies the
// capped fraction by MPC_AcWorld.SeasonWinter for the components whose winter
// role (AcPrimitiveDataSlots::BiomeWinterRole) asks for a response. The volcanic wall has no float 4.
static constexpr int32 WinterCoverCustomData = 4;
// ACBD-HISM-v4 (#8111) appends Spring aridity at 5, sampled at the root (UAcWorldStreamer::SampleSpringAridity). The
// short grass's Spring flush keeps only AcSeasonSpringAridMeadow of its green-up there.
static constexpr int32 SpringAridityCustomData = 5;
static constexpr int32 DressingCustomDataFloats = 6;
// Grass and herbs append the Autumn exposure and woodland blend at the root. The live MPC weight
// drives the change without rebuilding the instances.
static constexpr int32 AutumnExposureCustomData = 6;
static constexpr int32 AutumnWoodlandCustomData = 7;
static constexpr int32 GrassCustomDataFloats = 8;
// Only coarse pasture plants and fern clumps carry a stand sample.
static constexpr int32 AutumnStandCustomData = 8;
static constexpr int32 PastureCustomDataFloats = AutumnStandCustomData + 1;

// How a dressing component responds to winter, in AcPrimitiveDataSlots::BiomeWinterRole. 0 (the default, and every
// component that never sets it) is no response.
enum class EAcBiomeWinterRole : uint8
{
	/** Stones, mushrooms and anything unclassified keep their look. */
	None = 0,
	/** Grass goes to straw and settles shorter, so only straw tips stand above settled snow. */
	Grass = 1,
	/** Woody scrub and evergreen shrubs mute to a dry olive-brown and keep their height. */
	DormantLeaf = 2,
	/** Bright flowers are culled; a few dull stems remain. */
	Flower = 3,
	/** Ferns, herbs and weeds die back: most are culled, the few that stay stand as pale dried stems. */
	Herb = 4,
	/** Clover and runners dry on exposed ground and sink beneath settled snow. */
	CreepingHerb = 5,
	/** Fallen leaves and needles show through the gaps in settled snow. */
	Litter = 6,
	/** Tall wetland sedge dries in winter without the lawn's height loss or white tips. */
	Sedge = 7,
};
