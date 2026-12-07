#include "AcBridgeReader.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"

#include "HAL/PlatformMisc.h"

bool FAcBridgeReader::ReadTeleport(FAcTeleportState& Out) const
{
	if (NativeEpoch && NativeLobby)
	{
		FAcNativeTeleportState NativeTeleport{};
		if (NativeLobby->CopyNativeTeleport(NativeTeleport) != NativeEpoch)
		{
			return false;
		}
		Out = {};
		Out.NativeEpoch = NativeEpoch;
		Out.bActive = NativeTeleport.bActive;
		Out.TeleportSeq = NativeTeleport.Sequence;
		Out.DestCellId = NativeTeleport.DestinationCell;
		Out.DestLandblock = NativeTeleport.DestinationCell >> 16;
		Out.bNativeLogoffRequested = NativeTeleport.bLogoffVisualRequested;
		return true;
	}
	if (Shared == nullptr)
	{
		return false;
	}
	const AcTeleport& T = Shared->teleport;
	const uint32 S0 = T.seq;
	if (S0 & 1u)
	{
		return false; // writer mid-update
	}
	// No dirty check: the caller needs the CURRENT state each tick, not just on change.
	FPlatformMisc::MemoryBarrier();
	FAcTeleportState Tmp;
	Tmp.bActive = (T.flags & AC_TP_ACTIVE) != 0u;
	Tmp.bClientExited = (T.flags & AC_TP_CLIENT_EXITED) != 0u;
	Tmp.bClientWarpValid = (T.flags & AC_TP_CLIENT_WARP) != 0u;
	Tmp.bClientModeValid = (T.flags & AC_TP_CLIENT_MODE_VALID) != 0u;
	Tmp.bClientInPortalSpace = (T.flags & AC_TP_CLIENT_PORTAL) != 0u;
	Tmp.ClientWarp = T.client_warp;
	Tmp.TeleportSeq = T.teleport_seq;
	Tmp.DestLandblock = T.dest_landblock;
	Tmp.DestCellId = T.dest_cell_id;
	Tmp.HeldMs = T.held_ms;
	FPlatformMisc::MemoryBarrier(); // finish the copy before re-checking seq
	if (T.seq != S0)
	{
		return false; // lapped mid-copy -> retry next tick
	}
	Out = Tmp;
	return true;
}
