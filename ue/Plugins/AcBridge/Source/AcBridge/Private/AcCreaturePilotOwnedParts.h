#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"

/**
 * Optional payload parts.json (mattekar-authored-creature-parts-1): the retail part swaps this payload models itself
 * (ADR 0056 section 4). A look whose clothing table swaps in a creature-only part, the armoured banderling's capped
 * head, is drawn whole by a payload authored for that look, so the swap needs no worn remaster: a creature whose every
 * swapped part is listed here, with the same GfxObj, stays on the payload. Without the file a payload owns no swaps.
 */
struct FAcCreaturePilotOwnedParts
{
	/** The client's part-swap index keeps parts below 256. */
	static constexpr int32 PartLimit = 256;
	/** The GfxObj each listed Local part swaps in. */
	TMap<int32,uint32> GfxByPart;
	/** True when every non-zero entry of PartGfx (indexed by Local part) is listed here with that GfxObj. */
	bool OwnsEverySwap(TConstArrayView<uint32> PartGfx) const;
};

bool AcReadCreaturePilotOwnedParts(const FString& Json, FAcCreaturePilotOwnedParts& OutParts, FString& OutError);
/** An absent file is valid and leaves OutParts empty; a malformed one is an error. */
bool AcLoadCreaturePilotOwnedParts(const FString& Directory, FAcCreaturePilotOwnedParts& OutParts, FString& OutError);
