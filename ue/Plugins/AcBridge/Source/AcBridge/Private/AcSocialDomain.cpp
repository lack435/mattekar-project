#include "AcSocialDomain.h"

#include "AcEntryWidgetBuilds.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeSubsystem.h"
#include "AcNativeSocialState.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcUiWindowManager.h"
#include "AcBridgeInput.h"
#include "AcChatDomain.h"
#include "AcEditHudDomain.h"
#include "AcFellowshipHudWidget.h"
#include "AcSocialRequestWidget.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcMessageShadowDomain.h"
#include "AcNotificationsDomain.h"
#include "AcRetailSocialDomain.h"
#include "AcRetailUiDomain.h"
#include "AcSocialWidget.h"
#include "AcUiModel.h"
#include "AcSettingsDomain.h"
#include "AcSettingsModel.h"
#include "MattekarSettingsSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"

namespace
{
	UAcSocialDomain* FindSocialDomain(UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World != nullptr
			? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		return Bridge != nullptr ? Bridge->GetSocialDomain() : nullptr;
	}

	FAutoConsoleCommandWithWorld GSocialShowCmd(
		TEXT("ac.Social.Show"),
		TEXT("Toggle the ADR 0034 Social window."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			if (UAcSocialDomain* Social = FindSocialDomain(World))
				Social->ToggleSocialWindow();
		}));

	FAutoConsoleCommandWithWorldAndArgs GSocialTabCmd(
		TEXT("ac.Social.Tab"),
		TEXT("Live verification: open Social at tab 0=Allegiance, 1=Fellowship, 2=Friends, 3=Squelch."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				if (UAcSocialDomain* Social = FindSocialDomain(World))
					Social->ShowSocialTab(Args.Num() > 0 ? FCString::Atoi(*Args[0]) : 0);
			}));

	FAutoConsoleCommandWithWorldAndArgs GSocialCreateCmd(
		TEXT("ac.Social.Create"),
		TEXT("Live verification: create a fellowship. Args: <name> [share_xp]."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcSocialDomain* Social = FindSocialDomain(World);
				if (Social != nullptr && Social->GetModel() != nullptr && Args.Num() > 0)
				{
					Social->GetModel()->CreateFellowship(
						Args[0], Args.Num() > 1 && FCString::Atoi(*Args[1]) != 0);
				}
			}));

	FAutoConsoleCommandWithWorldAndArgs GSocialOpenCmd(
		TEXT("ac.Social.Open"),
		TEXT("Live verification: set fellowship openness. Args: <0|1>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcSocialDomain* Social = FindSocialDomain(World);
				if (Social != nullptr && Social->GetModel() != nullptr && Args.Num() > 0)
					Social->GetModel()->SetFellowshipOpen(FCString::Atoi(*Args[0]) != 0);
			}));

	FAutoConsoleCommandWithWorldAndArgs GSocialQuitCmd(
		TEXT("ac.Social.Quit"),
		TEXT("Live verification: quit or disband. Args: [disband=0|1]."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcSocialDomain* Social = FindSocialDomain(World);
				if (Social != nullptr && Social->GetModel() != nullptr)
				{
					if (Args.Num() > 0 && FCString::Atoi(*Args[0]) != 0)
						Social->GetModel()->DisbandFellowship();
					else
						Social->GetModel()->QuitFellowship();
				}
			}));

	FAutoConsoleCommandWithWorldAndArgs GSocialSwearCmd(
		TEXT("ac.Social.Swear"),
		TEXT("Live verification: swear to a selected target. Args: <iid>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcSocialDomain* Social = FindSocialDomain(World);
				if (Social != nullptr && Social->GetModel() != nullptr && Args.Num() > 0)
				{
					Social->GetModel()->SwearAllegiance(
						static_cast<int64>(FCString::Strtoui64(*Args[0], nullptr, 0)));
				}
			}));

	FAutoConsoleCommandWithWorldAndArgs GSocialFriendAddCmd(
		TEXT("ac.Social.FriendAdd"),
		TEXT("Live verification: add a friend by name. Args: <name>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcSocialDomain* Social = FindSocialDomain(World);
				if (Social != nullptr && Social->GetModel() != nullptr && Args.Num() > 0)
					Social->GetModel()->AddFriend(Args[0], 0);
			}));

	FAutoConsoleCommandWithWorldAndArgs GSocialFriendRemoveCmd(
		TEXT("ac.Social.FriendRemove"),
		TEXT("Live verification: remove a friend. Args: <iid>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcSocialDomain* Social = FindSocialDomain(World);
				if (Social != nullptr && Social->GetModel() != nullptr && Args.Num() > 0)
					Social->GetModel()->RemoveFriend(
						static_cast<int64>(FCString::Strtoui64(*Args[0], nullptr, 0)));
			}));

	FAutoConsoleCommandWithWorldAndArgs GSocialFriendTellCmd(
		TEXT("ac.Social.FriendTell"),
		TEXT("Live verification: prefill a tell to an online Friend. Args: <iid>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcSocialDomain* Social = FindSocialDomain(World);
				if (Social != nullptr && Social->GetModel() != nullptr && Args.Num() > 0)
					Social->GetModel()->SendTellToFriend(
						static_cast<int64>(FCString::Strtoui64(*Args[0], nullptr, 0)));
			}));

	FAutoConsoleCommandWithWorldAndArgs GSocialAppearOfflineCmd(
		TEXT("ac.Social.AppearOffline"),
		TEXT("Live verification: set the character-owned Appear Offline option. Args: <0|1>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcSocialDomain* Social = FindSocialDomain(World);
				if (Social != nullptr && Args.Num() > 0)
					Social->RequestGameplayOption(
						TEXT("gameplay.appear_offline"), FCString::Atoi(*Args[0]) != 0);
			}));

	FAutoConsoleCommandWithWorldAndArgs GSocialSquelchCharacterCmd(
		TEXT("ac.Social.SquelchCharacter"),
		TEXT("Live verification: squelch one character by name. Args: <name>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcSocialDomain* Social = FindSocialDomain(World);
				if (Social != nullptr && Social->GetModel() != nullptr && Args.Num() > 0)
					Social->GetModel()->SquelchCharacter(Args[0]);
			}));

	FAutoConsoleCommandWithWorldAndArgs GSocialSquelchAccountCmd(
		TEXT("ac.Social.SquelchAccount"),
		TEXT("Live verification: squelch an account via character name. Args: <name>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcSocialDomain* Social = FindSocialDomain(World);
				if (Social != nullptr && Social->GetModel() != nullptr && Args.Num() > 0)
					Social->GetModel()->SquelchAccount(Args[0]);
			}));

	FAutoConsoleCommandWithWorldAndArgs GSocialSquelchRemoveCmd(
		TEXT("ac.Social.SquelchRemove"),
		TEXT("Live verification: remove a Squelch row by name. Args: <name>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcSocialDomain* Social = FindSocialDomain(World);
				if (Social != nullptr && Social->GetModel() != nullptr && Args.Num() > 0)
					Social->GetModel()->RemoveSquelch(Args[0]);
			}));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GSocialStatusCmd(
		TEXT("ac.Social.Status"),
		TEXT("Live verification: report the current Social model state."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
			[](const TArray<FString>&, UWorld* World, FOutputDevice& Ar)
			{
				UAcSocialDomain* Social = FindSocialDomain(World);
				UAcSocialModel* Model = Social != nullptr
					? Social->GetModel() : nullptr;
				if (Model == nullptr)
				{
					Ar.Log(TEXT("social_model_unavailable"));
					return;
				}
				Ar.Logf(TEXT("connected=%s allegiance_valid=%s allegiance=%s "
					"allegiance_generation=%lld friends_valid=%s friends=%d "
					"friends_generation=%lld squelch_valid=%s squelches=%d "
					"squelch_generation=%lld pending=%s status=%s"),
					Model->IsConnected() ? TEXT("true") : TEXT("false"),
					Model->IsAllegianceValid() ? TEXT("true") : TEXT("false"),
					Model->IsInAllegiance() ? TEXT("true") : TEXT("false"),
					static_cast<long long>(Model->GetAllegianceGeneration()),
					Model->AreFriendsValid() ? TEXT("true") : TEXT("false"),
					Model->GetFriends().Num(),
					static_cast<long long>(Model->GetFriendsGeneration()),
					Model->IsSquelchValid() ? TEXT("true") : TEXT("false"),
					Model->GetSquelches().Num(),
					static_cast<long long>(Model->GetSquelchGeneration()),
					Model->IsOperationPending() ? TEXT("true") : TEXT("false"),
					*Model->GetStatusMessage());
			}));
}

void UAcSocialDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Model = NewObject<UAcSocialModel>(this);
	Model->OwnerDomain = this;
	// Notifications registers before Social (AcBridgeSubsystem.cpp): an invitation's refusal goes there
	// while the Social window is closed.
	Notifications = Owner.GetDomain<UAcNotificationsDomain>();
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		RegisterWindowHooks(*WindowManager);
	}
}

void UAcSocialDomain::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	// Toggle-only: the key's toggle opens and closes; a tab opens through the show-tab path.
	const TWeakObjectPtr<UAcSocialDomain> Weak(this);
	FAcUiWindowHooks Hooks;
	Hooks.TabCount = 4;
	Hooks.Open = [Weak](int32 Tab, FAcUiControlOutcome& Outcome)
	{
		UAcSocialDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		if (UAcRetailSocialDomain* Hosted = Domain->FindHostedSocial())
		{
			Outcome.Via = TEXT("UAcRetailSocialDomain");
			if (Tab != INDEX_NONE)
			{
				return Hosted->ShowTab(Tab);
			}
			Hosted->SetOpen(true);
			return true;
		}
		if (Tab != INDEX_NONE)
		{
			Domain->ShowSocialTab(Tab);
			Outcome.Via = TEXT("UAcSocialDomain::ShowSocialTab");
			return true;
		}
		if (Domain->SocialWidget == nullptr || !Domain->SocialWidget->IsSocialOpen())
		{
			Domain->ToggleSocialWindow();
		}
		Outcome.Via = TEXT("UAcSocialDomain::ToggleSocialWindow");
		return true;
	};
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcSocialDomain* Domain = Weak.Get();
		if (!Domain)
		{
			return false;
		}
		if (UAcRetailSocialDomain* Hosted = Domain->FindHostedSocial())
		{
			Hosted->SetOpen(false);
			Outcome.Via = TEXT("UAcRetailSocialDomain");
			return true;
		}
		if (!Domain->SocialWidget)
		{
			return false;
		}
		if (Domain->SocialWidget->IsSocialOpen())
		{
			Domain->ToggleSocialWindow();
		}
		Outcome.Via = TEXT("UAcSocialDomain::ToggleSocialWindow");
		return true;
	};
	Hooks.Toggle = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcSocialDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		Domain->ToggleSocialWindow();
		Outcome.Via = TEXT("UAcSocialDomain::ToggleSocialWindow");
		return true;
	};
	WindowManager.RegisterWindowHooks(TEXT("Social"), MoveTemp(Hooks));
}

void UAcSocialDomain::Deinitialize()
{
	if (Model != nullptr)
	{
		Model->OwnerDomain.Reset();
		Model->SetTransportState(false, TEXT("Not connected to the game."));
	}
	TeardownSocialWidget();
	TeardownInvitePrompt();
	TeardownFellowshipHud();
	LastSnapshotSeq = 0u;
	LastAllegianceSeq = 0u;
	LastFriendsSeq = 0u;
	LastSquelchSeq = 0u;
	LastResultSeq = 0u;
	PendingRequestSeq = 0u;
	PendingRequestId = 0u;
	PendingDeadlineSeconds = 0.0;
	TerminalStatusDeadlineSeconds = 0.0;
	Model = nullptr;
	Notifications = nullptr;
	Subsystem = nullptr;
}

void UAcSocialDomain::TickDomain(
	const FAcFrameContextV2& Ctx, float)
{
	if (Subsystem == nullptr || Model == nullptr ||
		Subsystem->GetReader() == nullptr)
	{
		return;
	}
	if (Ctx.bInWorld)
	{
		if (AcEntryWidgetBuilds::MayBuild(SocialWidget == nullptr))
		{
			EnsureSocialWidget();
		}
		EnsureFellowshipHud();
		HandleToggleKey();
	}
	else
	{
		TeardownSocialWidget();
		TeardownInvitePrompt();
		TeardownFellowshipHud();
	}
	if (UAcLobbyDomain* Lobby = GetNativeLobby())
	{
		TickNative(*Lobby, Ctx);
		ExpireOperationState(FPlatformTime::Seconds());
		RefreshInvitePrompt(Ctx.bInWorld);
		return;
	}
	FAcSocialSnapshotState Snapshot;
	bool bRejected = false;
	if (Subsystem->GetReader()->ReadSocial(
		LastSnapshotSeq, Snapshot, &bRejected))
	{
		if (Snapshot.bValid && Snapshot.bComplete && Ctx.bInWorld &&
			Ctx.PlayerGuid != 0u && Snapshot.PlayerIid == Ctx.PlayerGuid)
		{
			ApplySnapshot(Snapshot);
		}
		else
		{
			Model->SetFellowshipUnavailable(
				TEXT("Your fellowship is not available right now."));
		}
	}
	else if (bRejected)
	{
		Model->SetFellowshipUnavailable(
			TEXT("Your fellowship is not available right now."));
	}
	FAcAllegianceSnapshotState Allegiance;
	bRejected = false;
	if (Subsystem->GetReader()->ReadAllegiance(
		LastAllegianceSeq, Allegiance, &bRejected))
	{
		if (Allegiance.bValid && Allegiance.bComplete && Ctx.bInWorld &&
			Ctx.PlayerGuid != 0u && Allegiance.PlayerIid == Ctx.PlayerGuid)
		{
			ApplyAllegianceSnapshot(Allegiance);
		}
		else
		{
			Model->SetAllegianceUnavailable(
				TEXT("Your allegiance is not available right now."));
		}
	}
	else if (bRejected)
	{
		Model->SetAllegianceUnavailable(
			TEXT("Your allegiance is not available right now."));
	}
	FAcFriendsSnapshotState FriendsSnapshot;
	bRejected = false;
	if (Subsystem->GetReader()->ReadFriends(
		LastFriendsSeq, FriendsSnapshot, &bRejected))
	{
		if (FriendsSnapshot.bValid && FriendsSnapshot.bComplete && Ctx.bInWorld &&
			Ctx.PlayerGuid != 0u && FriendsSnapshot.PlayerIid == Ctx.PlayerGuid)
		{
			ApplyFriendsSnapshot(FriendsSnapshot);
		}
		else
		{
			Model->SetFriendsUnavailable(TEXT("Your friends are not available right now."));
		}
	}
	else if (bRejected)
	{
		Model->SetFriendsUnavailable(TEXT("Your friends are not available right now."));
	}
	FAcSquelchSnapshotState SquelchSnapshot;
	bRejected = false;
	if (Subsystem->GetReader()->ReadSquelch(
		LastSquelchSeq, SquelchSnapshot, &bRejected))
	{
		if (SquelchSnapshot.bValid && SquelchSnapshot.bComplete && Ctx.bInWorld &&
			Ctx.PlayerGuid != 0u && SquelchSnapshot.PlayerIid == Ctx.PlayerGuid)
		{
			ApplySquelchSnapshot(SquelchSnapshot);
		}
		else
		{
			Model->SetSquelchUnavailable(TEXT("Your squelches are not available right now."));
		}
	}
	else if (bRejected)
	{
		Model->SetSquelchUnavailable(TEXT("Your squelches are not available right now."));
	}
	FAcBridgeInputWriter* Writer = Subsystem->GetInputSource()
		? Subsystem->GetInputSource()->GetWriter() : nullptr;
	FAcSocialOperationResultState Result;
	if (Writer != nullptr &&
		Writer->ReadSocialOperationResult(LastResultSeq, Result))
	{
		ProcessOperationResult(Result);
	}
	ExpireOperationState(FPlatformTime::Seconds());
	RefreshInvitePrompt(Ctx.bInWorld);
}

void UAcSocialDomain::ExpireOperationState(double Now)
{
	if (PendingRequestId != 0u && PendingDeadlineSeconds > 0.0 &&
		Now >= PendingDeadlineSeconds)
	{
		PendingRequestId = 0u;
		PendingRequestSeq = 0u;
		PendingDeadlineSeconds = 0.0;
		TerminalStatusDeadlineSeconds = Now + 4.0;
		Model->SetOperationState(EAcSocialOperationStatus::Indeterminate,
			TEXT("No answer came in time. Check the list before trying again."));
	}
	else if (PendingRequestId == 0u && TerminalStatusDeadlineSeconds > 0.0 &&
		Now >= TerminalStatusDeadlineSeconds)
	{
		TerminalStatusDeadlineSeconds = 0.0;
		Model->SetOperationState(EAcSocialOperationStatus::Idle, FString());
	}
}

void UAcSocialDomain::OnBridgeLost()
{
	LastSnapshotSeq = 0u;
	LastAllegianceSeq = 0u;
	LastFriendsSeq = 0u;
	LastSquelchSeq = 0u;
	LastResultSeq = 0u;
	NativeSocialRevision = 0;
	NativePromptGeneration = 0;
	NativeStatusGeneration = 0;
	NativeAllegianceVisibilityEpoch = 0;
	bNativeAllegianceVisible = false;
	bNativeShareExperience = false;
	PendingRequestSeq = 0u;
	PendingRequestId = 0u;
	PendingDeadlineSeconds = 0.0;
	TerminalStatusDeadlineSeconds = 0.0;
	if (Model != nullptr)
	{
		Model->SetTransportState(false, TEXT("Not connected to the game."));
	}
	TeardownInvitePrompt();
}

void UAcSocialDomain::ApplySnapshot(
	const FAcSocialSnapshotState& Snapshot)
{
	TArray<FAcFellowshipMemberValue> Members;
	Members.Reserve(Snapshot.Members.Num());
	for (const FAcFellowshipMemberState& Source : Snapshot.Members)
	{
		FAcFellowshipMemberValue Row;
		Row.ObjectId = static_cast<int64>(Source.ObjectId);
		Row.Name = Source.Name;
		Row.Level = static_cast<int32>(Source.Level);
		Row.XpSharePercent = Source.XpSharePercent;
		Row.XpShareWeight = Source.XpShareWeight;
		Row.XpShareTotalWeight = Source.XpShareTotalWeight;
		Row.CurrentHealth = static_cast<int32>(Source.CurrentHealth);
		Row.MaxHealth = static_cast<int32>(Source.MaxHealth);
		Row.CurrentStamina = static_cast<int32>(Source.CurrentStamina);
		Row.MaxStamina = static_cast<int32>(Source.MaxStamina);
		Row.CurrentMana = static_cast<int32>(Source.CurrentMana);
		Row.MaxMana = static_cast<int32>(Source.MaxMana);
		Row.bLeader = Source.ObjectId == Snapshot.LeaderIid;
		Members.Add(MoveTemp(Row));
	}
	Model->ReplaceSnapshot(
		Snapshot.BridgeEpoch, Snapshot.PlayerEpoch,
		Snapshot.Generation, Snapshot.PlayerIid,
		Snapshot.LeaderIid, Snapshot.FellowshipFlags,
		Snapshot.bFellowshipPresent, Snapshot.FellowshipName,
		Snapshot.bInvitePending, Snapshot.PendingInviteContext,
		Snapshot.PendingInviterName,
		MoveTemp(Members));
}

void UAcSocialDomain::ApplyAllegianceSnapshot(
	const FAcAllegianceSnapshotState& Snapshot)
{
	auto Convert = [](const FAcAllegianceMemberState& Source)
	{
		FAcAllegianceMemberValue Row;
		Row.ObjectId = static_cast<int64>(Source.ObjectId);
		Row.Name = Source.Name;
		Row.Title = Source.Title;
		Row.Rank = static_cast<int32>(Source.Rank);
		Row.Level = static_cast<int32>(Source.Level);
		Row.XpProduced = static_cast<int32>(Source.XpProduced);
		Row.Gender = Source.Gender;
		Row.Heritage = Source.Heritage;
		Row.bOnline = Source.bOnline;
		return Row;
	};
	TArray<FAcAllegianceMemberValue> Vassals;
	Vassals.Reserve(Snapshot.Vassals.Num());
	for (const FAcAllegianceMemberState& Source : Snapshot.Vassals)
	{
		Vassals.Add(Convert(Source));
	}
	const FAcAllegianceMemberValue Self = Convert(Snapshot.Self);
	const FAcAllegianceMemberValue Monarch = Convert(Snapshot.Monarch);
	const FAcAllegianceMemberValue Patron = Convert(Snapshot.Patron);
	Model->ReplaceAllegianceSnapshot(
		Snapshot.BridgeEpoch, Snapshot.PlayerEpoch, Snapshot.Generation,
		Snapshot.PlayerIid, Snapshot.Rank, Snapshot.TotalMembers,
		Snapshot.TotalFollowers, Snapshot.MonarchIid, Snapshot.PatronIid,
		Snapshot.bPresent, Snapshot.AllegianceName, Self, Monarch, Patron,
		Snapshot.bInvitePending,
		Snapshot.PendingSwearContext, Snapshot.PendingSwearerName,
		MoveTemp(Vassals));
}

void UAcSocialDomain::ApplyFriendsSnapshot(
	const FAcFriendsSnapshotState& Snapshot)
{
	TArray<FAcFriendValue> Rows;
	Rows.Reserve(Snapshot.Friends.Num());
	for (const FAcFriendState& Source : Snapshot.Friends)
	{
		FAcFriendValue Row;
		Row.ObjectId = static_cast<int64>(Source.ObjectId);
		Row.Name = Source.Name;
		Row.bOnline = Source.bOnline;
		Rows.Add(MoveTemp(Row));
	}
	Rows.Sort([](const FAcFriendValue& Left, const FAcFriendValue& Right)
	{
		if (Left.bOnline != Right.bOnline) return Left.bOnline;
		return Left.Name.Compare(Right.Name, ESearchCase::IgnoreCase) < 0;
	});
	Model->ReplaceFriendsSnapshot(
		Snapshot.BridgeEpoch, Snapshot.PlayerEpoch, Snapshot.Generation,
		Snapshot.PlayerIid, MoveTemp(Rows));
}

void UAcSocialDomain::ApplySquelchSnapshot(
	const FAcSquelchSnapshotState& Snapshot)
{
	TArray<FAcSquelchValue> Rows;
	Rows.Reserve(Snapshot.Entries.Num());
	for (const FAcSquelchEntryState& Source : Snapshot.Entries)
	{
		FAcSquelchValue Row;
		Row.Name = Source.Name;
		Row.bAccount = Source.bAccount;
		Rows.Add(MoveTemp(Row));
	}
	Model->ReplaceSquelchSnapshot(
		Snapshot.BridgeEpoch, Snapshot.PlayerEpoch, Snapshot.Generation,
		Snapshot.PlayerIid, MoveTemp(Rows));
}

bool UAcSocialDomain::RequestOperation(
	uint32 Operation, uint32 TargetIid, uint32 Value,
	uint32 InviteContext, const FString& Name)
{
	const bool bSquelchOperation =
		Operation >= AC_SOCIAL_OPERATION_SQUELCH_CHARACTER;
	const bool bFriendsOperation = !bSquelchOperation &&
		Operation >= AC_SOCIAL_OPERATION_ADD_FRIEND;
	const bool bAllegianceOperation = !bSquelchOperation && !bFriendsOperation &&
		Operation >= AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE;
	if ((Subsystem == nullptr && !SubmitForTesting) || Model == nullptr ||
		(bSquelchOperation ? !Model->bSquelchValid :
		 bFriendsOperation ? !Model->bFriendsValid :
		 bAllegianceOperation ? !Model->bAllegianceValid : !Model->bValid) ||
		Model->OperationStatus == EAcSocialOperationStatus::Pending)
	{
		return false;
	}
	if (UsesNativeSocial())
	{
		return RequestNativeOperation(Operation, TargetIid, Value, InviteContext, Name);
	}
	FAcBridgeInputWriter* Writer = Subsystem != nullptr && Subsystem->GetInputSource()
		? Subsystem->GetInputSource()->GetWriter() : nullptr;
	if (Writer == nullptr && !SubmitForTesting)
	{
		Model->SetOperationState(EAcSocialOperationStatus::Unavailable,
			TEXT("That is not available right now."));
		return false;
	}
	FAcSocialOperationRequest Request;
	Request.RequestId = NextRequestId++;
	if (NextRequestId == 0u) NextRequestId = 1u;
	Request.BridgeEpoch = Model->BridgeEpoch;
	Request.PlayerEpoch = Model->PlayerEpoch;
	Request.PlayerIid = static_cast<uint32>(Model->PlayerObjectId);
	Request.ExpectedGeneration = static_cast<uint64>(bSquelchOperation
		? Model->SquelchGeneration : bFriendsOperation
			? Model->FriendsGeneration : bAllegianceOperation
			? Model->AllegianceGeneration : Model->Generation);
	Request.Operation = Operation;
	Request.TargetIid = TargetIid;
	Request.Value = Value;
	Request.InviteContext = InviteContext;
	Request.Name = Name;
	uint32 RequestSeq = 0u;
	bool bSubmitted = false;
	if (SubmitForTesting)
	{
		bSubmitted = SubmitForTesting(Request);
		RequestSeq = static_cast<uint32>(Request.RequestId);
	}
	else
	{
		bSubmitted = Writer->SubmitSocialOperation(Request, RequestSeq);
	}
	if (!bSubmitted || RequestSeq == 0u)
	{
		Model->SetOperationState(EAcSocialOperationStatus::Unavailable,
			TEXT("Still busy with the last request. Try again in a moment."));
		return false;
	}
	PendingRequestId = Request.RequestId;
	PendingRequestSeq = RequestSeq;
	PendingTargetName.Reset();
	if (Operation == AC_SOCIAL_OPERATION_RECRUIT_FELLOW ||
		Operation == AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE)
	{
		// The bridge sends either only to the selected player, so the selection names the target.
		if (const UAcUiModel* Ui = GetUiModel())
		{
			const FAcUiSelection& Selection = Ui->GetSelection();
			if (Selection.bValid && Selection.SelectedIid == static_cast<int64>(TargetIid))
			{
				PendingTargetName = Selection.Name;
			}
		}
	}
	// #3339: a recruit or swear ends once it is sent (the bridge's short refusal window); only an
	// answer to an invitation waits on the server's longer reconcile.
	PendingDeadlineSeconds = FPlatformTime::Seconds() +
		(Operation == AC_SOCIAL_OPERATION_RESPOND_FELLOWSHIP_INVITE ||
		 Operation == AC_SOCIAL_OPERATION_RESPOND_ALLEGIANCE_INVITE
			? 40.0 : 10.0);
	TerminalStatusDeadlineSeconds = 0.0;
	Model->SetOperationState(EAcSocialOperationStatus::Pending,
		TEXT("Waiting for the server..."));
	return true;
}

bool UAcSocialDomain::SelectFellow(uint32 ObjectIid)
{
	if (SelectForTesting)
	{
		if (ObjectIid == 0u) return false;
		SelectForTesting(ObjectIid);
		return true;
	}
	// The world selection on either backend (#7111): the native session has no bridge writer.
	UAcUiModel* UiModel = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (UiModel == nullptr || ObjectIid == 0u)
	{
		return false;
	}
	UiModel->Select(ObjectIid);
	return true;
}

bool UAcSocialDomain::BeginTellRecipient(const FString& Recipient)
{
	UAcChatDomain* Chat = Subsystem != nullptr
		? Subsystem->GetDomain<UAcChatDomain>() : nullptr;
	return Chat != nullptr && Chat->BeginTellRecipient(Recipient);
}

uint32 UAcSocialDomain::GetWorldSelectionIid() const
{
	const UAcUiModel* Ui = Subsystem != nullptr
		? Subsystem->GetUiModel() : nullptr;
	if (Ui == nullptr) return 0u;
	const FAcUiSelection& Selection = Ui->GetSelection();
	return Selection.bValid && Selection.bHasTarget &&
		Selection.SelectedIid > 0 && Selection.SelectedIid <= MAX_uint32
		? static_cast<uint32>(Selection.SelectedIid) : 0u;
}

UAcUiModel* UAcSocialDomain::GetUiModel() const
{
	return Subsystem != nullptr ? Subsystem->GetUiModel() : nullptr;
}

UAcSettingsModel* UAcSocialDomain::GetSettingsModel() const
{
	UWorld* World = Subsystem != nullptr ? Subsystem->GetWorld() : nullptr;
	UGameInstance* GameInstance = World != nullptr
		? World->GetGameInstance() : nullptr;
	UMattekarSettingsSubsystem* Settings = GameInstance != nullptr
		? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	return Settings != nullptr ? Settings->GetSettingsModel() : nullptr;
}

bool UAcSocialDomain::RequestGameplayOption(FName Id, bool bValue)
{
	if (UsesNativeSocial() && Id == FName(TEXT("gameplay.fellowship_share_xp")))
	{
		FAcNativeSocialCommand Command;
		Command.Action = {AcCore::ESocialActionType::ShareExperiencePreference, bValue ? 1u : 0u, {}};
		return SubmitNativeOperation(Command);
	}
	UAcSettingsDomain* SettingsDomain = Subsystem != nullptr
		? Subsystem->GetDomain<UAcSettingsDomain>() : nullptr;
	const bool bSubmitted = SettingsDomain != nullptr &&
		SettingsDomain->RequestGameplayOption(Id, bValue);
	if (!bSubmitted && Model != nullptr &&
		Model->OperationStatus != EAcSocialOperationStatus::Pending)
	{
		TerminalStatusDeadlineSeconds = FPlatformTime::Seconds() + 4.0;
		Model->SetOperationState(EAcSocialOperationStatus::Rejected,
			TEXT("That option cannot be changed right now."));
	}
	return bSubmitted;
}

UAcRetailSocialDomain* UAcSocialDomain::FindHostedSocial() const
{
	const UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	return Host && Host->IsHosting() ? Subsystem->GetDomain<UAcRetailSocialDomain>() : nullptr;
}

void UAcSocialDomain::ToggleSocialWindow()
{
	if (UAcRetailSocialDomain* Hosted = FindHostedSocial())
	{
		Hosted->SetOpen(!Hosted->IsOpen());
		return;
	}
	EnsureSocialWidget();
	if (SocialWidget != nullptr)
	{
		SocialWidget->SetSocialOpen(!SocialWidget->IsSocialOpen());
	}
}

void UAcSocialDomain::ShowSocialTab(int32 Index)
{
	if (UAcRetailSocialDomain* Hosted = FindHostedSocial())
	{
		Hosted->ShowTab(Index);
		return;
	}
	EnsureSocialWidget();
	if (SocialWidget != nullptr)
	{
		SocialWidget->SetActiveTabForVerification(Index);
		SocialWidget->SetSocialOpen(true);
	}
}

void UAcSocialDomain::ShowFellowActions(uint32 ObjectIid)
{
	// Social's Fellowship tab (ac.Social.Tab 1) with the member chosen: its Make leader and Dismiss act on it.
	ShowSocialTab(1);
	if (UAcRetailSocialDomain* Hosted = FindHostedSocial())
	{
		Hosted->SelectFellow(ObjectIid);
		return;
	}
	if (SocialWidget != nullptr && ObjectIid != 0u)
	{
		SocialWidget->ActivateFellow(ObjectIid);
	}
}

void UAcSocialDomain::EnsureFellowshipHud()
{
	if (FellowshipHud != nullptr) return;
	UWorld* World = Subsystem != nullptr ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr) return;
	FellowshipHud = CreateWidget<UAcFellowshipHudWidget>(World, UAcFellowshipHudWidget::StaticClass());
	if (FellowshipHud != nullptr)
	{
		UAcUiWindowManager::PresentIn(Subsystem, FellowshipHud);
		FellowshipHud->SetModels(this, GetUiModel());
	}
}

void UAcSocialDomain::TeardownFellowshipHud()
{
	if (FellowshipHud != nullptr)
	{
		FellowshipHud->RemoveFromParent();
		FellowshipHud->SetModels(nullptr, nullptr);
		FellowshipHud = nullptr;
	}
}

void UAcSocialDomain::EnsureSocialWidget()
{
	if (SocialWidget != nullptr) return;
	UWorld* World = Subsystem != nullptr ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr ||
		GEngine->GameViewport == nullptr) return;
	SocialWidget = CreateWidget<UAcSocialWidget>(
		World, UAcSocialWidget::StaticClass());
	if (SocialWidget != nullptr)
	{
		SocialWidget->SetSocialDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, SocialWidget);
		SocialWidget->SetSocialOpen(false);
	}
}

void UAcSocialDomain::TeardownSocialWidget()
{
	if (SocialWidget != nullptr)
	{
		SocialWidget->RemoveFromParent();
		SocialWidget->SetSocialDomain(nullptr);
		SocialWidget = nullptr;
	}
}

void UAcSocialDomain::HandleToggleKey()
{
	UAcBridgeInput* Input = Subsystem != nullptr
		? Subsystem->GetInputSource() : nullptr;
	if (Input == nullptr)
	{
		return;
	}
	if (Input->ConsumeActionPressed(TEXT("ui.social")))
	{
		ToggleSocialWindow();
	}
	// #3698: retail's F3 / F4 panel keys, Social's Allegiance and Fellowship tabs.
	else if (Input->ConsumeActionPressed(TEXT("ui.allegiance")))
	{
		ToggleSocialTab(0);
	}
	else if (Input->ConsumeActionPressed(TEXT("ui.fellowship")))
	{
		ToggleSocialTab(1);
	}
}

void UAcSocialDomain::ToggleSocialTab(int32 Index)
{
	if (UAcRetailSocialDomain* Hosted = FindHostedSocial())
	{
		if (Hosted->IsOpen() && Hosted->GetActiveTab() == Index)
		{
			Hosted->SetOpen(false);
		}
		else
		{
			Hosted->ShowTab(Index);
		}
		return;
	}
	EnsureSocialWidget();
	if (SocialWidget != nullptr && SocialWidget->IsSocialOpen() && SocialWidget->GetActiveTab() == Index)
	{
		SocialWidget->SetSocialOpen(false);
		return;
	}
	ShowSocialTab(Index);
}

/**
 * #2455: why the server refused a recruit or a swear, in the player's words (the server's own line where it
 * words one, else the client's string for the WeenieError). Name is the target's, when the selection named it.
 * Only the immediate refusals reach here: the other player's later answer is chat's (#3339).
 */
static FString ServerRefusalMessage(uint32 ServerError, const FString& Name)
{
	const FString Who = Name.IsEmpty() ? FString(TEXT("That player")) : Name;
	switch (ServerError)
	{
	case 0x0417u:
		return FString::Printf(TEXT("%s is not accepting fellowship requests."), *Who);
	case 0x0418u:
		return FString::Printf(TEXT("%s is not accepting fellowship requests from you."), *Who);
	case 0x0419u:
		return FString::Printf(TEXT("%s is too far away to recruit."), *Who);
	case 0x041Au:
		return FString::Printf(TEXT("%s is already a member of a fellowship."), *Who);
	case 0x041Bu:
		return FString::Printf(TEXT("%s is not close enough to your level."), *Who);
	case 0x041Cu:
	case 0x0412u:
		return FString::Printf(TEXT("%s is busy."), *Who);
	case 0x041Eu:
		return TEXT("Your fellowship is full.");
	case 0x0518u:
		return FString::Printf(TEXT("This fellowship is locked; %s cannot be recruited into the fellowship."), *Who);
	case 0x040Bu:
		return TEXT("You have already sworn allegiance.");
	case 0x0410u:
		return TEXT("You cannot swear to a lower level character.");
	case 0x04E7u:
		return TEXT("You cannot swear allegiance while you own a mansion.");
	case 0x058Cu:
		return TEXT("The Olthoi have loyalty only to their Olthoi Queen!");
	default:
		return TEXT("That was refused.");
	}
}

void UAcSocialDomain::ProcessOperationResult(
	const FAcSocialOperationResultState& Result)
{
	if (Model == nullptr || Result.RequestId != PendingRequestId ||
		Result.RequestSeq != PendingRequestSeq)
	{
		return;
	}
	PendingRequestId = 0u;
	PendingRequestSeq = 0u;
	PendingDeadlineSeconds = 0.0;
	TerminalStatusDeadlineSeconds = FPlatformTime::Seconds() + 4.0;
	if (Result.TerminalState == AC_SOCIAL_TERMINAL_SUCCEEDED)
	{
		// #3339: a recruit or swear the bridge ended as sent (not reconciled) is with the other player.
		const bool bSent = (Result.Operation == AC_SOCIAL_OPERATION_RECRUIT_FELLOW ||
			Result.Operation == AC_SOCIAL_OPERATION_SWEAR_ALLEGIANCE) &&
			(Result.Flags & AC_SOCIAL_RESULT_RECONCILED) == 0u;
		Model->SetOperationState(EAcSocialOperationStatus::Succeeded,
			bSent ? TEXT("Request sent.") : TEXT("Done."));
	}
	else if (Result.TerminalState == AC_SOCIAL_TERMINAL_UNAVAILABLE)
	{
		Model->SetOperationState(EAcSocialOperationStatus::Unavailable,
			TEXT("That cannot be done right now."));
	}
	else if (Result.TerminalState == AC_SOCIAL_TERMINAL_INDETERMINATE)
	{
		Model->SetOperationState(EAcSocialOperationStatus::Indeterminate,
			Result.ErrorCode == AC_SOCIAL_ERROR_TIMEOUT
				? TEXT("No answer came in time. Check the list before trying again.")
				: TEXT("It is not clear whether that worked. Check the list before trying again."));
	}
	else if (Result.ErrorCode == AC_SOCIAL_ERROR_SERVER_REFUSED)
	{
		const FString Message = ServerRefusalMessage(Result.ServerError, PendingTargetName);
		UE_LOG(LogAcUi, Log, TEXT("Social: operation %u refused by the server (WeenieError 0x%04X): %s"),
			Result.Operation, Result.ServerError, *Message);
		Model->SetOperationState(EAcSocialOperationStatus::Rejected, Message);
	}
	else
	{
		Model->SetOperationState(EAcSocialOperationStatus::Rejected,
			Result.ErrorCode == AC_SOCIAL_ERROR_STALE_GENERATION
				? TEXT("The list changed first. Check it and try again.")
				: TEXT("That was refused."));
	}
	PendingTargetName.Reset();
	const bool bFellowshipAnswer = Result.Operation == AC_SOCIAL_OPERATION_RESPOND_FELLOWSHIP_INVITE;
	const bool bAllegianceAnswer = Result.Operation == AC_SOCIAL_OPERATION_RESPOND_ALLEGIANCE_INVITE;
	if ((bFellowshipAnswer || bAllegianceAnswer) && Result.TerminalState != AC_SOCIAL_TERMINAL_SUCCEEDED)
	{
		// #2414, #3336: a request's answer says plainly what became of it, from either surface. A refused one
		// was answered, joined elsewhere or expired before it went (the bridge holds none to answer).
		const bool bGone = Result.TerminalState == AC_SOCIAL_TERMINAL_REJECTED &&
			(Result.ErrorCode == AC_SOCIAL_ERROR_INELIGIBLE ||
			 Result.ErrorCode == AC_SOCIAL_ERROR_STALE_GENERATION);
		const bool bJoinUnseen = bFellowshipAnswer && Result.Value != 0u &&
			Result.TerminalState == AC_SOCIAL_TERMINAL_INDETERMINATE;
		const FString Message = bGone
			? FString(bFellowshipAnswer ? TEXT("That invitation is no longer open.") : TEXT("That request is no longer open."))
			: bJoinUnseen ? FString(TEXT("You haven't joined the fellowship. The invitation may have expired."))
			: Model->GetStatusMessage();
		Model->SetOperationState(Model->GetOperationStatus(), Message);
		if (!HasOpenRemasteredSocial() && Notifications)
		{
			Notifications->Post(FText::FromString(Message), EAcNotificationSeverity::Warning);
		}
	}
}

bool UAcSocialDomain::IsSocialWindowOpen() const
{
	if (const UAcRetailSocialDomain* Hosted = FindHostedSocial())
	{
		return Hosted->IsOpen();
	}
	return HasOpenRemasteredSocial();
}

bool UAcSocialDomain::HasOpenRemasteredSocial() const
{
	if (FindHostedSocial())
	{
		return false;
	}
	return SocialWidget && SocialWidget->IsSocialOpen();
}

bool UAcSocialDomain::AnswerFellowshipInvite(bool bAccept)
{
	if (!Model)
	{
		return false;
	}
	if (Model->RespondToFellowshipInvite(bAccept))
	{
		return true;
	}
	ReportAnswerRefusal(Model->HasPendingFellowshipInvite(), TEXT("That invitation is no longer open."));
	return false;
}

bool UAcSocialDomain::AnswerAllegianceInvite(bool bAccept)
{
	if (!Model)
	{
		return false;
	}
	if (Model->RespondToAllegianceInvite(bAccept))
	{
		return true;
	}
	ReportAnswerRefusal(Model->HasPendingAllegianceInvite(), TEXT("That request is no longer open."));
	return false;
}

void UAcSocialDomain::ReportAnswerRefusal(bool bStillPending, const TCHAR* GoneMessage)
{
	if (!bStillPending)
	{
		ReportInviteProblem(GoneMessage);
	}
	else if (Model->IsOperationPending())
	{
		ReportInviteProblem(TEXT("Still waiting on your last request. Try again in a moment."));
	}
	else if (Model->GetOperationStatus() == EAcSocialOperationStatus::Unavailable &&
		!Model->GetStatusMessage().IsEmpty())
	{
		// The request found no way to the game and said so on the status line; say it centre-screen too
		// while Social is closed.
		if (!HasOpenRemasteredSocial() && Notifications)
		{
			Notifications->Post(FText::FromString(Model->GetStatusMessage()), EAcNotificationSeverity::Warning);
		}
	}
	else
	{
		ReportInviteProblem(TEXT("That cannot be done right now."));
	}
}

void UAcSocialDomain::ReportInviteProblem(const FString& Message)
{
	if (!Model)
	{
		return;
	}
	if (HasOpenRemasteredSocial() && !Model->IsOperationPending())
	{
		TerminalStatusDeadlineSeconds = FPlatformTime::Seconds() + 4.0;
		Model->SetOperationState(EAcSocialOperationStatus::Rejected, Message);
	}
	else if (Notifications)
	{
		Notifications->Post(FText::FromString(Message), EAcNotificationSeverity::Warning);
	}
}

void UAcSocialDomain::RefreshInvitePrompt(bool bInWorld)
{
	const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	const bool bPrompting = bInWorld && Model && !HasOpenRemasteredSocial() && !UAcEditHudDomain::IsEditingIn(World);
	// One plate at a time where both would stand: the invitation first, the swear request once it is answered.
	const bool bFellowship = bPrompting && Model->HasPendingFellowshipInvite();
	const bool bAllegiance = bPrompting && !bFellowship && Model->HasPendingAllegianceInvite();
	if (bFellowship)
	{
		EnsureRequestPrompt(EAcSocialRequestKind::Fellowship);
	}
	if (bAllegiance)
	{
		EnsureRequestPrompt(EAcSocialRequestKind::Allegiance);
	}
	if (InvitePrompt)
	{
		InvitePrompt->ShowInvite(bFellowship, bFellowship ? Model->GetPendingFellowshipInviter() : FString());
	}
	if (AllegiancePrompt)
	{
		AllegiancePrompt->ShowInvite(bAllegiance, bAllegiance ? Model->GetPendingAllegianceSwearer() : FString());
	}
	SyncRetailInvites(bFellowship, bAllegiance);
}

FString UAcSocialDomain::FindRetailInvitePrompt(uint32 ConfirmationType) const
{
	// The native session's requester is the server's question already; with the retail client, the message ring's
	// shadow keeps the question the server asked (re/wire/confirmation-events.md).
	const UAcMessageShadowDomain* Shadow = Subsystem ? Subsystem->GetDomain<UAcMessageShadowDomain>() : nullptr;
	const AcCore::FShadowConfirmation* Open =
		!UsesNativeSocial() && Shadow ? Shadow->GetShadow().FindConfirmation(ConfirmationType) : nullptr;
	return Open ? FString(ANSI_TO_TCHAR(Open->Prompt.c_str())) : FString();
}

void UAcSocialDomain::SyncRetailInvites(bool bFellowship, bool bAllegiance)
{
	// Original View draws retail's own dialog on its retail UI host (#5387, re/wire/ui-dialogs.md).
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	const bool bRetail = Legacy && Legacy->IsRetailUiHosted();
	UAcRetailUiDomain* Host = bRetail ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		bRetail ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	if (InvitePrompt)
	{
		InvitePrompt->SyncRetailDialog(Host, Appearance.Get(),
			bFellowship ? FindRetailInvitePrompt(RetailFellowshipConfirmation) : FString());
	}
	if (AllegiancePrompt)
	{
		AllegiancePrompt->SyncRetailDialog(Host, Appearance.Get(),
			bAllegiance ? FindRetailInvitePrompt(RetailAllegianceConfirmation) : FString());
	}
}

UAcSocialRequestWidget* UAcSocialDomain::EnsureRequestPrompt(EAcSocialRequestKind Kind)
{
	TObjectPtr<UAcSocialRequestWidget>& Prompt =
		Kind == EAcSocialRequestKind::Allegiance ? AllegiancePrompt : InvitePrompt;
	if (Prompt)
	{
		return Prompt;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !GEngine || !GEngine->GameViewport)
	{
		return nullptr;
	}
	Prompt = CreateWidget<UAcSocialRequestWidget>(World, UAcSocialRequestWidget::StaticClass());
	if (Prompt)
	{
		Prompt->SetKind(Kind);
		Prompt->SetSocialDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, Prompt);
	}
	return Prompt;
}

void UAcSocialDomain::TeardownInvitePrompt()
{
	for (TObjectPtr<UAcSocialRequestWidget>* Prompt : {&InvitePrompt, &AllegiancePrompt})
	{
		if (*Prompt)
		{
			(*Prompt)->RemoveFromParent();
			(*Prompt)->SetSocialDomain(nullptr);
			*Prompt = nullptr;
		}
	}
}
