#include "AcNativeSessionWorker.h"

#include "AcNativeDecalChannel.h"
#include "AcCore/AcLoginMessages.h"
#include "HAL/PlatformTime.h"
#include "Math/NumericLimits.h"
#include "Misc/ScopeLock.h"

static constexpr double LogoffTimeoutSeconds = 25.0;

bool FAcNativeSessionWorker::RequestCharacterLogoff()
{
	FScopeLock Lock(&UpdateMutex);
	return Update.Phase == EAcNativeSessionPhase::InWorld && !bCloseRequested.load() &&
		!bCharacterLogoffRequested.exchange(true);
}

void FAcNativeSessionWorker::PumpCharacterLogoff(double Now)
{
	if (!bAwaitingLogoff && !bLogoffConfirmed)
	{
		BeginCharacterLogoff(Now);
		return;
	}
	if (!bLogoffConfirmed)
	{
		if (Now >= ApplicationDeadline)
		{
			BeginClose(EAcNativeSessionError::LogoffTimeout);
			return;
		}
		// Keep applying server-controlled animation through the usual motion and snapshot path.
		PumpMovement(Now);
		return;
	}
	bool bCovered = false;
	{
		FScopeLock Lock(&UpdateMutex);
		bCovered = bLogoffCovered;
	}
	if (bCovered || Now >= ApplicationDeadline)
	{
		FinishCharacterLogoff(Now);
	}
}

void FAcNativeSessionWorker::BeginCharacterLogoff(double Now)
{
	FlushPlayerOptions();
	if (Phase != EAcNativeSessionPhase::InWorld)
	{
		return;
	}
	const uint32 CharacterId = PlayerId;
	ApplicationDeadline = Now + LogoffTimeoutSeconds;
	bLogoffConfirmed = false;
	bAwaitingLogoff = true;
	{
		FScopeLock Lock(&UpdateMutex);
		MovementInputs.Reset();
		LastMovementInput = {};
		// Retail lets the server's logout motion play before starting the world collapse.
		LogoffVisualStart = Now + 2.0;
		PresentationAudit->Expect(EAcNativePresentationKind::Logout, PlayerId, 0,
			FPlatformTime::Seconds(), Update.WorldEntrySequence);
	}
	StopHeldMovement();
	Send(LoginQueue, Words({AcCore::CharacterLogoffMessageType, CharacterId}));
}

void FAcNativeSessionWorker::FinishCharacterLogoff(double Now)
{
	ApplicationDeadline = Now + LogoffTimeoutSeconds;
	Publish(EAcNativeSessionPhase::ReturningToCharacterList);
	if (PendingRoster)
	{
		PublishRoster(*PendingRoster);
		PendingRoster.reset();
	}
}

void FAcNativeSessionWorker::ConfirmCharacterLogoff()
{
	bAwaitingLogoff = false;
	if (Phase == EAcNativeSessionPhase::InWorld && bCharacterLogoffRequested.load())
	{
		if (!bLogoffConfirmed)
		{
			// An unavailable presenter must not prevent a headless client from returning.
			ApplicationDeadline = FPlatformTime::Seconds() + 5.0;
		}
		bLogoffConfirmed = true;
		return;
	}
	bLogoffConfirmed = true;
	Publish(EAcNativeSessionPhase::Closing);
	Disconnect();
}

void FAcNativeSessionWorker::BeginClose(EAcNativeSessionError InError)
{
	if (Phase == EAcNativeSessionPhase::Closing)
	{
		return;
	}
	Error = InError;
	Startup.FinishLogin(false, Phase, State, InError);
	Publish(EAcNativeSessionPhase::Closing);
	if (State == AcCore::ETransportState::Connected)
	{
		if (bAwaitingLogoff && InError == EAcNativeSessionError::None)
		{
			return;
		}
		if (!bAwaitingLogoff && !bLogoffConfirmed && PlayerId)
		{
			bAwaitingLogoff = true;
			ApplicationDeadline = FPlatformTime::Seconds() + LogoffTimeoutSeconds;
			if (Send(LoginQueue, Words({AcCore::CharacterLogoffMessageType, PlayerId})))
			{
				return;
			}
		}
	}
	Disconnect();
}

void FAcNativeSessionWorker::Disconnect()
{
	ApplicationDeadline = TNumericLimits<double>::Max();
	Apply(Connection.Disconnect({}, FPlatformTime::Seconds()));
}

void FAcNativeSessionWorker::ResetCharacterLocked()
{
	if (Decal)
	{
		if (DecalInventoryTicket)
		{
			Decal->Reply(DecalInventoryTicket, AcDecal::EResult::StaleSession);
		}
		if (DecalSpellTicket)
		{
			Decal->Reply(DecalSpellTicket, AcDecal::EResult::StaleSession);
		}
		if (Vendor.Id)
		{
			RecordDecalVendorClose(Vendor.Id);
		}
		Decal->ResetCharacter();
	}
	// Keep the connection, DAT negotiation and Decal journal. Reset the reducers
	// before any messages for the next character can populate them.
	WorldState.Reset();
	bInitialLoginCompleteTaken = false;
	LastActionSequence.store(0);
	RequestedCharacter.store(0);
	PlayerState.reset();
	KeptWindowsKnown = 0;
	KeptWindowsShown = 0;
	GameplayCommands.Close();
	RemoteMovement.Reset();
	PlayerMovement.Reset();
	TeleportHold.Reset();
	LogoffVisualStart = 0.0;
	bLogoffCovered = false;
	SmartBoxFrames = {};
	MovementInputs.Reset();
	LastMovementInput = {};
	LastMovementInputTime = 0.0;
	MovementSnapshot = {};
	MovementSnapshotSeconds = 0.0;
	RequestedViewer.Reset();
	PublishedViewer.Reset();
	ActiveViewerFollow.Reset();
	ViewerFollow.Reset();
	RemoteMovementSnapshot.clear();
	CreatureDeath = {};
	AttachmentSnapshot.clear();
	ResetMovementActions();
	OriginalViewRoomRegistrations.Reset();
	PlacementSamples = {};
	WeatherPublication = {};
	SkyRows.clear();
	SkySignature = 0;

	ClearInscriptionLocked();
	Housing = {};
	Book = {};
	PublishedBook = {};
	PublishedBookRevision = 0;
	ServerQuestions.Reset();
	ServerDialogs = {};
	ClientQuestion.Reset();
	AbandonHouseQueryDeadline = 0.0;
	AbandonHouseQueryRequestId = 0;
	bAbandonHousePromptPending = false;
	Vendor = {};
	DecalVendorStage = {};
	PendingStagedVendor.Reset();
	Trade = {};
	Chess = {};
	ChessState = {};
	ChessSnapshot = {};
	BarberAppearance = {};
	Barber = {};
	BarberSnapshot = {};
	Salvage = {};
	SalvageTool = 0;
	SalvageRequest.Reset();
	SalvageDeadline = 0.0;
	bAwaitingSalvageResult = false;
	SalvageResult = {};
	SalvageCombination.Reset();
	CraftingPrompt = {};
	PendingCraftChances.Reset();
	LocalCraftConfirmation.reset();
	ConfirmedCraftUse.reset();
	CraftingPromptDeadline = 0.0;
	CraftingRequestDeadline = 0.0;
	bCraftingAnswerSent = false;

	ExternalContainer = {};
	bInventoryQueued = false;
	bInventoryUseAwaitingDone = false;
	bInventoryUseReplacementQueued = false;
	InventoryResult = {};
	ReleasedUseResult = {};
	PendingInventory = {};
	PendingGroundMerge.Reset();
	PendingToolbarSelectionRevision.Reset();
	PendingInventoryWield.Reset();
	PendingInventoryItem = 0;
	PendingInventoryRequestId = 0;
	InventoryDeadline = 0.0;
	SpellDeadline = 0.0;
	bPendingExternalClose = false;
	bCreateShortcutAfterPickup = false;
	bUseDoneUncertain = false;
	LastItemUse = -ItemUseInterval;
	DecalInventoryTicket = 0;
	DecalSpellTicket = 0;
	PublishedBurdenWeight = 0;
	PublishedBurdenCapacity = 0;
	SelectedObjectId = 0;
	SelectionIdentityRevision = 0;
	PreviousSelectedObjectId = 0;
	AutoTargetMode = AcCore::ECombatMode::Unknown;
	LastDefendedAttackTime.Reset();
	bCombatAutoTargetPending = false;
	StackSelection = {};
	UnresolvedGroundSplit = {};
	PendingSplitPlacement = {};
	Update.InventorySplitPlacements.Reset();
	SelectionQueries = {};
	SelectionRange = {};
	bOriginalSelectionView = false;
	bSelectedPartVisible = false;
	bSelectionProbeAwaitingFrame = false;
	PublishedSelectionIndicator = {};
	Combat = {};
	PublishedCombatSnapshot = {};
	PublishedCombatBar = {};
	PublishedCombatMode = 0;
	PublishedRequestedCombatMode = AcCore::ECombatMode::Unknown;
	ObservedEndowment = {};
	ContractReceipts.Reset();
	QueuedTitle = 0;
	PendingCharacterAdvance.Reset();
	CharacterAdvanceResult = {};

	QueuedChatOffers.Reset();
	PendingChatOffers.Reset();
	QueuedChatLinkClicks.Reset();
	ChatRooms = {};
	PendingChatReceipts.Reset();
	LastNamedTellRecipient.Reset();
	LastIncomingTeller = 0;
	LastIncomingTellerName.Reset();
	bObservedAfk = false;
	SocialFriends.clear();
	SocialSquelch.reset();
	PendingSquelch.Reset();
	bSquelchQueued = false;
	SocialLocalPrompt.reset();
	FellowshipOpenPreference.reset();
	FellowshipChat = {};
	bFellowshipUpdatesRequested = false;
	bAllegianceRefreshQueued = false;
	FellowshipInvite = {};
	AllegianceInvite = {};
	SocialStatus.Reset();
	bSocialRefused = false;
	ScriptEvents = {};
	ParticleEvents.Reset();
	TeleportParticleSequence = 0;
	TeleportParticleStamp.Reset();
	TeleportParticleMark.Reset();
	ScriptTypeEvents = {};
	ScriptSoundQueues.Reset();
	LocalPlacementSoundQueues.Reset();
	LocalSoundScopeCell.Reset();
	ScriptSoundPrograms.Reset();
	AudibleScriptRoots.Reset();
	NewPlacedScriptOwners.Reset();
	SoundEvents = Phase == EAcNativeSessionPhase::ReturningToCharacterList ? MakeSoundRing() : AcSoundEvents{};
	OriginalViewSoundListener = {};
	UiEvents.Reset();
	UiEntrySequence = UiEventSequence;
	EntryText.Reset();
	PendingServerChatOffers.Reset();
	bEntryReplayPending = false;
}
