// ADR 0046 P3-14b (v98): the background appraisal channel's UE side -- publish a request, read the
// bridge's ack -- and the player-command timestamp background work yields to.

#include "AcBridgeInputWriter.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"

uint32 FAcBridgeInputWriter::RequestAppraisal(uint32 Iid)
{
	if (Shared == nullptr || Iid == 0u || !TryLockInput())
	{
		return 0u;
	}
	uint32 Seq = 0u;
	if (Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION)
	{
		Seq = AcBridge_RequestAppraisal(Shared, Iid);
	}
	UnlockInput();
	return Seq;
}

bool FAcBridgeInputWriter::ReadAppraisalAck(FAcAppraisalAckState& Out) const
{
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const volatile AcAppraisalAck* Ack = &Shared->appraisal_ack;
	for (int32 Attempt = 0; Attempt < 4; ++Attempt)
	{
		const uint32 Before = Ack->seq;
		if ((Before & 1u) != 0u)
		{
			continue;
		}
		FPlatformMisc::MemoryBarrier();
		FAcAppraisalAckState Copy;
		Copy.BridgeEpoch = Ack->bridge_epoch;
		Copy.RequestSeq = Ack->request_seq;
		Copy.Iid = Ack->iid;
		Copy.Result = Ack->result;
		FPlatformMisc::MemoryBarrier();
		if (Ack->seq == Before)
		{
			Out = Copy;
			return true;
		}
	}
	return false;
}

void FAcBridgeInputWriter::NoteCommand()
{
	LastCommandSeconds = FPlatformTime::Seconds();
}
