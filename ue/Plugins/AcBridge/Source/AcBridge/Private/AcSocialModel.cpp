#include "AcSocialModel.h"
#include "AcSocialDomain.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

void UAcSocialModel::ReplaceSnapshot(
	uint32 InBridgeEpoch, uint32 InPlayerEpoch,
	uint64 InGeneration, uint32 InPlayerIid,
	uint32 InLeaderIid, uint32 InFellowshipFlags,
	bool bInFellowshipPresent, const FString& InFellowshipName,
	bool bInInvitePending, uint32 InInviteContext,
	const FString& InInviterName,
	TArray<FAcFellowshipMemberValue>&& InMembers)
{
	bConnected = true;
	bValid = true;
	BridgeEpoch = InBridgeEpoch;
	PlayerEpoch = InPlayerEpoch;
	Generation = InGeneration <= static_cast<uint64>(MAX_int64)
		? static_cast<int64>(InGeneration) : MAX_int64;
	PlayerObjectId = static_cast<int64>(InPlayerIid);
	LeaderObjectId = static_cast<int64>(InLeaderIid);
	bFellowshipPresent = bInFellowshipPresent;
	bFellowshipOpen =
		(InFellowshipFlags & AC_FELLOWSHIP_OPEN) != 0u;
	bFellowshipLocked =
		(InFellowshipFlags & AC_FELLOWSHIP_LOCKED) != 0u;
	bShareXp =
		(InFellowshipFlags & AC_FELLOWSHIP_SHARE_XP) != 0u;
	bIsLeader = bFellowshipPresent && InLeaderIid == InPlayerIid;
	// #2414: a player in a fellowship has no invitation to answer (the server refuses a recruit of a
	// fellow, and the bridge refuses the answer), however the bridge's request record reads.
	bInvitePending = bInInvitePending && !bFellowshipPresent && InInviteContext != 0u;
	PendingInviteContext = bInvitePending ? InInviteContext : 0u;
	FellowshipName = bFellowshipPresent ? InFellowshipName : FString();
	PendingInviterName = bInvitePending ? InInviterName : FString();
	FellowshipMembers = MoveTemp(InMembers);
	if (OperationStatus == EAcSocialOperationStatus::Unavailable)
	{
		OperationStatus = EAcSocialOperationStatus::Idle;
		StatusMessage.Reset();
	}
	RefreshEligibility();
	OnSocialChanged.Broadcast();
}

void UAcSocialModel::ReplaceAllegianceSnapshot(
	uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint64 InGeneration,
	uint32 InPlayerIid, uint32 InRank, uint32 InTotalMembers,
	uint32 InTotalFollowers, uint32 InMonarchIid, uint32 InPatronIid,
	bool bInPresent, const FString& InName,
	const FAcAllegianceMemberValue& InSelf,
	const FAcAllegianceMemberValue& InMonarch,
	const FAcAllegianceMemberValue& InPatron,
	bool bInInvitePending, uint32 InInviteContext,
	const FString& InSwearerName,
	TArray<FAcAllegianceMemberValue>&& InVassals)
{
	bConnected = true;
	bAllegianceValid = true;
	BridgeEpoch = InBridgeEpoch;
	PlayerEpoch = InPlayerEpoch;
	PlayerObjectId = static_cast<int64>(InPlayerIid);
	AllegianceGeneration = InGeneration <= static_cast<uint64>(MAX_int64)
		? static_cast<int64>(InGeneration) : MAX_int64;
	bAllegiancePresent = bInPresent;
	AllegianceName = bInPresent ? InName : FString();
	AllegianceTitle = bInPresent ? InSelf.Title : FString();
	AllegianceRank = bInPresent ? static_cast<int32>(InRank) : 0;
	TotalFollowers = bInPresent ? static_cast<int32>(InTotalFollowers) : 0;
	MonarchFollowers = bInPresent && InTotalMembers > 0u
		? static_cast<int32>(InTotalMembers - 1u) : 0;
	PlayerXpProduced = bInPresent ? InSelf.XpProduced : 0;
	MonarchObjectId = bInPresent ? static_cast<int64>(InMonarchIid) : 0;
	PatronObjectId = bInPresent ? static_cast<int64>(InPatronIid) : 0;
	Monarch = InMonarchIid != 0u ? InMonarch : FAcAllegianceMemberValue{};
	Patron = InPatronIid != 0u ? InPatron : FAcAllegianceMemberValue{};
	Vassals = MoveTemp(InVassals);
	bAllegianceInvitePending = bInInvitePending;
	PendingAllegianceInviteContext = bInInvitePending ? InInviteContext : 0u;
	PendingSwearerName = bInInvitePending ? InSwearerName : FString();
	RefreshEligibility();
	OnSocialChanged.Broadcast();
}

void UAcSocialModel::ReplaceFriendsSnapshot(
	uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint64 InGeneration,
	uint32 InPlayerIid, TArray<FAcFriendValue>&& InFriends)
{
	bConnected = true;
	bFriendsValid = true;
	BridgeEpoch = InBridgeEpoch;
	PlayerEpoch = InPlayerEpoch;
	PlayerObjectId = static_cast<int64>(InPlayerIid);
	FriendsGeneration = InGeneration <= static_cast<uint64>(MAX_int64)
		? static_cast<int64>(InGeneration) : MAX_int64;
	Friends = MoveTemp(InFriends);
	if (OperationStatus == EAcSocialOperationStatus::Unavailable)
	{
		OperationStatus = EAcSocialOperationStatus::Idle;
		StatusMessage.Reset();
	}
	RefreshEligibility();
	OnSocialChanged.Broadcast();
}

void UAcSocialModel::ReplaceSquelchSnapshot(
	uint32 InBridgeEpoch, uint32 InPlayerEpoch, uint64 InGeneration,
	uint32 InPlayerIid, TArray<FAcSquelchValue>&& InEntries)
{
	bConnected = true;
	bSquelchValid = true;
	BridgeEpoch = InBridgeEpoch;
	PlayerEpoch = InPlayerEpoch;
	PlayerObjectId = static_cast<int64>(InPlayerIid);
	SquelchGeneration = InGeneration <= static_cast<uint64>(MAX_int64)
		? static_cast<int64>(InGeneration) : MAX_int64;
	Squelches = MoveTemp(InEntries);
	if (OperationStatus == EAcSocialOperationStatus::Unavailable)
	{
		OperationStatus = EAcSocialOperationStatus::Idle;
		StatusMessage.Reset();
	}
	RefreshEligibility();
	OnSocialChanged.Broadcast();
}

void UAcSocialModel::SetTransportState(
	bool bInConnected, const FString& InMessage)
{
	const bool bChanged = bConnected != bInConnected || bValid ||
		StatusMessage != InMessage || bFellowshipPresent || bInvitePending ||
		bAllegianceValid || bAllegiancePresent || bAllegianceInvitePending ||
		bFriendsValid || Friends.Num() != 0 || bSquelchValid || Squelches.Num() != 0;
	bConnected = bInConnected;
	bValid = false;
	BridgeEpoch = 0u;
	PlayerEpoch = 0u;
	Generation = 0;
	PlayerObjectId = 0;
	LeaderObjectId = 0;
	bFellowshipPresent = false;
	bFellowshipOpen = false;
	bFellowshipLocked = false;
	bShareXp = false;
	bIsLeader = false;
	bInvitePending = false;
	bAllegianceValid = false;
	bAllegiancePresent = false;
	bAllegianceInvitePending = false;
	bFriendsValid = false;
	bSquelchValid = false;
	PendingInviteContext = 0u;
	PendingAllegianceInviteContext = 0u;
	AllegianceGeneration = 0;
	FriendsGeneration = 0;
	SquelchGeneration = 0;
	MonarchObjectId = 0;
	PatronObjectId = 0;
	AllegianceRank = 0;
	TotalFollowers = 0;
	MonarchFollowers = 0;
	PlayerXpProduced = 0;
	FellowshipName.Reset();
	AllegianceName.Reset();
	AllegianceTitle.Reset();
	PendingSwearerName.Reset();
	PendingInviterName.Reset();
	FellowshipMembers.Reset();
	Monarch = FAcAllegianceMemberValue{};
	Patron = FAcAllegianceMemberValue{};
	Vassals.Reset();
	Friends.Reset();
	Squelches.Reset();
	StatusMessage = InMessage;
	OperationStatus = EAcSocialOperationStatus::Unavailable;
	RefreshEligibility();
	if (bChanged)
	{
		OnSocialChanged.Broadcast();
	}
}

void UAcSocialModel::SetFellowshipUnavailable(const FString& InMessage)
{
	bConnected = true;
	bValid = false;
	Generation = 0;
	LeaderObjectId = 0;
	bFellowshipPresent = false;
	bFellowshipOpen = false;
	bFellowshipLocked = false;
	bShareXp = false;
	bIsLeader = false;
	bInvitePending = false;
	PendingInviteContext = 0u;
	FellowshipName.Reset();
	PendingInviterName.Reset();
	FellowshipMembers.Reset();
	SetFamilyStatus(InMessage);
	RefreshEligibility();
	OnSocialChanged.Broadcast();
}

void UAcSocialModel::SetAllegianceUnavailable(const FString& InMessage)
{
	bConnected = true;
	bAllegianceValid = false;
	bAllegiancePresent = false;
	bAllegianceInvitePending = false;
	AllegianceGeneration = 0;
	MonarchObjectId = 0;
	PatronObjectId = 0;
	AllegianceRank = 0;
	TotalFollowers = 0;
	MonarchFollowers = 0;
	PlayerXpProduced = 0;
	PendingAllegianceInviteContext = 0u;
	AllegianceName.Reset();
	AllegianceTitle.Reset();
	PendingSwearerName.Reset();
	Monarch = FAcAllegianceMemberValue{};
	Patron = FAcAllegianceMemberValue{};
	Vassals.Reset();
	SetFamilyStatus(InMessage);
	RefreshEligibility();
	OnSocialChanged.Broadcast();
}

void UAcSocialModel::SetFriendsUnavailable(const FString& InMessage)
{
	bConnected = true;
	bFriendsValid = false;
	FriendsGeneration = 0;
	Friends.Reset();
	SetFamilyStatus(InMessage);
	RefreshEligibility();
	OnSocialChanged.Broadcast();
}

void UAcSocialModel::SetSquelchUnavailable(const FString& InMessage)
{
	bConnected = true;
	bSquelchValid = false;
	SquelchGeneration = 0;
	Squelches.Reset();
	SetFamilyStatus(InMessage);
	RefreshEligibility();
	OnSocialChanged.Broadcast();
}

void UAcSocialModel::SetFamilyStatus(const FString& InMessage)
{
	// One family's state shows in its own list. As a snapshot does, it ends a connection or
	// operation warning; an action that is waiting or has just answered keeps its message, so
	// the status line never shows this in that action's tone.
	if (OperationStatus == EAcSocialOperationStatus::Unavailable)
	{
		OperationStatus = EAcSocialOperationStatus::Idle;
	}
	if (OperationStatus == EAcSocialOperationStatus::Idle)
	{
		StatusMessage = InMessage;
	}
}

bool UAcSocialModel::CanDismissFellow(int64 ObjectId) const
{
	return bValid && bIsLeader && ObjectId > 0 &&
		ObjectId != PlayerObjectId && FellowshipMembers.ContainsByPredicate(
			[ObjectId](const FAcFellowshipMemberValue& Member)
			{
				return Member.ObjectId == ObjectId;
			});
}

bool UAcSocialModel::CanAssignLeader(int64 ObjectId) const
{
	return CanDismissFellow(ObjectId);
}

bool UAcSocialModel::CanSwearAllegiance() const
{
	return bAllegianceValid && PatronObjectId == 0 &&
		OperationStatus != EAcSocialOperationStatus::Pending;
}

bool UAcSocialModel::CanSwearAllegianceTo(int64 ObjectId) const
{
	return CanSwearAllegiance() && ObjectId > 0 && ObjectId <= MAX_uint32 &&
		ObjectId != PlayerObjectId && ObjectId != PatronObjectId &&
		ObjectId != Patron.ObjectId &&
		!Vassals.ContainsByPredicate([ObjectId](const FAcAllegianceMemberValue& Row)
		{
			return Row.ObjectId == ObjectId;
		});
}

bool UAcSocialModel::CanBreakAllegiance() const
{
	return bAllegianceValid && PatronObjectId > 0 &&
		OperationStatus != EAcSocialOperationStatus::Pending;
}

bool UAcSocialModel::CanKickVassal(int64 ObjectId) const
{
	return bAllegianceValid && ObjectId > 0 &&
		OperationStatus != EAcSocialOperationStatus::Pending &&
		Vassals.ContainsByPredicate([ObjectId](const FAcAllegianceMemberValue& Row)
		{
			return Row.ObjectId == ObjectId;
		});
}

bool UAcSocialModel::CanAddFriend(const FString& Name) const
{
	const FString Candidate = Name.TrimStartAndEnd();
	return bFriendsValid && OperationStatus != EAcSocialOperationStatus::Pending &&
		Friends.Num() < static_cast<int32>(AC_FRIENDS_MAX_ENTRIES) &&
		!Candidate.IsEmpty() && !Friends.ContainsByPredicate(
			[&Candidate](const FAcFriendValue& Row)
			{
				return Row.Name.Equals(Candidate, ESearchCase::IgnoreCase);
			});
}

bool UAcSocialModel::CanRemoveFriend(int64 ObjectId) const
{
	return bFriendsValid && ObjectId > 0 &&
		OperationStatus != EAcSocialOperationStatus::Pending &&
		Friends.ContainsByPredicate([ObjectId](const FAcFriendValue& Row)
		{
			return Row.ObjectId == ObjectId;
		});
}

bool UAcSocialModel::CanSendTellToFriend(int64 ObjectId) const
{
	return bFriendsValid && ObjectId > 0 &&
		Friends.ContainsByPredicate([ObjectId](const FAcFriendValue& Row)
		{
			return Row.ObjectId == ObjectId && Row.bOnline;
		});
}

bool UAcSocialModel::CanSquelchName(const FString& Name) const
{
	const FString Candidate = Name.TrimStartAndEnd();
	const bool bExisting = Squelches.ContainsByPredicate(
		[&Candidate](const FAcSquelchValue& Row)
		{
			return Row.Name.Equals(Candidate, ESearchCase::IgnoreCase);
		});
	return bSquelchValid && OperationStatus != EAcSocialOperationStatus::Pending &&
		!Candidate.IsEmpty() &&
		(bExisting || Squelches.Num() < static_cast<int32>(AC_SQUELCH_MAX_ENTRIES));
}

bool UAcSocialModel::CanRemoveSquelch(const FString& Name) const
{
	const FString Candidate = Name.TrimStartAndEnd();
	return bSquelchValid && OperationStatus != EAcSocialOperationStatus::Pending &&
		Squelches.ContainsByPredicate([&Candidate](const FAcSquelchValue& Row)
		{
			return Row.Name.Equals(Candidate, ESearchCase::IgnoreCase);
		});
}

bool UAcSocialModel::CreateFellowship(
	const FString& Name, bool bShareExperience)
{
	return bCanCreate && OwnerDomain.IsValid() &&
		OwnerDomain->RequestOperation(
			AC_SOCIAL_OPERATION_CREATE_FELLOWSHIP, 0u,
			bShareExperience ? 1u : 0u, 0u, Name);
}

bool UAcSocialModel::RecruitFellow(int64 ObjectId)
{
	return bCanRecruit && ObjectId > 0 && ObjectId <= MAX_uint32 &&
		ObjectId != PlayerObjectId && OwnerDomain.IsValid() &&
		OwnerDomain->RequestOperation(AC_SOCIAL_OPERATION_RECRUIT_FELLOW,
			static_cast<uint32>(ObjectId), 0u, 0u, FString());
}

bool UAcSocialModel::DismissFellow(int64 ObjectId)
{
	return CanDismissFellow(ObjectId) && ObjectId <= MAX_uint32 &&
		OwnerDomain.IsValid() && OwnerDomain->RequestOperation(
			AC_SOCIAL_OPERATION_DISMISS_FELLOW,
			static_cast<uint32>(ObjectId), 0u, 0u, FString());
}

bool UAcSocialModel::AssignLeader(int64 ObjectId)
{
	return CanAssignLeader(ObjectId) && ObjectId <= MAX_uint32 &&
		OwnerDomain.IsValid() && OwnerDomain->RequestOperation(
			AC_SOCIAL_OPERATION_ASSIGN_FELLOWSHIP_LEADER,
			static_cast<uint32>(ObjectId), 0u, 0u, FString());
}

bool UAcSocialModel::SetFellowshipOpen(bool bOpen)
{
	return bCanChangeOpenness && OwnerDomain.IsValid() &&
		OwnerDomain->RequestOperation(
			AC_SOCIAL_OPERATION_SET_FELLOWSHIP_OPEN, 0u,
			bOpen ? 1u : 0u, 0u, FString());
}

bool UAcSocialModel::QuitFellowship()
{
	return bCanQuit && OwnerDomain.IsValid() &&
		OwnerDomain->RequestOperation(
			AC_SOCIAL_OPERATION_QUIT_FELLOWSHIP,
			0u, 0u, 0u, FString());
}

bool UAcSocialModel::DisbandFellowship()
{
	return bCanDisband && OwnerDomain.IsValid() &&
		OwnerDomain->RequestOperation(
			AC_SOCIAL_OPERATION_DISBAND_FELLOWSHIP,
			0u, 0u, 0u, FString());
}

bool UAcSocialModel::RespondToFellowshipInvite(bool bAccept)
{
	return bValid && bInvitePending && PendingInviteContext != 0u &&
		OwnerDomain.IsValid() && OwnerDomain->RequestOperation(
			AC_SOCIAL_OPERATION_RESPOND_FELLOWSHIP_INVITE,
			0u, bAccept ? 1u : 0u, PendingInviteContext, FString());
}

bool UAcSocialModel::SwearAllegiance(int64 ObjectId)
{
	return CanSwearAllegianceTo(ObjectId) && OwnerDomain.IsValid() &&
		OwnerDomain->RequestOperation(AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE,
			static_cast<uint32>(ObjectId), 0u, 0u, FString());
}

bool UAcSocialModel::BreakAllegiance()
{
	return CanBreakAllegiance() && PatronObjectId <= MAX_uint32 &&
		OwnerDomain.IsValid() && OwnerDomain->RequestOperation(
			AC_SOCIAL_OPERATION_BREAK_ALLEGIANCE,
			static_cast<uint32>(PatronObjectId), 0u, 0u, FString());
}

bool UAcSocialModel::KickVassal(int64 ObjectId)
{
	return CanKickVassal(ObjectId) && ObjectId <= MAX_uint32 &&
		OwnerDomain.IsValid() && OwnerDomain->RequestOperation(
			AC_SOCIAL_OPERATION_KICK_VASSAL,
			static_cast<uint32>(ObjectId), 0u, 0u, FString());
}

bool UAcSocialModel::RespondToAllegianceInvite(bool bAccept)
{
	return bAllegianceValid && bAllegianceInvitePending &&
		PendingAllegianceInviteContext != 0u &&
		!PendingSwearerName.IsEmpty() && OwnerDomain.IsValid() &&
		OwnerDomain->RequestOperation(
			AC_SOCIAL_OPERATION_RESPOND_ALLEGIANCE_INVITE,
			0u, bAccept ? 1u : 0u, PendingAllegianceInviteContext,
			PendingSwearerName);
}

bool UAcSocialModel::AddFriend(
	const FString& Name, int64 SelectedObjectId)
{
	const FString Candidate = Name.TrimStartAndEnd();
	return CanAddFriend(Candidate) && SelectedObjectId >= 0 &&
		SelectedObjectId <= MAX_uint32 && OwnerDomain.IsValid() &&
		OwnerDomain->RequestOperation(AC_SOCIAL_OPERATION_ADD_FRIEND,
			static_cast<uint32>(SelectedObjectId), 0u, 0u, Candidate);
}

bool UAcSocialModel::RemoveFriend(int64 ObjectId)
{
	return CanRemoveFriend(ObjectId) && ObjectId <= MAX_uint32 &&
		OwnerDomain.IsValid() && OwnerDomain->RequestOperation(
			AC_SOCIAL_OPERATION_REMOVE_FRIEND,
			static_cast<uint32>(ObjectId), 0u, 0u, FString());
}

bool UAcSocialModel::SendTellToFriend(int64 ObjectId)
{
	if (!CanSendTellToFriend(ObjectId) || !OwnerDomain.IsValid()) return false;
	const FAcFriendValue* Row = Friends.FindByPredicate(
		[ObjectId](const FAcFriendValue& Candidate)
		{
			return Candidate.ObjectId == ObjectId;
		});
	return Row != nullptr && OwnerDomain->BeginTellRecipient(Row->Name);
}

bool UAcSocialModel::SquelchCharacter(const FString& Name)
{
	const FString Candidate = Name.TrimStartAndEnd();
	return CanSquelchName(Candidate) && OwnerDomain.IsValid() &&
		OwnerDomain->RequestOperation(AC_SOCIAL_OPERATION_SQUELCH_CHARACTER,
			0u, 0u, 0u, Candidate);
}

bool UAcSocialModel::SquelchAccount(const FString& Name)
{
	const FString Candidate = Name.TrimStartAndEnd();
	return CanSquelchName(Candidate) && OwnerDomain.IsValid() &&
		OwnerDomain->RequestOperation(AC_SOCIAL_OPERATION_SQUELCH_ACCOUNT,
			0u, 0u, 0u, Candidate);
}

bool UAcSocialModel::RemoveSquelch(const FString& Name)
{
	const FString Candidate = Name.TrimStartAndEnd();
	return CanRemoveSquelch(Candidate) && OwnerDomain.IsValid() &&
		OwnerDomain->RequestOperation(AC_SOCIAL_OPERATION_REMOVE_SQUELCH,
			0u, 0u, 0u, Candidate);
}

void UAcSocialModel::SetOperationState(
	EAcSocialOperationStatus InStatus, const FString& InMessage)
{
	OperationStatus = InStatus;
	StatusMessage = InMessage;
	RefreshEligibility();
	OnSocialChanged.Broadcast();
}

void UAcSocialModel::RefreshEligibility()
{
	bCanCreate = bValid && !bFellowshipPresent;
	bCanQuit = bValid && bFellowshipPresent;
	bCanDisband = bValid && bFellowshipPresent && bIsLeader;
	bCanChangeOpenness = bCanDisband;
	bCanRecruit = bValid && bFellowshipPresent &&
		(bIsLeader || bFellowshipOpen) &&
		FellowshipMembers.Num() < static_cast<int32>(AC_FELLOWSHIP_MAX_MEMBERS);
	if (OperationStatus == EAcSocialOperationStatus::Pending)
	{
		bCanCreate = false;
		bCanRecruit = false;
		bCanQuit = false;
		bCanDisband = false;
		bCanChangeOpenness = false;
	}
}
