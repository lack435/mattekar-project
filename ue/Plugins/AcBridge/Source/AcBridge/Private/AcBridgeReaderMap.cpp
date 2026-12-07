#include "AcBridgeReader.h"

#include "AcCore/AcLandCoordinates.h"
#include "HAL/PlatformMisc.h"
#include "Math/UnrealMathUtility.h"

bool FAcBridgeReader::ReadMapPlayer(FAcMapPlayerState& Out) const
{
	if (IsNative())
	{
		return ReadNativeMapPlayer(Out);
	}
	if (Shared == nullptr)
	{
		return false;
	}
	const AcMapPlayerSnapshot& Source = Shared->map_player;
	const uint32 Seq = Source.seq;
	if ((Seq & 1u) != 0u)
	{
		return false;
	}

	FPlatformMisc::MemoryBarrier();
	AcMapPlayerSnapshot Copy{};
	FMemory::Memcpy(&Copy, &Source, sizeof(Copy));
	FPlatformMisc::MemoryBarrier();
	if (Source.seq != Seq)
	{
		return false;
	}

	return DecodeMapPlayerSnapshot(Copy, Out);
}

bool FAcBridgeReader::ReadNativeMapPlayer(FAcMapPlayerState& Out) const
{
	// The native session's map player (#7112), as the bridge's snapshot reads it: the player's cell from this frame,
	// outside (a marker and coordinates) when it is a land cell. A teleport starts a new player generation.
	if (!NativeEpoch || !NativeFrame)
	{
		return false;
	}
	const AcFrameHeader& Header = NativeFrame->header;
	const uint32 PlayerIid = Header.player_object_id;
	if (PlayerIid == 0u || Header.frame_index == 0u)
	{
		return false;
	}
	const uint32 Count = FMath::Min<uint32>(Header.object_count, AC_BRIDGE_MAX_OBJECTS);
	const AcObject* Player = nullptr;
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		if (NativeFrame->objects[Index].object_id == PlayerIid)
		{
			Player = &NativeFrame->objects[Index];
			break;
		}
	}
	if (!Player || Player->cell_id == 0u)
	{
		return false;
	}
	FAcMapPlayerState Result;
	Result.bSnapshotValid = true;
	Result.BridgeEpoch = NativeEpoch;
	Result.PlayerEpoch = GetNativeTeleportSequence();
	Result.PlayerIid = PlayerIid;
	Result.ObservedFrame = Header.frame_index;
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	if (AcCore::FindLandCellCoordinates(Player->cell_id, EastWest, NorthSouth))
	{
		Result.bMarkerValid = true;
		Result.bCoordinateQueryValid = true;
		Result.CoordinateEastWest = EastWest;
		Result.CoordinateNorthSouth = NorthSouth;
	}
	Out = MoveTemp(Result);
	return true;
}

bool FAcBridgeReader::DecodeMapPlayerSnapshot(const AcMapPlayerSnapshot& Copy,
	FAcMapPlayerState& Out)
{
	constexpr uint32 AllowedFlags = AC_MAP_PLAYER_SNAPSHOT_VALID |
		AC_MAP_PLAYER_MARKER_VALID | AC_MAP_PLAYER_COORDINATE_QUERY_VALID;
	if (Copy.schema != AC_MAP_PLAYER_SCHEMA ||
		Copy.byte_size != sizeof(AcMapPlayerSnapshot) ||
		Copy._reserved != 0u ||
		(Copy.flags & ~AllowedFlags) != 0u ||
		(Copy.flags & AC_MAP_PLAYER_MARKER_VALID) != 0u &&
			(Copy.flags & AC_MAP_PLAYER_SNAPSHOT_VALID) == 0u ||
		(Copy.flags & AC_MAP_PLAYER_COORDINATE_QUERY_VALID) != 0u &&
			(Copy.flags & AC_MAP_PLAYER_MARKER_VALID) == 0u ||
		!FMath::IsFinite(Copy.coordinate_east_west) ||
		!FMath::IsFinite(Copy.coordinate_north_south))
	{
		return false;
	}

	const bool bSnapshotValid = (Copy.flags & AC_MAP_PLAYER_SNAPSHOT_VALID) != 0u;
	if (bSnapshotValid && (Copy.bridge_epoch == 0u || Copy.player_epoch == 0u ||
		Copy.player_iid == 0u || Copy.observed_frame == 0u))
	{
		return false;
	}
	if (!bSnapshotValid && (Copy.flags != 0u || Copy.player_iid != 0u))
	{
		return false;
	}
	if ((Copy.flags & AC_MAP_PLAYER_COORDINATE_QUERY_VALID) == 0u &&
		(Copy.coordinate_east_west != 0.0 || Copy.coordinate_north_south != 0.0))
	{
		return false;
	}

	FAcMapPlayerState Result;
	Result.bSnapshotValid = bSnapshotValid;
	Result.bMarkerValid = (Copy.flags & AC_MAP_PLAYER_MARKER_VALID) != 0u;
	Result.bCoordinateQueryValid =
		(Copy.flags & AC_MAP_PLAYER_COORDINATE_QUERY_VALID) != 0u;
	Result.BridgeEpoch = Copy.bridge_epoch;
	Result.PlayerEpoch = Copy.player_epoch;
	Result.PlayerIid = Copy.player_iid;
	Result.ObservedFrame = Copy.observed_frame;
	Result.CoordinateEastWest = Copy.coordinate_east_west;
	Result.CoordinateNorthSouth = Copy.coordinate_north_south;
	Out = MoveTemp(Result);
	return true;
}
