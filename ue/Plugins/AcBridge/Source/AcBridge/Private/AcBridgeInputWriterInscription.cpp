// #4010 (v161): UE's inscription for an item; the bridge's answer is read by FAcBridgeReader::ReadInscriptionAnswer.

#include "AcBookCodePage.h"
#include "AcBridgeInputWriter.h"
#include "HAL/PlatformMisc.h"

bool FAcBridgeInputWriter::SubmitInscription(uint32 BridgeEpoch, uint32 Iid, const FString& Text, uint32& OutPublishSeq)
{
	OutPublishSeq = 0u;
	if (!Shared || Iid == 0u || !TryLockInput())
	{
		return false;
	}
	AcInscriptionTransport& Mailbox = Shared->inscription;
	bool bSent = false;
	int32 Length = 0;
	if (Shared->control.magic == AC_BRIDGE_MAGIC && Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Mailbox.publish_seq == Mailbox.answered_seq &&
		AcBookCodePage::Encode(Text, Mailbox.text, static_cast<int32>(AC_INSCRIPTION_TEXT_MAX), Length))
	{
		Mailbox.bridge_epoch = BridgeEpoch;
		Mailbox.iid = Iid;
		Mailbox.text_length = static_cast<uint32>(Length);
		FPlatformMisc::MemoryBarrier();
		Mailbox.publish_seq = AcBridge_CraftingSeqNext(Mailbox.publish_seq);
		OutPublishSeq = Mailbox.publish_seq;
		bSent = true;
	}
	UnlockInput();
	return bSent;
}
