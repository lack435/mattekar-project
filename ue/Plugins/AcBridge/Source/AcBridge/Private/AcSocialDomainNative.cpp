#include "AcSocialDomain.h"

#include <algorithm>

#include "AcBookCodePage.h"
#include "AcBridgeReaderTypes.h"
#include "AcBridgeSubsystem.h"
#include "AcCoreFellowshipProjection.h"
#include "AcFrameContext.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeSocial.h"
#include "AcNativeSessionTypes.h"
#include "AcNativeSocialState.h"
#include "AcRetailSocialDomain.h"
#include "AcSocialWidget.h"

using AcCore::ESocialActionType;

UAcLobbyDomain* UAcSocialDomain::GetNativeLobby() const
{
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby && Lobby->IsNativeBackend() ? Lobby : nullptr;
}

bool UAcSocialDomain::UsesNativeSocial() const
{
	return GetNativeLobby() != nullptr;
}

static FAcSocialSnapshotState ProjectFellowship(const FAcNativeSocialSnapshot& Snapshot)
{
	FAcSocialSnapshotState Result;
	Result.bInvitePending = Snapshot.FellowshipInvite.bPending;
	Result.PendingInviteContext = Snapshot.FellowshipInvite.Context;
	Result.PendingInviterName = Snapshot.FellowshipInvite.Text;
	if (const auto& Fellowship = Snapshot.Fellowship)
	{
		Result.bFellowshipPresent = true;
		Result.FellowshipName = AcBookCodePage::Decode(Fellowship->Name);
		Result.LeaderIid = Fellowship->LeaderId;
		Result.FellowshipFlags = AcProjectFellowshipFlags(*Fellowship);
		static constexpr int32 EvenShares[] = {100, 75, 60, 55, 50, 45, 40, 35, 31};
		const size_t MemberCount = Fellowship->Members.size();
		int32 SharePercent = 0;
		if (Fellowship->ShareExperience)
		{
			SharePercent = -1;
			if (Fellowship->EvenExperienceSplit && MemberCount > 0 && MemberCount <= UE_ARRAY_COUNT(EvenShares))
			{
				SharePercent = EvenShares[MemberCount - 1];
			}
		}
		for (size_t Index = 0; Index < MemberCount; ++Index)
		{
			FAcFellowshipMemberState& Row = Result.Members.AddDefaulted_GetRef();
			AcProjectFellowshipMember(Fellowship->Members[Index], Row);
			Row.XpSharePercent = SharePercent;
			if (Index < Snapshot.FellowshipXpShares.size())
			{
				Row.XpShareWeight = Snapshot.FellowshipXpShares[Index].Weight;
				Row.XpShareTotalWeight = Snapshot.FellowshipXpShares[Index].TotalWeight;
			}
		}
	}
	return Result;
}

static FAcAllegianceMemberState ProjectAllegianceMember(const AcCore::FAllegianceNode& Node,
	const TMap<uint32, FString>& Titles)
{
	FAcAllegianceMemberState Row;
	Row.ObjectId = Node.CharacterId;
	Row.Name = AcBookCodePage::Decode(Node.Name);
	if (const FString* Title = Titles.Find(Node.CharacterId))
	{
		Row.Title = *Title;
	}
	Row.Rank = Node.Rank;
	Row.Level = Node.Level.value_or(0);
	Row.Gender = Node.Gender;
	Row.Heritage = Node.Heritage;
	Row.XpProduced = Node.TithedExperience;
	Row.XpCached = Node.CachedExperience;
	Row.bOnline = (Node.Flags & 1u) != 0;
	return Row;
}

static FAcAllegianceSnapshotState ProjectAllegiance(const FAcNativeSocialSnapshot& Snapshot)
{
	FAcAllegianceSnapshotState Result;
	Result.bInvitePending = Snapshot.AllegianceInvite.bPending;
	Result.PendingSwearContext = Snapshot.AllegianceInvite.Context;
	Result.PendingSwearerName = Snapshot.AllegianceInvite.Text;
	if (const auto& Allegiance = Snapshot.Allegiance)
	{
		Result.TotalMembers = Allegiance->TotalMembers;
		Result.TotalFollowers = Allegiance->TotalVassals;
		Result.AllegianceName = AcBookCodePage::Decode(Allegiance->Name);
		for (const AcCore::FAllegianceNode& Node : Allegiance->Nodes)
		{
			if (Node.CharacterId == Snapshot.PlayerId)
			{
				Result.Self = ProjectAllegianceMember(Node, Snapshot.AllegianceTitles);
				Result.PatronIid = Node.ParentId;
				Result.Rank = Node.Rank;
			}
			if (!Node.ParentId)
			{
				Result.Monarch = ProjectAllegianceMember(Node, Snapshot.AllegianceTitles);
				Result.MonarchIid = Node.CharacterId;
			}
			if (Node.ParentId == Snapshot.PlayerId)
			{
				Result.Vassals.Add(ProjectAllegianceMember(Node, Snapshot.AllegianceTitles));
			}
		}
		if (Result.PatronIid)
		{
			for (const AcCore::FAllegianceNode& Node : Allegiance->Nodes)
			{
				if (Node.CharacterId == Result.PatronIid)
				{
					Result.Patron = ProjectAllegianceMember(Node, Snapshot.AllegianceTitles);
					break;
				}
			}
		}
		Result.bPresent = Result.Self.ObjectId != 0;
	}
	return Result;
}

void UAcSocialDomain::TickNative(UAcLobbyDomain& Lobby, const FAcFrameContextV2& Context)
{
	UpdateNativeAllegianceVisibility(Lobby, Context);
	FAcNativeSocialSnapshot Snapshot;
	if (!Context.bInWorld || !AcLobbyNativeSocial::CopySocial(Lobby, NativeSocialRevision, Snapshot))
	{
		return;
	}
	if (Snapshot.PlayerId != Context.PlayerGuid)
	{
		return;
	}
	bNativeShareExperience = Snapshot.bShareExperience;
	const auto SetIdentity = [&](auto& Value)
	{
		Value.BridgeEpoch = Context.BridgeEpoch;
		Value.PlayerEpoch = Context.BridgeEpoch;
		Value.Generation = NativeSocialRevision;
		Value.PlayerIid = Snapshot.PlayerId;
	};
	FAcSocialSnapshotState Fellowship = ProjectFellowship(Snapshot);
	SetIdentity(Fellowship);
	ApplySnapshot(Fellowship);
	FAcAllegianceSnapshotState Allegiance = ProjectAllegiance(Snapshot);
	SetIdentity(Allegiance);
	ApplyAllegianceSnapshot(Allegiance);
	FAcFriendsSnapshotState Friends;
	SetIdentity(Friends);
	for (const AcCore::FFriendData& Source : Snapshot.Friends)
	{
		Friends.Friends.Add({Source.CharacterId, Source.Online != 0 && !Source.AppearOffline,
			AcBookCodePage::Decode(Source.Name)});
	}
	ApplyFriendsSnapshot(Friends);
	if (Snapshot.Squelch)
	{
		FAcSquelchSnapshotState Squelch;
		SetIdentity(Squelch);
		for (const auto& [CharacterId, Entry] : Snapshot.Squelch->Characters)
		{
			if (!Entry.Name.empty() && std::any_of(Entry.ChatTypeMaskWords.begin(), Entry.ChatTypeMaskWords.end(),
				[](uint32 Word) { return Word != 0; }))
			{
				Squelch.Entries.Add({Entry.WireZoneFlag != 0, AcBookCodePage::Decode(Entry.Name)});
			}
		}
		ApplySquelchSnapshot(Squelch);
	}
	ApplyNativeOperationStatus(Snapshot, FPlatformTime::Seconds());
	if (Snapshot.LocalPrompt && NativePromptGeneration != Snapshot.PromptGeneration)
	{
		NativePromptGeneration = Snapshot.PromptGeneration;
		ShowSocialTab(0);
		if (UAcRetailSocialDomain* Hosted = FindHostedSocial())
		{
			Hosted->ShowNativeQuestion(*Snapshot.LocalPrompt, Snapshot.PromptGeneration);
		}
		else if (SocialWidget)
		{
			SocialWidget->AskNativeAllegiance(*Snapshot.LocalPrompt, Snapshot.PromptGeneration);
		}
		else
		{
			AnswerNativeAllegiance(Snapshot.PromptGeneration, false);
		}
	}
}

void UAcSocialDomain::ApplyNativeOperationStatus(const FAcNativeSocialSnapshot& Snapshot, double Now)
{
	// Every fellowship, friend or allegiance update carries the last line again.
	if (Snapshot.StatusGeneration == NativeStatusGeneration)
	{
		return;
	}
	NativeStatusGeneration = Snapshot.StatusGeneration;
	const EAcSocialOperationStatus Status = Snapshot.bSquelchPending ? EAcSocialOperationStatus::Pending :
		Snapshot.Status.IsEmpty() ? EAcSocialOperationStatus::Idle :
		Snapshot.bRefused ? EAcSocialOperationStatus::Rejected : EAcSocialOperationStatus::Succeeded;
	// The session itself ends a pending squelch.
	const bool bFinished = Status == EAcSocialOperationStatus::Succeeded || Status == EAcSocialOperationStatus::Rejected;
	TerminalStatusDeadlineSeconds = bFinished ? Now + 4.0 : 0.0;
	Model->SetOperationState(Status, Snapshot.Status);
}

void UAcSocialDomain::UpdateNativeAllegianceVisibility(UAcLobbyDomain& Lobby, const FAcFrameContextV2& Context)
{
	if (!Context.bInWorld || NativeAllegianceVisibilityEpoch != Context.BridgeEpoch)
	{
		NativeAllegianceVisibilityEpoch = Context.BridgeEpoch;
		bNativeAllegianceVisible = false;
	}
	if (!Context.bInWorld)
	{
		return;
	}
	const UAcRetailSocialDomain* Hosted = FindHostedSocial();
	const bool bVisible = Hosted ? Hosted->IsOpen() && Hosted->GetActiveTab() == 0 :
		SocialWidget && SocialWidget->IsSocialOpen() && SocialWidget->GetActiveTab() == 0;
	if (bVisible != bNativeAllegianceVisible)
	{
		FAcNativeSocialCommand Request;
		Request.Action = {ESocialActionType::RequestAllegianceUpdates, bVisible ? 1u : 0u, {}};
		if (AcLobbyNativeSocial::RequestSocial(Lobby, Request, Context.BridgeEpoch) == EAcNativeGameplayResult::Queued)
		{
			bNativeAllegianceVisible = bVisible;
		}
	}
}

bool UAcSocialDomain::RequestNativeOperation(uint32 Operation, uint32 TargetIid, uint32 Value,
	uint32 InviteContext, const FString& Name)
{
	FAcNativeSocialCommand Command;
	Command.TargetId = TargetIid;
	Command.Action.Value = Value;
	switch (Operation)
	{
	case AC_SOCIAL_OPERATION_CREATE_FELLOWSHIP: Command.Action.Type = ESocialActionType::CreateFellowship; break;
	case AC_SOCIAL_OPERATION_RECRUIT_FELLOW: Command.Action.Type = ESocialActionType::RecruitFellow; break;
	case AC_SOCIAL_OPERATION_DISMISS_FELLOW: Command.Action.Type = ESocialActionType::DismissFellow; break;
	case AC_SOCIAL_OPERATION_ASSIGN_FELLOWSHIP_LEADER: Command.Action.Type = ESocialActionType::AssignFellowshipLeader; break;
	case AC_SOCIAL_OPERATION_SET_FELLOWSHIP_OPEN: Command.Action.Type = ESocialActionType::SetFellowshipOpen; break;
	case AC_SOCIAL_OPERATION_QUIT_FELLOWSHIP:
	case AC_SOCIAL_OPERATION_DISBAND_FELLOWSHIP:
		Command.Action.Type = ESocialActionType::QuitFellowship;
		Command.Action.Value = Operation == AC_SOCIAL_OPERATION_DISBAND_FELLOWSHIP;
		break;
	case AC_SOCIAL_OPERATION_RESPOND_FELLOWSHIP_INVITE:
	case AC_SOCIAL_OPERATION_RESPOND_ALLEGIANCE_INVITE:
		Command.Kind = EAcNativeSocialCommandKind::AnswerServer;
		Command.Type = Operation == AC_SOCIAL_OPERATION_RESPOND_FELLOWSHIP_INVITE ? 4u : 1u;
		Command.Context = InviteContext;
		Command.bAccepted = Value != 0;
		break;
	case AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE: Command.Action.Type = ESocialActionType::SwearAllegiance; break;
	case AC_SOCIAL_OPERATION_BREAK_ALLEGIANCE: Command.Action.Type = ESocialActionType::BreakAllegiance; break;
	case AC_SOCIAL_OPERATION_KICK_VASSAL: Command.Kind = EAcNativeSocialCommandKind::KickVassal; break;
	case AC_SOCIAL_OPERATION_ADD_FRIEND: Command.Action.Type = ESocialActionType::AddFriend; break;
	case AC_SOCIAL_OPERATION_REMOVE_FRIEND: Command.Action.Type = ESocialActionType::RemoveFriend; break;
	case AC_SOCIAL_OPERATION_SQUELCH_CHARACTER:
	case AC_SOCIAL_OPERATION_SQUELCH_ACCOUNT:
	case AC_SOCIAL_OPERATION_REMOVE_SQUELCH:
		Command.Kind = EAcNativeSocialCommandKind::Squelch;
		Command.Squelch.Name = Name;
		Command.Squelch.bAdd = Operation != AC_SOCIAL_OPERATION_REMOVE_SQUELCH;
		Command.Squelch.Kind = Operation == AC_SOCIAL_OPERATION_SQUELCH_CHARACTER ? EAcNativeSquelchKind::Character :
			Operation == AC_SOCIAL_OPERATION_SQUELCH_ACCOUNT ? EAcNativeSquelchKind::Account :
			EAcNativeSquelchKind::RemoveVisibleEntry;
		break;
	default: return false;
	}
	// The server compares names byte for byte: they go out in its own code page, and one it cannot hold does not go.
	TArray<char> Text;
	Text.SetNumZeroed(Name.Len() + 1);
	int32 Length = 0;
	if (!AcBookCodePage::Encode(Name, Text.GetData(), Text.Num(), Length))
	{
		if (Model)
		{
			Model->SetOperationState(EAcSocialOperationStatus::Unavailable, TEXT("Use letters the game supports."));
		}
		return false;
	}
	Command.Action.Text.assign(Text.GetData(), Length);
	return SubmitNativeOperation(Command);
}

bool UAcSocialDomain::SubmitNativeOperation(const FAcNativeSocialCommand& Command)
{
	UAcLobbyDomain* Lobby = GetNativeLobby();
	return Lobby && Model && AcLobbyNativeSocial::RequestSocial(*Lobby, Command, Model->BridgeEpoch) == EAcNativeGameplayResult::Queued;
}

bool UAcSocialDomain::AnswerNativeAllegiance(uint32 Generation, bool bAccept)
{
	FAcNativeSocialCommand Command;
	Command.Kind = EAcNativeSocialCommandKind::AnswerLocal;
	Command.Context = Generation;
	Command.bAccepted = bAccept;
	return SubmitNativeOperation(Command);
}
