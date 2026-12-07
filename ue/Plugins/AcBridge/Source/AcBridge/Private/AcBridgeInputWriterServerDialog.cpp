// v138 (#2902): the server dialog answer; the dialogs are read by FAcBridgeReader::ReadServerDialogs.

#include "AcBridgeInputWriter.h"

#include "HAL/PlatformMisc.h"

bool FAcBridgeInputWriter::SubmitServerDialogResponse(uint32 BridgeEpoch, uint32 Serial, bool bYes)
{
	if (Shared == nullptr || Serial == 0u || !TryLockInput())
	{
		return false;
	}
	AcServerDialogResponse& Response = Shared->server_dialogs.response;
	const bool bReady = Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Response.schema == AC_SERVER_DIALOG_SCHEMA && Response.publish_seq == Response.accepted_seq;
	if (!bReady)
	{
		UnlockInput();
		return false;
	}
	Response.bridge_epoch = BridgeEpoch;
	Response.serial = Serial;
	Response.decision = bYes ? AC_SERVER_DIALOG_DECISION_YES : AC_SERVER_DIALOG_DECISION_NO;
	FPlatformMisc::MemoryBarrier();
	Response.publish_seq = AcBridge_CraftingSeqNext(Response.publish_seq);
	UnlockInput();
	return true;
}
