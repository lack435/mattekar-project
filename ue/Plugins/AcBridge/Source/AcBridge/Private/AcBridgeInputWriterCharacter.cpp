#include "AcBridgeInputWriter.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

bool FAcBridgeInputWriter::SubmitCharacterOperation(
	const FAcCharacterOperationRequest& Request, uint32& OutRequestSeq)
{
	OutRequestSeq = 0u;
	if (Shared == nullptr || Request.RequestId == 0u ||
		Request.BridgeEpoch == 0u || Request.PlayerEpoch == 0u ||
		Request.ExpectedGeneration == 0u || Request.PlayerIid == 0u ||
		Request.Operation < AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_1 ||
		Request.Operation > AC_CHARACTER_OPERATION_TRAIN_SKILL ||
		Request.TargetId == 0u || !TryLockInput())
	{
		return false;
	}

	AcCharacterExtension& Extension = Shared->character_extension;
	AcCharacterOperationMailbox& Mailbox = Extension.mailbox;
	const AcCharacterSnapshotHeader& Header = Extension.snapshot.header;
	const bool bSnapshotDirectoryValid =
		Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Header.schema == AC_CHARACTER_SNAPSHOT_SCHEMA &&
		(Header.flags & (AC_CHARACTER_SNAPSHOT_VALID |
			AC_CHARACTER_SNAPSHOT_COMPLETE)) ==
			(AC_CHARACTER_SNAPSHOT_VALID |
			 AC_CHARACTER_SNAPSHOT_COMPLETE);
	const bool bPriorTerminalAcknowledged =
		Mailbox.terminal_result_seq == 0u ||
		(Mailbox.terminal_ack_seq != 0u &&
		 Mailbox.terminal_ack_seq == Mailbox.terminal_result_seq);
	const bool bResultSlotAvailable =
		(Extension.result_control.flags &
			AC_CHARACTER_RESULT_TERMINAL) == 0u ||
		(Extension.result_control.result_publish_seq != 0u &&
		 Extension.result_control.result_publish_seq ==
			Extension.result.published_seq &&
		 Mailbox.terminal_ack_seq == Extension.result.published_seq);
	if (!bSnapshotDirectoryValid ||
		Mailbox.publish_seq != Mailbox.accepted_seq ||
		Mailbox.dispatch_state != AC_CHARACTER_DISPATCH_NONE ||
		!bPriorTerminalAcknowledged || !bResultSlotAvailable)
	{
		UnlockInput();
		return false;
	}

	const uint32 NextSeq =
		AcBridge_CharacterSeqNext(Mailbox.publish_seq);
	Mailbox.schema = AC_CHARACTER_MAILBOX_SCHEMA;
	Mailbox.bridge_epoch = Request.BridgeEpoch;
	Mailbox.player_epoch = Request.PlayerEpoch;
	Mailbox.request_id_lo = static_cast<uint32>(Request.RequestId);
	Mailbox.request_id_hi =
		static_cast<uint32>(Request.RequestId >> 32);
	Mailbox.expected_generation_lo =
		static_cast<uint32>(Request.ExpectedGeneration);
	Mailbox.expected_generation_hi =
		static_cast<uint32>(Request.ExpectedGeneration >> 32);
	Mailbox.player_iid = Request.PlayerIid;
	Mailbox.operation = Request.Operation;
	Mailbox.target_id = Request.TargetId;
	Mailbox.expected_advancement_class =
		Request.ExpectedAdvancementClass;
	Mailbox.expected_base_value = Request.ExpectedBaseValue;
	Mailbox.expected_effective_value = Request.ExpectedEffectiveValue;
	Mailbox.terminal_request_seq = 0u;
	Mailbox.terminal_result_seq = 0u;
	Mailbox.terminal_state = AC_CHARACTER_TERMINAL_NONE;
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = NextSeq;
	OutRequestSeq = NextSeq;
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::AcknowledgeCharacterOperationResult(
	uint32 PublishedSeq, uint32 RequestSeq, uint64 RequestId,
	uint32 TerminalState)
{
	if (Shared == nullptr ||
		Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	if (!TryLockInput())
	{
		return false;
	}
	const AcCharacterOperationResultControl& LockedControl =
		Shared->character_extension.result_control;
	AcCharacterOperationMailbox& Mailbox =
		Shared->character_extension.mailbox;
	const AcCharacterOperationResult& Result =
		Shared->character_extension.result;
	const uint32 RequestIdLo = static_cast<uint32>(RequestId);
	const uint32 RequestIdHi = static_cast<uint32>(RequestId >> 32);
	const bool bPublicationStillMatches =
		LockedControl.seq != 0u &&
		(LockedControl.seq & 1u) == 0u &&
		LockedControl.schema == AC_CHARACTER_RESULT_SCHEMA &&
		(LockedControl.flags & AC_CHARACTER_RESULT_TERMINAL) != 0u &&
		LockedControl.result_publish_seq == PublishedSeq &&
		Result.published_seq == PublishedSeq &&
		Result.request_seq == RequestSeq &&
		Result.request_id_lo == RequestIdLo &&
		Result.request_id_hi == RequestIdHi &&
		Result.terminal_state == TerminalState;
	const bool bTerminalIdentityMatches =
		Mailbox.schema == AC_CHARACTER_MAILBOX_SCHEMA &&
		Mailbox.accepted_seq == RequestSeq &&
		Mailbox.request_id_lo == RequestIdLo &&
		Mailbox.request_id_hi == RequestIdHi &&
		Mailbox.terminal_request_seq == RequestSeq &&
		Mailbox.terminal_result_seq == PublishedSeq &&
		Mailbox.terminal_state == TerminalState &&
		Mailbox.dispatch_state == AC_CHARACTER_DISPATCH_TERMINAL;
	const bool bAlreadyAcknowledged =
		Mailbox.schema == AC_CHARACTER_MAILBOX_SCHEMA &&
		Mailbox.accepted_seq == RequestSeq &&
		Mailbox.terminal_ack_seq == PublishedSeq;
	if (!bPublicationStillMatches ||
		(!bTerminalIdentityMatches && !bAlreadyAcknowledged))
	{
		UnlockInput();
		return false;
	}
	if (bTerminalIdentityMatches)
	{
		Mailbox.terminal_ack_seq = PublishedSeq;
	}
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::SubmitPlayerOption(
	const FAcPlayerOptionRequest& Request, uint32& OutRequestSeq)
{
	OutRequestSeq = 0u;
	const bool bOptionAllowed = Request.OptionId < AC_PLAYER_OPTION_COUNT &&
		(Request.OptionId < 32u
			? (AC_PLAYER_OPTION_SUPPORTED_LO & (1u << Request.OptionId)) != 0u
			: (AC_PLAYER_OPTION_SUPPORTED_HI & (1u << (Request.OptionId - 32u))) != 0u);
	if (Shared == nullptr || Request.RequestId == 0u ||
		Request.BridgeEpoch == 0u || Request.PlayerEpoch == 0u ||
		Request.PlayerIid == 0u || Request.ExpectedGeneration == 0u ||
		!bOptionAllowed || !TryLockInput())
	{
		return false;
	}

	AcPlayerOptionExtension& Extension =
		Shared->player_option_extension;
	AcPlayerOptionMailbox& Mailbox = Extension.mailbox;
	AcPlayerOptionSnapshot Snapshot{};
	bool bSnapshotCoherent = false;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Extension.snapshot.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u)
		{
			continue;
		}
		FPlatformMisc::MemoryBarrier();
		const AcPlayerOptionSnapshot Copy = Extension.snapshot;
		FPlatformMisc::MemoryBarrier();
		if (Extension.snapshot.seq == Seq0)
		{
			Snapshot = Copy;
			bSnapshotCoherent = true;
			break;
		}
	}
	const bool bSnapshotValid =
		bSnapshotCoherent &&
		Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Snapshot.schema == AC_PLAYER_OPTION_SCHEMA &&
		Snapshot.byte_size == sizeof(AcPlayerOptionSnapshot) &&
		(Snapshot.flags & (AC_PLAYER_OPTION_SNAPSHOT_VALID |
			AC_PLAYER_OPTION_SNAPSHOT_COMPLETE)) ==
			(AC_PLAYER_OPTION_SNAPSHOT_VALID |
			 AC_PLAYER_OPTION_SNAPSHOT_COMPLETE) &&
		Snapshot.supported_lo == AC_PLAYER_OPTION_SUPPORTED_LO &&
		Snapshot.supported_hi == AC_PLAYER_OPTION_SUPPORTED_HI &&
		Snapshot.bridge_epoch == Request.BridgeEpoch &&
		Snapshot.player_epoch == Request.PlayerEpoch &&
		Snapshot.player_iid == Request.PlayerIid &&
		(((static_cast<uint64>(Snapshot.generation_hi) << 32) |
			Snapshot.generation_lo) == Request.ExpectedGeneration);
	const bool bPriorTerminalAcknowledged =
		Mailbox.terminal_result_seq == 0u ||
		(Mailbox.terminal_ack_seq != 0u &&
		 Mailbox.terminal_ack_seq == Mailbox.terminal_result_seq);
	const bool bResultSlotAvailable =
		(Extension.result_control.flags &
			AC_PLAYER_OPTION_RESULT_TERMINAL) == 0u ||
		(Extension.result_control.result_publish_seq != 0u &&
		 Extension.result_control.result_publish_seq ==
			Extension.result.published_seq &&
		 Mailbox.terminal_ack_seq == Extension.result.published_seq);
	const bool bOptionSupported = Request.OptionId < 32u
		? (Snapshot.supported_lo & (1u << Request.OptionId)) != 0u
		: (Snapshot.supported_hi & (1u << (Request.OptionId - 32u))) != 0u;
	if (!bSnapshotValid || !bOptionSupported ||
		Mailbox.publish_seq != Mailbox.accepted_seq ||
		Mailbox.dispatch_state != AC_PLAYER_OPTION_DISPATCH_NONE ||
		!bPriorTerminalAcknowledged || !bResultSlotAvailable)
	{
		UnlockInput();
		return false;
	}

	const uint32 NextSeq =
		AcBridge_InventorySeqNext(Mailbox.publish_seq);
	Mailbox.schema = AC_PLAYER_OPTION_MAILBOX_SCHEMA;
	Mailbox.bridge_epoch = Request.BridgeEpoch;
	Mailbox.player_epoch = Request.PlayerEpoch;
	Mailbox.player_iid = Request.PlayerIid;
	Mailbox.request_id_lo = static_cast<uint32>(Request.RequestId);
	Mailbox.request_id_hi = static_cast<uint32>(Request.RequestId >> 32);
	Mailbox.expected_generation_lo =
		static_cast<uint32>(Request.ExpectedGeneration);
	Mailbox.expected_generation_hi =
		static_cast<uint32>(Request.ExpectedGeneration >> 32);
	Mailbox.option_id = Request.OptionId;
	Mailbox.desired_value = Request.bDesiredValue ? 1u : 0u;
	Mailbox.terminal_request_seq = 0u;
	Mailbox.terminal_result_seq = 0u;
	Mailbox.terminal_state = AC_PLAYER_OPTION_TERMINAL_NONE;
	Mailbox.error_code = AC_PLAYER_OPTION_ERROR_NONE;
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = NextSeq;
	OutRequestSeq = NextSeq;
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::AcknowledgePlayerOptionResult(
	uint32 PublishedSeq, uint32 RequestSeq, uint64 RequestId,
	uint32 TerminalState)
{
	if (Shared == nullptr ||
		Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION ||
		!TryLockInput())
	{
		return false;
	}
	const AcPlayerOptionResultControl& Control =
		Shared->player_option_extension.result_control;
	AcPlayerOptionMailbox& Mailbox =
		Shared->player_option_extension.mailbox;
	const AcPlayerOptionResult& Result =
		Shared->player_option_extension.result;
	const uint32 RequestIdLow = static_cast<uint32>(RequestId);
	const uint32 RequestIdHigh = static_cast<uint32>(RequestId >> 32);
	const bool bPublicationMatches =
		Control.seq != 0u && (Control.seq & 1u) == 0u &&
		Control.schema == AC_PLAYER_OPTION_RESULT_SCHEMA &&
		Control.byte_size == sizeof(AcPlayerOptionResult) &&
		Control.bridge_epoch != 0u &&
		(Control.flags & ~(AC_PLAYER_OPTION_RESULT_TERMINAL |
			AC_PLAYER_OPTION_RESULT_RECONCILED)) == 0u &&
		(Control.flags & AC_PLAYER_OPTION_RESULT_TERMINAL) != 0u &&
		Control._reserved[0] == 0u && Control._reserved[1] == 0u &&
		Control.result_publish_seq == PublishedSeq &&
		Result.published_seq == PublishedSeq &&
		Result.request_seq == RequestSeq &&
		Result.request_id_lo == RequestIdLow &&
		Result.request_id_hi == RequestIdHigh &&
		Result.terminal_state == TerminalState &&
		Result.flags == Control.flags &&
		Result.observed_bridge_epoch == Control.bridge_epoch &&
		Result._reserved[0] == 0u && Result._reserved[1] == 0u &&
		(Result.terminal_state != AC_PLAYER_OPTION_TERMINAL_SUCCEEDED ||
		 (Result.observed_player_epoch != 0u &&
		  Result.observed_player_iid != 0u &&
		  (Result.observed_generation_lo != 0u ||
		   Result.observed_generation_hi != 0u)));
	const bool bTerminalMatches =
		Mailbox.schema == AC_PLAYER_OPTION_MAILBOX_SCHEMA &&
		Mailbox.accepted_seq == RequestSeq &&
		Mailbox.request_id_lo == RequestIdLow &&
		Mailbox.request_id_hi == RequestIdHigh &&
		Mailbox.terminal_request_seq == RequestSeq &&
		Mailbox.terminal_result_seq == PublishedSeq &&
		Mailbox.terminal_state == TerminalState &&
		Mailbox.dispatch_state == AC_PLAYER_OPTION_DISPATCH_TERMINAL;
	const bool bAlreadyAcknowledged =
		Mailbox.schema == AC_PLAYER_OPTION_MAILBOX_SCHEMA &&
		Mailbox.accepted_seq == RequestSeq &&
		Mailbox.terminal_ack_seq == PublishedSeq;
	if (!bPublicationMatches ||
		(!bTerminalMatches && !bAlreadyAcknowledged))
	{
		UnlockInput();
		return false;
	}
	if (bTerminalMatches)
	{
		Mailbox.terminal_ack_seq = PublishedSeq;
	}
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::SubmitTitle(
	const FAcTitleRequest& Request, uint32& OutRequestSeq)
{
	OutRequestSeq = 0u;
	if (Shared == nullptr || Request.RequestId == 0u ||
		Request.BridgeEpoch == 0u || Request.PlayerEpoch == 0u ||
		Request.PlayerIid == 0u || Request.ExpectedGeneration == 0u ||
		Request.TitleId == 0u || !TryLockInput())
	{
		return false;
	}
	AcTitleExtension& Extension = Shared->title_extension;
	AcTitleMailbox& Mailbox = Extension.mailbox;
	AcTitleSnapshot Snapshot{};
	bool bSnapshotCoherent = false;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Extension.snapshot.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u) { continue; }
		FPlatformMisc::MemoryBarrier();
		const AcTitleSnapshot Copy = Extension.snapshot;
		FPlatformMisc::MemoryBarrier();
		if (Extension.snapshot.seq == Seq0)
		{
			Snapshot = Copy;
			bSnapshotCoherent = true;
			break;
		}
	}
	const uint64 SnapshotGeneration =
		(static_cast<uint64>(Snapshot.generation_hi) << 32) |
		Snapshot.generation_lo;
	bool bEarned = false;
	for (uint32 Index = 0; Index < Snapshot.title_count &&
		Index < AC_TITLE_MAX_ENTRIES; ++Index)
	{
		bEarned |= Snapshot.title_ids[Index] == Request.TitleId;
	}
	const bool bSnapshotValid = bSnapshotCoherent &&
		Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Snapshot.schema == AC_TITLE_SCHEMA &&
		Snapshot.byte_size == sizeof(AcTitleSnapshot) &&
		(Snapshot.flags & (AC_TITLE_SNAPSHOT_VALID |
			AC_TITLE_SNAPSHOT_COMPLETE | AC_TITLE_SNAPSHOT_OVERFLOW)) ==
			(AC_TITLE_SNAPSHOT_VALID | AC_TITLE_SNAPSHOT_COMPLETE) &&
		Snapshot.title_count <= AC_TITLE_MAX_ENTRIES &&
		Snapshot.bridge_epoch == Request.BridgeEpoch &&
		Snapshot.player_epoch == Request.PlayerEpoch &&
		Snapshot.player_iid == Request.PlayerIid &&
		SnapshotGeneration == Request.ExpectedGeneration;
	const bool bPriorTerminalAcknowledged =
		Mailbox.terminal_request_seq == 0u ||
		Mailbox.terminal_ack_seq == Mailbox.terminal_request_seq;
	if (!bSnapshotValid || !bEarned ||
		Mailbox.publish_seq != Mailbox.accepted_seq ||
		Mailbox.dispatch_state != AC_TITLE_DISPATCH_NONE ||
		!bPriorTerminalAcknowledged)
	{
		UnlockInput();
		return false;
	}
	const uint32 NextSeq = AcBridge_InventorySeqNext(Mailbox.publish_seq);
	Mailbox.schema = AC_TITLE_MAILBOX_SCHEMA;
	Mailbox.bridge_epoch = Request.BridgeEpoch;
	Mailbox.player_epoch = Request.PlayerEpoch;
	Mailbox.player_iid = Request.PlayerIid;
	Mailbox.request_id_lo = static_cast<uint32>(Request.RequestId);
	Mailbox.request_id_hi = static_cast<uint32>(Request.RequestId >> 32);
	Mailbox.expected_generation_lo = static_cast<uint32>(Request.ExpectedGeneration);
	Mailbox.expected_generation_hi = static_cast<uint32>(Request.ExpectedGeneration >> 32);
	Mailbox.title_id = Request.TitleId;
	Mailbox.terminal_ack_seq = 0u;
	Mailbox.terminal_request_seq = 0u;
	Mailbox.terminal_state = AC_TITLE_TERMINAL_NONE;
	Mailbox.error_code = AC_TITLE_ERROR_NONE;
	Mailbox.observed_generation_lo = 0u;
	Mailbox.observed_generation_hi = 0u;
	Mailbox._reserved[0] = 0u;
	Mailbox._reserved[1] = 0u;
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = NextSeq;
	OutRequestSeq = NextSeq;
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::ReadTitleResult(
	uint32 RequestSeq, uint64 RequestId, FAcTitleResultState& Out)
{
	if (Shared == nullptr || RequestSeq == 0u || RequestId == 0u ||
		!TryLockInput())
	{
		return false;
	}
	const AcTitleMailbox Mailbox = Shared->title_extension.mailbox;
	UnlockInput();
	const uint64 MailboxRequestId =
		(static_cast<uint64>(Mailbox.request_id_hi) << 32) |
		Mailbox.request_id_lo;
	if (Mailbox.schema != AC_TITLE_MAILBOX_SCHEMA ||
		Mailbox.accepted_seq != RequestSeq ||
		Mailbox.terminal_request_seq != RequestSeq ||
		MailboxRequestId != RequestId ||
		Mailbox.dispatch_state != AC_TITLE_DISPATCH_TERMINAL ||
		Mailbox.terminal_state == AC_TITLE_TERMINAL_NONE ||
		Mailbox._reserved[0] != 0u || Mailbox._reserved[1] != 0u)
	{
		return false;
	}
	Out.RequestSeq = RequestSeq;
	Out.RequestId = RequestId;
	Out.TerminalState = Mailbox.terminal_state;
	Out.ErrorCode = Mailbox.error_code;
	Out.ObservedGeneration =
		(static_cast<uint64>(Mailbox.observed_generation_hi) << 32) |
		Mailbox.observed_generation_lo;
	return true;
}

bool FAcBridgeInputWriter::AcknowledgeTitleResult(
	uint32 RequestSeq, uint64 RequestId, uint32 TerminalState)
{
	if (Shared == nullptr || RequestSeq == 0u || RequestId == 0u ||
		!TryLockInput())
	{
		return false;
	}
	AcTitleMailbox& Mailbox = Shared->title_extension.mailbox;
	const uint64 MailboxRequestId =
		(static_cast<uint64>(Mailbox.request_id_hi) << 32) |
		Mailbox.request_id_lo;
	const bool bMatches = Mailbox.schema == AC_TITLE_MAILBOX_SCHEMA &&
		Mailbox.accepted_seq == RequestSeq &&
		Mailbox.terminal_request_seq == RequestSeq &&
		MailboxRequestId == RequestId &&
		Mailbox.dispatch_state == AC_TITLE_DISPATCH_TERMINAL &&
		Mailbox.terminal_state == TerminalState;
	if (bMatches)
	{
		Mailbox.terminal_ack_seq = RequestSeq;
	}
	UnlockInput();
	return bMatches;
}

bool FAcBridgeInputWriter::AcknowledgeOrphanedTitleResult(bool& OutSettled)
{
	OutSettled = false;
	if (Shared == nullptr || !TryLockInput())
	{
		return false;
	}
	AcTitleMailbox& Mailbox = Shared->title_extension.mailbox;
	const uint64 RequestId =
		(static_cast<uint64>(Mailbox.request_id_hi) << 32) |
		Mailbox.request_id_lo;
	const bool bOrphanedTerminal = Mailbox.schema == AC_TITLE_MAILBOX_SCHEMA &&
		Mailbox.accepted_seq != 0u &&
		Mailbox.terminal_request_seq == Mailbox.accepted_seq &&
		Mailbox.terminal_ack_seq != Mailbox.terminal_request_seq &&
		Mailbox.dispatch_state == AC_TITLE_DISPATCH_TERMINAL &&
		Mailbox.terminal_state != AC_TITLE_TERMINAL_NONE &&
		RequestId != 0u &&
		Mailbox._reserved[0] == 0u && Mailbox._reserved[1] == 0u;
	if (bOrphanedTerminal)
	{
		Mailbox.terminal_ack_seq = Mailbox.terminal_request_seq;
	}
	const bool bIdle = Mailbox.dispatch_state == AC_TITLE_DISPATCH_NONE &&
		Mailbox.publish_seq == Mailbox.accepted_seq;
	OutSettled = bIdle || bOrphanedTerminal;
	UnlockInput();
	return bOrphanedTerminal;
}
