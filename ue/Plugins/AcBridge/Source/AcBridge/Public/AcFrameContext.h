#pragma once

#include "CoreMinimal.h"
#include "AcPresentationFrame.h"

/** Keep fail-safe rendering suppression distinct from player-facing interior certainty. */
struct FAcInteriorClassification
{
	bool bSuppressOverworld = false;
	bool bEnclosedInteriorKnown = false;

	static constexpr FAcInteriorClassification Resolve(bool bInEnvCell,
		bool bCellClassificationKnown, bool bCellSeenOutside)
	{
		return {
			bInEnvCell && (!bCellClassificationKnown || !bCellSeenOutside),
			bInEnvCell && bCellClassificationKnown && !bCellSeenOutside,
		};
	}
};

/**
 * Per-tick frame snapshot handed to the registered domains (ADR 0010): the subsystem copies
 * the active shared-memory frame once per Tick, builds this context, and dispatches it to
 * every UAcDomain in registration order. Deliberately a plain non-UHT header so the protocol
 * header stays out of UCLASS headers -- domains that need protocol structs include this (or
 * the protocol header) in their .cpp only.
 */
// FAcFrameContextV2 is declared in AcPresentationFrame.h so the immutable
// publication and its read-only provider handle remain one contract.
