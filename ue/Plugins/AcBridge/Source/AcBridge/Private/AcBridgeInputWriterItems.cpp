#include "AcBridgeInputWriter.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

bool FAcBridgeInputWriter::SubmitInventoryOperation(
	const FAcInventoryOperationRequest& Request)
{
	if (Shared == nullptr || Request.RequestId == 0u ||
		Request.Action == AC_INVENTORY_ACTION_NONE ||
		Request.Action > AC_INVENTORY_ACTION_SPLIT_FROM_WORLD ||
		Request.VendorLines.Num() > static_cast<int32>(AC_VENDOR_MAX_ITEMS) ||
		!TryLockInput())
	{
		return false;
	}
	AcInventoryExtension& Extension = Shared->inventory_extension;
	AcInventoryOperationMailbox& Mailbox = Extension.mailbox;
	const bool bDirectoryValid =
		Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Extension.header.magic == AC_INVENTORY_EXTENSION_MAGIC &&
		Extension.header.schema == AC_INVENTORY_EXTENSION_SCHEMA &&
		Extension.header.byte_size == sizeof(AcInventoryExtension);
	const bool bPriorTerminalAcknowledged = Mailbox.terminal_result_seq == 0u ||
		(Mailbox.terminal_ack_seq != 0u &&
		 (Mailbox.terminal_ack_seq == Mailbox.terminal_result_seq ||
		  AcBridge_InventorySeqDistance(Mailbox.terminal_result_seq,
			  Mailbox.terminal_ack_seq) <= AC_INVENTORY_RESULT_MAX));
	if (!bDirectoryValid || Mailbox.publish_seq != Mailbox.accepted_seq ||
		Mailbox.dispatch_state != AC_INVENTORY_DISPATCH_NONE ||
		!bPriorTerminalAcknowledged)
	{
		UnlockInput();
		return false;
	}
	const uint32 NextSeq = AcBridge_InventorySeqNext(Mailbox.publish_seq);
	Mailbox.schema = AC_INVENTORY_MAILBOX_SCHEMA;
	Mailbox.bridge_epoch = Extension.header.bridge_epoch;
	Mailbox.player_epoch = Request.PlayerEpoch;
	Mailbox.request_id_lo = static_cast<uint32>(Request.RequestId);
	Mailbox.request_id_hi = static_cast<uint32>(Request.RequestId >> 32);
	Mailbox.expected_inventory_generation_lo = static_cast<uint32>(Request.InventoryGeneration);
	Mailbox.expected_inventory_generation_hi = static_cast<uint32>(Request.InventoryGeneration >> 32);
	Mailbox.expected_external_generation_lo = static_cast<uint32>(Request.ExternalGeneration);
	Mailbox.expected_external_generation_hi = static_cast<uint32>(Request.ExternalGeneration >> 32);
	Mailbox.expected_vendor_generation_lo = static_cast<uint32>(Request.VendorGeneration);
	Mailbox.expected_vendor_generation_hi = static_cast<uint32>(Request.VendorGeneration >> 32);
	Mailbox.action = Request.Action;
	Mailbox.flags = Request.Flags;
	Mailbox.source_iid = Request.SourceIid;
	Mailbox.target_iid = Request.TargetIid;
	Mailbox.destination_iid = Request.DestinationIid;
	Mailbox.ordinal_or_wield_location = Request.OrdinalOrWieldLocation;
	Mailbox.quantity = Request.Quantity;
	Mailbox.vendor_session_generation = Request.VendorSessionGeneration;
	Mailbox.vendor_currency_wcid = Request.VendorCurrencyWcid;
	Mailbox.vendor_total = Request.VendorTotal;
	Mailbox.vendor_line_count = static_cast<uint32>(Request.VendorLines.Num());
	if (Mailbox.vendor_line_count != 0u)
	{
		FMemory::Memcpy(Mailbox.vendor_lines, Request.VendorLines.GetData(),
			sizeof(AcVendorTransactionLine) * Mailbox.vendor_line_count);
	}
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = NextSeq;
	UnlockInput();
	return true;
}

void FAcBridgeInputWriter::SetTargetQuery(uint32 SourceIid, uint32 TargetIid)
{
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return;
	}
	AcInventoryOperationMailbox& Mailbox = Shared->inventory_extension.mailbox;
	if (Mailbox.target_query_seq != 0u && Mailbox.target_query_source_iid == SourceIid &&
		Mailbox.target_query_target_iid == TargetIid)
	{
		return;
	}
	// The pair first, then the seq the bridge watches (it echoes both in its answer).
	Mailbox.target_query_source_iid = SourceIid;
	Mailbox.target_query_target_iid = TargetIid;
	FPlatformMisc::MemoryBarrier();
	Mailbox.target_query_seq = AcBridge_InventorySeqNext(Mailbox.target_query_seq);
}

uint32 FAcBridgeInputWriter::ReadTargetQueryAnswer(uint32 SourceIid, uint32 TargetIid) const
{
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return AC_TARGET_QUERY_NONE;
	}
	const AcInventoryOperationResults& Ring = Shared->inventory_extension.results;
	const uint32 AskedSeq = Shared->inventory_extension.mailbox.target_query_seq;
	for (int32 Attempt = 0; Attempt < 3; ++Attempt)
	{
		const uint32 RingSeq = Ring.seq;
		if ((RingSeq & 1u) != 0u)
		{
			continue;
		}
		FPlatformMisc::MemoryBarrier();
		const uint32 AnswerSeq = Ring.target_query_seq;
		const uint32 AnswerSource = Ring.target_query_source_iid;
		const uint32 AnswerTarget = Ring.target_query_target_iid;
		const uint32 Result = Ring.target_query_result;
		FPlatformMisc::MemoryBarrier();
		if (Ring.seq != RingSeq)
		{
			continue;
		}
		return AnswerSeq == AskedSeq && AnswerSource == SourceIid && AnswerTarget == TargetIid
			? Result : AC_TARGET_QUERY_NONE;
	}
	return AC_TARGET_QUERY_NONE;
}

uint32 FAcBridgeInputWriter::DrainInventoryOperationResults(uint32& InOutCursor,
	TArray<FAcInventoryOperationResultState>& Out, uint32& OutDropped,
	uint32& OutResultFlags)
{
	OutDropped = 0;
	OutResultFlags = 0;
	if (Shared == nullptr ||
		Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return 0;
	}
	const AcInventoryOperationResults& Ring = Shared->inventory_extension.results;
	const uint32 RingSeq = Ring.seq;
	if ((RingSeq & 1u) != 0u)
	{
		return 0;
	}
	FPlatformMisc::MemoryBarrier();
	const uint32 Published = Ring.result_publish_seq;
	const uint32 Oldest = Ring.oldest_retained_seq;
	const uint32 ResultFlags = Ring.flags;
	if (Published == 0u)
	{
		FPlatformMisc::MemoryBarrier();
		if (Ring.seq == RingSeq)
		{
			OutResultFlags = ResultFlags;
		}
		return 0;
	}
	uint32 Cursor = InOutCursor;
	if (Cursor == 0u)
	{
		Cursor = Oldest ? AcBridge_InventorySeqPrevious(Oldest) : 0u;
	}
	const uint32 Available = AcBridge_InventorySeqDistance(Cursor, Published);
	const uint32 Retained = Oldest != 0u
		? AcBridge_InventorySeqDistance(Oldest, Published) + 1u : 0u;
	uint32 Dropped = 0;
	if (Available > Retained)
	{
		Dropped = Available - Retained;
		Cursor = AcBridge_InventorySeqPrevious(Oldest);
	}

	TArray<FAcInventoryOperationResultState> Copies;
	uint32 HighestCopiedTerminal = 0;
	while (Cursor != Published)
	{
		const uint32 Seq = AcBridge_InventorySeqNext(Cursor);
		FPlatformMisc::MemoryBarrier();
		const AcInventoryOperationResult Record =
			Ring.results[(Seq - 1u) % AC_INVENTORY_RESULT_MAX];
		FPlatformMisc::MemoryBarrier();
		if (Ring.result_publish_seq != Published || Record.published_seq != Seq)
		{
			break;
		}
		FAcInventoryOperationResultState& Copy = Copies.AddDefaulted_GetRef();
		Copy.PublishedSeq = Record.published_seq;
		Copy.RequestSeq = Record.request_seq;
		Copy.RequestId = (static_cast<uint64>(Record.request_id_hi) << 32) |
			Record.request_id_lo;
		Copy.BridgeEpoch = Record.bridge_epoch;
		Copy.PlayerEpoch = Record.player_epoch;
		Copy.Action = Record.action;
		Copy.State = Record.state;
		Copy.Error = Record.error_code;
		Copy.Flags = Record.flags;
		Copy.SourceIid = Record.source_iid;
		Copy.TargetIid = Record.target_iid;
		Copy.NativeError = Record.native_error;
		Copy.ObservedInventoryGeneration =
			(static_cast<uint64>(Record.observed_inventory_generation_hi) << 32) |
			Record.observed_inventory_generation_lo;
		Copy.ObservedExternalGeneration =
			(static_cast<uint64>(Record.observed_external_generation_hi) << 32) |
			Record.observed_external_generation_lo;
		Copy.ObservedVendorGeneration =
			(static_cast<uint64>(Record.observed_vendor_generation_hi) << 32) |
			Record.observed_vendor_generation_lo;
		if ((Record.flags & AC_INVENTORY_RESULT_TERMINAL) != 0u)
		{
			HighestCopiedTerminal = Seq;
		}
		Cursor = Seq;
	}
	FPlatformMisc::MemoryBarrier();
	if (Ring.seq != RingSeq)
	{
		return 0;
	}
	Out.Append(Copies);
	InOutCursor = Cursor;
	OutDropped = Dropped;
	OutResultFlags = ResultFlags;
	if (HighestCopiedTerminal != 0u && TryLockInput())
	{
		AcInventoryOperationMailbox& Mailbox = Shared->inventory_extension.mailbox;
		if (Mailbox.terminal_ack_seq == 0u ||
			(Mailbox.terminal_ack_seq != HighestCopiedTerminal &&
			 AcBridge_InventorySeqDistance(Mailbox.terminal_ack_seq,
				 HighestCopiedTerminal) <= AC_INVENTORY_RESULT_MAX))
		{
			Mailbox.terminal_ack_seq = HighestCopiedTerminal;
		}
		UnlockInput();
	}
	return static_cast<uint32>(Copies.Num());
}

bool FAcBridgeInputWriter::SubmitCraftingOperation(
	const FAcCraftingOperationRequest& Request, uint32& OutRequestSeq)
{
	OutRequestSeq = 0u;
	if (Shared == nullptr || Request.RequestId == 0u || Request.BridgeEpoch == 0u ||
		Request.PlayerEpoch == 0u || Request.InventoryGeneration == 0u ||
		Request.SessionGeneration == 0u || Request.ToolIid == 0u ||
		Request.ItemIids.IsEmpty() ||
		Request.ItemIids.Num() > static_cast<int32>(AC_CRAFTING_MAX_ITEMS) ||
		!TryLockInput()) return false;
	AcCraftingOperationMailbox& Mailbox = Shared->crafting_operation.mailbox;
	const bool bReady = Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Mailbox.schema == AC_CRAFTING_OPERATION_SCHEMA &&
		Mailbox.publish_seq == Mailbox.accepted_seq &&
		Mailbox.dispatch_state == AC_CRAFTING_DISPATCH_NONE;
	if (!bReady) { UnlockInput(); return false; }
	const uint32 Next = AcBridge_CraftingSeqNext(Mailbox.publish_seq);
	Mailbox.bridge_epoch = Request.BridgeEpoch;
	Mailbox.player_epoch = Request.PlayerEpoch;
	Mailbox.request_id_lo = static_cast<uint32>(Request.RequestId);
	Mailbox.request_id_hi = static_cast<uint32>(Request.RequestId >> 32);
	Mailbox.expected_inventory_generation_lo =
		static_cast<uint32>(Request.InventoryGeneration);
	Mailbox.expected_inventory_generation_hi =
		static_cast<uint32>(Request.InventoryGeneration >> 32);
	Mailbox.expected_session_generation = Request.SessionGeneration;
	Mailbox.tool_iid = Request.ToolIid;
	Mailbox.flags = Request.Flags;
	Mailbox.item_count = static_cast<uint32>(Request.ItemIids.Num());
	FMemory::Memzero(Mailbox.item_iids, sizeof(Mailbox.item_iids));
	FMemory::Memcpy(Mailbox.item_iids, Request.ItemIids.GetData(),
		sizeof(uint32) * Mailbox.item_count);
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = Next;
	OutRequestSeq = Next;
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::ReadCraftingOperationResult(
	uint32& InOutLastSeq, FAcCraftingOperationResultState& Out)
{
	if (Shared == nullptr || Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
		return false;
	const AcCraftingOperationResultControl& Control =
		Shared->crafting_operation.result_control;
	const uint32 Seq = Control.seq;
	if ((Seq & 1u) != 0u || Control.schema != AC_CRAFTING_RESULT_SCHEMA ||
		Control.result_publish_seq == 0u ||
		Control.result_publish_seq == InOutLastSeq) return false;
	FPlatformMisc::MemoryBarrier();
	const AcCraftingOperationResult Copy = Shared->crafting_operation.result;
	FPlatformMisc::MemoryBarrier();
	if (Control.seq != Seq || Copy.published_seq != Control.result_publish_seq ||
		Copy.unsuitable_count > AC_CRAFTING_MAX_RESULT_ROWS ||
		Copy.material_count > AC_CRAFTING_MAX_RESULT_ROWS) return false;
	if (!TryLockInput()) return false;
	AcCraftingOperationMailbox& Mailbox = Shared->crafting_operation.mailbox;
	if (Mailbox.terminal_result_seq != Copy.published_seq)
	{
		UnlockInput();
		return false;
	}
	Mailbox.terminal_ack_seq = Copy.published_seq;
	UnlockInput();
	Out.PublishedSeq = Copy.published_seq;
	Out.RequestSeq = Copy.request_seq;
	Out.RequestId = (static_cast<uint64>(Copy.request_id_hi) << 32) |
		Copy.request_id_lo;
	Out.SubmittedBridgeEpoch = Copy.submitted_bridge_epoch;
	Out.SubmittedPlayerEpoch = Copy.submitted_player_epoch;
	Out.TerminalState = Copy.terminal_state;
	Out.ErrorCode = Copy.error_code;
	Out.Flags = Copy.flags;
	Out.SkillUsed = Copy.skill_used;
	Out.PercentReturn = Copy.percent_return;
	Out.AugmentationBonus = Copy.augmentation_bonus;
	Out.ObservedInventoryGeneration =
		(static_cast<uint64>(Copy.observed_inventory_generation_hi) << 32) |
		Copy.observed_inventory_generation_lo;
	Out.UnsuitableIids.Reset();
	Out.Materials.Reset();
	Out.UnsuitableIids.Append(Copy.unsuitable_iids, Copy.unsuitable_count);
	Out.Materials.Append(Copy.materials, Copy.material_count);
	InOutLastSeq = Copy.published_seq;
	return true;
}

bool FAcBridgeInputWriter::ReadCraftingConfirmation(
	uint32& InOutGeneration, FAcCraftingConfirmationState& Out)
{
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION) return false;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const AcCraftingConfirmationSnapshot& Snapshot =
			Shared->crafting_confirmation.snapshot;
		const uint32 Seq = Snapshot.seq;
		if (Seq == 0u || (Seq & 1u) != 0u) continue;
		FPlatformMisc::MemoryBarrier();
		const AcCraftingConfirmationSnapshot Copy = Snapshot;
		FPlatformMisc::MemoryBarrier();
		if (Snapshot.seq != Seq || Copy.schema != AC_CRAFTING_CONFIRMATION_SCHEMA ||
			Copy.byte_size != sizeof(AcCraftingConfirmationSnapshot) ||
			Copy.generation == 0u || Copy.generation == InOutGeneration ||
			Copy.text_length >= AC_CRAFTING_CONFIRMATION_TEXT_MAX ||
			Copy.text[Copy.text_length] != '\0') continue;
		Out.Generation = Copy.generation;
		Out.Flags = Copy.flags;
		Out.BridgeEpoch = Copy.bridge_epoch;
		Out.PlayerEpoch = Copy.player_epoch;
		Out.RequestSeq = Copy.request_seq;
		Out.RequestId = (static_cast<uint64>(Copy.request_id_hi) << 32) |
			Copy.request_id_lo;
		Out.Kind = Copy.kind;
		Out.SourceIid = Copy.source_iid;
		Out.TargetIid = Copy.target_iid;
		Out.ServerType = Copy.server_type;
		Out.ServerContext = Copy.server_context;
		Out.Text = (Copy.flags & AC_CRAFTING_CONFIRMATION_TEXT_VALID) != 0u
			? FString(UTF8_TO_TCHAR(Copy.text)) : FString();
		InOutGeneration = Copy.generation;
		return true;
	}
	return false;
}

bool FAcBridgeInputWriter::SubmitCraftingConfirmationResponse(
	const FAcCraftingConfirmationState& Confirmation, bool bAccept)
{
	if (Shared == nullptr || !Confirmation.IsActive() ||
		Confirmation.Generation == 0u || Confirmation.RequestSeq == 0u ||
		Confirmation.RequestId == 0u || !TryLockInput()) return false;
	AcCraftingConfirmationSnapshot& Snapshot =
		Shared->crafting_confirmation.snapshot;
	AcCraftingConfirmationResponse& Response =
		Shared->crafting_confirmation.response;
	const bool bReady = Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Snapshot.schema == AC_CRAFTING_CONFIRMATION_SCHEMA &&
		(Snapshot.flags & (AC_CRAFTING_CONFIRMATION_VALID |
		 AC_CRAFTING_CONFIRMATION_ACTIVE)) ==
			(AC_CRAFTING_CONFIRMATION_VALID |
			 AC_CRAFTING_CONFIRMATION_ACTIVE) &&
		Snapshot.generation == Confirmation.Generation &&
		Snapshot.bridge_epoch == Confirmation.BridgeEpoch &&
		Snapshot.player_epoch == Confirmation.PlayerEpoch &&
		Snapshot.request_seq == Confirmation.RequestSeq &&
		((static_cast<uint64>(Snapshot.request_id_hi) << 32) |
		 Snapshot.request_id_lo) == Confirmation.RequestId &&
		Response.schema == AC_CRAFTING_CONFIRMATION_SCHEMA &&
		Response.publish_seq == Response.accepted_seq;
	if (!bReady)
	{
		UnlockInput();
		return false;
	}
	const uint32 Next = AcBridge_CraftingSeqNext(Response.publish_seq);
	Response.bridge_epoch = Confirmation.BridgeEpoch;
	Response.player_epoch = Confirmation.PlayerEpoch;
	Response.request_seq = Confirmation.RequestSeq;
	Response.request_id_lo = static_cast<uint32>(Confirmation.RequestId);
	Response.request_id_hi = static_cast<uint32>(Confirmation.RequestId >> 32);
	Response.confirmation_generation = Confirmation.Generation;
	Response.decision = bAccept
		? AC_CRAFTING_CONFIRMATION_DECISION_ACCEPT
		: AC_CRAFTING_CONFIRMATION_DECISION_DECLINE;
	FPlatformMisc::MemoryBarrier();
	Response.publish_seq = Next;
	UnlockInput();
	return true;
}

/** The mailbox takes a request: none pending, and the bridge has cleared the last one's acknowledged terminal. */
static bool AcItemShortcutMailboxIdle(const AcItemShortcutExtension& Extension)
{
	const AcItemShortcutMailbox& Mailbox = Extension.mailbox;
	const bool bPriorTerminalAcknowledged =
		Mailbox.terminal_result_seq == 0u ||
		(Mailbox.terminal_ack_seq != 0u &&
		 Mailbox.terminal_ack_seq == Mailbox.terminal_result_seq);
	const bool bResultSlotAvailable =
		(Extension.result_control.flags &
			AC_ITEM_SHORTCUT_RESULT_TERMINAL) == 0u ||
		(Extension.result_control.result_publish_seq != 0u &&
		 Extension.result_control.result_publish_seq ==
			Extension.result.published_seq &&
		 Mailbox.terminal_ack_seq == Extension.result.published_seq);
	return Mailbox.publish_seq == Mailbox.accepted_seq &&
		Mailbox.dispatch_state == AC_ITEM_SHORTCUT_DISPATCH_NONE &&
		bPriorTerminalAcknowledged && bResultSlotAvailable;
}

bool FAcBridgeInputWriter::IsItemShortcutMailboxIdle() const
{
	return Shared != nullptr && Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		AcItemShortcutMailboxIdle(Shared->item_shortcut_extension);
}

bool FAcBridgeInputWriter::SubmitItemShortcut(
	const FAcItemShortcutRequest& Request, uint32& OutRequestSeq)
{
	OutRequestSeq = 0u;
	if (Shared == nullptr || Request.RequestId == 0u ||
		Request.BridgeEpoch == 0u || Request.PlayerEpoch == 0u ||
		Request.ExpectedGeneration == 0u ||
		Request.SlotIndex >= AC_ITEM_SHORTCUT_SLOT_COUNT ||
		(Request.Action != AC_ITEM_SHORTCUT_ACTION_ASSIGN &&
		 Request.Action != AC_ITEM_SHORTCUT_ACTION_REMOVE) ||
		(Request.Action == AC_ITEM_SHORTCUT_ACTION_ASSIGN &&
		 Request.ObjectIid == 0u) || !TryLockInput())
	{
		return false;
	}

	AcItemShortcutExtension& Extension =
		Shared->item_shortcut_extension;
	AcItemShortcutMailbox& Mailbox = Extension.mailbox;
	const AcItemShortcutSnapshot& Snapshot = Extension.snapshot;
	// Read under the input lock, so this check and the publish below see one mailbox.
	const bool bSnapshotValid =
		Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Snapshot.schema == AC_ITEM_SHORTCUT_SCHEMA &&
		Snapshot.byte_size == sizeof(AcItemShortcutSnapshot) &&
		(Snapshot.flags & (AC_ITEM_SHORTCUT_SNAPSHOT_VALID |
			AC_ITEM_SHORTCUT_SNAPSHOT_COMPLETE)) ==
			(AC_ITEM_SHORTCUT_SNAPSHOT_VALID |
			 AC_ITEM_SHORTCUT_SNAPSHOT_COMPLETE);
	if (!bSnapshotValid || !AcItemShortcutMailboxIdle(Extension))
	{
		UnlockInput();
		return false;
	}

	const uint32 NextSeq =
		AcBridge_InventorySeqNext(Mailbox.publish_seq);
	Mailbox.schema = AC_ITEM_SHORTCUT_MAILBOX_SCHEMA;
	Mailbox.bridge_epoch = Request.BridgeEpoch;
	Mailbox.player_epoch = Request.PlayerEpoch;
	Mailbox.request_id_lo = static_cast<uint32>(Request.RequestId);
	Mailbox.request_id_hi =
		static_cast<uint32>(Request.RequestId >> 32);
	Mailbox.expected_generation_lo =
		static_cast<uint32>(Request.ExpectedGeneration);
	Mailbox.expected_generation_hi =
		static_cast<uint32>(Request.ExpectedGeneration >> 32);
	Mailbox.action = Request.Action;
	Mailbox.slot_index = Request.SlotIndex;
	Mailbox.object_iid = Request.ObjectIid;
	Mailbox.terminal_request_seq = 0u;
	Mailbox.terminal_result_seq = 0u;
	Mailbox.terminal_state = AC_ITEM_SHORTCUT_TERMINAL_NONE;
	Mailbox.error_code = AC_ITEM_SHORTCUT_ERROR_NONE;
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = NextSeq;
	OutRequestSeq = NextSeq;
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::ReadItemShortcutResult(
	uint32& InOutLastSeq, FAcItemShortcutResultState& Out)
{
	if (Shared == nullptr ||
		Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const AcItemShortcutExtension& Extension =
		Shared->item_shortcut_extension;
	const AcItemShortcutResultControl& Control =
		Extension.result_control;
	const uint32 Seq0 = Control.seq;
	if (Seq0 == 0u || (Seq0 & 1u) != 0u)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	const AcItemShortcutResultControl ControlCopy = Control;
	const AcItemShortcutResult ResultCopy = Extension.result;
	FPlatformMisc::MemoryBarrier();
	if (Control.seq != Seq0 ||
		ControlCopy.schema != AC_ITEM_SHORTCUT_RESULT_SCHEMA ||
		ControlCopy.byte_size != sizeof(AcItemShortcutResult) ||
		ControlCopy.bridge_epoch == 0u ||
		(ControlCopy.flags & AC_ITEM_SHORTCUT_RESULT_TERMINAL) == 0u ||
		(ControlCopy.flags & ~(AC_ITEM_SHORTCUT_RESULT_TERMINAL |
			AC_ITEM_SHORTCUT_RESULT_RECONCILED)) != 0u ||
		ControlCopy._reserved[0] != 0u ||
		ControlCopy._reserved[1] != 0u ||
		ControlCopy.result_publish_seq == 0u ||
		ControlCopy.result_publish_seq == InOutLastSeq ||
		ResultCopy.published_seq != ControlCopy.result_publish_seq ||
		ResultCopy.request_seq == 0u ||
		(ResultCopy.request_id_lo == 0u && ResultCopy.request_id_hi == 0u) ||
		(ResultCopy.action != AC_ITEM_SHORTCUT_ACTION_ASSIGN &&
		 ResultCopy.action != AC_ITEM_SHORTCUT_ACTION_REMOVE) ||
		ResultCopy.slot_index >= AC_ITEM_SHORTCUT_SLOT_COUNT ||
		(ResultCopy.action == AC_ITEM_SHORTCUT_ACTION_ASSIGN &&
		 ResultCopy.object_iid == 0u) ||
		(ResultCopy.action == AC_ITEM_SHORTCUT_ACTION_REMOVE &&
		 ResultCopy.object_iid != 0u) ||
		ResultCopy.terminal_state < AC_ITEM_SHORTCUT_TERMINAL_SUCCEEDED ||
		ResultCopy.terminal_state > AC_ITEM_SHORTCUT_TERMINAL_INDETERMINATE ||
		ResultCopy.error_code > AC_ITEM_SHORTCUT_ERROR_RESULT_BACKPRESSURE ||
		ResultCopy.flags != ControlCopy.flags ||
		(ResultCopy.flags & AC_ITEM_SHORTCUT_RESULT_TERMINAL) == 0u ||
		(ResultCopy.terminal_state == AC_ITEM_SHORTCUT_TERMINAL_SUCCEEDED &&
		 ResultCopy.error_code != AC_ITEM_SHORTCUT_ERROR_NONE) ||
		(ResultCopy.terminal_state != AC_ITEM_SHORTCUT_TERMINAL_SUCCEEDED &&
		 ResultCopy.error_code == AC_ITEM_SHORTCUT_ERROR_NONE))
	{
		return false;
	}

	FAcItemShortcutResultState Copy;
	Copy.PublishedSeq = ResultCopy.published_seq;
	Copy.RequestSeq = ResultCopy.request_seq;
	Copy.RequestId =
		(static_cast<uint64>(ResultCopy.request_id_hi) << 32) |
		ResultCopy.request_id_lo;
	Copy.SubmittedBridgeEpoch =
		ResultCopy.submitted_bridge_epoch;
	Copy.SubmittedPlayerEpoch =
		ResultCopy.submitted_player_epoch;
	Copy.Action = ResultCopy.action;
	Copy.SlotIndex = ResultCopy.slot_index;
	Copy.ObjectIid = ResultCopy.object_iid;
	Copy.TerminalState = ResultCopy.terminal_state;
	Copy.ErrorCode = ResultCopy.error_code;
	Copy.Flags = ResultCopy.flags;
	Copy.BeforeObjectIid = ResultCopy.before_object_iid;
	Copy.AfterObjectIid = ResultCopy.after_object_iid;
	Copy.ObservedGeneration =
		(static_cast<uint64>(
			ResultCopy.observed_generation_hi) << 32) |
		ResultCopy.observed_generation_lo;

	if (!TryLockInput())
	{
		return false;
	}
	AcItemShortcutMailbox& Mailbox =
		Shared->item_shortcut_extension.mailbox;
	const bool bMatches =
		Mailbox.schema == AC_ITEM_SHORTCUT_MAILBOX_SCHEMA &&
		Mailbox.accepted_seq == ResultCopy.request_seq &&
		Mailbox.request_id_lo == ResultCopy.request_id_lo &&
		Mailbox.request_id_hi == ResultCopy.request_id_hi &&
		Mailbox.terminal_request_seq == ResultCopy.request_seq &&
		Mailbox.terminal_result_seq == ResultCopy.published_seq &&
		Mailbox.terminal_state == ResultCopy.terminal_state &&
		Mailbox.dispatch_state == AC_ITEM_SHORTCUT_DISPATCH_TERMINAL;
	const bool bAlreadyAcknowledged =
		Mailbox.terminal_ack_seq == ResultCopy.published_seq;
	if (!bMatches && !bAlreadyAcknowledged)
	{
		UnlockInput();
		return false;
	}
	if (bMatches)
	{
		Mailbox.terminal_ack_seq = ResultCopy.published_seq;
	}
	UnlockInput();
	InOutLastSeq = ResultCopy.published_seq;
	Out = Copy;
	return true;
}
