#include "AcPreWorldDomain.h"

#include "AcInputActionCatalog.h"
#include "AcNativeSessionTypes.h"
#include "AcTeleportGate.h"
#include "AcUiZBands.h"
#include "AcWorldEntryAssets.h"
#include "AcRemasteredSky.h"
#include "AcRetailContracts.h"

#include "AcBridgeInputWriter.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterPreviewStage.h"
#include "AcCharacterSceneDomain.h"
#include "AcCharacterSceneFraming.h"
#include "AcCharacterScreens.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcPreWorldCreationCredits.h"
#include "AcPreWorldNativeCreation.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcPreWorldScreen.h"
#include "AcRetailCreationScreen.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcKeybindPresetPrompt.h"
#include "MattekarSettingsSubsystem.h"
#include "Materials/MaterialInterface.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"

namespace
{
	constexpr double PreWorldOperationTimeoutSeconds = 20.0;
	constexpr double PreWorldEnterTimeoutSeconds = 130.0;
	constexpr double PreWorldDeleteTimeoutSeconds = 45.0;

	uint64 AcNewPreWorldRequestId()
	{
		uint64 Value =
			FPlatformTime::Cycles64() ^
			(static_cast<uint64>(FPlatformProcess::GetCurrentProcessId())
				<< 32);
		return Value != 0u ? Value : 1u;
	}

}

UAcPreWorldDomain::UAcPreWorldDomain()
{
	// A default subobject rather than one made in Initialize: automation tests construct the domain directly and
	// still frame its preview (SetPreviewFraming, GetPreviewDistance).
	PreviewStage = CreateDefaultSubobject<UAcCharacterPreviewStage>(TEXT("PreviewStage"));
	CreationZoom = MakePimpl<FAcCreationZoom>();
}

void UAcPreWorldDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Lobby = Owner.GetDomain<UAcLobbyDomain>();
	Model = NewObject<UAcPreWorldModel>(this);
	Model->OwnerDomain = this;
}

void UAcPreWorldDomain::Deinitialize()
{
	// Exiting the game (packaged or -game, including Alt+F4) must not strand
	// the hidden client at its roster. The bridge remains alive long enough
	// to consume this main-thread shutdown request. Stopping PIE or closing
	// the editor never closes the client (#2080).
	if (const UWorld* World = GetWorld();
		World && (!Lobby || !Lobby->IsNativeBackend()) && ShouldCloseClientOnTeardown(World->WorldType))
	{
		RequestShutdown();
	}
	for (const TFuture<void>& Prewarm : EntryDataPrewarms)
	{
		Prewarm.Wait();
	}
	EntryDataPrewarms.Reset();
	TeardownPreview();
	TeardownRetailRosterScreen();
	TeardownScreen();
	if (Model != nullptr)
	{
		Model->OwnerDomain.Reset();
	}
	Model = nullptr;
	Subsystem = nullptr;
	Lobby = nullptr;
	PendingOperation = FAcPreWorldPendingOperation();
	CreationDraft.Reset();
	NativeCreation.Reset();
	NativeCreationRequestId = 0;
	NativeDeletionRequestId = 0;
	bAwaitingInitialLookSelection = false;
	bCreationDraftAppliedThisTick = false;
	bCancelCreationQueued = false;
	QueuedCreationAction = EAcPreWorldQueuedCreationAction::None;
	PendingAckPublishedSeq = 0u;
	PendingAckRequestSeq = 0u;
	PendingAckRequestId = 0u;
	PendingAckTerminalState = 0u;
	bShutdownAwaitingDisconnect = false;
}

void UAcPreWorldDomain::TickDomain(
	const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	// While the roster is up, load what the first in-world frames would otherwise load synchronously
	// (#8327), ahead of the scenery behind the roster: one still queued at entry blocks the game thread
	// on everything in flight (#9380). Held for the session; a headless run renders none of it.
	if (!Ctx.bInWorld && !WorldEntryAssets.IsRequested() && FApp::CanEverRender())
	{
		WorldEntryAssets.RequestFirst(AcWorldEntryAssets::Gather());
		TFuture<void> Prewarms[] = {AcRetailContracts::PrewarmTable(), UAcRemasteredSky::PrewarmCatalogue()};
		for (TFuture<void>& Prewarm : Prewarms)
		{
			if (Prewarm.IsValid())
			{
				EntryDataPrewarms.Add(MoveTemp(Prewarm));
			}
		}
	}
	ForgetStaleCreationAttributeLocks();
	if (Lobby && Lobby->IsNativeBackend())
	{
		TickNative(Lobby->GetNativeUpdate(), Dt);
		return;
	}
	if (Subsystem == nullptr || Model == nullptr ||
		Subsystem->GetReader() == nullptr)
	{
		return;
	}

	FAcBridgeInputWriter* Writer = Subsystem->GetInputWriter();
	FAcPreWorldOperationResultState Result;
	if (Subsystem->GetReader()->ReadPreWorldOperationResult(
		LastResultSeq, Result))
	{
		ProcessOperationResult(Result);
	}
	// The terminal is acknowledged the tick it is read (a failed write retries next tick), so the mailbox
	// takes the creator's next proposal this tick rather than the next.
	if (Writer != nullptr && PendingAckPublishedSeq != 0u &&
		Writer->AcknowledgePreWorldOperationResult(
			PendingAckPublishedSeq, PendingAckRequestSeq,
			PendingAckRequestId, PendingAckTerminalState))
	{
		PendingAckPublishedSeq = 0u;
		PendingAckRequestSeq = 0u;
		PendingAckRequestId = 0u;
		PendingAckTerminalState = 0u;
	}

	FAcPreWorldSnapshotState Snapshot;
	if (Subsystem->GetReader()->ReadPreWorld(
		LastSnapshotSeq, Snapshot))
	{
		if (Snapshot.bValid && Snapshot.bComplete)
		{
			ApplySnapshot(Snapshot);
		}
		else
		{
			Model->SetTransportState(
				true, EAcPreWorldPresentationMode::Unavailable,
				NSLOCTEXT("MattekarPreWorld", "CharactersUnavailable",
					"Your characters are unavailable right now.").ToString(),
				true);
		}
	}
	// The barber's publications on the same channels (v139, #2903) are UAcBarberDomain's, never the creator's.
	FAcPreWorldCreationCatalogState Catalog;
	if (Subsystem->GetReader()->ReadPreWorldCreationCatalog(
			LastCreationCatalogSeq, Catalog) && !Catalog.bBarber)
	{
		Model->ReplaceCreationCatalog(MoveTemp(Catalog));
	}
	FAcPreWorldCreationStateState CreationState;
	const bool bCreationStateRead = Subsystem->GetReader()->ReadPreWorldCreationState(
		LastCreationStateSeq, CreationState) && !CreationState.bBarber;
	if (bCreationStateRead)
	{
		if (TimedEchoSubmittedSeconds > 0.0)
		{
			UE_LOG(LogAcBridge, Verbose, TEXT("PreWorld timing: echo %llu read %.1f ms (%llu frames) after submit"),
				static_cast<unsigned long long>(CreationState.StateGeneration),
				(FPlatformTime::Seconds() - TimedEchoSubmittedSeconds) * 1000.0,
				static_cast<unsigned long long>(GFrameCounter - TimedEchoSubmittedFrame));
			TimedEchoSubmittedSeconds = 0.0;
		}
		Model->ReplaceCreationState(MoveTemp(CreationState));
	}

	if (PendingOperation.bActive &&
		FPlatformTime::Seconds() >=
			PendingOperation.DeadlineSeconds)
	{
		if (PendingOperation.Operation == AC_PREWORLD_OPERATION_APPLY_PROPOSAL)
		{
			CreationDraft.OnRefused();
			DropQueuedCreateOnRefusal();
		}
		PendingOperation = FAcPreWorldPendingOperation();
		Model->SetOperationState(
			EAcPreWorldOperationStatus::Indeterminate,
			TEXT("The client did not confirm the operation. It was not retried."));
	}

	// The draft follows the echo read this tick: the answer to its proposal rebases it, as does any other
	// new echo while nothing is in flight; then the next coalesced proposal goes at once.
	if (bCreationDraftAppliedThisTick)
	{
		bCreationDraftAppliedThisTick = false;
		CreationDraft.OnApplied(Model->GetCreationState().Echo);
		Model->OnPreWorldChanged.Broadcast();
	}
	else if (bCreationStateRead && !CreationDraft.IsSettled())
	{
		CreationDraft.OnEcho(Model->GetCreationState().Echo);
		Model->OnPreWorldChanged.Broadcast();
	}
	// The queued Cancel goes once the choice ahead of it has answered and that terminal is acknowledged; a
	// refused submission stays queued for a few ticks (the writer refuses until the bridge takes the
	// acknowledgement), and is dropped if the creator closed meanwhile.
	// Steps kept behind a heritage, gender or profession edit apply once its refit is the echo.
	if (Model->HasCreationCatalog() && Model->HasCreationState() &&
		CreationDraft.ReplayQueued(Model->GetCreationCatalog(), Model->GetCreationState()))
	{
		Model->OnPreWorldChanged.Broadcast();
	}
	if (bCancelCreationQueued && !PendingOperation.bActive && PendingAckPublishedSeq == 0u)
	{
		bCancelCreationQueued = false;
		if (RequestCancelCreation())
		{
			QueuedCancelSubmitFailures = 0;
		}
		else if (Model->GetMode() == EAcPreWorldPresentationMode::Creating &&
			++QueuedCancelSubmitFailures < MaxCreationDraftSubmitFailures)
		{
			bCancelCreationQueued = true;
		}
		else
		{
			QueuedCancelSubmitFailures = 0;
		}
	}
	// The writer refuses a new operation until the last terminal is acknowledged, so the pump waits for the
	// acknowledgement rather than spend its retry budget on a known wait.
	if (PendingAckPublishedSeq == 0u)
	{
		PumpCreationDraft(true);
		// A Randomize or Create asked while the draft settled goes once it has (#2248).
		PumpQueuedCreationAction();
	}

	if (Model->GetMode() == EAcPreWorldPresentationMode::Creating &&
		Model->HasCreationCatalog() &&
		Model->HasCreationState())
	{
		UpdatePreview(Dt);
	}
	else
	{
		TeardownPreview();
	}

	// While pre-world Original View is entering or presenting, hide the Mattekar roster screen so
	// its opaque panel (ZOrder 10000, above the Original View surface) does not cover the client
	// frame -- and, crucially, so its interactive controls (Enter, Delete) cannot receive a stray
	// click behind the overlay. This spans the whole active window, not just the presenting cut:
	// this domain ticks before the legacy view domain, so gating on Original alone would leave the
	// roster live and clickable for the tick the legacy domain flips WaitingForFreshFrame -> Original.
	// Any non-Remastered legacy mode means Original View owns the screen; rebuilt on exit.
	const UAcLegacyViewDomain* const Legacy = Subsystem->GetDomain<UAcLegacyViewDomain>();
	const bool bOriginalViewActive =
		Legacy != nullptr && Legacy->GetMode() != EAcLegacyViewMode::Remastered;
	// This session latch is deliberately retained from the preceding in-world tick. It
	// suppresses the roster even when this frame is the first evidence of a missed logout
	// arc. The gate ticks later and retains its final portal frame until our next tick.
	const UAcTeleportGate* Portal = Subsystem->GetDomain<UAcTeleportGate>();
	const bool bLogoutPending = Portal && Portal->IsPreWorldPresentationPending();
	if (Ctx.bInWorld ||
		Model->GetMode() == EAcPreWorldPresentationMode::InWorld ||
		bOriginalViewActive || bLogoutPending)
	{
		TeardownScreen();
	}
	else if (Model->IsConnected())
	{
		EnsureScreen();
	}
}

void UAcPreWorldDomain::OnBridgeLost()
{
	if (Lobby && Lobby->IsNativeBackend())
	{
		return;
	}
	if (Subsystem != nullptr && Subsystem->GetReader() != nullptr &&
		Subsystem->GetReader()->IsConnected())
	{
		return;
	}
	const bool bShutdown =
		bShutdownAwaitingDisconnect ||
		(PendingOperation.bActive &&
		 PendingOperation.Operation ==
			AC_PREWORLD_OPERATION_SHUTDOWN);
	if (PendingOperation.bActive && !bShutdown && Model != nullptr)
	{
		Model->SetOperationState(
			EAcPreWorldOperationStatus::Indeterminate,
			TEXT("The client disconnected. The operation was not retried."));
	}
	PendingOperation = FAcPreWorldPendingOperation();
	CreationDraft.Reset();
	bCreationDraftAppliedThisTick = false;
	bCancelCreationQueued = false;
	QueuedCreationAction = EAcPreWorldQueuedCreationAction::None;
	bShutdownAwaitingDisconnect = false;
	PresentedBridgeEpoch = 0u;
	TeardownPreview();
	if (Model != nullptr)
	{
		Model->SetTransportState(
			false, EAcPreWorldPresentationMode::Disconnected,
			NSLOCTEXT("MattekarPreWorld", "Reconnecting", "Reconnecting to the game...").ToString(), true);
	}
	if (!bShutdown && Lobby && Lobby->IsLobbyMode())
	{
		// ADR 0054: the client went (the server list, a disconnect, a crash); the lobby shows instead.
		TeardownScreen();
		return;
	}
	if (bShutdown)
	{
		UGameInstance* GameInstance = GetWorld() != nullptr
			? GetWorld()->GetGameInstance() : nullptr;
		UMattekarSettingsSubsystem* Settings = GameInstance != nullptr
			? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
		if (Settings != nullptr)
		{
			Settings->CompleteGracefulClientShutdown();
		}
		else
		{
			FPlatformMisc::RequestExit(false);
		}
	}
}

void UAcPreWorldDomain::ApplySnapshot(
	const FAcPreWorldSnapshotState& Snapshot)
{
	if (PresentedBridgeEpoch != 0u &&
		PresentedBridgeEpoch != Snapshot.BridgeEpoch &&
		PendingOperation.bActive)
	{
		Model->SetOperationState(
			EAcPreWorldOperationStatus::Indeterminate,
			TEXT("The client restarted. The operation was not retried."));
		PendingOperation = FAcPreWorldPendingOperation();
	}
	if (PresentedBridgeEpoch != Snapshot.BridgeEpoch)
	{
		CreationDraft.Reset();
		bCancelCreationQueued = false;
		QueuedCreationAction = EAcPreWorldQueuedCreationAction::None;
	}
	PresentedBridgeEpoch = Snapshot.BridgeEpoch;
	if (Snapshot.Mode != AC_PREWORLD_MODE_CREATING &&
		Model->GetMode() ==
			EAcPreWorldPresentationMode::Creating)
	{
		Model->ClearCreationDraft();
		CreationDraft.Reset();
		bCancelCreationQueued = false;
		QueuedCreationAction = EAcPreWorldQueuedCreationAction::None;
	}

	TArray<FAcPreWorldIdentityValue> Values;
	Values.Reserve(Snapshot.Identities.Num());
	for (const FAcPreWorldIdentityState& Identity : Snapshot.Identities)
	{
		FAcPreWorldIdentityValue Value;
		Value.Gid = static_cast<int64>(Identity.Gid);
		Value.RawName = Identity.RawName;
		Value.DisplayName =
			(Identity.Flags &
			 AC_PREWORLD_IDENTITY_DISPLAY_NAME_VALID) != 0u
			? Identity.DisplayName : Identity.RawName;
		Value.RosterOrder =
			static_cast<int32>(Identity.RosterOrder);
		Value.NativeSlot = Identity.NativeSlot == UINT32_MAX
			? -1 : static_cast<int32>(Identity.NativeSlot);
		Value.GreyedSeconds =
			static_cast<int32>(Identity.GreyedSeconds);
		Value.bEnterEligible =
			(Identity.Flags &
			 AC_PREWORLD_IDENTITY_ENTER_ELIGIBLE) != 0u;
		Value.bDeleteEligible =
			(Identity.Flags &
			 AC_PREWORLD_IDENTITY_DELETE_ELIGIBLE) != 0u;
		Value.bSoftDeleted =
			(Identity.Flags &
			 AC_PREWORLD_IDENTITY_SOFT_DELETED) != 0u;
		Value.bDeletedSet =
			(Identity.Flags &
			 AC_PREWORLD_IDENTITY_DELETED_SET) != 0u;
		Values.Add(MoveTemp(Value));
	}
	Model->ReplaceSnapshot(
		Snapshot.BridgeEpoch, Snapshot.Generation,
		Snapshot.Mode, Snapshot.Availability,
		Snapshot.SelectedGid, Snapshot.AllowedCharacters,
		Snapshot.bStale, MoveTemp(Values));

	if (PendingOperation.bActive &&
		PendingOperation.Operation ==
			AC_PREWORLD_OPERATION_SELECT &&
		Snapshot.SelectedGid == PendingOperation.TargetGid &&
		Snapshot.Generation >= PendingOperation.SubmittedGeneration)
	{
		Model->SetOperationState(
			EAcPreWorldOperationStatus::Succeeded,
			TEXT("Character selected."));
	}
}

void UAcPreWorldDomain::ProcessOperationResult(
	const FAcPreWorldOperationResultState& Result)
{
	const bool bMatchesPending =
		PendingOperation.bActive &&
		PendingOperation.RequestSeq == Result.RequestSeq &&
		PendingOperation.RequestId == Result.RequestId &&
		PendingOperation.Operation == Result.Operation &&
		PendingOperation.TargetGid == Result.TargetGid;
	const FString Message = ResultMessage(
		Result.TerminalState, Result.ErrorCode, Result.Operation);
	EAcPreWorldOperationStatus Status =
		EAcPreWorldOperationStatus::Indeterminate;
	switch (Result.TerminalState)
	{
	case AC_PREWORLD_TERMINAL_SUCCEEDED:
		Status = EAcPreWorldOperationStatus::Succeeded;
		break;
	case AC_PREWORLD_TERMINAL_REJECTED:
	case AC_PREWORLD_TERMINAL_INVALID_REQUEST:
		Status = EAcPreWorldOperationStatus::Rejected;
		break;
	case AC_PREWORLD_TERMINAL_UNAVAILABLE:
		Status = EAcPreWorldOperationStatus::Unavailable;
		break;
	case AC_PREWORLD_TERMINAL_CANCELLED_BEFORE_DISPATCH:
		Status = EAcPreWorldOperationStatus::Cancelled;
		break;
	default:
		Status = EAcPreWorldOperationStatus::Indeterminate;
		break;
	}
	FString PresentedMessage = Message;
	bShutdownAwaitingDisconnect =
		bMatchesPending &&
		Result.Operation == AC_PREWORLD_OPERATION_SHUTDOWN &&
		Result.TerminalState == AC_PREWORLD_TERMINAL_SUCCEEDED;
	if (!bMatchesPending &&
		Status == EAcPreWorldOperationStatus::Succeeded)
	{
		PresentedMessage =
			NSLOCTEXT("MattekarPreWorld", "EarlierRequestCompleted",
				"Your earlier request completed.").ToString();
	}
	if (bMatchesPending)
	{
		UE_LOG(LogAcBridge, Verbose, TEXT("PreWorld timing: operation %u terminal %u read %.1f ms (%llu frames) after submit"),
			Result.Operation, Result.TerminalState,
			(FPlatformTime::Seconds() - PendingOperation.SubmittedSeconds) * 1000.0,
			static_cast<unsigned long long>(GFrameCounter - PendingOperation.SubmittedFrame));
		TimedEchoSubmittedSeconds = PendingOperation.SubmittedSeconds;
		TimedEchoSubmittedFrame = PendingOperation.SubmittedFrame;
	}
	if (bMatchesPending &&
		Result.Operation == AC_PREWORLD_OPERATION_CANCEL_CREATE &&
		Result.TerminalState == AC_PREWORLD_TERMINAL_SUCCEEDED)
	{
		Model->ClearCreationDraft();
		CreationDraft.Reset();
	}
	if (bMatchesPending && Result.Operation == AC_PREWORLD_OPERATION_APPLY_PROPOSAL)
	{
		if (Status == EAcPreWorldOperationStatus::Succeeded)
		{
			// The draft already shows the choice: an accepted proposal is quiet, and the draft is rebased
			// onto this tick's echo. Anything else snaps back to the echo and says why.
			bCreationDraftAppliedThisTick = true;
			Status = EAcPreWorldOperationStatus::Idle;
			PresentedMessage.Reset();
		}
		else
		{
			CreationDraft.OnRefused();
			DropQueuedCreateOnRefusal();
		}
	}
	PendingOperation = FAcPreWorldPendingOperation();
	Model->SetOperationState(Status, PresentedMessage, Result.Operation == AC_PREWORLD_OPERATION_SUBMIT_CREATE ||
		Result.Operation == AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES);
	PendingAckPublishedSeq = Result.PublishedSeq;
	PendingAckRequestSeq = Result.RequestSeq;
	PendingAckRequestId = Result.RequestId;
	PendingAckTerminalState = Result.TerminalState;
}

bool UAcPreWorldDomain::RequestSelect(uint32 Gid)
{
	if (Model == nullptr || !Model->IsValid() ||
		Model->IsStale() ||
		Model->GetMode() !=
			EAcPreWorldPresentationMode::CharacterList)
	{
		return false;
	}
	FAcPreWorldIdentityValue Identity;
	if (!Model->FindIdentity(static_cast<int64>(Gid), Identity) ||
		(!Identity.bEnterEligible && !Identity.bRestoreEligible))
	{
		return false;
	}
	if (Lobby && Lobby->IsNativeBackend())
	{
		const FAcNativeSessionUpdate* Update = Lobby->GetNativeUpdate();
		if (!Update || Update->Phase != EAcNativeSessionPhase::CharacterList ||
			Model->GetOperationStatus() == EAcPreWorldOperationStatus::Pending)
		{
			return false;
		}
		bAwaitingInitialLookSelection = false;
		ApplyNativeRoster(*Update, Gid);
		return true;
	}
	return SubmitOperation(AC_PREWORLD_OPERATION_SELECT, Gid);
}

bool UAcPreWorldDomain::RequestEnter()
{
	if (Model == nullptr || !Model->IsValid() ||
		Model->IsStale() ||
		Model->GetMode() !=
			EAcPreWorldPresentationMode::CharacterList ||
		Model->GetSelectedGid() <= 0 ||
		Model->GetSelectedGid() > MAX_uint32)
	{
		return false;
	}
	FAcPreWorldIdentityValue Identity;
	if (!Model->FindIdentity(Model->GetSelectedGid(), Identity) ||
		!Identity.bEnterEligible)
	{
		return false;
	}
	if (Lobby && Lobby->IsNativeBackend())
	{
		const bool bAccepted = Lobby->RequestNativeEnter(static_cast<uint32>(Model->GetSelectedGid()));
		if (bAccepted)
		{
			Model->SetOperationState(EAcPreWorldOperationStatus::Pending, TEXT("Entering the world..."));
		}
		return bAccepted;
	}
	return SubmitOperation(
		AC_PREWORLD_OPERATION_ENTER,
		static_cast<uint32>(Model->GetSelectedGid()));
}

bool UAcPreWorldDomain::RequestDelete(
	uint32 Gid, const FString& ConfirmedName,
	uint32 ExpectedBridgeEpoch,
	uint64 ExpectedGeneration)
{
	if (Model == nullptr || !Model->IsValid() ||
		Model->IsStale() ||
		Model->GetMode() !=
			EAcPreWorldPresentationMode::CharacterList ||
		!Model->CanDelete() ||
		Model->GetBridgeEpoch() != ExpectedBridgeEpoch ||
		Model->GetGeneration() < 0 ||
		static_cast<uint64>(Model->GetGeneration()) !=
			ExpectedGeneration)
	{
		return false;
	}
	FAcPreWorldIdentityValue Identity;
	if (!Model->FindIdentity(static_cast<int64>(Gid), Identity) ||
		!Identity.bDeleteEligible ||
		Identity.bSoftDeleted || Identity.bDeletedSet ||
		Identity.GreyedSeconds != 0 ||
		!Identity.DisplayName.Equals(ConfirmedName, ESearchCase::CaseSensitive))
	{
		Model->SetOperationState(
			EAcPreWorldOperationStatus::Rejected,
			TEXT("The character name or roster changed. Review the roster and type the current name again."));
		return false;
	}
	return SubmitOperation(
		AC_PREWORLD_OPERATION_DELETE, Gid, nullptr,
		&ConfirmedName);
}

bool UAcPreWorldDomain::ShouldCloseClientOnTeardown(
	const EWorldType::Type WorldType) const
{
	// Only a Game world is the player's own session; mirrors the Game-only
	// window-close guard in UMattekarSettingsSubsystem.
	if (WorldType != EWorldType::Game || !Model || !Model->IsConnected() ||
		!Model->IsValid() || PendingOperation.bActive)
	{
		return false;
	}
	const EAcPreWorldPresentationMode Mode = Model->GetMode();
	return Mode == EAcPreWorldPresentationMode::CharacterList ||
		Mode == EAcPreWorldPresentationMode::Creating;
}

bool UAcPreWorldDomain::RequestShutdown()
{
	if (Lobby && Lobby->IsNativeBackend())
	{
		Lobby->RequestQuit();
		return true;
	}
	const EAcPreWorldPresentationMode Mode =
		Model != nullptr ? Model->GetMode() :
			EAcPreWorldPresentationMode::Disconnected;
	if (Model == nullptr || !Model->IsValid() ||
		Model->IsStale() ||
		(Mode != EAcPreWorldPresentationMode::CharacterList &&
		 Mode != EAcPreWorldPresentationMode::Creating))
	{
		return false;
	}
	return SubmitOperation(
		AC_PREWORLD_OPERATION_SHUTDOWN, 0u);
}

bool UAcPreWorldDomain::IsServerListOffered() const
{
	return Lobby && Lobby->IsLobbyMode();
}

bool UAcPreWorldDomain::RequestServerList()
{
	return IsServerListOffered() && Lobby->RequestCloseClient();
}

bool UAcPreWorldDomain::IsLoadDecalOffered() const
{
	return Lobby && Lobby->IsNativeBackend() && Lobby->IsDecalInstalled();
}

bool UAcPreWorldDomain::IsLoadDecalChosen() const
{
	return Lobby && Lobby->IsLoadDecalChosen();
}

bool UAcPreWorldDomain::SetLoadDecal(bool bLoad)
{
	return IsLoadDecalOffered() && Lobby->SetLoadDecal(bLoad);
}

bool UAcPreWorldDomain::IsLoadRynthCoreOffered() const
{
	return Lobby && Lobby->IsNativeBackend() && UAcLobbyDomain::IsLoadRynthCoreOffered();
}

bool UAcPreWorldDomain::IsLoadRynthCoreChosen() const
{
	return Lobby && Lobby->IsLoadRynthCoreChosen();
}

bool UAcPreWorldDomain::SetLoadRynthCore(bool bLoad)
{
	return IsLoadRynthCoreOffered() && Lobby->SetLoadRynthCore(bLoad);
}

bool UAcPreWorldDomain::RequestBeginCreation()
{
	if (Model == nullptr || !Model->IsValid() ||
		Model->IsStale() ||
		Model->GetMode() !=
			EAcPreWorldPresentationMode::CharacterList ||
		!Model->CanCreate())
	{
		return false;
	}
	return SubmitOperation(
		AC_PREWORLD_OPERATION_BEGIN_CREATE, 0u);
}

bool UAcPreWorldDomain::RequestApplyCreation(
	const AcPreWorldCreationProposal& Proposal)
{
	if (Model == nullptr || !Model->IsValid() ||
		Model->IsStale() ||
		Model->GetMode() != EAcPreWorldPresentationMode::Creating ||
		!Model->HasCreationCatalog() ||
		!Model->HasCreationState() ||
		!CanEditCreationDraft())
	{
		return false;
	}
	if (CreationDraft.Propose(Model->GetCreationCatalog(), Model->GetCreationState(), Proposal) !=
		EAcPreWorldDraftEdit::Applied)
	{
		return false;
	}
	Model->OnPreWorldChanged.Broadcast();
	PumpCreationDraft(false);
	return true;
}

bool UAcPreWorldDomain::CanEditCreationNow() const
{
	return Model != nullptr && Model->IsValid() && !Model->IsStale() &&
		Model->GetMode() == EAcPreWorldPresentationMode::Creating && Model->HasCreationCatalog() &&
		Model->HasCreationState() && CanEditCreationDraft();
}

bool UAcPreWorldDomain::FinishCreationEdit(EAcPreWorldDraftEdit Edit)
{
	if (Edit == EAcPreWorldDraftEdit::Unaffordable)
	{
		Model->SetOperationState(EAcPreWorldOperationStatus::Rejected,
			NSLOCTEXT("MattekarPreWorld", "NotEnoughCredits", "You do not have enough credits for that.").ToString());
	}
	if (Edit == EAcPreWorldDraftEdit::Queued)
	{
		// Kept behind the settling heritage, gender or profession edit; applied when its refit arrives.
		return true;
	}
	if (Edit != EAcPreWorldDraftEdit::Applied)
	{
		return false;
	}
	// The draft shows the choice now; the proposal goes now if the mailbox is free, else when it is.
	Model->OnPreWorldChanged.Broadcast();
	PumpCreationDraft(false);
	return true;
}

bool UAcPreWorldDomain::StepCreation(EAcPreWorldCreationField Field, int32 Index, int32 Direction)
{
	if (!CanEditCreationNow())
	{
		return false;
	}
	return FinishCreationEdit(
		CreationDraft.Step(Model->GetCreationCatalog(), Model->GetCreationState(), Field, Index, Direction));
}

bool UAcPreWorldDomain::ChooseCreation(EAcPreWorldCreationField Field, int32 Value)
{
	if (!CanEditCreationNow())
	{
		return false;
	}
	return FinishCreationEdit(
		CreationDraft.Choose(Model->GetCreationCatalog(), Model->GetCreationState(), Field, Value));
}

bool UAcPreWorldDomain::ChooseCreationShade(EAcPreWorldCreationField Field, float Shade)
{
	if (!CanEditCreationNow())
	{
		return false;
	}
	return FinishCreationEdit(
		CreationDraft.ChooseShade(Model->GetCreationCatalog(), Model->GetCreationState(), Field, Shade));
}

bool UAcPreWorldDomain::CanStepCreation(EAcPreWorldCreationField Field, int32 Index, int32 Direction) const
{
	if (!Model || !Model->HasCreationCatalog() || !Model->HasCreationState() || Model->IsStale() ||
		!CanEditCreationDraft())
	{
		return false;
	}
	// Busy is a step behind a settling identity edit: the draft keeps it (Queued), so it is available.
	const EAcPreWorldDraftEdit Edit =
		CreationDraft.CanStep(Model->GetCreationCatalog(), Model->GetCreationState(), Field, Index, Direction);
	return Edit == EAcPreWorldDraftEdit::Applied || Edit == EAcPreWorldDraftEdit::Busy;
}

bool UAcPreWorldDomain::CanEditCreationDraft() const
{
	// The draft coalesces behind its own proposal in flight, never behind another operation (Randomize,
	// Create, a queued Cancel): an edit then would be sent after that operation had changed the creator.
	return Model != nullptr && Model->GetOperationStatus() != EAcPreWorldOperationStatus::Pending &&
		!bCancelCreationQueued && QueuedCreationAction == EAcPreWorldQueuedCreationAction::None &&
		(!PendingOperation.bActive || PendingOperation.Operation == AC_PREWORLD_OPERATION_APPLY_PROPOSAL);
}

const AcPreWorldCreationProposal& UAcPreWorldDomain::GetPresentedCreation() const
{
	static const AcPreWorldCreationProposal Empty{};
	return Model != nullptr ? CreationDraft.Present(Model->GetCreationState().Echo) : Empty;
}

bool UAcPreWorldDomain::IsCreationIdentityPending() const
{
	return Model != nullptr && CreationDraft.IsIdentityPending(Model->GetCreationState().Echo);
}

int32 UAcPreWorldDomain::GetPresentedRemainingAttributeCredits() const
{
	return Model != nullptr ? AcPreWorldCreationCredits::PredictedRemainingAttributeCredits(
		Model->GetCreationState(), GetPresentedCreation()) : 0;
}

int32 UAcPreWorldDomain::GetPresentedRemainingSkillCredits() const
{
	return Model != nullptr ? AcPreWorldCreationCredits::PredictedRemainingSkillCredits(
		Model->GetCreationCatalog(), Model->GetCreationState(), GetPresentedCreation()) : 0;
}

void UAcPreWorldDomain::PumpCreationDraft(bool bSnapBackOnFailure)
{
	if (Model == nullptr || PendingOperation.bActive ||
		Model->GetMode() != EAcPreWorldPresentationMode::Creating ||
		!Model->HasCreationCatalog() || !Model->HasCreationState() || Model->IsStale())
	{
		return;
	}
	const AcPreWorldCreationProposal Echo = Model->GetCreationState().Echo;
	const TOptional<AcPreWorldCreationProposal> Due = CreationDraft.TakeDue(Echo);
	if (!Due.IsSet())
	{
		return;
	}
	if (SubmitOperation(AC_PREWORLD_OPERATION_APPLY_PROPOSAL, 0u, &Due.GetValue()))
	{
		CreationDraft.MarkSent(Due.GetValue(), Echo);
		CreationDraftSubmitFailures = 0;
		if (NativeCreation && bCreationDraftAppliedThisTick)
		{
			bCreationDraftAppliedThisTick = false;
			PublishNativeCreation(/*bAcknowledgeProposal=*/true);
		}
	}
	else if (bSnapBackOnFailure && ++CreationDraftSubmitFailures >= MaxCreationDraftSubmitFailures)
	{
		// The writer refuses while the bridge holds the input lock or has not yet taken the last
		// acknowledgement, so a tick's refusal is retried; one that persists is the request itself: show the
		// echo and say so rather than retry forever.
		CreationDraftSubmitFailures = 0;
		CreationDraft.OnRefused();
		DropQueuedCreateOnRefusal();
		Model->SetOperationState(
			EAcPreWorldOperationStatus::Unavailable,
			TEXT("The request was rejected locally or the client state changed before submission."));
		Model->OnPreWorldChanged.Broadcast();
	}
}

bool UAcPreWorldDomain::RequestCancelCreation(bool bKeepDraft)
{
	bKeepNativeCreation = bKeepDraft;
	// Cancel is the recovery escape from an already-open native creator. It
	// remains available when a malformed catalog/state disables every action
	// that reads or submits that draft.
	if (Model == nullptr || !Model->IsValid() ||
		Model->IsStale() ||
		Model->GetMode() != EAcPreWorldPresentationMode::Creating)
	{
		return false;
	}
	if (bKeepDraft && NativeCreation && Model->HasCreationState())
	{
		if (bCreationDraftAppliedThisTick)
		{
			bCreationDraftAppliedThisTick = false;
			PublishNativeCreation(/*bAcknowledgeProposal=*/true);
		}
		// Flush unapplied native draft edits (and queued steps behind an identity edit) into NativeCreation before
		// CreationDraft.Reset() discards them so LeaveNativeCreation keeps what the player saw.
		for (int32 Pass = 0; Pass < 4; ++Pass)
		{
			const AcPreWorldCreationProposal Echo = Model->GetCreationState().Echo;
			TOptional<AcPreWorldCreationProposal> Due = CreationDraft.TakeDue(Echo);
			if (!Due.IsSet())
			{
				if (!CreationDraft.ReplayQueued(Model->GetCreationCatalog(), Model->GetCreationState()))
				{
					break;
				}
				Due = CreationDraft.TakeDue(Model->GetCreationState().Echo);
				if (!Due.IsSet())
				{
					break;
				}
			}
			const bool bChooseProfession = Due->template_index != Echo.template_index;
			if (!NativeCreation->Apply(*Due, bChooseProfession, AcCharacterScreens::IsEnabled()))
			{
				break;
			}
			CreationDraft.MarkSent(*Due, Echo);
			PublishNativeCreation(/*bAcknowledgeProposal=*/true);
		}
	}
	CreationDraft.Reset();
	// Cancel wins over a Randomize or Create still waiting for the draft.
	QueuedCreationAction = EAcPreWorldQueuedCreationAction::None;
	if (PendingOperation.bActive &&
		PendingOperation.Operation == AC_PREWORLD_OPERATION_APPLY_PROPOSAL)
	{
		// A draft proposal is in flight: the draft is discarded now and Cancel goes when it answers. A new
		// queue starts its own retry count.
		bCancelCreationQueued = true;
		QueuedCancelSubmitFailures = 0;
		Model->OnPreWorldChanged.Broadcast();
		return true;
	}
	return SubmitOperation(
		AC_PREWORLD_OPERATION_CANCEL_CREATE, 0u);
}

bool UAcPreWorldDomain::SubmitOperation(
	uint32 Operation, uint32 TargetGid,
	const AcPreWorldCreationProposal* Proposal,
	const FString* DeletionConfirmedName)
{
	if (Lobby && Lobby->IsNativeBackend())
	{
		if (Operation == AC_PREWORLD_OPERATION_DELETE && DeletionConfirmedName)
		{
			return SubmitNativeDeletion(TargetGid, *DeletionConfirmedName);
		}
		return SubmitNativeCreationOperation(Operation, Proposal);
	}
	if ((Subsystem == nullptr && !TestOperationSender) || Model == nullptr ||
		PendingOperation.bActive)
	{
		return false;
	}
	FAcBridgeInputWriter* Writer = Subsystem != nullptr ? Subsystem->GetInputWriter() : nullptr;
	if (Writer == nullptr && !TestOperationSender)
	{
		return false;
	}
	FAcPreWorldOperationRequest Request;
	Request.RequestId = AcNewPreWorldRequestId();
	Request.BridgeEpoch = Model->BridgeEpoch;
	Request.ExpectedGeneration =
		static_cast<uint64>(Model->Generation);
	Request.Operation = Operation;
	Request.TargetGid = TargetGid;
	if (Proposal != nullptr)
	{
		Request.bHasCreationProposal = true;
		Request.CreationProposal = *Proposal;
	}
	if (DeletionConfirmedName != nullptr)
	{
		Request.DeletionConfirmedName =
			*DeletionConfirmedName;
	}
	uint32 RequestSeq = 0u;
	const bool bSubmitted = TestOperationSender ? TestOperationSender(Operation)
		: Writer->SubmitPreWorldOperation(Request, RequestSeq);
	if (!bSubmitted)
	{
		// The draft's pump retries a refused proposal for a few ticks and reports it itself.
		if (Operation != AC_PREWORLD_OPERATION_APPLY_PROPOSAL)
		{
			Model->SetOperationState(
				EAcPreWorldOperationStatus::Unavailable,
				TEXT("The request was rejected locally or the client state changed before submission."));
		}
		return false;
	}
	PendingOperation.bActive = true;
	PendingOperation.RequestId = Request.RequestId;
	PendingOperation.RequestSeq = RequestSeq;
	PendingOperation.BridgeEpoch = Request.BridgeEpoch;
	PendingOperation.SubmittedGeneration =
		Request.ExpectedGeneration;
	PendingOperation.Operation = Operation;
	PendingOperation.TargetGid = TargetGid;
	PendingOperation.SubmittedSeconds = FPlatformTime::Seconds();
	PendingOperation.SubmittedFrame = GFrameCounter;
	PendingOperation.DeadlineSeconds =
		FPlatformTime::Seconds() +
		(Operation == AC_PREWORLD_OPERATION_ENTER ||
		 Operation == AC_PREWORLD_OPERATION_SUBMIT_CREATE ||
		 Operation ==
			AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES
			? PreWorldEnterTimeoutSeconds
			: Operation == AC_PREWORLD_OPERATION_DELETE
				? PreWorldDeleteTimeoutSeconds
			: PreWorldOperationTimeoutSeconds);
	FString PendingMessage;
	if (Operation == AC_PREWORLD_OPERATION_ENTER)
	{
		PendingMessage = TEXT("Entering the world...");
	}
	else if (Operation == AC_PREWORLD_OPERATION_SHUTDOWN)
	{
		PendingMessage = TEXT("Closing the game client...");
	}
	else if (Operation == AC_PREWORLD_OPERATION_SELECT)
	{
		PendingMessage = TEXT("Selecting character...");
	}
	else if (Operation == AC_PREWORLD_OPERATION_BEGIN_CREATE)
	{
		PendingMessage = TEXT("Opening character creation...");
	}
	else if (Operation == AC_PREWORLD_OPERATION_RANDOMIZE)
	{
		PendingMessage = NSLOCTEXT("MattekarPreWorld", "Randomizing",
			"Randomizing...").ToString();
	}
	else if (Operation == AC_PREWORLD_OPERATION_SUBMIT_CREATE ||
			 Operation ==
				AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES)
	{
		PendingMessage =
			NSLOCTEXT("MattekarPreWorld", "CreatingCharacter",
				"Creating your character...").ToString();
	}
	else if (Operation == AC_PREWORLD_OPERATION_CANCEL_CREATE)
	{
		PendingMessage = TEXT("Discarding the character draft...");
	}
	else if (Operation == AC_PREWORLD_OPERATION_DELETE)
	{
		PendingMessage =
			NSLOCTEXT("MattekarPreWorld", "DeletingCharacter",
				"Deleting the character...").ToString();
	}
	if (Operation != AC_PREWORLD_OPERATION_APPLY_PROPOSAL)
	{
		// A creator proposal is the optimistic draft's (ADR 0020): its choice already shows, so the
		// controls stay live rather than wait on a pending state.
		Model->SetOperationState(
			EAcPreWorldOperationStatus::Pending,
			PendingMessage);
	}
	return true;
}

FString UAcPreWorldDomain::ResultMessage(
	uint32 TerminalState, uint32 ErrorCode,
	uint32 Operation) const
{
	if (TerminalState == AC_PREWORLD_TERMINAL_SUCCEEDED)
	{
		if (Operation == AC_PREWORLD_OPERATION_ENTER)
		{
			return TEXT("World entry confirmed.");
		}
		if (Operation == AC_PREWORLD_OPERATION_SHUTDOWN)
		{
			return TEXT("Close request accepted.");
		}
		if (Operation == AC_PREWORLD_OPERATION_BEGIN_CREATE)
		{
			return TEXT("Character creation is ready.");
		}
		if (Operation == AC_PREWORLD_OPERATION_APPLY_PROPOSAL)
		{
			return NSLOCTEXT("MattekarPreWorld", "ChoicesUpdated",
				"Your choices are updated.").ToString();
		}
		if (Operation == AC_PREWORLD_OPERATION_RANDOMIZE)
		{
			return NSLOCTEXT("MattekarPreWorld", "ChoicesRandomized",
				"New choices are ready.").ToString();
		}
		if (Operation == AC_PREWORLD_OPERATION_SUBMIT_CREATE ||
			Operation ==
				AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES)
		{
			return TEXT("Character creation succeeded.");
		}
		if (Operation == AC_PREWORLD_OPERATION_CANCEL_CREATE)
		{
			return TEXT("Character creation was cancelled.");
		}
		if (Operation == AC_PREWORLD_OPERATION_DELETE)
		{
			return NSLOCTEXT("MattekarPreWorld", "DeleteScheduled",
				"The character is scheduled for deletion.").ToString();
		}
		return TEXT("Character selected.");
	}
	if (TerminalState ==
		AC_PREWORLD_TERMINAL_CANCELLED_BEFORE_DISPATCH)
	{
		return TEXT("The request was cancelled before it reached the client.");
	}
	if (TerminalState == AC_PREWORLD_TERMINAL_INDETERMINATE)
	{
		return TEXT("The client outcome is uncertain. The request was not retried.");
	}
	switch (ErrorCode)
	{
	case AC_PREWORLD_ERROR_STALE_BRIDGE_EPOCH:
	case AC_PREWORLD_ERROR_STALE_GENERATION:
		return TEXT("The roster changed. Review it and try again.");
	case AC_PREWORLD_ERROR_NOT_ELIGIBLE:
		return TEXT("That character is not eligible for this action.");
	case AC_PREWORLD_ERROR_NAME_CONFIRMATION_MISMATCH:
		return TEXT("The typed name no longer exactly matches that character.");
	case AC_PREWORLD_ERROR_NATIVE_NOT_READY:
		return TEXT("The client is not ready for that action.");
	case AC_PREWORLD_ERROR_BRIDGE_RESET:
		return TEXT("The bridge restarted. The request was not retried.");
	case AC_PREWORLD_ERROR_CATALOG_UNAVAILABLE:
		return NSLOCTEXT("MattekarPreWorld", "ChoicesUnavailable",
			"Character choices are not available right now.").ToString();
	case AC_PREWORLD_ERROR_STALE_CATALOG:
		return NSLOCTEXT("MattekarPreWorld", "ChoicesChanged",
			"The character choices changed. Check them and try again.").ToString();
	case AC_PREWORLD_ERROR_INVALID_PROPOSAL:
		return NSLOCTEXT("MattekarPreWorld", "ChoicesInvalid",
			"Some choices are incomplete or not allowed. Check them and try again.").ToString();
	case AC_PREWORLD_ERROR_PRIVILEGE_REQUEST:
		return NSLOCTEXT("MattekarPreWorld", "ChoicesNotPermitted",
			"Some of those choices are not available to this account.").ToString();
	case AC_PREWORLD_ERROR_NAME_REJECTED:
		return NSLOCTEXT("MattekarPreWorld", "NameRejected",
			"That name is not available. Try another.").ToString();
	case AC_PREWORLD_ERROR_ROSTER_FULL:
		return TEXT("This account has no available character slot.");
	case AC_PREWORLD_ERROR_CREDIT_CONFIRMATION_REQUIRED:
		return NSLOCTEXT("MattekarPreWorld", "UnusedAttributeCredits",
			"You have unused attribute credits. Spend them, or choose Create with unused attributes.").ToString();
	case AC_PREWORLD_ERROR_VERIFICATION_REJECTED:
		return TEXT("The server rejected character creation.");
	default:
		return TEXT("The client rejected the request.");
	}
}

uint64 UAcPreWorldDomain::GetScreenResponsiveUpdateCount() const
{
	return Screen != nullptr
		? Screen->GetResponsiveUpdateCount() : 0u;
}

FVector2D UAcPreWorldDomain::GetScreenResponsiveFrameSize() const
{
	return Screen != nullptr
		? Screen->GetResponsiveFrameSize() : FVector2D::ZeroVector;
}

uint64 UAcPreWorldDomain::GetScreenNarrationCount() const
{
	return Screen != nullptr
		? Screen->GetNarrationCount() : 0u;
}

int32 UAcPreWorldDomain::GetScreenCreationPage() const
{
	return RetailCreationScreen ? NativeCreationPage : Screen ? Screen->GetCreationPage() : -1;
}

FString UAcPreWorldDomain::GetScreenFocusedControlName() const
{
	return Screen != nullptr
		? Screen->GetFocusedControlName() : FString();
}

void UAcPreWorldDomain::RestoreScreenFocusAfterModal()
{
	if (Screen != nullptr)
	{
		Screen->RestoreFocusAfterModal();
	}
}

bool UAcPreWorldDomain::OpenScreenBrightnessCalibration()
{
	return Screen && Screen->OpenBrightnessCalibration();
}

bool UAcPreWorldDomain::SetScreenBrightnessCalibrationValue(float BrightnessEV)
{
	return Screen && Screen->SetBrightnessCalibrationValue(BrightnessEV);
}

bool UAcPreWorldDomain::AnswerScreenBrightnessCalibration(bool bContinue)
{
	return Screen && Screen->AnswerBrightnessCalibration(bContinue);
}

FString UAcPreWorldDomain::DescribeScreenBrightnessCalibration() const
{
	return Screen ? Screen->DescribeBrightnessCalibration() : FString();
}

bool UAcPreWorldDomain::OpenScreenKeybindPreset()
{
	return Screen && Screen->OpenKeybindPreset();
}

bool UAcPreWorldDomain::AnswerScreenKeybindPreset(TOptional<EAcInputPreset> Preset)
{
	const AcKeybindPresetPrompt::EAnswer Answer = !Preset.IsSet() ? AcKeybindPresetPrompt::EAnswer::Keep
		: Preset.GetValue() == EAcInputPreset::Classic ? AcKeybindPresetPrompt::EAnswer::Classic
		: AcKeybindPresetPrompt::EAnswer::Modern;
	return Screen && Screen->AnswerKeybindPreset(Answer);
}

bool UAcPreWorldDomain::ImportScreenKeybindPreset()
{
	return Screen && Screen->AnswerKeybindPreset(AcKeybindPresetPrompt::EAnswer::Import);
}

FString UAcPreWorldDomain::DescribeScreenKeybindPreset() const
{
	return Screen ? Screen->DescribeKeybindPreset() : FString();
}

bool UAcPreWorldDomain::ShowScreenCreationPage(int32 Page)
{
	if (!Screen)
	{
		return false;
	}
	Screen->ShowCreationPage(Page);
	return true;
}

bool UAcPreWorldDomain::DragScreenPreview(const FVector2D& LocalDelta, bool bPan)
{
	return Screen && Screen->DragPreview(LocalDelta, bPan);
}

bool UAcPreWorldDomain::WheelScreenPreview(float Notches)
{
	return Screen && Screen->WheelPreview(Notches);
}

bool UAcPreWorldDomain::StepScreenCreationField(int32 Field, int32 Direction)
{
	if (!Screen || Field < 0 || Field > static_cast<int32>(EAcPreWorldCreationField::Skill) || Direction == 0)
	{
		return false;
	}
	Screen->AdjustCreationField(static_cast<EAcPreWorldCreationField>(Field), 0, Direction);
	return true;
}

bool UAcPreWorldDomain::ClickScreenCreationControl(const FString& WidgetName)
{
	return Screen && Screen->ClickCreationControl(WidgetName);
}

FString UAcPreWorldDomain::DescribeScreenCreationSkills() const
{
	return Screen ? Screen->DescribeCreationSkills() : FString();
}

const FAcCharacterCatalogEntry* UAcPreWorldDomain::FindSkillDefinition(uint32 SkillId) const
{
	if (const FAcCharacterCatalogEntry* Override = SkillDefinitionsForTests.Find(SkillId))
	{
		return Override;
	}
	if (NativeCreation)
	{
		// The server's own table, which may rename, rework or add skills.
		return NativeCreation->FindSkillDefinition(SkillId);
	}
	const UAcCharacterDomain* Character = Subsystem ? Subsystem->GetDomain<UAcCharacterDomain>() : nullptr;
	return Character ? Character->FindSkillDefinition(SkillId) : nullptr;
}

bool UAcPreWorldDomain::ActivateScreenStartArea(int32 StartArea)
{
	if (!Screen)
	{
		return false;
	}
	Screen->ActivateStartArea(StartArea);
	return true;
}

FString UAcPreWorldDomain::DescribePreviewCamera() const
{
	return PreviewStage ? PreviewStage->DescribeCamera() : FString();
}

void UAcPreWorldDomain::EnsureScreen()
{
	if (!GetWorld())
	{
		return;
	}
	if (Screen && Screen->UsesSceneLayout() != UAcPreWorldScreen::WantsSceneLayout(GetWorld()))
	{
		// ac.CharacterScreens changed while it was up.
		TeardownScreen();
	}
	if (!Screen)
	{
		Screen = CreateWidget<UAcPreWorldScreen>(GetWorld(), UAcPreWorldScreen::StaticClass());
		if (Screen)
		{
			Screen->SetPreWorldDomain(this);
			Screen->SetPreviewFigure(PreviewStage ? PreviewStage->GetFigureMaterial() : nullptr);
			Screen->AddToViewport(AcUiZBands::PreWorld);
		}
	}
	// The screen is opaque across the viewport. Preview CaptureScene() remains
	// independent of the skipped main view, including appearance and camera edits.
	const UAcCharacterSceneDomain* Scene = Subsystem ? Subsystem->GetDomain<UAcCharacterSceneDomain>() : nullptr;
	const bool bSceneDrawn = Scene && Scene->DrawsView();
	CoveredWorldRendering.SetViewport(Screen && Screen->IsInViewport() && !bSceneDrawn
		? GetWorld()->GetGameViewport() : nullptr);
}

void UAcPreWorldDomain::TeardownScreen()
{
	// Resume before exposing the world (also on Original View and PIE teardown).
	CoveredWorldRendering.SetViewport(nullptr);
	if (Screen != nullptr)
	{
		Screen->RemoveFromParent();
		Screen = nullptr;
	}
}

void UAcPreWorldDomain::UpdatePreview(float Dt)
{
	if (Subsystem == nullptr || Model == nullptr ||
		GetWorld() == nullptr || PreviewStage == nullptr)
	{
		return;
	}
	const FAcPreWorldCreationStateState& State =
		Model->GetCreationState();
	if (!State.bPreviewValid || State.PreviewSetupId == 0u)
	{
		TeardownPreview();
		return;
	}
	if (UpdateCreationScene(Dt))
	{
		return;
	}
	UMaterialInterface* const ShownFigure = PreviewStage->GetFigureMaterial();
	uint32 Environment = 0;
	if (RetailCreationScreen)
	{
		const AcPreWorldCreationProposal& Draft = GetPresentedCreation();
		if (PreviewBarberHeritage != Draft.heritage_key || PreviewBarberGender != Draft.gender_key)
		{
			PreviewBarberHeritage = Draft.heritage_key;
			PreviewBarberGender = Draft.gender_key;
			PreviewBarberEnvironment = 0;
			TArray<uint32> Hair, Eyes;
			uint32 Skin = 0;
			IAcOriginalViewUiAppearance::GetRetail()->FindBarberArt(PreviewBarberHeritage,
				PreviewBarberGender, Hair, Eyes, Skin, PreviewBarberEnvironment);
		}
		Environment = PreviewBarberEnvironment;
	}
	PreviewStage->SetBarberEnvironment(Environment);
	PreviewStage->SetFigureScale(NativeCreation ? NativeCreation->GetBodyScale() : 1.0f);
	PreviewStage->Update(*GetWorld(), *Subsystem, State.PreviewSetupId, State.StateGeneration,
		FAcCharacterPreviewComposition{State.PartSwaps, State.TextureOverrides, State.PaletteShifts, State.Palettes},
		Dt);
	// The screen shows the stage's target from the frame it is made.
	if (Screen != nullptr && PreviewStage->GetFigureMaterial() != ShownFigure)
	{
		Screen->SetPreviewFigure(PreviewStage->GetFigureMaterial());
	}
	if (RetailCreationScreen && PreviewStage->GetFigureMaterial() != ShownFigure)
	{
		RetailCreationScreen->SetPreviewFigure(PreviewStage->GetFigureMaterial());
	}
}

void UAcPreWorldDomain::RotatePreview(float DeltaDegrees)
{
	// A press is a step here; the scene's figure takes a bolder one, and turns to it (UpdateCreationScene).
	static constexpr float SceneTurnScale = 3.0f;
	CreationTurn += DeltaDegrees * SceneTurnScale;
	if (PreviewStage)
	{
		PreviewStage->Rotate(DeltaDegrees);
	}
}

void UAcPreWorldDomain::PanPreview(float DeltaHorizontal, float DeltaVertical)
{
	if (PreviewStage)
	{
		PreviewStage->Pan(DeltaHorizontal, DeltaVertical);
	}
}

void UAcPreWorldDomain::ZoomPreview(float Notches)
{
	CreationZoom->Move(Notches * AcCharacterSceneFraming::ZoomNotch);
	if (PreviewStage)
	{
		PreviewStage->Zoom(Notches);
	}
}

void UAcPreWorldDomain::ResetPreviewView()
{
	CreationZoom->Reset();
	FaceCreationCamera();
	if (PreviewStage)
	{
		PreviewStage->ResetView();
	}
}

void UAcPreWorldDomain::SetPreviewFraming(EAcCharacterPreviewFraming Framing, uint32 HeritageKey)
{
	if (Framing != GetPreviewFraming() && Framing == EAcCharacterPreviewFraming::Face)
	{
		FaceCreationCamera();
	}
	if (PreviewStage)
	{
		PreviewStage->SetFraming(Framing, HeritageKey);
	}
}

void UAcPreWorldDomain::ShowCreationStep(int32 Page, bool bClothing)
{
	CreationZoom->ShowStep(Page, bClothing);
}

EAcCharacterPreviewFraming UAcPreWorldDomain::GetPreviewFraming() const
{
	return PreviewStage ? PreviewStage->GetFraming() : EAcCharacterPreviewFraming::Body;
}

float UAcPreWorldDomain::GetPreviewDistance() const
{
	return PreviewStage ? PreviewStage->GetDistance() : 0.0f;
}

float UAcPreWorldDomain::GetPreviewYawDegrees() const
{
	return PreviewStage ? PreviewStage->GetYawDegrees() : 0.0f;
}

void UAcPreWorldDomain::SetPreviewPresentedPixels(float Pixels)
{
	if (PreviewStage)
	{
		PreviewStage->SetPresentedSize(Pixels, Pixels);
	}
}

AActor* UAcPreWorldDomain::GetPreviewActor() const
{
	return PreviewStage ? PreviewStage->GetActor() : nullptr;
}

uint64 UAcPreWorldDomain::GetAppliedPreviewGeneration() const
{
	return PreviewStage ? PreviewStage->GetAppliedGeneration() : 0u;
}

void UAcPreWorldDomain::TeardownPreview()
{
	LeaveCreationScene();
	PreviewBarberHeritage = 0;
	PreviewBarberGender = 0;
	PreviewBarberEnvironment = 0;
	if (PreviewStage)
	{
		PreviewStage->Teardown();
	}
	if (Screen != nullptr)
	{
		Screen->SetPreviewFigure(nullptr);
	}
}
