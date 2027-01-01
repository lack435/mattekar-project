#include "AcNativeSessionWorker.h"

#include "AcNativeDecalChannel.h"
#include "AcCore/AcLoginMessages.h"
#include "HAL/PlatformTime.h"
#include "Math/NumericLimits.h"
#include "Misc/ScopeLock.h"

static constexpr double LogoffTimeoutSeconds = 25.0;
static constexpr double LogoffRetrySeconds = 1.0;
// No longer than an item move itself waits for its answer.
static constexpr double ItemMoveLogoffSeconds = 15.0;

static const TCHAR* const LogoffWaitsNotice = TEXT("Logging off when your current action ends.");

bool AcIsBusyRefusal(const AcCore::FCommunicationEvent& Event, uint32 PlayerId)
{
	const auto* Refusal = std::get_if<AcCore::FCommunicationError>(&Event.Payload);
	return Refusal && Event.Type == AcCore::ECommunicationEventType::WeenieError && Refusal->ErrorCode == AcBusyErrorCode &&
		(!Event.Envelope || Event.Envelope->ObjectId == PlayerId);
}

static bool IsItemMove(AcCore::EInventoryActionType Type)
{
	using EType = AcCore::EInventoryActionType;
	switch (Type)
	{
	case EType::PutInContainer:
	case EType::GetAndWield:
	case EType::Drop:
	case EType::MergeStacks:
	case EType::SplitToContainer:
	case EType::SplitToGround:
	case EType::SplitToWield:
	case EType::Give:
	case EType::Buy:
	case EType::Sell:
		return true;
	default:
		return false;
	}
}

bool FAcNativeSessionWorker::RequestCharacterLogoff()
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load() || bLogoffAfterItemMove ||
		bCharacterLogoffRequested.load())
	{
		return false;
	}
	if (bPlayerInMidAir)
	{
		PostGameplayNotice(TEXT("Cannot log off while in mid-air."));
		return true;
	}
	if (LogoffRetryAt)
	{
		PostGameplayNotice(LogoffWaitsNotice);
		return true;
	}
	PostGameplayNotice(TEXT("Logging off..."), false);
	if (bInventoryQueued)
	{
		bLogoffAfterItemMove = true;
		ItemMoveLogoffDeadline = FPlatformTime::Seconds() + ItemMoveLogoffSeconds;
		return true;
	}
	bCharacterLogoffRequested.store(true);
	return true;
}

void FAcNativeSessionWorker::PumpLogoffAfterItemMove(double Now)
{
	FScopeLock Lock(&UpdateMutex);
	if (!bLogoffAfterItemMove)
	{
		return;
	}
	// The route is also held by an item use, which retail does not wait for, and briefly by an action not sent yet.
	const bool bUnsent = PendingInventory.Type == AcCore::EInventoryActionType::None && !DeferredItemUse;
	const bool bMoving = bInventoryQueued && (bUnsent || IsItemMove(PendingInventory.Type) || IsTargetedUseRefusable());
	if (bMoving && Now < ItemMoveLogoffDeadline)
	{
		return;
	}
	bLogoffAfterItemMove = false;
	bCharacterLogoffRequested.store(true);
}

bool FAcNativeSessionWorker::IsTargetedUseRefusable() const
{
	return GetClientRules().bRefusesWhenBusy && PendingInventory.Type == AcCore::EInventoryActionType::UseWithTarget;
}

bool FAcNativeSessionWorker::ObserveLogoffRefusal(const uint8* Data, size_t Size, double Now)
{
	const bool bAsked = bAwaitingLogoff && !bLogoffConfirmed;
	const bool bAskedAgain = LogoffRetryAt && !bLogoffRetryRefused;
	AcCore::FCommunicationEvent Event;
	if (!(bAsked || bAskedAgain) || !AcCore::DecodeCommunicationEvent(Data, Size, Event))
	{
		return false;
	}
	if (const auto* Refusal = std::get_if<AcCore::FCommunicationError>(&Event.Payload))
	{
		LastLogoffError = Refusal->ErrorCode;
	}
	if (!AcIsBusyRefusal(Event, PlayerId))
	{
		return false;
	}
	if (!GetClientRules().bRefusesWhenBusy)
	{
		// It may have answered something else, so the logoff goes on. A later GDLE drops one in these words though, and a
		// server that took it ignores another.
		if (!LogoffRepeatAt)
		{
			LogoffRepeatAt = Now + LogoffRetrySeconds;
		}
		return false;
	}
	if (Phase == EAcNativeSessionPhase::Closing)
	{
		// Nothing is left to wait for. The server logs the character off once the connection has gone.
		Disconnect();
		return true;
	}
	if (bAsked)
	{
		// Back to playing: whatever keeps the character busy may be a fight.
		bAwaitingLogoff = false;
		ApplicationDeadline = TNumericLimits<double>::Max();
		PresentationAudit->Complete(LogoffAuditTicket, EAcNativePresentationResult::Skipped, FPlatformTime::Seconds(),
			TEXT("logoff refused"));
	}
	if (!LogoffRetryDeadline)
	{
		UE_LOG(LogAcNativeSession, Display, TEXT("The server refused the logoff as busy; asking again for %.0f s"),
			LogoffTimeoutSeconds);
		LogoffRetryDeadline = Now + LogoffTimeoutSeconds;
		Combat.AbortAutomaticAttack(TEXT("logoff"));
		PostGameplayNotice(LogoffWaitsNotice);
	}
	bLogoffRetryRefused = true;
	FScopeLock Lock(&UpdateMutex);
	LogoffVisualStart = 0.0;
	bLogoffCovered = false;
	LogoffRetryAt = Now + LogoffRetrySeconds;
	bCharacterLogoffRequested.store(false);
	return true;
}

void FAcNativeSessionWorker::PumpLogoffRetry(double Now)
{
	if (!LogoffRetryAt || Now < LogoffRetryAt || Phase != EAcNativeSessionPhase::InWorld)
	{
		return;
	}
	if (bLogoffRetryRefused && Now < LogoffRetryDeadline)
	{
		if (IsTargetedUseRefusable())
		{
			return;
		}
		bLogoffRetryRefused = false;
		{
			FScopeLock Lock(&UpdateMutex);
			LogoffRetryAt = Now + LogoffRetrySeconds;
		}
		SendLogoff(PlayerId);
		return;
	}
	const bool bTaken = !bLogoffRetryRefused;
	{
		FScopeLock Lock(&UpdateMutex);
		LogoffRetryAt = 0.0;
		// Not refused this time: the character is leaving. The logoff goes out once more there, which the server ignores.
		bCharacterLogoffRequested.store(bTaken);
	}
	if (!bTaken)
	{
		LogoffRetryDeadline = 0.0;
		LogoffsSent = 0;
		LastLogoffError = 0;
		PostGameplayNotice(TEXT("The server would not log you off while you are busy. Please try again."));
	}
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
			LogLogoffTimeout(Now);
			BeginClose(EAcNativeSessionError::LogoffTimeout);
			return;
		}
		if (LogoffRepeatAt && Now >= LogoffRepeatAt)
		{
			LogoffRepeatAt = 0.0;
			SendLogoff(PlayerId);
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
	LogoffRepeatAt = 0.0;
	{
		FScopeLock Lock(&UpdateMutex);
		MovementInputs.Reset();
		LastMovementInput = {};
		// Retail lets the server's logout motion play before starting the world collapse.
		LogoffVisualStart = Now + 2.0;
		LogoffAuditTicket = PresentationAudit->Expect(EAcNativePresentationKind::Logout, PlayerId, 0,
			FPlatformTime::Seconds(), Update.WorldEntrySequence);
	}
	StopHeldMovement();
	SendLogoff(CharacterId);
}

bool FAcNativeSessionWorker::SendLogoff(uint32 CharacterId)
{
	++LogoffsSent;
	return Send(LoginQueue, Words({AcCore::CharacterLogoffMessageType, CharacterId}));
}

void FAcNativeSessionWorker::LogLogoffTimeout(double Now) const
{
	const AcLinkStatusSnapshot Link = LinkStatus.Build(Now);
	const FString Heard = (Link.flags & AC_LINK_STATUS_HEARTBEAT_VALID) != 0
		? FString::Printf(TEXT("%.1f s ago"), Link.heartbeat_age_ms / 1000.0) : FString(TEXT("never"));
	UE_LOG(LogAcNativeSession, Warning,
		TEXT("The logoff timed out: %s; sent %d time(s), last server packet %s, last error while waiting 0x%X, %llu packet(s) missing"),
		bLogoffConfirmed ? TEXT("confirmed, but no character list came") : TEXT("never confirmed"), LogoffsSent, *Heard,
		LastLogoffError, static_cast<uint64>(Connection.GetMissingPacketCount()));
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
	if (LogoffRetryAt)
	{
		FScopeLock Lock(&UpdateMutex);
		LogoffRetryAt = 0.0;
		bCharacterLogoffRequested.store(true);
	}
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
			if (SendLogoff(PlayerId))
			{
				return;
			}
		}
	}
	Disconnect();
}

void FAcNativeSessionWorker::PumpQuitFlush(double Now)
{
	// #8338: the application is exiting. The logoff went out with the close request; repeat what the server has
	// not acknowledged (the protocol's own retransmission) for a short bounded flush, then close the connection,
	// never waiting for the server's answer. ACE and GDLE log the character off when the connection closes.
	if (QuitFlushDeadline == 0.0)
	{
		QuitFlushDeadline = Now + QuitFlushSeconds;
		QuitNextRepeat = Now + QuitRepeatSeconds;
		return;
	}
	if (Now >= QuitFlushDeadline)
	{
		Disconnect();
		return;
	}
	if (Now >= QuitNextRepeat)
	{
		QuitNextRepeat = Now + QuitRepeatSeconds;
		Apply(Connection.RetransmitUnacknowledged(Now));
	}
}

void FAcNativeSessionWorker::Disconnect()
{
	ApplicationDeadline = TNumericLimits<double>::Max();
	AcCore::FTransportStep Step = Connection.Disconnect({}, FPlatformTime::Seconds());
	if (!bQuitClose.load())
	{
		Apply(std::move(Step));
		return;
	}
	// Nothing answers the close once the application has gone, so it goes more than once: one lost datagram must not
	// leave the character in the world until the server times it out. The close carries no sequence, so a copy is inert.
	const std::vector<AcCore::FTransportDatagram> Copies = Step.Datagrams;
	const AcCore::ETransportState StepState = Step.State;
	Apply(std::move(Step));
	for (int32 Copy = 1; Copy < QuitDisconnectCopies; ++Copy)
	{
		for (const AcCore::FTransportDatagram& Datagram : Copies)
		{
			SendDatagram(Datagram, StepState);
		}
	}
}

void FAcNativeSessionWorker::ResetCharacterLocked()
{
	if (Decal)
	{
		if (DecalInventoryTicket)
		{
			Decal->Reply(DecalInventoryTicket, AcDecal::EResult::StaleSession);
		}
		if (DeferredItemUse && DeferredItemUseTicket)
		{
			Decal->Reply(DeferredItemUseTicket, AcDecal::EResult::StaleSession);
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
	EnvironmentOverride = {};
	AdminFogColor.store(0u);
	bInitialLoginCompleteTaken = false;
	UnreadItemsSeen = 0;
	UnreadItemsSettleAt = 0.0;
	LastActionSequence.store(0);
	RequestedCharacter.store(0);
	PlayerState.reset();
	KeptWindowsKnown = 0;
	KeptWindowsShown = 0;
	GameplayCommands.Close();
	AppraisalPacer.Reset();
	RemoteMovement.Reset();
	PlayerMovement.Reset();
	TeleportHold.Reset();
	HiddenWatch = {};
	LogoffVisualStart = 0.0;
	bLogoffCovered = false;
	bLogoffAfterItemMove = false;
	LogoffRetryAt = 0.0;
	LogoffRetryDeadline = 0.0;
	bLogoffRetryRefused = false;
	bPlayerAirborne = false;
	bPlayerInMidAir = false;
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
	BarberServerAppearance = {};
	BarberAppearance = {};
	BarberPreservedFields = 0u;
	Barber = {};
	BarberSnapshot = {};
	Salvage = {};
	SalvageTool = 0;
	SalvageRequest.Reset();
	SalvageDeadline = 0.0;
	bAwaitingSalvageResult = false;
	PluginSalvageHoldDeadline = 0.0;
	UnansweredPluginSalvages = 0;
	LoggedRynthSalvageReasons.Reset();
	SalvageResult = {};
	SalvageCombination.Reset();
	SalvageWatch.Reset();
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
	TakenMergeTotal.Reset();
	PendingToolbarSelectionRevision.Reset();
	PendingInventoryWield.Reset();
	PendingInventoryItem = 0;
	PendingInventoryRequestId = 0;
	InventoryDeadline = 0.0;
	SpellDeadline = 0.0;
	bPendingExternalClose = false;
	bCreateShortcutAfterPickup = false;
	bUseDoneUncertain = false;
	UseDoneUncertainDeadline = 0.0;
	LastItemUse = -ItemUseInterval;
	LastItemUseId = 0;
	DeferredItemUse.Reset();
	DeferredItemUseTicket = 0;
	AttackUseHoldDeadline = 0.0;
	DecalInventoryTicket = 0;
	PublishedBurdenWeight = 0;
	PublishedBurdenCapacity = 0;
	SelectedObjectId = 0;
	UnloggedSelections.Reset();
	SelectionIdentityRevision = 0;
	PreviousSelectedObjectId = 0;
	UsePickedId = 0;
	LastFriendId = LastEnemyId = HelpStepId = 0;
	FocusUse = {};
	bFocusUsePending = false;
	UnansweredUses.Reset();
	FocusUseBrokenOffAt.reset();
	AutoTargetMode = AcCore::ECombatMode::Unknown;
	LastDefendedAttackTime.Reset();
	bCombatAutoTargetPending = false;
	bEarlyAutoTargetPending = false;
	ConfirmedCombatDeaths.Reset();
	CombatVictims.Reset();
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
	UseHintQuestion.Reset();
	PublishedUseHint = {};
	++UseHintRevision;
	Combat = {};
	HeldSpellCast.Reset();
	HeldSpellCastSelection = 0;
	NextCast.Reset();
	CastAwaitingDone = 0;
	if (Decal)
	{
		// The next character's plugins read its default power, not the last character's slider (MATTEKAR-2G).
		Decal->PublishRequestedAttackPower(Combat.GetDesiredPower());
	}
	PublishedCombatSnapshot = {};
	PublishedCombatBar = {};
	PublishedCombatMode = 0;
	PublishedRequestedCombatMode = AcCore::ECombatMode::Unknown;
	ObservedEndowment = {};
	ContractReceipts.Reset();
	QueuedTitle = 0;
	PendingCharacterAdvance.Reset();
	DecalAdvances.Reset();
	CharacterAdvanceResult = {};

	QueuedChatOffers.Reset();
	PendingChatOffers.Reset();
	QueuedChatLinkClicks.Reset();
	QueuedRynthCoordinateClicks.Reset();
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
	SetSocialStatusLocked(TEXT(""), false);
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
	QuestList = {};
	bEntryReplayPending = false;
}
