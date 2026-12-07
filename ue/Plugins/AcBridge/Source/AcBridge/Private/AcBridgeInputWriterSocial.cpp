#include "AcBridgeInputWriter.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

bool FAcBridgeInputWriter::SubmitSocialOperation(
	const FAcSocialOperationRequest& Request, uint32& OutRequestSeq)
{
	OutRequestSeq = 0u;
	FTCHARToUTF8 NameUtf8(*Request.Name);
	const bool bNameRequired =
		Request.Operation == AC_SOCIAL_OPERATION_CREATE_FELLOWSHIP ||
		Request.Operation == AC_SOCIAL_OPERATION_RESPOND_ALLEGIANCE_INVITE ||
		Request.Operation == AC_SOCIAL_OPERATION_ADD_FRIEND ||
		Request.Operation >= AC_SOCIAL_OPERATION_SQUELCH_CHARACTER;
	const bool bNameValid = !bNameRequired ||
		(NameUtf8.Length() > 0 &&
		 NameUtf8.Length() < static_cast<int32>(AC_SOCIAL_NAME_MAX));
	if (Shared == nullptr || Request.RequestId == 0u ||
		Request.BridgeEpoch == 0u || Request.PlayerEpoch == 0u ||
		Request.PlayerIid == 0u || Request.ExpectedGeneration == 0u ||
		Request.Operation < AC_SOCIAL_OPERATION_CREATE_FELLOWSHIP ||
		Request.Operation > AC_SOCIAL_OPERATION_REMOVE_SQUELCH ||
		Request.Value > 1u || !bNameValid || !TryLockInput())
	{
		return false;
	}

	AcSocialExtension& Extension = Shared->social_extension;
	AcSocialOperationMailbox& Mailbox = Extension.mailbox;
	AcSocialSnapshot Snapshot{};
	AcAllegianceSnapshot Allegiance{};
	AcFriendsSnapshot Friends{};
	AcSquelchSnapshot Squelch{};
	const bool bSquelchOperation =
		Request.Operation >= AC_SOCIAL_OPERATION_SQUELCH_CHARACTER;
	const bool bFriendsOperation = !bSquelchOperation &&
		Request.Operation >= AC_SOCIAL_OPERATION_ADD_FRIEND;
	const bool bAllegianceOperation = !bSquelchOperation && !bFriendsOperation &&
		Request.Operation >= AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE;
	bool bSnapshotCoherent = false;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = bSquelchOperation ? Extension.squelch.seq
			: bFriendsOperation ? Extension.friends.seq
			: bAllegianceOperation ? Extension.allegiance.seq
			                       : Extension.snapshot.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u)
		{
			continue;
		}
		FPlatformMisc::MemoryBarrier();
		const AcSocialSnapshot Copy = Extension.snapshot;
		const AcAllegianceSnapshot AllegianceCopy = Extension.allegiance;
		const AcFriendsSnapshot FriendsCopy = Extension.friends;
		const AcSquelchSnapshot SquelchCopy = Extension.squelch;
		FPlatformMisc::MemoryBarrier();
		if ((bSquelchOperation ? Extension.squelch.seq
			: bFriendsOperation ? Extension.friends.seq
			: bAllegianceOperation ? Extension.allegiance.seq
			                       : Extension.snapshot.seq) == Seq0)
		{
			Snapshot = Copy;
			Allegiance = AllegianceCopy;
			Friends = FriendsCopy;
			Squelch = SquelchCopy;
			bSnapshotCoherent = true;
			break;
		}
	}
	const uint64 SnapshotGeneration = bSquelchOperation
		? (static_cast<uint64>(Squelch.generation_hi) << 32) |
			Squelch.generation_lo
		: bFriendsOperation ? (static_cast<uint64>(Friends.generation_hi) << 32) |
			Friends.generation_lo
		: bAllegianceOperation ? (static_cast<uint64>(Allegiance.generation_hi) << 32) |
			Allegiance.generation_lo
		: (static_cast<uint64>(Snapshot.generation_hi) << 32) |
			Snapshot.generation_lo;
	const bool bSnapshotValid = bSnapshotCoherent &&
		Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		(bSquelchOperation
			? Squelch.schema == AC_SQUELCH_SCHEMA &&
			  Squelch.byte_size == sizeof(AcSquelchSnapshot) &&
			  (Squelch.flags & (AC_SQUELCH_SNAPSHOT_VALID |
				  AC_SQUELCH_SNAPSHOT_COMPLETE)) ==
				  (AC_SQUELCH_SNAPSHOT_VALID |
				   AC_SQUELCH_SNAPSHOT_COMPLETE) &&
			  Squelch.bridge_epoch == Request.BridgeEpoch &&
			  Squelch.player_epoch == Request.PlayerEpoch &&
			  Squelch.player_iid == Request.PlayerIid
			: bFriendsOperation
			? Friends.schema == AC_FRIENDS_SCHEMA &&
			  Friends.byte_size == sizeof(AcFriendsSnapshot) &&
			  (Friends.flags & (AC_FRIENDS_SNAPSHOT_VALID |
				  AC_FRIENDS_SNAPSHOT_COMPLETE)) ==
				  (AC_FRIENDS_SNAPSHOT_VALID |
				   AC_FRIENDS_SNAPSHOT_COMPLETE) &&
			  Friends.bridge_epoch == Request.BridgeEpoch &&
			  Friends.player_epoch == Request.PlayerEpoch &&
			  Friends.player_iid == Request.PlayerIid
			: bAllegianceOperation
			? Allegiance.schema == AC_ALLEGIANCE_SCHEMA &&
			  Allegiance.byte_size == sizeof(AcAllegianceSnapshot) &&
			  (Allegiance.flags & (AC_ALLEGIANCE_SNAPSHOT_VALID |
				  AC_ALLEGIANCE_SNAPSHOT_COMPLETE)) ==
				  (AC_ALLEGIANCE_SNAPSHOT_VALID |
				   AC_ALLEGIANCE_SNAPSHOT_COMPLETE) &&
			  Allegiance.bridge_epoch == Request.BridgeEpoch &&
			  Allegiance.player_epoch == Request.PlayerEpoch &&
			  Allegiance.player_iid == Request.PlayerIid
			: Snapshot.schema == AC_SOCIAL_SCHEMA &&
			  Snapshot.byte_size == sizeof(AcSocialSnapshot) &&
			  (Snapshot.flags & (AC_SOCIAL_SNAPSHOT_VALID |
				  AC_SOCIAL_SNAPSHOT_COMPLETE)) ==
				  (AC_SOCIAL_SNAPSHOT_VALID |
				   AC_SOCIAL_SNAPSHOT_COMPLETE) &&
			  Snapshot.bridge_epoch == Request.BridgeEpoch &&
			  Snapshot.player_epoch == Request.PlayerEpoch &&
			  Snapshot.player_iid == Request.PlayerIid) &&
		SnapshotGeneration == Request.ExpectedGeneration;
	const bool bPriorTerminalAcknowledged =
		Mailbox.terminal_result_seq == 0u ||
		(Mailbox.terminal_ack_seq != 0u &&
		 Mailbox.terminal_ack_seq == Mailbox.terminal_result_seq);
	const bool bResultSlotAvailable =
		(Extension.result_control.flags & AC_SOCIAL_RESULT_TERMINAL) == 0u ||
		(Extension.result_control.result_publish_seq != 0u &&
		 Extension.result_control.result_publish_seq ==
			Extension.result.published_seq &&
		 Mailbox.terminal_ack_seq == Extension.result.published_seq);
	if (!bSnapshotValid ||
		Mailbox.publish_seq != Mailbox.accepted_seq ||
		Mailbox.dispatch_state != AC_SOCIAL_DISPATCH_NONE ||
		!bPriorTerminalAcknowledged || !bResultSlotAvailable)
	{
		UnlockInput();
		return false;
	}

	const uint32 NextSeq = AcBridge_InventorySeqNext(Mailbox.publish_seq);
	Mailbox.schema = AC_SOCIAL_MAILBOX_SCHEMA;
	Mailbox.bridge_epoch = Request.BridgeEpoch;
	Mailbox.player_epoch = Request.PlayerEpoch;
	Mailbox.player_iid = Request.PlayerIid;
	Mailbox.request_id_lo = static_cast<uint32>(Request.RequestId);
	Mailbox.request_id_hi = static_cast<uint32>(Request.RequestId >> 32);
	Mailbox.expected_generation_lo =
		static_cast<uint32>(Request.ExpectedGeneration);
	Mailbox.expected_generation_hi =
		static_cast<uint32>(Request.ExpectedGeneration >> 32);
	Mailbox.operation = Request.Operation;
	Mailbox.target_iid = Request.TargetIid;
	Mailbox.value = Request.Value;
	Mailbox.invite_context = Request.InviteContext;
	Mailbox.dispatch_state = AC_SOCIAL_DISPATCH_NONE;
	Mailbox.terminal_request_seq = 0u;
	Mailbox.terminal_result_seq = 0u;
	Mailbox.terminal_state = AC_SOCIAL_TERMINAL_NONE;
	Mailbox.error_code = AC_SOCIAL_ERROR_NONE;
	FMemory::Memzero(Mailbox.name, sizeof(Mailbox.name));
	if (bNameRequired)
	{
		FMemory::Memcpy(Mailbox.name, NameUtf8.Get(), NameUtf8.Length());
	}
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = NextSeq;
	OutRequestSeq = NextSeq;
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::ReadSocialOperationResult(
	uint32& InOutLastSeq, FAcSocialOperationResultState& Out)
{
	if (Shared == nullptr ||
		Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const AcSocialExtension& Extension = Shared->social_extension;
	const AcSocialOperationResultControl& Control = Extension.result_control;
	const uint32 Seq0 = Control.seq;
	if (Seq0 == 0u || (Seq0 & 1u) != 0u)
	{
		return false;
	}
	FPlatformMisc::MemoryBarrier();
	const AcSocialOperationResultControl ControlCopy = Control;
	const AcSocialOperationResult ResultCopy = Extension.result;
	FPlatformMisc::MemoryBarrier();
	if (Control.seq != Seq0 ||
		ControlCopy.schema != AC_SOCIAL_RESULT_SCHEMA ||
		ControlCopy.byte_size != sizeof(AcSocialOperationResult) ||
		ControlCopy.bridge_epoch == 0u ||
		(ControlCopy.flags & AC_SOCIAL_RESULT_TERMINAL) == 0u ||
		(ControlCopy.flags & ~(AC_SOCIAL_RESULT_TERMINAL |
			AC_SOCIAL_RESULT_RECONCILED)) != 0u ||
		ControlCopy._reserved[0] != 0u || ControlCopy._reserved[1] != 0u ||
		ControlCopy.result_publish_seq == 0u ||
		ControlCopy.result_publish_seq == InOutLastSeq ||
		ResultCopy.published_seq != ControlCopy.result_publish_seq ||
		ResultCopy.request_seq == 0u ||
		(ResultCopy.request_id_lo == 0u && ResultCopy.request_id_hi == 0u) ||
		ResultCopy.operation < AC_SOCIAL_OPERATION_CREATE_FELLOWSHIP ||
		ResultCopy.operation > AC_SOCIAL_OPERATION_REMOVE_SQUELCH ||
		ResultCopy.value > 1u ||
		ResultCopy.terminal_state < AC_SOCIAL_TERMINAL_SUCCEEDED ||
		ResultCopy.terminal_state > AC_SOCIAL_TERMINAL_INDETERMINATE ||
		ResultCopy.error_code > AC_SOCIAL_ERROR_SERVER_REFUSED ||
		((ResultCopy.error_code == AC_SOCIAL_ERROR_SERVER_REFUSED) !=
		 (ResultCopy.server_error != 0u)) ||
		ResultCopy.flags != ControlCopy.flags ||
		(ResultCopy.terminal_state == AC_SOCIAL_TERMINAL_SUCCEEDED &&
		 ResultCopy.error_code != AC_SOCIAL_ERROR_NONE) ||
		(ResultCopy.terminal_state != AC_SOCIAL_TERMINAL_SUCCEEDED &&
		 ResultCopy.error_code == AC_SOCIAL_ERROR_NONE) ||
		ResultCopy._reserved[0] != 0u || ResultCopy._reserved[1] != 0u)
	{
		return false;
	}

	FAcSocialOperationResultState Copy;
	Copy.PublishedSeq = ResultCopy.published_seq;
	Copy.RequestSeq = ResultCopy.request_seq;
	Copy.RequestId =
		(static_cast<uint64>(ResultCopy.request_id_hi) << 32) |
		ResultCopy.request_id_lo;
	Copy.Operation = ResultCopy.operation;
	Copy.TargetIid = ResultCopy.target_iid;
	Copy.Value = ResultCopy.value;
	Copy.TerminalState = ResultCopy.terminal_state;
	Copy.ErrorCode = ResultCopy.error_code;
	Copy.Flags = ResultCopy.flags;
	Copy.ObservedGeneration =
		(static_cast<uint64>(ResultCopy.observed_generation_hi) << 32) |
		ResultCopy.observed_generation_lo;
	Copy.ObservedLeaderIid = ResultCopy.observed_leader_iid;
	Copy.ObservedMemberCount = ResultCopy.observed_member_count;
	Copy.ServerError = ResultCopy.server_error;

	if (!TryLockInput())
	{
		return false;
	}
	AcSocialOperationMailbox& Mailbox =
		Shared->social_extension.mailbox;
	const bool bMatches = Mailbox.schema == AC_SOCIAL_MAILBOX_SCHEMA &&
		Mailbox.accepted_seq == ResultCopy.request_seq &&
		Mailbox.request_id_lo == ResultCopy.request_id_lo &&
		Mailbox.request_id_hi == ResultCopy.request_id_hi &&
		Mailbox.terminal_request_seq == ResultCopy.request_seq &&
		Mailbox.terminal_result_seq == ResultCopy.published_seq &&
		Mailbox.terminal_state == ResultCopy.terminal_state &&
		Mailbox.dispatch_state == AC_SOCIAL_DISPATCH_TERMINAL;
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
