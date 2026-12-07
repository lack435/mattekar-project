#include "AcBridgeInputWriter.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

bool FAcBridgeInputWriter::SubmitHousingAction(
	const FAcHousingActionRequest& Request, uint32& OutRequestSeq)
{
	OutRequestSeq = 0u;
	if (Shared == nullptr || Request.RequestId == 0u || Request.BridgeEpoch == 0u ||
		Request.PlayerEpoch == 0u || Request.PlayerIid == 0u ||
		Request.ExpectedProfileGeneration == 0u || Request.MarkerIid == 0u ||
		(Request.Action != AC_HOUSING_ACTION_BUY &&
		 Request.Action != AC_HOUSING_ACTION_MAINTENANCE) ||
		Request.ItemIids.Num() == 0 ||
		Request.ItemIids.Num() > static_cast<int32>(AC_HOUSING_MAX_STAGED_ITEMS) ||
		!TryLockInput()) return false;
	TSet<uint32> Seen;
	for (const uint32 Iid : Request.ItemIids)
	{
		if (Iid == 0u || Seen.Contains(Iid)) { UnlockInput(); return false; }
		Seen.Add(Iid);
	}
	AcHousingExtension& Extension = Shared->housing_extension;
	AcHousingProfileSnapshot Profile{};
	bool bCoherent = false;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Extension.profile.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u) continue;
		FPlatformMisc::MemoryBarrier();
		Profile = Extension.profile;
		FPlatformMisc::MemoryBarrier();
		if (Extension.profile.seq == Seq0 && Profile.seq == Seq0)
		{
			bCoherent = true;
			break;
		}
	}
	const uint64 Generation = (static_cast<uint64>(Profile.generation_hi) << 32) |
		Profile.generation_lo;
	AcHousingActionMailbox& Mailbox = Extension.mailbox;
	const bool bPriorTerminalAcknowledged = Mailbox.terminal_result_seq == 0u ||
		Mailbox.terminal_ack_seq == Mailbox.terminal_result_seq;
	if (!bCoherent || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION ||
		Profile.schema != AC_HOUSING_PROFILE_SCHEMA ||
		Profile.byte_size != sizeof(AcHousingProfileSnapshot) ||
		(Profile.flags & (AC_HOUSING_PROFILE_VALID | AC_HOUSING_PROFILE_COMPLETE |
		 AC_HOUSING_PROFILE_ACTIVE)) !=
		(AC_HOUSING_PROFILE_VALID | AC_HOUSING_PROFILE_COMPLETE |
		 AC_HOUSING_PROFILE_ACTIVE) ||
		Profile.bridge_epoch != Request.BridgeEpoch ||
		Profile.player_epoch != Request.PlayerEpoch ||
		Profile.player_iid != Request.PlayerIid ||
		Profile.marker_iid != Request.MarkerIid ||
		Generation != Request.ExpectedProfileGeneration ||
		Mailbox.publish_seq != Mailbox.accepted_seq ||
		Mailbox.dispatch_state != AC_HOUSING_ACTION_STATE_NONE ||
		!bPriorTerminalAcknowledged)
	{
		UnlockInput();
		return false;
	}
	const uint32 NextSeq = AcBridge_InventorySeqNext(Mailbox.publish_seq);
	const uint32 AcceptedSeq = Mailbox.accepted_seq;
	FMemory::Memzero(&Mailbox, sizeof(Mailbox));
	Mailbox.accepted_seq = AcceptedSeq;
	Mailbox.schema = AC_HOUSING_ACTION_SCHEMA;
	Mailbox.bridge_epoch = Request.BridgeEpoch;
	Mailbox.player_epoch = Request.PlayerEpoch;
	Mailbox.request_id_lo = static_cast<uint32>(Request.RequestId);
	Mailbox.request_id_hi = static_cast<uint32>(Request.RequestId >> 32);
	Mailbox.expected_profile_generation_lo =
		static_cast<uint32>(Request.ExpectedProfileGeneration);
	Mailbox.expected_profile_generation_hi =
		static_cast<uint32>(Request.ExpectedProfileGeneration >> 32);
	Mailbox.action = Request.Action;
	Mailbox.flags = Request.bConfirmed ? AC_HOUSING_ACTION_REQUEST_CONFIRMED : 0u;
	Mailbox.marker_iid = Request.MarkerIid;
	Mailbox.item_count = static_cast<uint32>(Request.ItemIids.Num());
	for (int32 Index = 0; Index < Request.ItemIids.Num(); ++Index)
	{
		Mailbox.item_iids[Index] = Request.ItemIids[Index];
	}
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = NextSeq;
	OutRequestSeq = NextSeq;
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::ReadHousingActionResult(
	uint32 RequestSeq, uint64 RequestId, FAcHousingActionResultState& Out)
{
	if (Shared == nullptr || RequestSeq == 0u || RequestId == 0u || !TryLockInput())
		return false;
	AcHousingActionResult Result{};
	bool bCoherent = false;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Shared->housing_extension.result.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u) continue;
		FPlatformMisc::MemoryBarrier();
		Result = Shared->housing_extension.result;
		FPlatformMisc::MemoryBarrier();
		if (Shared->housing_extension.result.seq == Seq0 && Result.seq == Seq0)
		{
			bCoherent = true;
			break;
		}
	}
	const AcHousingActionMailbox Mailbox = Shared->housing_extension.mailbox;
	UnlockInput();
	const uint64 ResultRequestId = (static_cast<uint64>(Result.request_id_hi) << 32) |
		Result.request_id_lo;
	if (!bCoherent || Result.published_seq == 0u || Result.request_seq != RequestSeq ||
		ResultRequestId != RequestId || Mailbox.accepted_seq != RequestSeq ||
		Mailbox.terminal_request_seq != RequestSeq ||
		Mailbox.terminal_result_seq != Result.published_seq ||
		Mailbox.terminal_state != Result.state ||
		(Result.flags & AC_HOUSING_ACTION_RESULT_TERMINAL) == 0u) return false;
	Out.PublishedSeq = Result.published_seq;
	Out.RequestSeq = RequestSeq;
	Out.RequestId = RequestId;
	Out.State = Result.state;
	Out.ErrorCode = Result.error_code;
	Out.Flags = Result.flags;
	Out.ObservedProfileGeneration =
		(static_cast<uint64>(Result.observed_profile_generation_hi) << 32) |
		Result.observed_profile_generation_lo;
	return true;
}

bool FAcBridgeInputWriter::AcknowledgeHousingActionResult(
	uint32 PublishedSeq, uint32 RequestSeq, uint64 RequestId, uint32 TerminalState)
{
	if (Shared == nullptr || PublishedSeq == 0u || RequestSeq == 0u ||
		RequestId == 0u || !TryLockInput()) return false;
	AcHousingActionMailbox& Mailbox = Shared->housing_extension.mailbox;
	const AcHousingActionResult& Result = Shared->housing_extension.result;
	const uint64 ResultRequestId = (static_cast<uint64>(Result.request_id_hi) << 32) |
		Result.request_id_lo;
	const bool bMatches = Result.published_seq == PublishedSeq &&
		Result.request_seq == RequestSeq && ResultRequestId == RequestId &&
		Result.state == TerminalState && Mailbox.terminal_result_seq == PublishedSeq &&
		Mailbox.terminal_request_seq == RequestSeq;
	if (bMatches) Mailbox.terminal_ack_seq = PublishedSeq;
	UnlockInput();
	return bMatches;
}

bool FAcBridgeInputWriter::AcknowledgeOrphanedHousingActionResult(bool& OutSettled)
{
	OutSettled = false;
	if (Shared == nullptr || !TryLockInput()) return false;
	AcHousingActionMailbox& Mailbox = Shared->housing_extension.mailbox;
	AcHousingActionResult& Result = Shared->housing_extension.result;
	const uint64 MailboxRequestId = (static_cast<uint64>(Mailbox.request_id_hi) << 32) |
		Mailbox.request_id_lo;
	const uint64 ResultRequestId = (static_cast<uint64>(Result.request_id_hi) << 32) |
		Result.request_id_lo;
	const bool bOrphanedTerminal =
		Mailbox.schema == AC_HOUSING_ACTION_SCHEMA &&
		Mailbox.accepted_seq != 0u && MailboxRequestId != 0u &&
		Mailbox.terminal_request_seq == Mailbox.accepted_seq &&
		Mailbox.terminal_result_seq != 0u &&
		Mailbox.terminal_ack_seq != Mailbox.terminal_result_seq &&
		Mailbox.terminal_state != AC_HOUSING_ACTION_STATE_NONE &&
		Result.published_seq == Mailbox.terminal_result_seq &&
		Result.request_seq == Mailbox.terminal_request_seq &&
		ResultRequestId == MailboxRequestId && Result.state == Mailbox.terminal_state &&
		(Result.flags & AC_HOUSING_ACTION_RESULT_TERMINAL) != 0u;
	if (bOrphanedTerminal) Mailbox.terminal_ack_seq = Mailbox.terminal_result_seq;
	const bool bIdle = Mailbox.dispatch_state == AC_HOUSING_ACTION_STATE_NONE &&
		Mailbox.publish_seq == Mailbox.accepted_seq;
	OutSettled = bIdle || bOrphanedTerminal;
	UnlockInput();
	return bOrphanedTerminal;
}

bool FAcBridgeInputWriter::SubmitHousingManagement(
	const FAcHousingManagementRequest& Request, uint32& OutRequestSeq)
{
	OutRequestSeq = 0u;
	FTCHARToUTF8 NameUtf8(*Request.Name);
	const bool bNamed = Request.Action == AC_HOUSING_ACTION_ADD_GUEST ||
		Request.Action == AC_HOUSING_ACTION_REMOVE_GUEST ||
		Request.Action == AC_HOUSING_ACTION_SET_GUEST_STORAGE ||
		Request.Action == AC_HOUSING_ACTION_BOOT_PLAYER;
	const bool bRecall = Request.Action == AC_HOUSING_ACTION_RECALL_HOUSE ||
		Request.Action == AC_HOUSING_ACTION_RECALL_MANSION;
	const bool bMansionRecall = Request.Action == AC_HOUSING_ACTION_RECALL_MANSION;
	const bool bAbandon = Request.Action == AC_HOUSING_ACTION_ABANDON;
	const bool bHookVisibility =
		Request.Action == AC_HOUSING_ACTION_SET_HOOKS_VISIBLE;
	// A boot (v113) needs only the house: the bridge checks HAS_HOUSE and nothing else.
	const bool bBoot = Request.Action == AC_HOUSING_ACTION_BOOT_PLAYER ||
		Request.Action == AC_HOUSING_ACTION_BOOT_ALL;
	const bool bHouseBound = bMansionRecall || bAbandon || bHookVisibility || bBoot;
	if (Shared == nullptr || Request.RequestId == 0u || Request.BridgeEpoch == 0u ||
		Request.PlayerEpoch == 0u || Request.PlayerIid == 0u ||
		(bHouseBound ? Request.ExpectedHouseGeneration == 0u
		             : Request.ExpectedAccessGeneration == 0u) ||
		(bHookVisibility && Request.ExpectedHookGeneration == 0u) ||
		Request.Action < AC_HOUSING_ACTION_SET_OPEN ||
		Request.Action > AC_HOUSING_ACTION_BOOT_ALL ||
		(!bRecall && Request.Value > 1u) ||
		((Request.Action == AC_HOUSING_ACTION_REMOVE_ALL_GUESTS ||
		  Request.Action == AC_HOUSING_ACTION_REMOVE_ALL_STORAGE || bAbandon || bBoot) &&
		 Request.Value != 0u) ||
		(bNamed && (NameUtf8.Length() <= 0 ||
		 NameUtf8.Length() >= static_cast<int32>(AC_HOUSING_GUEST_NAME_MAX))) ||
		(!bNamed && !Request.Name.IsEmpty()) || !TryLockInput()) return false;
	AcHousingExtension& Extension = Shared->housing_extension;
	AcHousingAccessSnapshot Access{};
	AcHousingSnapshot Housing{};
	bool bCoherent = false;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = bHouseBound
			? Extension.snapshot.seq : Extension.access.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u) continue;
		FPlatformMisc::MemoryBarrier();
		if (bHouseBound) Housing = Extension.snapshot;
		else Access = Extension.access;
		FPlatformMisc::MemoryBarrier();
		const uint32 Seq1 = bHouseBound
			? Extension.snapshot.seq : Extension.access.seq;
		const uint32 CopySeq = bHouseBound ? Housing.seq : Access.seq;
		if (Seq1 == Seq0 && CopySeq == Seq0)
		{
			bCoherent = true;
			break;
		}
	}
	const uint64 Generation = bHouseBound
		? ((static_cast<uint64>(Housing.generation_hi) << 32) | Housing.generation_lo)
		: ((static_cast<uint64>(Access.generation_hi) << 32) | Access.generation_lo);
	const uint64 ExpectedGeneration = bHouseBound
		? Request.ExpectedHouseGeneration : Request.ExpectedAccessGeneration;
	const uint64 HookGeneration = (static_cast<uint64>(Housing.hook_generation_hi) << 32) |
		Housing.hook_generation_lo;
	AcHousingManagementMailbox& Mailbox = Extension.management_mailbox;
	const bool bPriorTerminalAcknowledged = Mailbox.terminal_result_seq == 0u ||
		Mailbox.terminal_ack_seq == Mailbox.terminal_result_seq;
	const bool bProfileMatches = bHouseBound
		? (Housing.schema == AC_HOUSING_SCHEMA &&
			Housing.byte_size == sizeof(AcHousingSnapshot) &&
			(Housing.flags & (AC_HOUSING_VALID | AC_HOUSING_COMPLETE)) ==
				(AC_HOUSING_VALID | AC_HOUSING_COMPLETE) &&
			Housing.bridge_epoch == Request.BridgeEpoch &&
			Housing.player_epoch == Request.PlayerEpoch &&
			Housing.player_iid == Request.PlayerIid)
		: (Access.schema == AC_HOUSING_ACCESS_SCHEMA &&
			Access.byte_size == sizeof(AcHousingAccessSnapshot) &&
			(Access.flags & (AC_HOUSING_ACCESS_VALID | AC_HOUSING_ACCESS_COMPLETE)) ==
				(AC_HOUSING_ACCESS_VALID | AC_HOUSING_ACCESS_COMPLETE) &&
			Access.bridge_epoch == Request.BridgeEpoch &&
			Access.player_epoch == Request.PlayerEpoch &&
			Access.player_iid == Request.PlayerIid);
	if (!bCoherent || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION ||
		!bProfileMatches ||
		Generation != ExpectedGeneration ||
		(bHookVisibility && HookGeneration != Request.ExpectedHookGeneration) ||
		Mailbox.publish_seq != Mailbox.accepted_seq ||
		Mailbox.dispatch_state != AC_HOUSING_ACTION_STATE_NONE ||
		!bPriorTerminalAcknowledged)
	{
		UnlockInput();
		return false;
	}
	const uint32 NextSeq = AcBridge_InventorySeqNext(Mailbox.publish_seq);
	const uint32 AcceptedSeq = Mailbox.accepted_seq;
	FMemory::Memzero(&Mailbox, sizeof(Mailbox));
	Mailbox.accepted_seq = AcceptedSeq;
	Mailbox.schema = AC_HOUSING_MANAGEMENT_SCHEMA;
	Mailbox.bridge_epoch = Request.BridgeEpoch;
	Mailbox.player_epoch = Request.PlayerEpoch;
	Mailbox.request_id_lo = static_cast<uint32>(Request.RequestId);
	Mailbox.request_id_hi = static_cast<uint32>(Request.RequestId >> 32);
	Mailbox.expected_access_generation_lo =
		static_cast<uint32>(Request.ExpectedAccessGeneration);
	Mailbox.expected_access_generation_hi =
		static_cast<uint32>(Request.ExpectedAccessGeneration >> 32);
	Mailbox.expected_house_generation_lo =
		static_cast<uint32>(Request.ExpectedHouseGeneration);
	Mailbox.expected_house_generation_hi =
		static_cast<uint32>(Request.ExpectedHouseGeneration >> 32);
	Mailbox.expected_hook_generation_lo =
		static_cast<uint32>(Request.ExpectedHookGeneration);
	Mailbox.expected_hook_generation_hi =
		static_cast<uint32>(Request.ExpectedHookGeneration >> 32);
	Mailbox.action = Request.Action;
	Mailbox.value = Request.Value;
	Mailbox.name_length = bNamed ? static_cast<uint32>(NameUtf8.Length()) : 0u;
	if (bNamed)
		FMemory::Memcpy(Mailbox.name, NameUtf8.Get(), NameUtf8.Length());
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = NextSeq;
	OutRequestSeq = NextSeq;
	UnlockInput();
	return true;
}

bool FAcBridgeInputWriter::ReadHousingManagementResult(
	uint32 RequestSeq, uint64 RequestId, FAcHousingManagementResultState& Out)
{
	if (Shared == nullptr || RequestSeq == 0u || RequestId == 0u || !TryLockInput())
		return false;
	AcHousingManagementResult Result{};
	bool bCoherent = false;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq0 = Shared->housing_extension.management_result.seq;
		if (Seq0 == 0u || (Seq0 & 1u) != 0u) continue;
		FPlatformMisc::MemoryBarrier();
		Result = Shared->housing_extension.management_result;
		FPlatformMisc::MemoryBarrier();
		if (Shared->housing_extension.management_result.seq == Seq0 &&
			Result.seq == Seq0) { bCoherent = true; break; }
	}
	const AcHousingManagementMailbox Mailbox =
		Shared->housing_extension.management_mailbox;
	UnlockInput();
	const uint64 ResultRequestId = (static_cast<uint64>(Result.request_id_hi) << 32) |
		Result.request_id_lo;
	if (!bCoherent || Result.published_seq == 0u || Result.request_seq != RequestSeq ||
		ResultRequestId != RequestId || Mailbox.accepted_seq != RequestSeq ||
		Mailbox.terminal_request_seq != RequestSeq ||
		Mailbox.terminal_result_seq != Result.published_seq ||
		Mailbox.terminal_state != Result.state ||
		(Result.flags & AC_HOUSING_ACTION_RESULT_TERMINAL) == 0u) return false;
	Out.PublishedSeq = Result.published_seq;
	Out.RequestSeq = RequestSeq;
	Out.RequestId = RequestId;
	Out.State = Result.state;
	Out.ErrorCode = Result.error_code;
	Out.Flags = Result.flags;
	Out.ObservedAccessGeneration =
		(static_cast<uint64>(Result.observed_access_generation_hi) << 32) |
		Result.observed_access_generation_lo;
	Out.ObservedHouseGeneration =
		(static_cast<uint64>(Result.observed_house_generation_hi) << 32) |
		Result.observed_house_generation_lo;
	return true;
}

bool FAcBridgeInputWriter::AcknowledgeHousingManagementResult(
	uint32 PublishedSeq, uint32 RequestSeq, uint64 RequestId, uint32 TerminalState)
{
	if (Shared == nullptr || PublishedSeq == 0u || RequestSeq == 0u ||
		RequestId == 0u || !TryLockInput()) return false;
	AcHousingManagementMailbox& Mailbox =
		Shared->housing_extension.management_mailbox;
	const AcHousingManagementResult& Result =
		Shared->housing_extension.management_result;
	const uint64 ResultRequestId = (static_cast<uint64>(Result.request_id_hi) << 32) |
		Result.request_id_lo;
	const bool bMatches = Result.published_seq == PublishedSeq &&
		Result.request_seq == RequestSeq && ResultRequestId == RequestId &&
		Result.state == TerminalState && Mailbox.terminal_result_seq == PublishedSeq &&
		Mailbox.terminal_request_seq == RequestSeq;
	if (bMatches) Mailbox.terminal_ack_seq = PublishedSeq;
	UnlockInput();
	return bMatches;
}

bool FAcBridgeInputWriter::AcknowledgeOrphanedHousingManagementResult(
	bool& OutSettled)
{
	OutSettled = false;
	if (Shared == nullptr || !TryLockInput()) return false;
	AcHousingManagementMailbox& Mailbox =
		Shared->housing_extension.management_mailbox;
	AcHousingManagementResult& Result =
		Shared->housing_extension.management_result;
	const uint64 MailboxRequestId = (static_cast<uint64>(Mailbox.request_id_hi) << 32) |
		Mailbox.request_id_lo;
	const uint64 ResultRequestId = (static_cast<uint64>(Result.request_id_hi) << 32) |
		Result.request_id_lo;
	const bool bOrphanedTerminal =
		Mailbox.schema == AC_HOUSING_MANAGEMENT_SCHEMA &&
		Mailbox.accepted_seq != 0u && MailboxRequestId != 0u &&
		Mailbox.terminal_request_seq == Mailbox.accepted_seq &&
		Mailbox.terminal_result_seq != 0u &&
		Mailbox.terminal_ack_seq != Mailbox.terminal_result_seq &&
		Mailbox.terminal_state != AC_HOUSING_ACTION_STATE_NONE &&
		Result.published_seq == Mailbox.terminal_result_seq &&
		Result.request_seq == Mailbox.terminal_request_seq &&
		ResultRequestId == MailboxRequestId && Result.state == Mailbox.terminal_state &&
		(Result.flags & AC_HOUSING_ACTION_RESULT_TERMINAL) != 0u;
	if (bOrphanedTerminal) Mailbox.terminal_ack_seq = Mailbox.terminal_result_seq;
	const bool bIdle = Mailbox.dispatch_state == AC_HOUSING_ACTION_STATE_NONE &&
		Mailbox.publish_seq == Mailbox.accepted_seq;
	OutSettled = bIdle || bOrphanedTerminal;
	UnlockInput();
	return bOrphanedTerminal;
}
