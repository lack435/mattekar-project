// v139 (#2903): the barber request; the session is read by FAcBridgeReader::ReadBarberSession.

#include "AcBridgeInputWriter.h"

#include "HAL/PlatformMisc.h"

bool FAcBridgeInputWriter::SubmitBarberRequest(uint32 BridgeEpoch, uint32 SessionGeneration,
	const FAcBarberRequest& Request, uint32& OutPublishSeq)
{
	OutPublishSeq = 0u;
	if (Shared == nullptr || Request.Operation == AC_BARBER_OP_NONE || !TryLockInput())
	{
		return false;
	}
	AcBarberRequest& Mailbox = Shared->barber.request;
	const bool bReady = Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Mailbox.schema == AC_BARBER_SCHEMA && Mailbox.publish_seq == Mailbox.accepted_seq;
	if (!bReady)
	{
		UnlockInput();
		return false;
	}
	Mailbox.bridge_epoch = BridgeEpoch;
	Mailbox.session_generation = SessionGeneration;
	Mailbox.operation = Request.Operation;
	Mailbox.target = Request.Target;
	Mailbox.value = Request.Value;
	Mailbox.shade = Request.Shade;
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = AcBridge_CraftingSeqNext(Mailbox.publish_seq);
	OutPublishSeq = Mailbox.publish_seq;
	UnlockInput();
	return true;
}
