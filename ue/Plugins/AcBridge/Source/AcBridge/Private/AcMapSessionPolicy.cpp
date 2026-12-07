#include "AcMapSessionPolicy.h"

#include "AcBridgeReaderTypes.h"
#include "AcMapModel.h"

bool AcMapSessionPolicy::IsConfirmedExit(bool bContextInWorld,
	bool bFrameAvailable, bool bFrameInWorld)
{
	return !bContextInWorld && bFrameAvailable && !bFrameInWorld;
}

bool AcMapSessionPolicy::AcceptMarker(const FAcMapPlayerState& State,
	uint32 BridgeEpoch, uint32 PlayerIid, uint64 ObservedFrame)
{
	return State.bSnapshotValid && State.bMarkerValid &&
		State.BridgeEpoch == BridgeEpoch && State.PlayerIid == PlayerIid &&
		State.ObservedFrame == ObservedFrame;
}

bool AcMapSessionPolicy::IsPlayerGenerationChanged(const FAcMapPlayerState& State,
	uint32 LastBridgeEpoch, uint32 LastPlayerEpoch, uint32 LastPlayerIid)
{
	return State.BridgeEpoch != LastBridgeEpoch ||
		State.PlayerEpoch != LastPlayerEpoch || State.PlayerIid != LastPlayerIid;
}

EMattekarMapPlayerPositionState AcMapSessionPolicy::ResolveUnavailablePositionState(
	bool bEnclosedInteriorKnown)
{
	return bEnclosedInteriorKnown
		? EMattekarMapPlayerPositionState::EnclosedInterior
		: EMattekarMapPlayerPositionState::Unavailable;
}
