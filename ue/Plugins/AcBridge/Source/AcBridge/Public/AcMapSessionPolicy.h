#pragma once

#include "CoreMinimal.h"

struct FAcMapPlayerState;
enum class EMattekarMapPlayerPositionState : uint8;

/** Pure ADR 0026 P3 lifecycle and snapshot matching policy. */
namespace AcMapSessionPolicy
{
	ACBRIDGE_API bool IsConfirmedExit(bool bContextInWorld,
		bool bFrameAvailable, bool bFrameInWorld);
	ACBRIDGE_API bool AcceptMarker(const FAcMapPlayerState& State,
		uint32 BridgeEpoch, uint32 PlayerIid, uint64 ObservedFrame);
	ACBRIDGE_API bool IsPlayerGenerationChanged(const FAcMapPlayerState& State,
		uint32 LastBridgeEpoch, uint32 LastPlayerEpoch, uint32 LastPlayerIid);
	ACBRIDGE_API EMattekarMapPlayerPositionState ResolveUnavailablePositionState(
		bool bEnclosedInteriorKnown);
}
