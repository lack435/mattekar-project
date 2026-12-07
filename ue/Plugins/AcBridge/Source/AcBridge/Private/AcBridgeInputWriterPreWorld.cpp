#include "AcBridgeInputWriter.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

bool FAcBridgeInputWriter::SubmitPreWorldOperation(
	const FAcPreWorldOperationRequest& Request,
	uint32& OutRequestSeq)
{
	OutRequestSeq = 0u;
	if (Shared == nullptr || Request.RequestId == 0u ||
		Request.BridgeEpoch == 0u ||
		Request.ExpectedGeneration == 0u ||
		Request.Operation < AC_PREWORLD_OPERATION_SELECT ||
		Request.Operation > AC_PREWORLD_OPERATION_DELETE ||
		((Request.Operation == AC_PREWORLD_OPERATION_SELECT ||
		  Request.Operation == AC_PREWORLD_OPERATION_ENTER ||
		  Request.Operation == AC_PREWORLD_OPERATION_DELETE) &&
		 Request.TargetGid == 0u) ||
		(Request.Operation != AC_PREWORLD_OPERATION_SELECT &&
		 Request.Operation != AC_PREWORLD_OPERATION_ENTER &&
		 Request.Operation != AC_PREWORLD_OPERATION_DELETE &&
		 Request.TargetGid != 0u) ||
		!TryLockInput())
	{
		return false;
	}

	AcPreWorldExtension& Extension =
		Shared->preworld_extension;
	AcPreWorldOperationMailbox& Mailbox =
		Extension.mailbox;
	const AcPreWorldExtensionHeader& Directory =
		Extension.header;
	const AcPreWorldSnapshot& SharedSnapshot =
		Extension.snapshot;
	AcPreWorldCreationExtension& Creation = Extension.creation;
	const uint32 SnapshotSeq0 =
		SharedSnapshot.header.seq;
	FPlatformMisc::MemoryBarrier();
	const AcPreWorldSnapshotHeader Header =
		SharedSnapshot.header;
	FPlatformMisc::MemoryBarrier();
	const bool bSnapshotStable =
		SnapshotSeq0 != 0u &&
		(SnapshotSeq0 & 1u) == 0u &&
		Header.seq == SnapshotSeq0 &&
		SharedSnapshot.header.seq == SnapshotSeq0;
	const uint64 Generation =
		static_cast<uint64>(Header.generation_lo) |
		(static_cast<uint64>(Header.generation_hi) << 32);
	uint32 RequiredAvailability = AC_PREWORLD_AVAILABLE_SHUTDOWN;
	if (Request.Operation == AC_PREWORLD_OPERATION_SELECT)
	{
		RequiredAvailability = AC_PREWORLD_AVAILABLE_SELECT;
	}
	else if (Request.Operation == AC_PREWORLD_OPERATION_ENTER)
	{
		RequiredAvailability = AC_PREWORLD_AVAILABLE_ENTER;
	}
	else if (Request.Operation == AC_PREWORLD_OPERATION_DELETE)
	{
		RequiredAvailability = AC_PREWORLD_AVAILABLE_DELETE;
	}
	else if (Request.Operation >=
				AC_PREWORLD_OPERATION_BEGIN_CREATE)
	{
		RequiredAvailability = AC_PREWORLD_AVAILABLE_CREATE;
	}
	const bool bProposalOperation =
		Request.Operation == AC_PREWORLD_OPERATION_APPLY_PROPOSAL ||
		Request.Operation == AC_PREWORLD_OPERATION_SUBMIT_CREATE ||
		Request.Operation ==
			AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES;
	const bool bCreationOperation =
		Request.Operation >= AC_PREWORLD_OPERATION_BEGIN_CREATE &&
		Request.Operation <= AC_PREWORLD_OPERATION_CANCEL_CREATE;
	const bool bCreationDirectoryValid =
		Creation.header.magic ==
			AC_PREWORLD_CREATION_EXTENSION_MAGIC &&
		Creation.header.schema ==
			AC_PREWORLD_CREATION_EXTENSION_SCHEMA &&
		Creation.header.byte_size ==
			sizeof(AcPreWorldCreationExtension) &&
		Creation.header.bridge_epoch == Request.BridgeEpoch &&
		Creation.header.catalog_offset ==
			offsetof(AcPreWorldCreationExtension, catalog) &&
		Creation.header.catalog_size ==
			sizeof(AcPreWorldCreationCatalog) &&
		Creation.header.state_offset ==
			offsetof(AcPreWorldCreationExtension, state) &&
		Creation.header.state_size ==
			sizeof(AcPreWorldCreationState) &&
		Creation.header.request_offset ==
			offsetof(AcPreWorldCreationExtension, request) &&
		Creation.header.request_size ==
			sizeof(AcPreWorldCreationRequest) &&
		Creation.header.result_offset ==
			offsetof(AcPreWorldCreationExtension, result) &&
		Creation.header.result_size ==
			sizeof(AcPreWorldCreationResultDetail);
	const AcPreWorldCreationProposal& Proposal =
		Request.CreationProposal;
	const bool bProposalNameTerminated =
		[](
			const char* Value,
			SIZE_T Capacity)
		{
			for (SIZE_T Index = 0; Index < Capacity; ++Index)
			{
				if (Value[Index] == '\0')
				{
					return true;
				}
			}
			return false;
		}(
			Proposal.requested_name,
			sizeof(Proposal.requested_name));
	const bool bProposalValid =
		!bProposalOperation ||
		(Request.bHasCreationProposal &&
		 Proposal.schema ==
			AC_PREWORLD_CREATION_PROPOSAL_SCHEMA &&
		 Proposal.flags == 0u &&
		 Proposal.skill_count <=
			AC_PREWORLD_CREATION_MAX_SKILLS &&
		 bProposalNameTerminated);
	FTCHARToUTF8 DeletionNameUtf8(*Request.DeletionConfirmedName);
	const int32 DeletionNameLength = DeletionNameUtf8.Length();
	bool bDeletionNameValid =
		Request.Operation != AC_PREWORLD_OPERATION_DELETE ||
		(DeletionNameLength > 0 &&
		 DeletionNameLength <
			static_cast<int32>(AC_PREWORLD_NAME_MAX));
	if (bDeletionNameValid &&
		Request.Operation == AC_PREWORLD_OPERATION_DELETE)
	{
		for (int32 Index = 0; Index < DeletionNameLength; ++Index)
		{
			const uint8 Value = static_cast<uint8>(
				DeletionNameUtf8.Get()[Index]);
			if (Value < 0x20u || Value > 0x7Eu)
			{
				bDeletionNameValid = false;
				break;
			}
		}
	}
	const bool bDirectoryValid =
		Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Directory.magic == AC_PREWORLD_EXTENSION_MAGIC &&
		Directory.schema == AC_PREWORLD_EXTENSION_SCHEMA &&
		Directory.byte_size == sizeof(AcPreWorldExtension) &&
		Directory.bridge_epoch == Request.BridgeEpoch &&
		Directory.snapshot_offset ==
			offsetof(AcPreWorldExtension, snapshot) &&
		Directory.snapshot_size == sizeof(AcPreWorldSnapshot) &&
		Directory.mailbox_offset ==
			offsetof(AcPreWorldExtension, mailbox) &&
		Directory.mailbox_size ==
			sizeof(AcPreWorldOperationMailbox) &&
		Directory.result_control_offset ==
			offsetof(AcPreWorldExtension, result_control) &&
		Directory.result_control_size ==
			sizeof(AcPreWorldOperationResultControl) &&
		Directory.result_offset ==
			offsetof(AcPreWorldExtension, result) &&
		Directory.result_size ==
			sizeof(AcPreWorldOperationResult);
	const bool bExpectedMode =
		Request.Operation == AC_PREWORLD_OPERATION_SHUTDOWN
			? (Header.mode == AC_PREWORLD_MODE_CHARACTER_LIST ||
			   Header.mode == AC_PREWORLD_MODE_CREATING)
			: Request.Operation >=
					AC_PREWORLD_OPERATION_APPLY_PROPOSAL &&
				  Request.Operation <=
					AC_PREWORLD_OPERATION_CANCEL_CREATE
				? Header.mode == AC_PREWORLD_MODE_CREATING
				: Header.mode ==
					AC_PREWORLD_MODE_CHARACTER_LIST;
	const bool bSnapshotCurrent =
		bSnapshotStable &&
		Header.schema == AC_PREWORLD_SNAPSHOT_SCHEMA &&
		Header.bridge_epoch == Request.BridgeEpoch &&
		(Header.flags &
			(AC_PREWORLD_SNAPSHOT_VALID |
			 AC_PREWORLD_SNAPSHOT_COMPLETE |
			 AC_PREWORLD_SNAPSHOT_STALE |
			 AC_PREWORLD_SNAPSHOT_OVERFLOW |
			 AC_PREWORLD_SNAPSHOT_MALFORMED)) ==
			(AC_PREWORLD_SNAPSHOT_VALID |
			 AC_PREWORLD_SNAPSHOT_COMPLETE) &&
		bExpectedMode &&
		(Header.availability & RequiredAvailability) != 0u &&
		Generation == Request.ExpectedGeneration;
	const bool bRosterHasRoom =
		Request.Operation != AC_PREWORLD_OPERATION_BEGIN_CREATE ||
		Header.active_count < Header.allowed_characters;
	const bool bPriorTerminalAcknowledged =
		Mailbox.terminal_result_seq == 0u ||
		(Mailbox.terminal_ack_seq != 0u &&
		 Mailbox.terminal_ack_seq ==
			Mailbox.terminal_result_seq);
	const bool bResultSlotAvailable =
		(Extension.result_control.flags &
			AC_PREWORLD_RESULT_TERMINAL) == 0u ||
		(Extension.result_control.result_publish_seq != 0u &&
		 Extension.result_control.result_publish_seq ==
			Extension.result.published_seq &&
		 Mailbox.terminal_ack_seq ==
			Extension.result.published_seq);
	if (!bDirectoryValid ||
		(bCreationOperation &&
		 !bCreationDirectoryValid) ||
		!bProposalValid || !bSnapshotCurrent || !bRosterHasRoom ||
		!bDeletionNameValid ||
		Mailbox.publish_seq != Mailbox.accepted_seq ||
		Mailbox.dispatch_state != AC_PREWORLD_DISPATCH_NONE ||
		!bPriorTerminalAcknowledged || !bResultSlotAvailable)
	{
		UnlockInput();
		return false;
	}

	if (bProposalOperation)
	{
		AcPreWorldCreationRequest CreationRequest{};
		CreationRequest.schema =
			AC_PREWORLD_CREATION_REQUEST_SCHEMA;
		CreationRequest.request_id_lo =
			static_cast<uint32>(Request.RequestId);
		CreationRequest.request_id_hi =
			static_cast<uint32>(Request.RequestId >> 32);
		CreationRequest.proposal = Proposal;
		Creation.request = CreationRequest;
	}
	if (Request.Operation == AC_PREWORLD_OPERATION_DELETE)
	{
		AcPreWorldDeletionRequest DeletionRequest{};
		DeletionRequest.schema =
			AC_PREWORLD_DELETION_REQUEST_SCHEMA;
		DeletionRequest.request_id_lo =
			static_cast<uint32>(Request.RequestId);
		DeletionRequest.request_id_hi =
			static_cast<uint32>(Request.RequestId >> 32);
		FMemory::Memcpy(
			DeletionRequest.confirmed_name,
			DeletionNameUtf8.Get(),
			DeletionNameLength);
		Extension.deletion_request = DeletionRequest;
	}
	else
	{
		Extension.deletion_request =
			AcPreWorldDeletionRequest{};
	}
	const uint32 NextSeq =
		AcBridge_CharacterSeqNext(Mailbox.publish_seq);
	Mailbox.schema = AC_PREWORLD_MAILBOX_SCHEMA;
	Mailbox.bridge_epoch = Request.BridgeEpoch;
	Mailbox.request_id_lo =
		static_cast<uint32>(Request.RequestId);
	Mailbox.request_id_hi =
		static_cast<uint32>(Request.RequestId >> 32);
	Mailbox.expected_generation_lo =
		static_cast<uint32>(Request.ExpectedGeneration);
	Mailbox.expected_generation_hi =
		static_cast<uint32>(Request.ExpectedGeneration >> 32);
	Mailbox.operation = Request.Operation;
	Mailbox.target_gid = Request.TargetGid;
	Mailbox.dispatch_state = AC_PREWORLD_DISPATCH_NONE;
	Mailbox.terminal_request_seq = 0u;
	Mailbox.terminal_result_seq = 0u;
	Mailbox.terminal_state = AC_PREWORLD_TERMINAL_NONE;
	Mailbox._reserved = 0u;
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = NextSeq;
	OutRequestSeq = NextSeq;
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::AcknowledgePreWorldOperationResult(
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
	const AcPreWorldOperationResultControl& Control =
		Shared->preworld_extension.result_control;
	AcPreWorldOperationMailbox& Mailbox =
		Shared->preworld_extension.mailbox;
	const AcPreWorldOperationResult& Result =
		Shared->preworld_extension.result;
	const uint32 RequestIdLo = static_cast<uint32>(RequestId);
	const uint32 RequestIdHi =
		static_cast<uint32>(RequestId >> 32);
	const bool bPublicationStillMatches =
		Control.seq != 0u && (Control.seq & 1u) == 0u &&
		Control.schema == AC_PREWORLD_RESULT_SCHEMA &&
		(Control.flags & AC_PREWORLD_RESULT_TERMINAL) != 0u &&
		Control.result_publish_seq == PublishedSeq &&
		Result.published_seq == PublishedSeq &&
		Result.request_seq == RequestSeq &&
		Result.request_id_lo == RequestIdLo &&
		Result.request_id_hi == RequestIdHi &&
		Result.terminal_state == TerminalState;
	const bool bAlreadyAcknowledged =
		Mailbox.schema == AC_PREWORLD_MAILBOX_SCHEMA &&
		Mailbox.terminal_ack_seq == PublishedSeq;
	if (!bPublicationStillMatches)
	{
		UnlockInput();
		return false;
	}
	if (!bAlreadyAcknowledged)
	{
		// An exact structurally valid retained result may be orphaned from the
		// accepted mailbox identity after an interrupted publication. Acking
		// that immutable slot lets the bridge replace it with the conservative
		// reconciliation terminal for the accepted request. No operation is
		// retried or inferred from this acknowledgement.
		Mailbox.terminal_ack_seq = PublishedSeq;
	}
	UnlockInput();
	return true;
}
