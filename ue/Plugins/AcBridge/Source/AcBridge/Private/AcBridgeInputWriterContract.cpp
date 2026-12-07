#include "AcBridgeInputWriter.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

bool FAcBridgeInputWriter::SubmitContractAbandon(
	const FAcContractActionRequest& Request, uint32& OutRequestSeq)
{
	OutRequestSeq = 0u;
	if (Shared == nullptr || Request.RequestId == 0u ||
		Request.BridgeEpoch == 0u || Request.PlayerEpoch == 0u ||
		Request.PlayerIid == 0u || Request.ExpectedGeneration == 0u ||
		Request.ContractId == 0u || !TryLockInput())
	{
		return false;
	}
	AcContractActionExtension& Extension = Shared->contract_action_extension;
	AcContractActionMailbox& Mailbox = Extension.mailbox;
	AcContractActionState State{};
	bool bStateCoherent = false;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Extension.state.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u) continue;
		FPlatformMisc::MemoryBarrier();
		const AcContractActionState Copy = Extension.state;
		FPlatformMisc::MemoryBarrier();
		if (Extension.state.seq == Seq0 && Copy.seq == Seq0)
		{
			State = Copy;
			bStateCoherent = true;
			break;
		}
	}
	TUniquePtr<AcJournalSnapshot> Snapshot = MakeUnique<AcJournalSnapshot>();
	FMemory::Memzero(Snapshot.Get(), sizeof(AcJournalSnapshot));
	bool bSnapshotCoherent = false;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Shared->journal_extension.snapshot.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u) continue;
		FPlatformMisc::MemoryBarrier();
		FMemory::Memcpy(Snapshot.Get(), &Shared->journal_extension.snapshot,
			sizeof(AcJournalSnapshot));
		FPlatformMisc::MemoryBarrier();
		if (Shared->journal_extension.snapshot.seq == Seq0 && Snapshot->seq == Seq0)
		{
			bSnapshotCoherent = true;
			break;
		}
	}
	const uint64 SnapshotGeneration =
		(static_cast<uint64>(Snapshot->generation_hi) << 32) |
		Snapshot->generation_lo;
	bool bContractPresent = false;
	for (uint32 Index = 0u; Index < Snapshot->contract_count &&
		Index < AC_JOURNAL_MAX_CONTRACTS; ++Index)
	{
		bContractPresent |= Snapshot->contracts[Index].contract_id == Request.ContractId;
	}
	const bool bStateValid = bStateCoherent &&
		State.schema == AC_CONTRACT_ACTION_STATE_SCHEMA &&
		State.byte_size == sizeof(AcContractActionState) &&
		State.bridge_epoch == Request.BridgeEpoch &&
		State.player_epoch == Request.PlayerEpoch &&
		State.player_iid == Request.PlayerIid;
	const bool bSnapshotValid = bSnapshotCoherent &&
		Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Snapshot->schema == AC_JOURNAL_SCHEMA &&
		Snapshot->byte_size == sizeof(AcJournalSnapshot) &&
		(Snapshot->flags & (AC_JOURNAL_VALID | AC_JOURNAL_COMPLETE)) ==
			(AC_JOURNAL_VALID | AC_JOURNAL_COMPLETE) &&
		Snapshot->contract_count <= AC_JOURNAL_MAX_CONTRACTS &&
		Snapshot->player_iid == Request.PlayerIid &&
		SnapshotGeneration == Request.ExpectedGeneration;
	const bool bPriorTerminalAcknowledged =
		Mailbox.terminal_request_seq == 0u ||
		Mailbox.terminal_ack_seq == Mailbox.terminal_request_seq;
	if (!bStateValid || !bSnapshotValid || !bContractPresent ||
		Mailbox.publish_seq != Mailbox.accepted_seq ||
		Mailbox.dispatch_state != AC_CONTRACT_ACTION_DISPATCH_NONE ||
		!bPriorTerminalAcknowledged)
	{
		UnlockInput();
		return false;
	}
	const uint32 NextSeq = AcBridge_InventorySeqNext(Mailbox.publish_seq);
	Mailbox.schema = AC_CONTRACT_ACTION_MAILBOX_SCHEMA;
	Mailbox.bridge_epoch = Request.BridgeEpoch;
	Mailbox.player_epoch = Request.PlayerEpoch;
	Mailbox.player_iid = Request.PlayerIid;
	Mailbox.request_id_lo = static_cast<uint32>(Request.RequestId);
	Mailbox.request_id_hi = static_cast<uint32>(Request.RequestId >> 32);
	Mailbox.expected_generation_lo = static_cast<uint32>(Request.ExpectedGeneration);
	Mailbox.expected_generation_hi = static_cast<uint32>(Request.ExpectedGeneration >> 32);
	Mailbox.contract_id = Request.ContractId;
	Mailbox.terminal_ack_seq = 0u;
	Mailbox.terminal_request_seq = 0u;
	Mailbox.terminal_state = AC_CONTRACT_ACTION_TERMINAL_NONE;
	Mailbox.error_code = AC_CONTRACT_ACTION_ERROR_NONE;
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

bool FAcBridgeInputWriter::ReadContractActionResult(
	uint32 RequestSeq, uint64 RequestId, FAcContractActionResultState& Out)
{
	if (Shared == nullptr || RequestSeq == 0u || RequestId == 0u || !TryLockInput())
		return false;
	const AcContractActionMailbox Mailbox =
		Shared->contract_action_extension.mailbox;
	UnlockInput();
	const uint64 MailboxRequestId =
		(static_cast<uint64>(Mailbox.request_id_hi) << 32) |
		Mailbox.request_id_lo;
	if (Mailbox.schema != AC_CONTRACT_ACTION_MAILBOX_SCHEMA ||
		Mailbox.accepted_seq != RequestSeq ||
		Mailbox.terminal_request_seq != RequestSeq ||
		MailboxRequestId != RequestId ||
		Mailbox.dispatch_state != AC_CONTRACT_ACTION_DISPATCH_TERMINAL ||
		Mailbox.terminal_state == AC_CONTRACT_ACTION_TERMINAL_NONE ||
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

bool FAcBridgeInputWriter::AcknowledgeContractActionResult(
	uint32 RequestSeq, uint64 RequestId, uint32 TerminalState)
{
	if (Shared == nullptr || RequestSeq == 0u || RequestId == 0u || !TryLockInput())
		return false;
	AcContractActionMailbox& Mailbox = Shared->contract_action_extension.mailbox;
	const uint64 MailboxRequestId =
		(static_cast<uint64>(Mailbox.request_id_hi) << 32) |
		Mailbox.request_id_lo;
	const bool bMatches = Mailbox.schema == AC_CONTRACT_ACTION_MAILBOX_SCHEMA &&
		Mailbox.accepted_seq == RequestSeq &&
		Mailbox.terminal_request_seq == RequestSeq &&
		MailboxRequestId == RequestId &&
		Mailbox.dispatch_state == AC_CONTRACT_ACTION_DISPATCH_TERMINAL &&
		Mailbox.terminal_state == TerminalState;
	if (bMatches) Mailbox.terminal_ack_seq = RequestSeq;
	UnlockInput();
	return bMatches;
}

bool FAcBridgeInputWriter::AcknowledgeOrphanedContractActionResult(bool& OutSettled)
{
	OutSettled = false;
	if (Shared == nullptr || !TryLockInput()) return false;
	AcContractActionMailbox& Mailbox = Shared->contract_action_extension.mailbox;
	const uint64 RequestId =
		(static_cast<uint64>(Mailbox.request_id_hi) << 32) |
		Mailbox.request_id_lo;
	const bool bOrphanedTerminal =
		Mailbox.schema == AC_CONTRACT_ACTION_MAILBOX_SCHEMA &&
		Mailbox.accepted_seq != 0u &&
		Mailbox.terminal_request_seq == Mailbox.accepted_seq &&
		Mailbox.terminal_ack_seq != Mailbox.terminal_request_seq &&
		Mailbox.dispatch_state == AC_CONTRACT_ACTION_DISPATCH_TERMINAL &&
		Mailbox.terminal_state != AC_CONTRACT_ACTION_TERMINAL_NONE &&
		RequestId != 0u && Mailbox._reserved[0] == 0u && Mailbox._reserved[1] == 0u;
	if (bOrphanedTerminal) Mailbox.terminal_ack_seq = Mailbox.terminal_request_seq;
	const bool bIdle =
		Mailbox.dispatch_state == AC_CONTRACT_ACTION_DISPATCH_NONE &&
		Mailbox.publish_seq == Mailbox.accepted_seq;
	OutSettled = bIdle || bOrphanedTerminal;
	UnlockInput();
	return bOrphanedTerminal;
}
