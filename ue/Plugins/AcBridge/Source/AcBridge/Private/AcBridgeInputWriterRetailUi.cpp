// v182 (#5387): a retail gameplay window moved or resized through its own MoveTo / ResizeTo, and (v195) shown or hidden
// through its own SetVisible; the layout is read by FAcBridgeReader::ReadRetailUiLayout.

#include "AcBridgeInputWriter.h"

#include "HAL/PlatformMisc.h"

bool FAcBridgeInputWriter::SubmitRetailSpellbook(const AcSpellbookRequest& Edit, uint32& OutSequence)
{
	if (!Shared || !AcSpellbook_ValidRequest(&Edit) || !TryLockInput())
	{
		return false;
	}
	AcSpellbookRequest& Mailbox = Shared->spellbook.request;
	const bool bReady = Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION && Mailbox.publish_seq == Mailbox.ack_seq;
	if (bReady)
	{
		const uint32 PreviousSequence = Mailbox.ack_seq;
		OutSequence = AcBridge_InventorySeqNext(PreviousSequence);
		Mailbox = Edit;
		Mailbox.ack_seq = PreviousSequence;
		Mailbox.publish_seq = OutSequence;
	}
	UnlockInput();
	return bReady;
}

bool FAcBridgeInputWriter::ReadRetailSpellbookDispatch(uint32 Sequence, const AcSpellbookRequest& Edit, uint32& OutResult)
{
	if (!Shared || Sequence == 0u || !TryLockInput())
	{
		return false;
	}
	const AcSpellbookRequest& Mailbox = Shared->spellbook.request;
	const bool bReady = Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Mailbox.ack_seq == Sequence && Mailbox.publish_seq == Sequence &&
		Mailbox.result != AC_SPELLBOOK_DISPATCH_NONE &&
		Mailbox.bridge_epoch == Edit.bridge_epoch && Mailbox.player_epoch == Edit.player_epoch &&
		Mailbox.player_iid == Edit.player_iid && Mailbox.operation == Edit.operation &&
		Mailbox.id == Edit.id && Mailbox.value == Edit.value;
	if (bReady)
	{
		OutResult = Mailbox.result;
	}
	UnlockInput();
	return bReady;
}

bool FAcBridgeInputWriter::RequestRetailUiWindow(uint32 ElementId, uint32 Op, int32 A, int32 B)
{
	const bool bKnownOp = Op == AC_RETAIL_UI_WINDOW_OP_MOVE || Op == AC_RETAIL_UI_WINDOW_OP_RESIZE ||
		Op == AC_RETAIL_UI_WINDOW_OP_SET_VISIBLE;
	if (Shared == nullptr || ElementId == 0u || !bKnownOp || !TryLockInput())
	{
		return false;
	}
	AcRetailUiWindowRequest& Request = Shared->retail_ui.request;
	const bool bReady = Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION && Request.publish_seq == Request.ack_seq;
	if (!bReady)
	{
		UnlockInput();
		return false;
	}
	Request.op = Op;
	Request.element_id = ElementId;
	Request.a = A;
	Request.b = B;
	FPlatformMisc::MemoryBarrier();
	Request.publish_seq = Request.publish_seq + 1u;
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::RequestRetailChatHistory(uint32& OutSequence)
{
	if (!Shared || !TryLockInput())
	{
		return false;
	}
	const bool bReady = Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION;
	if (bReady)
	{
		volatile uint32& Sequence = Shared->retail_chat_history.request_seq;
		OutSequence = Sequence + 1u;
		if (OutSequence == 0u)
		{
			OutSequence = 1u;
		}
		Sequence = OutSequence;
	}
	UnlockInput();
	return bReady;
}
