// #3019 (v144): the secure trade request; the session is read by FAcBridgeReader::ReadTradeSession.

#include "AcBridgeInputWriter.h"
#include "HAL/PlatformMisc.h"

bool FAcBridgeInputWriter::SubmitTradeRequest(uint32 BridgeEpoch, uint32 SessionGeneration, uint32 Operation,
	uint32 TargetIid, uint32& OutPublishSeq)
{
	OutPublishSeq = 0u;
	if (Shared == nullptr || Operation == AC_TRADE_OP_NONE || !TryLockInput())
	{
		return false;
	}
	AcTradeRequest& Mailbox = Shared->trade.request;
	const bool bReady = Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Mailbox.schema == AC_TRADE_SCHEMA && Mailbox.publish_seq == Mailbox.accepted_seq;
	if (!bReady)
	{
		UnlockInput();
		return false;
	}
	Mailbox.bridge_epoch = BridgeEpoch;
	Mailbox.session_generation = SessionGeneration;
	Mailbox.operation = Operation;
	Mailbox.target_iid = TargetIid;
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = AcBridge_CraftingSeqNext(Mailbox.publish_seq);
	OutPublishSeq = Mailbox.publish_seq;
	UnlockInput();
	return true;
}
