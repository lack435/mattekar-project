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
static constexpr int32 DressingCustomDataFloats = 4;
