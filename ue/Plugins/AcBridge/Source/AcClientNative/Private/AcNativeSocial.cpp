#include "AcNativeSessionWorker.h"

#include "AcNativeSession.h"
#include "AcNativeWireText.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

#include <algorithm>
#include <string_view>

using AcCore::ESocialActionType;

static constexpr uint32 PlayerDescriptionFlag = 0x08u;

static std::string_view FriendNameWithoutDisplayMarker(std::string_view Name)
{
	if (!Name.empty() && Name.front() == '+')
	{
		Name.remove_prefix(1);
	}
	return Name;
}

void FAcNativeSessionWorker::LoadAllegianceTitles()
{
	FAcNativeAllegianceTitles Titles;
	Titles.LoadInstalled(DatDirectory);
	FScopeLock Lock(&UpdateMutex);
	AllegianceTitles = MoveTemp(Titles);
}

static const TCHAR* SocialRefusalText(AcCore::ESocialActionRefusal Refusal)
{
	using AcCore::ESocialActionRefusal;
	switch (Refusal)
	{
	case ESocialActionRefusal::NoSelection:
	case ESocialActionRefusal::NotAPlayer: return TEXT("Choose a player first.");
	case ESocialActionRefusal::Self: return TEXT("You cannot choose yourself for that action.");
	case ESocialActionRefusal::LeaderRequired: return TEXT("Only the fellowship leader can do that.");
	case ESocialActionRefusal::AlreadyAFellow: return TEXT("That player is already in your fellowship.");
	case ESocialActionRefusal::FellowshipFull: return TEXT("Your fellowship is full.");
	case ESocialActionRefusal::FriendsFull: return TEXT("Your friends list is full.");
	case ESocialActionRefusal::EmptyName:
	case ESocialActionRefusal::InvalidText: return TEXT("Enter a valid name or message.");
	case ESocialActionRefusal::ConfirmationPending: return TEXT("Answer the current allegiance question first.");
	default: return TEXT("That social action is unavailable right now.");
	}
}

bool FAcNativeSessionWorker::CopySocial(uint32& InOutRevision, FAcNativeSocialSnapshot& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (SocialRevision == InOutRevision)
	{
		return false;
	}
	InOutRevision = SocialRevision;
	Out.PlayerId = WorldState.GetPlayerId();
	Out.Fellowship = WorldState.GetFellowship().Profile;
	if (Out.Fellowship && FellowshipOpenPreference)
	{
		Out.Fellowship->Open = *FellowshipOpenPreference;
	}
	Out.FellowshipXpShares = Out.Fellowship && QualityTables
		? AcCore::ComputeFellowshipXpShares(*Out.Fellowship, QualityTables->CharacterLevelExperience)
		: std::vector<AcCore::FFellowshipXpShare>();
	Out.Allegiance = WorldState.GetAllegiance();
	Out.AllegianceTitles.Reset();
	if (Out.Allegiance)
	{
		for (const AcCore::FAllegianceNode& Node : Out.Allegiance->Nodes)
		{
			if (const FString* Title = AllegianceTitles.Find(Node.Rank, Node.Heritage, Node.Gender))
			{
				Out.AllegianceTitles.Add(Node.CharacterId, *Title);
			}
		}
	}
	Out.Friends = SocialFriends;
	Out.Squelch = SocialSquelch;
	Out.bSquelchPending = bSquelchQueued || PendingSquelch.IsSet();
	Out.FellowshipInvite = FellowshipInvite;
	Out.AllegianceInvite = AllegianceInvite;
	Out.FellowshipInvite.bPending &= !IsDecalPromptDeferred(FellowshipConfirmationType, FellowshipInvite.Context);
	Out.AllegianceInvite.bPending &= !IsDecalPromptDeferred(AllegianceConfirmationType, AllegianceInvite.Context);
	Out.LocalPrompt = SocialLocalPrompt;
	Out.PromptGeneration = SocialPromptGeneration;
	Out.bShareExperience = IsPlayerOptionEnabled(AC_PLAYER_OPTION_FELLOWSHIP_SHARE_XP);
	Out.Status = SocialStatus;
	Out.StatusGeneration = SocialStatusGeneration;
	Out.bRefused = bSocialRefused;
	return true;
}

void FAcNativeSessionWorker::SetSocialStatusLocked(const TCHAR* Text, bool bRefused)
{
	SocialStatus = Text;
	bSocialRefused = bRefused;
	++SocialStatusGeneration;
	++SocialRevision;
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestSocial(const FAcNativeSocialCommand& Command)
{
	if (Command.Kind == EAcNativeSocialCommandKind::Squelch)
	{
		return RequestSquelch(Command.Squelch);
	}
	if (Command.Kind == EAcNativeSocialCommandKind::AllegianceHelp)
	{
		PostGameplayNotice(TEXT("Please see @help Allegiance for more information on how to use this command."));
		return EAcNativeGameplayResult::Queued;
	}
	FScopeLock Lock(&UpdateMutex);
	FAcNativeSocialCommand SelectedCommand = Command;
	if (Command.Kind == EAcNativeSocialCommandKind::Action &&
		(Command.Action.Type == ESocialActionType::RecruitFellow || Command.Action.Type == ESocialActionType::SwearAllegiance))
	{
		if (Command.TargetId && Command.TargetId != SelectedObjectId)
		{
			return EAcNativeGameplayResult::Unavailable;
		}
		SelectedCommand.TargetId = SelectedObjectId;
	}
	return GameplayCommands.Enqueue(std::move(SelectedCommand));
}

void FAcNativeSessionWorker::ObserveSocial(const AcCore::FInboundMessage& Message)
{
	if (const AcCore::FCommunicationEvent* Communication = std::get_if<AcCore::FCommunicationEvent>(&Message.Payload))
	{
		ObserveSquelchLocked(*Communication);
		return;
	}
	if (const auto* Event = std::get_if<AcCore::FSocialEvent>(&Message.Payload);
		Event && Event->Envelope.ObjectId == PlayerId)
	{
		if (const auto* Info = std::get_if<AcCore::FAllegianceInfoResponse>(&Event->Payload))
		{
			AppendAllegianceInfoLocked(*Info);
			return;
		}
		if (const auto* Login = std::get_if<AcCore::FAllegianceLoginNotification>(&Event->Payload))
		{
			AppendAllegianceLoginLocked(*Login);
			return;
		}
		if (Event->Envelope.EventType == AcCore::FellowshipFullUpdateEventType ||
			!WorldState.GetFellowship().Profile)
		{
			FellowshipOpenPreference.reset();
		}
		// #6730: retail's own chat lines for the fellowship's change (re/wire/fellowship-presentation.md).
		const std::optional<AcCore::FFellowshipFullUpdate>& Fellowship = WorldState.GetFellowship().Profile;
		for (FString& Text : FellowshipChat.Observe(*Event, Fellowship ? &*Fellowship : nullptr, PlayerId))
		{
			FAcNativeGameplayText Line;
			Line.Text = MoveTemp(Text);
			Line.ChatType = 0;
			AppendUiEvent({MoveTemp(Line)});
		}
		++SocialRevision;
	}
	if (std::holds_alternative<AcCore::FPlayerDescription>(Message.Payload) && Message.ObjectId == PlayerId)
	{
		bAllegianceRefreshQueued = true;
		++SocialRevision;
	}
	if (const auto* Quality = std::get_if<AcCore::FQualityDelta>(&Message.Payload);
		Quality && Quality->ObjectId.value_or(PlayerId) == PlayerId &&
		AcCore::GetQualityKind(Quality->Type) == AcCore::EQualityKind::InstanceId &&
		(Quality->Key == 25u || Quality->Key == 26u))
	{
		bAllegianceRefreshQueued = true;
	}
	const auto* Friends = std::get_if<AcCore::FFriendsUpdate>(&Message.Payload);
	if (!Friends || (Friends->Envelope && Friends->Envelope->ObjectId != PlayerId))
	{
		return;
	}
	if (Friends->UpdateType == 0)
	{
		SocialFriends = Friends->Friends;
		++SocialRevision;
	}
	else if (!Friends->Friends.empty())
	{
		const AcCore::FFriendData& Incoming = Friends->Friends.front();
		const auto Existing = std::find_if(SocialFriends.begin(), SocialFriends.end(),
			[&Incoming](const AcCore::FFriendData& Friend) { return Friend.CharacterId == Incoming.CharacterId; });
		switch (Friends->UpdateType)
		{
		case 1:
			if (Existing == SocialFriends.end())
			{
				SocialFriends.push_back(Incoming);
			}
			else
			{
				*Existing = Incoming;
			}
			break;
		case 2:
		case 3:
			// The login roster can omit the display marker used in an incremental removal.
			if (Existing != SocialFriends.end() &&
				FriendNameWithoutDisplayMarker(Existing->Name) == FriendNameWithoutDisplayMarker(Incoming.Name))
			{
				SocialFriends.erase(Existing);
			}
			break;
		case 4:
			if (Existing != SocialFriends.end())
			{
				Existing->Online = Incoming.Online;
				Existing->AppearOffline = Incoming.AppearOffline;
			}
			break;
		default:
			return;
		}
		++SocialRevision;
	}
}

void FAcNativeSessionWorker::PumpAllegianceRefresh()
{
	if (bAllegianceRefreshQueued)
	{
		const uint32 Sequence = LastActionSequence.load() + 1u;
		bAllegianceRefreshQueued = !SendGameAction(Sequence, AcCore::EncodeSocialAction(
			Sequence, {ESocialActionType::RequestAllegianceUpdates, 1, {}}));
	}
}

static FString FormatAllegianceInfoName(const AcCore::FAllegianceNode& Node, const FAcNativeAllegianceTitles& Titles)
{
	FString Name = AcDecodeNativeWireText(Node.Name);
	if (const FString* Title = Titles.Find(Node.Rank, Node.Heritage, Node.Gender))
	{
		if (!Title->IsEmpty())
		{
			Name = *Title + TEXT(" ") + Name;
		}
	}
	if (Node.Flags & 1u)
	{
		Name += TEXT(" *");
	}
	return Name;
}

// Retail's CM_Allegiance login notification (re/wire/social-events.md). Only a member of the profile has a name.
void FAcNativeSessionWorker::AppendAllegianceLoginLocked(const AcCore::FAllegianceLoginNotification& Login)
{
	const std::optional<AcCore::FAllegianceProfile>& Allegiance = WorldState.GetAllegiance();
	if (!Allegiance || Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load())
	{
		return;
	}
	const auto Member = std::find_if(Allegiance->Nodes.begin(), Allegiance->Nodes.end(),
		[&Login](const AcCore::FAllegianceNode& Node) { return Node.CharacterId == Login.CharacterId; });
	if (Member == Allegiance->Nodes.end() || Member->Name.empty())
	{
		return;
	}
	FAcNativeGameplayText Line;
	Line.Text = FString::Printf(TEXT("%s %s"), *AcDecodeNativeWireText(Member->Name),
		Login.LoginFlag ? TEXT("is logged in.") : TEXT("has logged out."));
	PublishServerChatLocked({MoveTemp(Line)}, nullptr, 0, FPlatformTime::Seconds());
}

void FAcNativeSessionWorker::AppendAllegianceInfoLocked(const AcCore::FAllegianceInfoResponse& Info)
{
	const auto& Nodes = Info.Profile.Nodes;
	const auto FindNode = [&Nodes](uint32 Id)
	{
		return std::find_if(Nodes.begin(), Nodes.end(),
			[Id](const AcCore::FAllegianceNode& Node) { return Id && Node.CharacterId == Id; });
	};
	const auto Subject = FindNode(Info.CharacterId);
	if (Subject == Nodes.end())
	{
		return;
	}
	const auto Append = [this](FString Text)
	{
		FAcNativeGameplayText Line;
		Line.Text = MoveTemp(Text);
		AppendUiEvent({MoveTemp(Line)});
	};
	Append(TEXT("Note: An asterisk (*) indicates that the character is currently online."));
	Append(FString::Printf(TEXT("Allegiance information for %s:"),
		*FormatAllegianceInfoName(*Subject, AllegianceTitles)));
	const auto Parent = FindNode(Subject->ParentId);
	if (Parent != Nodes.end())
	{
		Append(FString::Printf(TEXT("   Patron: %s"), *FormatAllegianceInfoName(*Parent, AllegianceTitles)));
	}
	bool bVassalsHeading = false;
	for (const AcCore::FAllegianceNode& Node : Nodes)
	{
		if (Node.ParentId == Info.CharacterId)
		{
			if (!bVassalsHeading)
			{
				Append(TEXT("   Vassals: "));
				bVassalsHeading = true;
			}
			Append(FString::Printf(TEXT("      %s"), *FormatAllegianceInfoName(Node, AllegianceTitles)));
		}
	}
}

void FAcNativeSessionWorker::PumpFellowshipUpdates()
{
	if (!WorldState.GetFellowship().Profile)
	{
		bFellowshipUpdatesRequested = false;
	}
	else if (!bFellowshipUpdatesRequested)
	{
		const uint32 Sequence = LastActionSequence.load() + 1u;
		bFellowshipUpdatesRequested = SendGameAction(Sequence, AcCore::EncodeSocialAction(
			Sequence, {ESocialActionType::RequestFellowshipUpdates, 1, {}}));
	}
}

void FAcNativeSessionWorker::ObserveSocialConfirmation(const AcCore::FConfirmationEvent& Event)
{
	if (Event.Type != FellowshipConfirmationType && Event.Type != AllegianceConfirmationType)
	{
		return;
	}
	FScopeLock Lock(&UpdateMutex);
	FAcNativeSocialRequest& Invite = Event.Type == FellowshipConfirmationType ? FellowshipInvite : AllegianceInvite;
	if (Event.Envelope.EventType == AcCore::ConfirmationRequestEventType)
	{
		const FString Prompt = AcDecodeNativeWireText(Event.Prompt);
		if (!Invite.bPending || Invite.Context != Event.Context || Invite.Text != Prompt)
		{
			Invite = {Event.Context, Prompt, true};
			++SocialRevision;
		}
	}
	else if (Invite.Context == Event.Context)
	{
		Invite = {};
		++SocialRevision;
	}
}

AcDecal::EResult FAcNativeSessionWorker::ReplyToSocialConfirmation(uint32 Type, uint32 Context, bool bAccepted)
{
	using AcDecal::EResult;
	if (Type != FellowshipConfirmationType && Type != AllegianceConfirmationType)
	{
		return EResult::Unsupported;
	}
	FAcNativeSocialRequest& Invite = Type == FellowshipConfirmationType ? FellowshipInvite : AllegianceInvite;
	if (!Invite.bPending || Invite.Context != Context)
	{
		return EResult::StaleConfirmation;
	}
	if (!SendServerConfirmation(Type, Context, bAccepted))
	{
		return EResult::Unavailable;
	}
	FScopeLock Lock(&UpdateMutex);
	Invite.bPending = false;
	++SocialRevision;
	return EResult::Succeeded;
}

void FAcNativeSessionWorker::SendSocial(const FAcNativeSocialCommand& Command)
{
	if (Command.Kind == EAcNativeSocialCommandKind::Squelch)
	{
		SendSquelch(Command.Squelch);
		return;
	}
	const auto PostStatus = [this](const TCHAR* Text, bool bRefused)
	{
		FScopeLock Lock(&UpdateMutex);
		SetSocialStatusLocked(Text, bRefused);
	};
	if (Command.Kind == EAcNativeSocialCommandKind::AnswerServer)
	{
		if (ReplyToSocialConfirmation(Command.Type, Command.Context, Command.bAccepted) == AcDecal::EResult::StaleConfirmation)
		{
			PostStatus(TEXT("That request is no longer open."), true);
		}
		return;
	}

	AcCore::FSocialActionState ActionState;
	ActionState.PlayerId = PlayerId;
	ActionState.WorldSelectionId = Command.TargetId;
	if (const auto Selected = WorldState.GetObjects().find(ActionState.WorldSelectionId); Selected != WorldState.GetObjects().end())
	{
		const AcCore::FPublicWeenieDesc& Description = Selected->second.Description.Weenie;
		ActionState.bWorldSelectionIsPlayer = (Description.DescriptionFlags & PlayerDescriptionFlag) != 0;
		ActionState.WorldSelectionName = Description.Name.Text;
	}
	ActionState.SelectedFellowId = Command.TargetId;
	ActionState.SelectedVassalId = Command.TargetId;
	ActionState.SelectedFriendId = Command.TargetId;
	ActionState.FriendCount = SocialFriends.size();
	ActionState.bShareExperiencePreference = IsPlayerOptionEnabled(AC_PLAYER_OPTION_FELLOWSHIP_SHARE_XP);
	ActionState.bSwearDialogOpen = ActionState.bBreakDialogOpen = ActionState.bKickDialogOpen = SocialLocalPrompt.has_value();
	std::optional<AcCore::FFellowshipFullUpdate> Fellowship = WorldState.GetFellowship().Profile;
	if (Fellowship && FellowshipOpenPreference)
	{
		Fellowship->Open = *FellowshipOpenPreference;
	}
	ActionState.Fellowship = Fellowship ? &*Fellowship : nullptr;
	ActionState.InitialFellowshipMemberCount = WorldState.GetFellowship().InitialMemberCount;
	ActionState.Allegiance = WorldState.GetAllegiance() ? &*WorldState.GetAllegiance() : nullptr;
	if (!ActionState.SelectedFriendId && Command.Action.Type == ESocialActionType::RemoveFriend)
	{
		ActionState.SelectedFriendId = AcCore::FindFriendByName(SocialFriends, Command.Action.Text);
	}
	AcCore::FSocialActionPlan Plan;
	if (Command.Kind == EAcNativeSocialCommandKind::AnswerLocal)
	{
		if (!SocialLocalPrompt || SocialPromptGeneration != Command.Context)
		{
			return;
		}
		Plan.First = AcCore::ConfirmSocialAction(ActionState, *SocialLocalPrompt, Command.bAccepted);
		{
			FScopeLock Lock(&UpdateMutex);
			SocialLocalPrompt.reset();
			++SocialRevision;
		}
		if (!Plan.First)
		{
			PostStatus(TEXT(""), false);
			return;
		}
	}
	else if (Command.Kind == EAcNativeSocialCommandKind::KickVassal)
	{
		Plan = AcCore::PlanKickVassal(ActionState);
	}
	else
	{
		if (Command.Action.Type == ESocialActionType::SetFellowshipOpen && Fellowship &&
			(Fellowship->Open != 0) == (Command.Action.Value != 0))
		{
			PostStatus(TEXT(""), false);
			return;
		}
		Plan = AcCore::PlanSocialAction(ActionState, Command.Action);
	}
	if (Plan.Refusal != AcCore::ESocialActionRefusal::None)
	{
		if (Plan.Refusal == AcCore::ESocialActionRefusal::EmptyName &&
			(Command.Action.Type == ESocialActionType::QueryAllegianceMember ||
				Command.Action.Type == ESocialActionType::SetAllegianceChatGag ||
				Command.Action.Type == ESocialActionType::AddAllegianceBan ||
				Command.Action.Type == ESocialActionType::RemoveAllegianceBan))
		{
			PostGameplayNotice(TEXT("Please specify an actual name."), true);
			return;
		}
		const bool bUnchanged = Plan.Refusal == AcCore::ESocialActionRefusal::Unchanged;
		PostStatus(bUnchanged ? TEXT("") : SocialRefusalText(Plan.Refusal), !bUnchanged);
		return;
	}
	if (Plan.Prompt)
	{
		FScopeLock Lock(&UpdateMutex);
		SocialLocalPrompt = std::move(Plan.Prompt);
		++SocialPromptGeneration;
		SetSocialStatusLocked(TEXT(""), false);
		return;
	}
	for (const auto* Action : {&Plan.First, &Plan.Second})
	{
		if (!*Action)
		{
			continue;
		}
		if ((*Action)->Type == ESocialActionType::ShareExperiencePreference)
		{
			FAcNativeOptionEdits Options;
			Options.Options.Add({AC_PLAYER_OPTION_FELLOWSHIP_SHARE_XP, (*Action)->Value != 0 ? 1 : 0});
			ApplyPlayerState({MoveTemp(Options)}, FPlatformTime::Seconds());
			if (Phase != EAcNativeSessionPhase::InWorld)
			{
				return;
			}
			continue;
		}
		const uint32 Sequence = LastActionSequence.load() + 1u;
		if (!SendGameAction(Sequence, AcCore::EncodeSocialAction(Sequence, **Action)))
		{
			PostStatus(TEXT("The social action could not be sent."), true);
			return;
		}
		LastSocialRequestAt = FPlatformTime::Seconds();
		FScopeLock Lock(&UpdateMutex);
		switch ((*Action)->Type)
		{
		case ESocialActionType::SetFellowshipOpen:
			FellowshipOpenPreference = (*Action)->Value != 0;
			break;
		case ESocialActionType::ClearFriends:
			SocialFriends.clear();
			break;
		default:
			break;
		}
	}
	if (Command.Action.Type != ESocialActionType::RequestAllegianceUpdates &&
		Command.Action.Type != ESocialActionType::QueryAllegianceMember)
	{
		PostStatus(TEXT("Request sent."), false);
	}
	if (Plan.First && Plan.First->Type == ESocialActionType::RecruitFellow)
	{
		// Not in retail, whose sender hears nothing until the other player answers (#10119).
		PostGameplayNotice(*FString::Printf(TEXT("You ask %s to join your fellowship."),
			*AcDecodeNativeWireText(ActionState.WorldSelectionName)), false);
	}
}

bool FAcNativeSession::CopySocial(uint32& InOutRevision, FAcNativeSocialSnapshot& Out) const
{
	return Worker && Worker->CopySocial(InOutRevision, Out);
}

EAcNativeGameplayResult FAcNativeSession::RequestSocial(const FAcNativeSocialCommand& Command)
{
	return Worker ? Worker->RequestSocial(Command) : EAcNativeGameplayResult::Unavailable;
}
