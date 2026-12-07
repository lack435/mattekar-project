// ADR 0035 P1 (v112, #2191): the spell-favorite editing channel's UE side -- publish one edit of the
// open spell tab (v116: or open a tab; v119: or append to another tab; v133: or place on any tab, optionally out
// of a source tab), read the bridge's ack. UAcActionBarDomain owns the one edit in flight.

#include "AcBridgeInputWriter.h"
#include "HAL/PlatformMisc.h"

uint32 FAcBridgeInputWriter::RequestSpellFavorite(uint32 Op, uint32 SpellId, uint32 Tab, uint32 Position,
	uint32 ExpectedTabCount, uint32 SourceTabPlusOne)
{
	// SELECT_TAB (v116, #2227) names a tab, not a spell.
	if (Shared == nullptr || Op == AC_SPELL_FAVORITE_OP_NONE ||
		(SpellId == 0u && Op != AC_SPELL_FAVORITE_OP_SELECT_TAB) || !TryLockInput())
	{
		return 0u;
	}
	uint32 Seq = 0u;
	if (Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION)
	{
		Seq = AcBridge_RequestSpellFavorite(Shared, Op, SpellId, Tab, Position, ExpectedTabCount, SourceTabPlusOne);
	}
	UnlockInput();
	if (Seq != 0u)
	{
		NoteCommand();
	}
	return Seq;
}

bool FAcBridgeInputWriter::ReadSpellFavoriteAck(FAcSpellFavoriteAckState& Out) const
{
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const volatile AcSpellFavoriteAck* Ack = &Shared->spell_favorite_ack;
	for (int32 Attempt = 0; Attempt < 4; ++Attempt)
	{
		const uint32 Before = Ack->seq;
		if ((Before & 1u) != 0u)
		{
			continue;
		}
		FPlatformMisc::MemoryBarrier();
		FAcSpellFavoriteAckState Copy;
		Copy.BridgeEpoch = Ack->bridge_epoch;
		Copy.RequestSeq = Ack->request_seq;
		Copy.Op = Ack->op;
		Copy.SpellId = Ack->spell_id;
		Copy.Result = Ack->result;
		Copy.ObservedIndex = Ack->observed_index;
		Copy.ObservedCount = Ack->observed_count;
		FPlatformMisc::MemoryBarrier();
		if (Ack->seq == Before)
		{
			Out = Copy;
			return true;
		}
	}
	return false;
}

bool FAcBridgeInputWriter::SubmitSpellEndowmentRequest(uint32 BridgeEpoch, uint32 Operation, uint32 Tab, uint32 ItemIid,
	uint32& OutPublishSeq)
{
	// v146 (#3209): the spell-bar endowment's request; the bridge takes one per frame.
	OutPublishSeq = 0u;
	if (Shared == nullptr || Operation == AC_SPELL_ENDOWMENT_OP_NONE || ItemIid == 0u || !TryLockInput())
	{
		return false;
	}
	AcSpellEndowmentRequest& Mailbox = Shared->spell_endowment.request;
	const bool bReady = Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Mailbox.schema == AC_SPELL_ENDOWMENT_SCHEMA && Mailbox.publish_seq == Mailbox.accepted_seq;
	if (!bReady)
	{
		UnlockInput();
		return false;
	}
	Mailbox.bridge_epoch = BridgeEpoch;
	Mailbox.operation = Operation;
	Mailbox.tab = Tab;
	Mailbox.item_iid = ItemIid;
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = AcBridge_CraftingSeqNext(Mailbox.publish_seq);
	OutPublishSeq = Mailbox.publish_seq;
	UnlockInput();
	return true;
}
