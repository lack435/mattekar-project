#include "AcJournalDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcUiWindowManager.h"
#include "AcJournalWidget.h"
#include "AcPresentationFrame.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeProgression.h"
#include "AcRetailJournalDomain.h"
#include "AcRetailUiDomain.h"
#include "AcUiCellLocation.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "ac_journal_policy.h"

namespace
{
	UAcJournalDomain* FindJournalDomain(UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World != nullptr
			? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		return Bridge != nullptr ? Bridge->GetDomain<UAcJournalDomain>() : nullptr;
	}

	FAutoConsoleCommandWithWorld GJournalToggleCmd(
		TEXT("ac.Journal.Toggle"),
		TEXT("Toggle the ADR 0037 Contracts/Journal/Page List window."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			if (UAcJournalDomain* Journal = FindJournalDomain(World))
				Journal->ToggleJournalWindow();
		}));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GJournalStatusCmd(
		TEXT("ac.Journal.Status"),
		TEXT("Report the current ADR 0037 Contracts model."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
			[](const TArray<FString>&, UWorld* World, FOutputDevice& Ar)
			{
				UAcJournalDomain* Journal = FindJournalDomain(World);
				UAcJournalModel* Model = Journal != nullptr ? Journal->GetModel() : nullptr;
				if (Model == nullptr)
				{
					Ar.Log(TEXT("journal_model_unavailable"));
					return;
				}
				FString AbandonReason;
				const int64 FirstContractId = Model->GetContractValues().IsEmpty()
					? 0 : Model->GetContractValues()[0].ContractId;
				const bool bCanAbandon = Journal->CanAbandonContract(
					FirstContractId, AbandonReason);
				Ar.Logf(TEXT("connected=%s valid=%s complete=%s overflow=%s generation=%lld contracts=%d action_bridge_epoch=%lld action_player_epoch=%lld can_abandon=%s abandon_reason=%s"),
					Model->IsConnected() ? TEXT("true") : TEXT("false"),
					Model->IsValid() ? TEXT("true") : TEXT("false"),
					Model->IsComplete() ? TEXT("true") : TEXT("false"),
					Model->IsOverflowed() ? TEXT("true") : TEXT("false"),
					Model->GetGeneration(), Model->GetContractValues().Num(),
					Model->GetActionBridgeEpoch(), Model->GetActionPlayerEpoch(),
					bCanAbandon ? TEXT("true") : TEXT("false"),
					AbandonReason.IsEmpty() ? TEXT("none") : *AbandonReason.Replace(TEXT(" "), TEXT("_")));
			}));

	FAutoConsoleCommandWithWorld GJournalSelectFirstCmd(
		TEXT("ac.Journal.SelectFirst"),
		TEXT("Select the first visible contract for ADR 0037 presentation verification."),
		FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
		{
			if (UAcJournalDomain* Journal = FindJournalDomain(World))
				Journal->SelectFirstContractForVerification();
		}));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GJournalTabCmd(
		TEXT("ac.Journal.Tab"),
		TEXT("Show Contracts (0), Journal (1), or Page List (2)."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
			{
				UAcJournalDomain* Journal = FindJournalDomain(World);
				if (Journal == nullptr || Args.Num() != 1)
				{
					Ar.Log(TEXT("usage: ac.Journal.Tab <0|1|2>"));
					return;
				}
				const int32 Index = FCString::Atoi(*Args[0]);
				if (Index < 0 || Index > 2)
				{
					Ar.Log(TEXT("usage: ac.Journal.Tab <0|1|2>"));
					return;
				}
				Journal->ShowJournalTab(Index);
				Ar.Log(TEXT("ok"));
			}));

#if WITH_EDITOR
	FAutoConsoleCommandWithWorldArgsAndOutputDevice GJournalFixtureCmd(
		TEXT("ac.Journal.PageFixture"),
		TEXT("Populate the current local page with the ADR 0037 retail test fixture."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
			[](const TArray<FString>&, UWorld* World, FOutputDevice& Ar)
			{
				UAcJournalDomain* Journal = FindJournalDomain(World);
				Ar.Log(Journal != nullptr && Journal->ConfigurePageForVerification()
					? TEXT("ok") : TEXT("page_fixture_failed"));
			}));

	FAutoConsoleCommandWithWorldArgsAndOutputDevice GJournalAbandonFirstCmd(
		TEXT("ac.Journal.AbandonFirst"),
		TEXT("Invoke the selected Contract Abandon handler for editor verification."),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
			[](const TArray<FString>&, UWorld* World, FOutputDevice& Ar)
			{
				UAcJournalDomain* Journal = FindJournalDomain(World);
				Ar.Log(Journal != nullptr &&
					Journal->TriggerFirstContractAbandonForVerification()
					? TEXT("ok") : TEXT("abandon_first_unavailable"));
			}));
#endif

	EAcContractStage StageKind(uint32 Stage)
	{
		switch (Stage)
		{
		case 1u: return EAcContractStage::Available;
		case 2u: return EAcContractStage::InProgress;
		case 3u: return EAcContractStage::DoneOrPendingRepeat;
		default: return Stage >= 4u
			? EAcContractStage::ProgressCounter : EAcContractStage::Unknown;
		}
	}

	FString StageLabel(uint32 Stage)
	{
		switch (Stage)
		{
		case 1u: return NSLOCTEXT("MattekarJournal", "StageAvailable", "Available").ToString();
		case 2u: return NSLOCTEXT("MattekarJournal", "StageInProgress", "In progress").ToString();
		// Done, or done and waiting to be repeated (the tracker's DoneOrPendingRepeat).
		case 3u: return NSLOCTEXT("MattekarJournal", "StageDone", "Done").ToString();
		default:
			return Stage >= 4u
				? FText::Format(NSLOCTEXT("MattekarJournal", "StageProgress", "Progress {0}"),
					FText::AsNumber(Stage - 4u)).ToString()
				: NSLOCTEXT("MattekarJournal", "StageUnknown", "Unknown").ToString();
		}
	}

	/** The contracts' state when none can be shown, as the player reads it (the list's state block). */
	FString ContractsUnavailableText()
	{
		return NSLOCTEXT("MattekarJournal", "ContractsUnavailableReason", "Contracts are unavailable.").ToString();
	}

	/** An Abandon whose answer never came (the window closed, the player changed, or it timed out). */
	FString AbandonUnknownText()
	{
		return NSLOCTEXT("MattekarJournal", "AbandonUnknown",
			"No answer to Abandon yet; the list updates if it went through.").ToString();
	}

	/** What the page store's load means for the player; empty when there is nothing to say. */
	FString PageStoreText(EAcJournalStoreState State)
	{
		switch (State)
		{
		case EAcJournalStoreState::Recovered:
			return NSLOCTEXT("MattekarJournal", "JournalRecovered",
				"Your journal was restored from its backup copy.").ToString();
		case EAcJournalStoreState::ReadOnlyNoAccount:
			return NSLOCTEXT("MattekarJournal", "JournalNoAccount",
				"Your journal can't be saved in this session.").ToString();
		case EAcJournalStoreState::ReadOnlyDamaged:
			return NSLOCTEXT("MattekarJournal", "JournalDamaged",
				"Your journal and its backup copy are damaged, so they are left as they are.").ToString();
		case EAcJournalStoreState::Ready:
		default:
			return FString();
		}
	}

	/** A change to the pages that could not be saved (the detail goes to the log). */
	FString PageNotSavedText()
	{
		return NSLOCTEXT("MattekarJournal", "PageNotSaved", "Your last change couldn't be saved.").ToString();
	}

}

void UAcJournalDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Model = NewObject<UAcJournalModel>(this);
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		RegisterWindowHooks(*WindowManager);
	}
}

// #5403: while Original View hosts retail's UI, the Journal window is retail's Quest Journal page; each view keeps its own
// open state and its own pages.
static UAcRetailJournalDomain* FindHostedRetailJournal(const UAcBridgeSubsystem* Bridge)
{
	const UAcRetailUiDomain* Host = Bridge ? Bridge->GetDomain<UAcRetailUiDomain>() : nullptr;
	return Host && Host->IsHosting() ? Bridge->GetDomain<UAcRetailJournalDomain>() : nullptr;
}

void UAcJournalDomain::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	// Toggle-only: the key's toggle opens and closes; a tab opens through the show-tab path.
	const TWeakObjectPtr<UAcJournalDomain> Weak(this);
	FAcUiWindowHooks Hooks;
	Hooks.TabCount = 3;
	Hooks.Open = [Weak](int32 Tab, FAcUiControlOutcome& Outcome)
	{
		UAcJournalDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		if (UAcRetailJournalDomain* Retail = FindHostedRetailJournal(Domain->Subsystem))
		{
			// A tab asked for opens there.
			Retail->OpenTab(Tab);
			Outcome.Via = TEXT("UAcRetailJournalDomain::OpenTab");
			return true;
		}
		if (Tab != INDEX_NONE)
		{
			Domain->ShowJournalTab(Tab);
			Outcome.Via = TEXT("UAcJournalDomain::ShowJournalTab");
			return true;
		}
		if (Domain->JournalWidget == nullptr || !Domain->JournalWidget->IsJournalOpen())
		{
			Domain->ToggleJournalWindow();
		}
		Outcome.Via = TEXT("UAcJournalDomain::ToggleJournalWindow");
		return true;
	};
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcJournalDomain* Domain = Weak.Get();
		if (UAcRetailJournalDomain* Retail = Domain ? FindHostedRetailJournal(Domain->Subsystem) : nullptr)
		{
			Retail->SetOpen(false);
			Outcome.Via = TEXT("UAcRetailJournalDomain::SetOpen");
			return true;
		}
		if (Domain == nullptr || Domain->JournalWidget == nullptr)
		{
			return false;
		}
		if (Domain->JournalWidget->IsJournalOpen())
		{
			Domain->ToggleJournalWindow();
		}
		Outcome.Via = TEXT("UAcJournalDomain::ToggleJournalWindow");
		return true;
	};
	Hooks.Toggle = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcJournalDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		if (UAcRetailJournalDomain* Retail = FindHostedRetailJournal(Domain->Subsystem))
		{
			Retail->SetOpen(!Retail->IsOpen());
			Outcome.Via = TEXT("UAcRetailJournalDomain::SetOpen");
			return true;
		}
		Domain->ToggleJournalWindow();
		Outcome.Via = TEXT("UAcJournalDomain::ToggleJournalWindow");
		return true;
	};
	WindowManager.RegisterWindowHooks(TEXT("Journal"), MoveTemp(Hooks));
}

void UAcJournalDomain::Deinitialize()
{
	if (bAbandonPending) OrphanPendingAbandon(AbandonUnknownText());
	ClearNativeAbandon(EAcContractOperationStatus::Indeterminate, AbandonUnknownText());
	if (JournalWidget != nullptr) JournalWidget->CommitJournalEdits();
	if (Model != nullptr) Model->SetUnavailable(ContractsUnavailableText());
	ClearPages();
	TeardownJournalWidget();
	LastSnapshotSeq = 0u;
	LastPlayerIid = 0u;
	Model = nullptr;
	Subsystem = nullptr;
}

void UAcJournalDomain::TickDomain(const FAcFrameContextV2& Ctx, float)
{
	if (Subsystem == nullptr || Model == nullptr || Subsystem->GetReader() == nullptr) return;
	FAcBridgeInputWriter* Writer = Subsystem->GetInputSource() != nullptr
		? Subsystem->GetInputSource()->GetWriter() : nullptr;
	if (bAbandonOrphanCleanupPending && !bAbandonPending && Writer != nullptr)
	{
		bool bSettled = false;
		Writer->AcknowledgeOrphanedContractActionResult(bSettled);
		bAbandonOrphanCleanupPending = !bSettled;
	}
	if (Ctx.bInWorld)
	{
		if (LastPlayerIid != Ctx.PlayerGuid)
		{
			// The operation belongs to the previous character. Orphan it for exact
			// terminal cleanup, then deliberately do not carry its UI status into
			// the newly selected character's model.
			if (bAbandonPending) OrphanPendingAbandon(AbandonUnknownText());
			ClearNativeAbandon(EAcContractOperationStatus::Indeterminate, AbandonUnknownText());
			if (JournalWidget != nullptr)
			{
				JournalWidget->CommitJournalEdits();
				JournalWidget->SetJournalOpen(false);
			}
			ClearPages();
			LastSnapshotSeq = 0u;
			Model->SetUnavailable(ContractsUnavailableText());
			LastPlayerIid = Ctx.PlayerGuid;
			Model->SetContractOperation(EAcContractOperationStatus::Idle, 0, FString());
			LoadPages(Ctx.PlayerGuid);
		}
		FAcMapPlayerState Location;
		bCurrentLocationValid = Subsystem->GetReader()->ReadMapPlayer(Location) &&
			Location.bSnapshotValid && Location.bCoordinateQueryValid &&
			Location.BridgeEpoch == Ctx.BridgeEpoch && Location.PlayerIid == Ctx.PlayerGuid;
		if (bCurrentLocationValid)
		{
			CurrentEastWest = Location.CoordinateEastWest;
			CurrentNorthSouth = Location.CoordinateNorthSouth;
		}
		EnsureJournalWidget();
		HandleToggleKey();
	}
	else
	{
		if (bAbandonPending) OrphanPendingAbandon(AbandonUnknownText());
		ClearNativeAbandon(EAcContractOperationStatus::Indeterminate, AbandonUnknownText());
		if (LastPlayerIid != 0u && JournalWidget != nullptr)
			JournalWidget->CommitJournalEdits();
		LastSnapshotSeq = 0u;
		LastPlayerIid = 0u;
		bCurrentLocationValid = false;
		Model->SetUnavailable(ContractsUnavailableText());
		ClearPages();
		TeardownJournalWidget();
	}
	// #2384: the frame's client clock, the one the bridge stamped the snapshot's ClientTime with.
	const AcLighting* Lighting = Ctx.Frame != nullptr ? &Ctx.Frame->header.lighting : nullptr;
	const TOptional<double> ClientNowSeconds = Lighting != nullptr && (Lighting->flags & AC_LIGHTING_STATE_VALID) != 0u
		? TOptional<double>(Lighting->game_time) : TOptional<double>();
	FAcJournalSnapshotState Snapshot;
	bool bRejected = false;
	if (Subsystem->GetReader()->ReadJournal(LastSnapshotSeq, Snapshot, &bRejected))
	{
		ReceiveSnapshot(Snapshot, Ctx.bInWorld ? Ctx.PlayerGuid : 0u, ClientNowSeconds);
	}
	else if (bRejected)
	{
		// The reader refused a malformed snapshot; the next good one replaces this.
		Model->SetUnavailable(NSLOCTEXT("MattekarJournal", "ContractsUnreadable",
			"Your contracts couldn't be read. They return when the game sends them again.").ToString());
	}
	else if (ClientNowSeconds.IsSet())
	{
		AgeUnagedContracts(ClientNowSeconds.GetValue());
	}
	ExpireNativeAbandon(FPlatformTime::Seconds());
	if (bAbandonPending && Writer != nullptr)
	{
		FAcContractActionResultState Result;
		if (Writer->ReadContractActionResult(
			PendingAbandonRequestSeq, PendingAbandonRequestId, Result))
		{
			EAcContractOperationStatus Status = EAcContractOperationStatus::Failed;
			FText Message = NSLOCTEXT("MattekarJournal", "AbandonFailed", "The contract couldn't be abandoned.");
			if (Result.TerminalState == AC_CONTRACT_ACTION_TERMINAL_SUCCEEDED)
			{
				Status = EAcContractOperationStatus::Succeeded;
				Message = NSLOCTEXT("MattekarJournal", "AbandonSucceeded", "Contract abandoned.");
			}
			else if (Result.TerminalState == AC_CONTRACT_ACTION_TERMINAL_INDETERMINATE)
			{
				Status = EAcContractOperationStatus::Indeterminate;
				Message = FText::FromString(AbandonUnknownText());
			}
			else
			{
				switch (Result.ErrorCode)
				{
				case AC_CONTRACT_ACTION_ERROR_STALE_EPOCH:
				case AC_CONTRACT_ACTION_ERROR_STALE_PLAYER:
				case AC_CONTRACT_ACTION_ERROR_STALE_GENERATION:
					Message = NSLOCTEXT("MattekarJournal", "AbandonStale",
						"Your contracts changed before Abandon went through. Try again.");
					break;
				case AC_CONTRACT_ACTION_ERROR_NOT_FOUND:
					Message = NSLOCTEXT("MattekarJournal", "AbandonGone", "That contract is no longer in your list.");
					break;
				case AC_CONTRACT_ACTION_ERROR_NATIVE_NOT_READY:
					Message = NSLOCTEXT("MattekarJournal", "AbandonNotReady",
						"The game isn't ready to abandon contracts yet. Try again.");
					break;
				case AC_CONTRACT_ACTION_ERROR_NATIVE_REJECTED:
					Message = NSLOCTEXT("MattekarJournal", "AbandonRefused", "The game refused to abandon the contract.");
					break;
				default:
					break;
				}
				UE_LOG(LogAcUi, Warning, TEXT("Journal: Abandon of contract %lld failed (error code %u)"),
					PendingAbandonContractId, static_cast<uint32>(Result.ErrorCode));
			}
			FinishAbandon(Status, Message.ToString(), Result.TerminalState);
		}
	}
}

void UAcJournalDomain::OnBridgeLost()
{
	if (bAbandonPending) OrphanPendingAbandon(AbandonUnknownText());
	ClearNativeAbandon(EAcContractOperationStatus::Indeterminate, AbandonUnknownText());
	if (JournalWidget != nullptr) JournalWidget->CommitJournalEdits();
	LastSnapshotSeq = 0u;
	LastPlayerIid = 0u;
	bCurrentLocationValid = false;
	if (Model != nullptr) Model->SetUnavailable(ContractsUnavailableText());
	ClearPages();
	TeardownJournalWidget();
}

void UAcJournalDomain::ReceiveSnapshot(const FAcJournalSnapshotState& Snapshot, uint32 PlayerIid,
	TOptional<double> ClientNowSeconds)
{
	// An empty login can omit 0x0314. Its later 0x0315 rows are authoritative even though the full list is unknown.
	if (Snapshot.bValid && PlayerIid != 0u && Snapshot.PlayerIid == PlayerIid)
	{
		ApplySnapshot(Snapshot, ClientNowSeconds);
	}
	else
	{
		Model->SetUnavailable(ContractsUnavailableText());
	}
}

void UAcJournalDomain::ApplySnapshot(const FAcJournalSnapshotState& Snapshot, TOptional<double> ClientNowSeconds)
{
	TArray<FAcContractValue> Contracts;
	Contracts.Reserve(Snapshot.Contracts.Num());
	for (const FAcJournalContractState& Source : Snapshot.Contracts)
	{
		FAcContractValue Value;
		Value.ContractId = static_cast<int64>(Source.ContractId);
		Value.RawStage = static_cast<int32>(Source.Stage);
		Value.Stage = StageKind(Source.Stage);
		Value.ProgressCount = Source.Stage >= 4u
			? static_cast<int32>(Source.Stage - 4u) : 0;
		Value.bMetadataAvailable =
			(Source.Flags & AC_JOURNAL_CONTRACT_METADATA_VALID) != 0u;
		Value.Name = Value.bMetadataAvailable && !Source.Name.IsEmpty()
			? Source.Name : NSLOCTEXT("MattekarJournal", "UnnamedContract", "Unnamed contract").ToString();
		Value.Status = StageLabel(Source.Stage);
		Value.bRepeatable = (Source.Flags & AC_JOURNAL_CONTRACT_REPEATABLE) != 0u;
		Value.bHasRepeatCountdown = Source.TimeWhenRepeats > 0.0;
		Value.RepeatRemainingSeconds = Source.TimeWhenRepeats -
			(Snapshot.ClientTime - Source.TimeOfServerUpdate);
		const bool bUseStartContact = AcJournal_UseStartContact(
			Source.Stage, !Source.ContactStartName.IsEmpty(),
			!Source.ContactEndName.IsEmpty()) != 0;
		Value.ContactName = bUseStartContact
			? Source.ContactStartName : Source.ContactEndName;
		Value.ContactLocation = AcUiCellLocation::Format(bUseStartContact
			? Source.ContactStartCellId : Source.ContactEndCellId);
		Value.QuestLocation = AcUiCellLocation::Format(Source.QuestCellId);
		const bool bUseProgress = Source.Stage == 2u || Source.Stage >= 4u;
		Value.Detail = bUseProgress && !Source.DescriptionProgress.IsEmpty()
			? Source.DescriptionProgress : Source.Description;
		if (Value.Detail.IsEmpty())
			Value.Detail = Source.DescriptionProgress;
		Value.bTimed = (Source.Flags & AC_JOURNAL_CONTRACT_TIMER_DEFINED) != 0u;
		if (Value.bTimed)
		{
			const double Remaining = Source.TimeWhenDone -
				(Snapshot.ClientTime - Source.TimeOfServerUpdate);
			Value.bTimerFinished = Remaining <= 0.0;
			Value.TimerRemainingSeconds = FMath::Max(0.0, Remaining);
		}
		Contracts.Add(MoveTemp(Value));
	}
	Contracts.Sort([](const FAcContractValue& Left, const FAcContractValue& Right)
	{
		const int32 NameOrder = Left.Name.Compare(Right.Name, ESearchCase::IgnoreCase);
		return NameOrder != 0 ? NameOrder < 0 : Left.ContractId < Right.ContractId;
	});
	// #2384: the bridge republishes the journal only on a change, so its timers may be older than this
	// read. A frame that lags the publish (its clock behind ClientTime) ages nothing. With no clock yet,
	// they count from now until a frame brings one (AgeUnagedContracts).
	const bool bStamped = Snapshot.ClientTime > 0.0 && FMath::IsFinite(Snapshot.ClientTime);
	const bool bClock = ClientNowSeconds.IsSet() && FMath::IsFinite(ClientNowSeconds.GetValue());
	const double AgeSeconds = bStamped && bClock
		? FMath::Max(0.0, ClientNowSeconds.GetValue() - Snapshot.ClientTime) : 0.0;
	UnagedClientTime = bStamped && !bClock ? Snapshot.ClientTime : 0.0;
	UnagedGeneration = Snapshot.Generation;
	Model->ReplaceContracts(Snapshot.PlayerIid, Snapshot.ActionBridgeEpoch,
		Snapshot.ActionPlayerEpoch, Snapshot.Generation,
		Snapshot.bComplete, Snapshot.bOverflow, MoveTemp(Contracts), AgeSeconds);
	ReconcileNativeAbandon(Snapshot);
}

void UAcJournalDomain::AgeUnagedContracts(double ClientNowSeconds)
{
	if (UnagedClientTime <= 0.0 || !FMath::IsFinite(ClientNowSeconds))
	{
		return;
	}
	// Only the contracts that snapshot built: the model may since have gone unavailable.
	if (Model->IsValid() && Model->GetGeneration() == static_cast<int64>(UnagedGeneration))
	{
		const double ReadAge = FPlatformTime::Seconds() - Model->GetObservedSeconds();
		Model->RebaseContractTimers(FMath::Max(ReadAge, ClientNowSeconds - UnagedClientTime));
	}
	UnagedClientTime = 0.0;
}

void UAcJournalDomain::ToggleJournalWindow()
{
	EnsureJournalWidget();
	if (JournalWidget != nullptr)
		JournalWidget->SetJournalOpen(!JournalWidget->IsJournalOpen());
}

void UAcJournalDomain::ShowJournalTab(int32 Index)
{
	EnsureJournalWidget();
	if (JournalWidget != nullptr)
	{
		JournalWidget->SetActiveTabForVerification(Index);
		JournalWidget->SetJournalOpen(true);
	}
}

void UAcJournalDomain::SelectFirstContractForVerification()
{
	EnsureJournalWidget();
	if (JournalWidget == nullptr || Model == nullptr ||
		Model->GetContractValues().IsEmpty()) return;
	JournalWidget->ActivateContract(Model->GetContractValues()[0].ContractId);
	JournalWidget->SetJournalOpen(true);
}

#if WITH_EDITOR
bool UAcJournalDomain::TriggerFirstContractAbandonForVerification()
{
	if (JournalWidget == nullptr || Model == nullptr ||
		Model->GetContractValues().IsEmpty()) return false;
	JournalWidget->ActivateContract(Model->GetContractValues()[0].ContractId);
	JournalWidget->TriggerAbandonForVerification();
	return true;
}
#endif

bool UAcJournalDomain::CanAbandonContract(
	int64 ContractId, FString& OutReason) const
{
	OutReason.Reset();
	if (Model == nullptr || !Model->IsValid())
	{
		OutReason = ContractsUnavailableText();
		return false;
	}
	if (bAbandonPending || NativeAbandonContractId != 0)
	{
		OutReason = NSLOCTEXT("MattekarJournal", "AbandonBusy", "A contract is already being abandoned.").ToString();
		return false;
	}
	if (ContractId <= 0 || ContractId > MAX_uint32 ||
		Model->GetContractValues().FindByPredicate(
			[ContractId](const FAcContractValue& Contract)
			{
				return Contract.ContractId == ContractId;
			}) == nullptr)
	{
		OutReason = NSLOCTEXT("MattekarJournal", "AbandonSelectFirst", "Select a contract first.").ToString();
		return false;
	}
	if (Model->GetActionBridgeEpoch() <= 0 ||
		Model->GetActionPlayerEpoch() <= 0 ||
		Model->GetPlayerObjectId() <= 0 || Model->GetGeneration() <= 0)
	{
		OutReason = NSLOCTEXT("MattekarJournal", "AbandonNotReadyYet",
			"The game isn't ready to abandon contracts yet. Try again.").ToString();
		return false;
	}
	return true;
}

bool UAcJournalDomain::AbandonContract(int64 ContractId)
{
	FString Reason;
	if (Subsystem != nullptr && Subsystem->GetReader() != nullptr && Subsystem->GetReader()->IsNative())
	{
		// #5403: the native session sends retail's Abandon (0x0316) itself; the server's tracker update removes the row.
		UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
		return SubmitNativeAbandon(ContractId, [Lobby](uint32 Id, uint32 Epoch)
		{
			return Lobby != nullptr && AcLobbyNativeProgression::RequestContractAbandon(*Lobby, Id, Epoch);
		}, FPlatformTime::Seconds());
	}
	if (!CanAbandonContract(ContractId, Reason) || Subsystem == nullptr ||
		Subsystem->GetInputSource() == nullptr ||
		Subsystem->GetInputSource()->GetWriter() == nullptr)
	{
		if (Model != nullptr && !Reason.IsEmpty())
			Model->SetContractOperation(EAcContractOperationStatus::Failed, 0, Reason);
		return false;
	}
	FAcContractActionRequest Request;
	Request.RequestId = ++NextAbandonRequestId;
	if (Request.RequestId == 0u) Request.RequestId = ++NextAbandonRequestId;
	Request.BridgeEpoch = static_cast<uint32>(Model->GetActionBridgeEpoch());
	Request.PlayerEpoch = static_cast<uint32>(Model->GetActionPlayerEpoch());
	Request.PlayerIid = static_cast<uint32>(Model->GetPlayerObjectId());
	Request.ExpectedGeneration = static_cast<uint64>(Model->GetGeneration());
	Request.ContractId = static_cast<uint32>(ContractId);
	uint32 RequestSeq = 0u;
	if (!Subsystem->GetInputSource()->GetWriter()->SubmitContractAbandon(
		Request, RequestSeq))
	{
		Model->SetContractOperation(EAcContractOperationStatus::Failed, 0,
			NSLOCTEXT("MattekarJournal", "AbandonStaleSubmit",
				"Your contracts changed before Abandon went through. Try again.").ToString());
		return false;
	}
	bAbandonPending = true;
	bAbandonOrphanCleanupPending = false;
	PendingAbandonRequestId = Request.RequestId;
	PendingAbandonRequestSeq = RequestSeq;
	PendingAbandonContractId = ContractId;
	const FAcContractValue* Contract = Model->GetContractValues().FindByPredicate(
		[ContractId](const FAcContractValue& Value)
		{
			return Value.ContractId == ContractId;
		});
	Model->SetContractOperation(EAcContractOperationStatus::Pending, ContractId,
		Contract != nullptr
			? FText::Format(NSLOCTEXT("MattekarJournal", "AbandoningNamed", "Abandoning {0}..."),
				FText::FromString(Contract->Name)).ToString()
			: NSLOCTEXT("MattekarJournal", "AbandoningContract", "Abandoning the contract...").ToString());
	return true;
}

// The native Abandon's wait for the server's row removal, as long as the bridge's action timeout.
static constexpr double NativeAbandonSeconds = 10.0;

bool UAcJournalDomain::SubmitNativeAbandon(int64 ContractId, TFunctionRef<bool(uint32, uint32)> Send, double NowSeconds)
{
	FString Reason;
	if (!CanAbandonContract(ContractId, Reason))
	{
		if (Model != nullptr && !Reason.IsEmpty())
			Model->SetContractOperation(EAcContractOperationStatus::Failed, 0, Reason);
		return false;
	}
	const uint32 Epoch = static_cast<uint32>(Model->GetActionBridgeEpoch());
	if (!Send(static_cast<uint32>(ContractId), Epoch))
	{
		Model->SetContractOperation(EAcContractOperationStatus::Failed, ContractId,
			NSLOCTEXT("MattekarJournal", "AbandonFailed", "The contract couldn't be abandoned.").ToString());
		return false;
	}
	// One at a time: a second click before the server removes the row sends nothing.
	NativeAbandonContractId = ContractId;
	NativeAbandonEpoch = Epoch;
	NativeAbandonDeadline = NowSeconds + NativeAbandonSeconds;
	Model->SetContractOperation(EAcContractOperationStatus::Pending, ContractId,
		NSLOCTEXT("MattekarJournal", "AbandoningContract", "Abandoning the contract...").ToString());
	return true;
}

void UAcJournalDomain::ReconcileNativeAbandon(const FAcJournalSnapshotState& Snapshot)
{
	if (NativeAbandonContractId == 0)
	{
		return;
	}
	if (Snapshot.ActionBridgeEpoch != NativeAbandonEpoch)
	{
		ClearNativeAbandon(EAcContractOperationStatus::Indeterminate, AbandonUnknownText());
	}
	else if (!Snapshot.Contracts.ContainsByPredicate([this](const FAcJournalContractState& Row)
		{
			return static_cast<int64>(Row.ContractId) == NativeAbandonContractId;
		}))
	{
		ClearNativeAbandon(EAcContractOperationStatus::Succeeded,
			NSLOCTEXT("MattekarJournal", "AbandonSucceeded", "Contract abandoned.").ToString());
	}
}

void UAcJournalDomain::ExpireNativeAbandon(double NowSeconds)
{
	if (NativeAbandonContractId != 0 && NowSeconds >= NativeAbandonDeadline)
	{
		ClearNativeAbandon(EAcContractOperationStatus::Indeterminate, AbandonUnknownText());
	}
}

void UAcJournalDomain::ClearNativeAbandon(EAcContractOperationStatus Status, const FString& Message)
{
	if (NativeAbandonContractId == 0)
	{
		return;
	}
	NativeAbandonContractId = 0;
	NativeAbandonEpoch = 0u;
	NativeAbandonDeadline = 0.0;
	if (Model != nullptr)
		Model->SetContractOperation(Status, 0, Message);
}

void UAcJournalDomain::FinishAbandon(EAcContractOperationStatus Status,
	const FString& Message, uint32 TerminalState)
{
	if (!bAbandonPending) return;
	FAcBridgeInputWriter* Writer = Subsystem != nullptr &&
		Subsystem->GetInputSource() != nullptr
		? Subsystem->GetInputSource()->GetWriter() : nullptr;
	if (TerminalState != AC_CONTRACT_ACTION_TERMINAL_NONE &&
		(Writer == nullptr || !Writer->AcknowledgeContractActionResult(
			PendingAbandonRequestSeq, PendingAbandonRequestId, TerminalState)))
	{
		return;
	}
	bAbandonPending = false;
	PendingAbandonRequestId = 0u;
	PendingAbandonRequestSeq = 0u;
	PendingAbandonContractId = 0;
	if (Model != nullptr) Model->SetContractOperation(Status, 0, Message);
}

void UAcJournalDomain::OrphanPendingAbandon(const FString& Message)
{
	if (!bAbandonPending) return;
	bAbandonPending = false;
	bAbandonOrphanCleanupPending = true;
	PendingAbandonRequestId = 0u;
	PendingAbandonRequestSeq = 0u;
	PendingAbandonContractId = 0;
	if (Model != nullptr)
		Model->SetContractOperation(EAcContractOperationStatus::Indeterminate, 0, Message);
}

FAcJournalPageValue* UAcJournalDomain::CurrentPage()
{
	return Pages.IsValidIndex(CurrentPageNumber - 1)
		? &Pages[CurrentPageNumber - 1] : nullptr;
}

void UAcJournalDomain::LoadPages(uint32 PlayerIid)
{
	Pages.Reset();
	PageStatus.Reset();
	FString Detail;
	PageStore.Load(PlayerIid, Pages, Detail);
	if (!Detail.IsEmpty())
	{
		UE_LOG(LogAcUi, Warning, TEXT("Journal: %s"), *Detail);
	}
	PageStatus = PageStoreText(PageStore.GetState());
	if (Pages.IsEmpty()) Pages.AddDefaulted();
	for (int32 Index = 0; Index < Pages.Num(); ++Index) Pages[Index].PageNumber = Index + 1;
	CurrentPageNumber = 1;
	PublishPages();
}

void UAcJournalDomain::ClearPages()
{
	Pages.Reset();
	PageStatus.Reset();
	CurrentPageNumber = 1;
	if (Model != nullptr) Model->ClearPages();
}

void UAcJournalDomain::PublishPages()
{
	if (Model == nullptr) return;
	TArray<FAcJournalPageValue> Copy = Pages;
	Model->ReplacePages(LastPlayerIid, MoveTemp(Copy), CurrentPageNumber,
		PageStore.IsWritable(), PageStatus);
}

bool UAcJournalDomain::SavePages()
{
	FString Diagnostic;
	if (!PageStore.Save(Pages, Diagnostic))
	{
		UE_LOG(LogAcUi, Warning, TEXT("Journal: personal journal could not be saved: %s"), *Diagnostic);
		PageStatus = PageNotSavedText();
		PublishPages();
		return false;
	}
	// Saved (a backup copy that was not written is for the log alone).
	if (!Diagnostic.IsEmpty())
	{
		UE_LOG(LogAcUi, Warning, TEXT("Journal: %s"), *Diagnostic);
	}
	PageStatus.Reset();
	return true;
}

bool UAcJournalDomain::UpdateCurrentPage(const FString& Label, const FString& Title,
	const FString& Notes, int32 Days, int32 Hours, int32 Minutes)
{
	FAcJournalPageValue* Page = CurrentPage();
	if (Page == nullptr || !PageStore.IsWritable()) return false;
	TArray<FAcJournalPageValue> Candidate = Pages;
	FAcJournalPageValue& Value = Candidate[CurrentPageNumber - 1];
	Value.Label = FAcJournalPageStore::SanitizeSingleLine(
		Label, FAcJournalPageStore::MaximumLabelBytes);
	Value.Title = FAcJournalPageStore::SanitizeSingleLine(
		Title, FAcJournalPageStore::MaximumTitleBytes);
	Value.Notes = FAcJournalPageStore::TruncateUtf8(
		Notes, FAcJournalPageStore::MaximumNotesBytes);
	Value.Days = FMath::Clamp(Days, 0, 3650);
	Value.Hours = FMath::Clamp(Hours, 0, 23);
	Value.Minutes = FMath::Clamp(Minutes, 0, 59);
	FString Error;
	if (!FAcJournalPageStore::ValidatePages(Candidate, Error))
	{
		UE_LOG(LogAcUi, Warning, TEXT("Journal: %s"), *Error);
		PageStatus = PageNotSavedText();
		PublishPages();
		return false;
	}
	Pages = MoveTemp(Candidate);
	SavePages();
	PublishPages();
	return true;
}

bool UAcJournalDomain::NewPage()
{
	if (!PageStore.IsWritable() || Pages.Num() >= FAcJournalPageStore::MaximumPages) return false;
	FAcJournalPageValue Page;
	Page.PageNumber = Pages.Num() + 1;
	Pages.Add(Page);
	CurrentPageNumber = Pages.Num();
	SavePages();
	PublishPages();
	return true;
}

bool UAcJournalDomain::GoToPage(int32 PageNumber)
{
	if (!Pages.IsValidIndex(PageNumber - 1)) return false;
	CurrentPageNumber = PageNumber;
	PublishPages();
	return true;
}

bool UAcJournalDomain::DeletePage(int32 PageNumber)
{
	if (!PageStore.IsWritable() || !Pages.IsValidIndex(PageNumber - 1)) return false;
	if (!FAcJournalPageStore::DeletePage(Pages, PageNumber)) return false;
	CurrentPageNumber = 1;
	SavePages();
	PublishPages();
	return true;
}

bool UAcJournalDomain::TogglePageTimer()
{
	FAcJournalPageValue* Page = CurrentPage();
	if (Page == nullptr || !PageStore.IsWritable()) return false;
	TArray<FAcJournalPageValue> Candidate = Pages;
	FAcJournalPageValue& Value = Candidate[CurrentPageNumber - 1];
	if (Value.bTimerRunning)
	{
		Value.bTimerRunning = false;
		Value.TimerEndUtc = 0;
	}
	else
	{
		const int64 Duration = static_cast<int64>(Value.Days) * 86400 +
			static_cast<int64>(Value.Hours) * 3600 +
			static_cast<int64>(Value.Minutes) * 60;
		Value.bTimerRunning = true;
		Value.TimerEndUtc = FDateTime::UtcNow().ToUnixTimestamp() + Duration;
	}
	FString Error;
	if (!FAcJournalPageStore::ValidatePages(Candidate, Error))
	{
		UE_LOG(LogAcUi, Warning, TEXT("Journal: %s"), *Error);
		PageStatus = PageNotSavedText();
		PublishPages();
		return false;
	}
	Pages = MoveTemp(Candidate);
	const bool bSaved = SavePages();
	PublishPages();
	return bSaved;
}

bool UAcJournalDomain::RecordPageLocation()
{
	FAcJournalPageValue* Page = CurrentPage();
	if (Page == nullptr || !PageStore.IsWritable() || !bCurrentLocationValid) return false;
	TArray<FAcJournalPageValue> Candidate = Pages;
	FAcJournalPageValue& Value = Candidate[CurrentPageNumber - 1];
	Value.bLocationSet = true;
	Value.EastWest = CurrentEastWest;
	Value.NorthSouth = CurrentNorthSouth;
	FString Error;
	if (!FAcJournalPageStore::ValidatePages(Candidate, Error))
	{
		PageStatus = NSLOCTEXT("MattekarJournal", "LocationOutsideMap",
			"This place is off the map, so it can't be recorded.").ToString();
		PublishPages();
		return false;
	}
	Pages = MoveTemp(Candidate);
	const bool bSaved = SavePages();
	PublishPages();
	return bSaved;
}

bool UAcJournalDomain::ConfigurePageForVerification()
{
	FAcJournalPageValue* Page = CurrentPage();
	if (Page == nullptr) return false;
	if (Page->bTimerRunning && !TogglePageTimer()) return false;
	if (!UpdateCurrentPage(TEXT("test label"), TEXT("test title"),
		TEXT("test notes"), 7, 0, 0)) return false;
	if (!RecordPageLocation()) return false;
	return TogglePageTimer();
}

void UAcJournalDomain::EnsureJournalWidget()
{
	if (JournalWidget != nullptr) return;
	UWorld* World = Subsystem != nullptr ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr) return;
	JournalWidget = CreateWidget<UAcJournalWidget>(World, UAcJournalWidget::StaticClass());
	if (JournalWidget != nullptr)
	{
		JournalWidget->SetJournalDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, JournalWidget);
		JournalWidget->SetJournalOpen(false);
	}
}

void UAcJournalDomain::TeardownJournalWidget()
{
	if (JournalWidget != nullptr)
	{
		JournalWidget->RemoveFromParent();
		JournalWidget->SetJournalDomain(nullptr);
		JournalWidget = nullptr;
	}
}

void UAcJournalDomain::HandleToggleKey()
{
	UAcBridgeInput* Input = Subsystem != nullptr ? Subsystem->GetInputSource() : nullptr;
	if (Input != nullptr && Input->ConsumeActionPressed(TEXT("ui.journal")))
	{
		// Retail's ToggleQuestManagementPanel while Original View hosts retail's UI; else Mattekar's journal.
		if (UAcRetailJournalDomain* Retail = FindHostedRetailJournal(Subsystem))
		{
			Retail->SetOpen(!Retail->IsOpen());
		}
		else
		{
			ToggleJournalWindow();
		}
	}
}
