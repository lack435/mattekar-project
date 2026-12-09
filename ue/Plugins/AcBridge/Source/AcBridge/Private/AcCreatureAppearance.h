#pragma once

#include "CoreMinimal.h"
#include "Misc/SecureHash.h"

struct AcBridgeFrame;
struct FAcNativeOriginalViewFrame;

// The retail Corpse template. A creature's corpse is a new object of this template
// that copies the creature's setup and ObjDesc, never its own template (#1526).
constexpr uint32 AcCorpseWeenieClassId = 21;

// A body dressed as a creature: a creature, or a creature's corpse, which draws the creature's
// setup and part swaps. Both take the per-part Restored outfit, and with it the creature
// replacement's worn-garment gate (#6057). Other animated setups (doors, levers) are neither.
inline bool AcIsCreatureBody(bool bIsCreature, uint32 WeenieClassId)
{
	return bIsCreature || WeenieClassId == AcCorpseWeenieClassId;
}

/** One object's appearance channels, as the bridge mirrors its applied ObjDesc. */
struct FAcCreatureAppearanceInput
{
	struct FPalette
	{
		uint32 PartIndex = 0;
		uint32 BaseDid = 0;
		TArrayView<const uint32> Colors;
		uint32 PaletteIndex = 0; // frame slot, for callers' change detection; not hashed
	};
	TArray<TPair<uint32,uint32>> Textures;
	TArray<TPair<uint32,uint32>> PartSwaps;
	TArray<FPalette> Palettes;
};

/**
 * Collect ObjectId's texture overrides, part swaps and composed palettes. False when a
 * required channel is truncated. The paired native presentation frame supplies part-scoped
 * texture changes independently of the flat override channel.
 */
bool AcGatherCreatureAppearance(const AcBridgeFrame& Frame, uint32 ObjectId, FAcCreatureAppearanceInput& Out,
	const FAcNativeOriginalViewFrame* NativeFrame = nullptr);

/**
 * Canonical appearance identity (ADR 0045): SHA-1 over the sorted channels encoded as
 * little-endian uint32 words. tools/creature_pilot/appearance.py is the mirror; both
 * pin the same fixture digest.
 */
FSHAHash AcHashCreatureAppearance(FAcCreatureAppearanceInput Input);
