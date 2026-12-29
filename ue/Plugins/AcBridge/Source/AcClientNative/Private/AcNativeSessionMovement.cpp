#include "AcNativeSessionWorker.h"

#include "AcNativeDecalChannel.h"
#include "AcNativeGameplay.h"
#include "AcNativeMotionTrace.h"
#include "AcNativeMotionCapture.h"
#include "AcNativeRynthLink.h"
#include "AcNativeServerPath.h"
#include "AcNativeWeenieErrorText.h"

#include "AcCore/AcInventoryEvents.h"
#include "AcCore/AcMotionInterpreter.h"
#include "AcCore/AcPhysicsMessages.h"
#include "AcCore/AcPlayerStateActions.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

#include <algorithm>
#include <array>

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
#include "ac_message_ring.h"
THIRD_PARTY_INCLUDES_END

// The player's movement on the transport thread: the held keys the game thread sends, and the keys that act once
// when pressed as retail's command interpreter takes them (Autorun, Stop and the posture keys; #5767, #5771).

static constexpr int32 MaxMovementInputs = 64;
static constexpr double MovementInputTimeoutSeconds = 0.5;

static TAutoConsoleVariable<float> CVarMeleeArrivalSlide(
	TEXT("ac.Crowd.Melee.ArrivalSlide"),
	-1.0f,
	TEXT("#7283 tuning override: how much of its ground motion the local player keeps for 0.3 s after a server MoveTo (a\n")
	TEXT("melee run-in, a use) stops it on arrival. -1 (default) follows Settings > Gameplay > Firm Melee Stops (ticked 0,\n")
	TEXT("clear 1). 1 is retail's: the stop's link carries the player ~0.4 m past the arrival point and back. 0 stops it\n")
	TEXT("dead; between damps the slide. Native backend; it changes the simulation."),
	ECVF_Default);

// The held keys Stop ends until they are pressed again (Run is a modifier, not a movement).
static constexpr uint32 MovementDirections = AC_IN_FORWARD | AC_IN_BACKWARD | AC_IN_TURN_LEFT | AC_IN_TURN_RIGHT |
	AC_IN_STRAFE_LEFT | AC_IN_STRAFE_RIGHT;
static constexpr uint32 StoppableButtons = MovementDirections | AC_IN_JUMP;

static int8 NativeMovementDirection(uint32 Buttons, uint32 Positive, uint32 Negative)
{
	return static_cast<int8>(!!(Buttons & Positive) - !!(Buttons & Negative));
}

// The weenie error whose text retail shows for a jump it refuses, or 0.
static uint32 GetJumpError(AcCore::EPlayerMovementInputResult Result)
{
	switch (Result)
	{
	case AcCore::EPlayerMovementInputResult::JumpBlockedInAir:
		return 0x0024u;
	case AcCore::EPlayerMovementInputResult::JumpBlockedByPosition:
		return 0x0048u;
	case AcCore::EPlayerMovementInputResult::JumpBlockedByBurden:
		return 0x0049u;
	default:
		return 0;
	}
}

static AcCore::FPlayerMovementInput ToCoreMovementInput(const FAcNativeMovementInput& Input, uint32 Buttons,
	bool bAutorun, uint32 PluginButtons)
{
	const uint32 PluginDirections = PluginButtons & MovementDirections;
	if (!Input.bEnabled && !bAutorun && !(PluginButtons & StoppableButtons))
	{
		// Suppression releases the movement lanes. Keep the default for local
		// input; the core retains the hold key already set in the interpreter.
		return {0, 0, 0, true, false, false, std::nullopt};
	}
	if (!Input.bEnabled)
	{
		Buttons = AC_IN_RUN;
	}
	if (PluginDirections)
	{
		// A plugin's held motions act as held keys (retail's command interpreter takes both). With none of the
		// player's own directions held, the plugin's walk or run applies.
		if (!(Buttons & MovementDirections))
		{
			Buttons = (Buttons & ~AC_IN_RUN) | (PluginButtons & AC_IN_RUN);
		}
		Buttons |= PluginDirections;
	}
	// Rynth's jump (RynthLink's JUMP) holds the jump key as a player would.
	Buttons |= PluginButtons & AC_IN_JUMP;
	if (bAutorun && !(Buttons & (AC_IN_FORWARD | AC_IN_BACKWARD)))
	{
		Buttons |= AC_IN_FORWARD;
	}
	return {NativeMovementDirection(Buttons, AC_IN_FORWARD, AC_IN_BACKWARD),
		NativeMovementDirection(Buttons, AC_IN_TURN_RIGHT, AC_IN_TURN_LEFT),
		NativeMovementDirection(Buttons, AC_IN_STRAFE_RIGHT, AC_IN_STRAFE_LEFT),
		(Buttons & AC_IN_RUN) != 0, (Buttons & AC_IN_JUMP) != 0, true,
		Input.bEnabled && Input.Heading.IsSet() ? std::optional<float>{Input.Heading.GetValue()} : std::nullopt,
		Input.TurnSpeed, Input.bHeadingYields};
}

void FAcNativeSessionWorker::SetMovementInput(const FAcNativeMovementInput& Input)
{
	FScopeLock Lock(&UpdateMutex);
	if (Update.Phase != EAcNativeSessionPhase::InWorld || bCloseRequested.load() || bCharacterLogoffRequested.load())
	{
		return;
	}
	LastMovementInputTime = FPlatformTime::Seconds();
	FAcNativeMovementInput Resolved = Input;
	if (Input.bButtonsUseRunModifier)
	{
		const bool bRunByDefault = !PlayerState || IsPlayerOptionEnabled(AcCore::RunAsDefaultMovementOptionId);
		if (bRunByDefault)
		{
			Resolved.Buttons ^= AC_IN_RUN;
			Resolved.bTapRun = !Resolved.bTapRun;
		}
		Resolved.bButtonsUseRunModifier = false;
	}
	if (!Resolved.TapButtons && LastMovementInput.Buttons == Resolved.Buttons && LastMovementInput.Heading == Resolved.Heading &&
		LastMovementInput.bEnabled == Resolved.bEnabled && LastMovementInput.TurnSpeed == Resolved.TurnSpeed)
	{
		return;
	}
	LastMovementInput = Resolved;
	LastMovementInput.TapButtons = 0;
	LastMovementInput.bTapRun = false;
	if (MovementInputs.Num() == MaxMovementInputs)
	{
		MovementInputs.Reset();
		MovementInputs.Add({{}, LastMovementInputTime});
	}
	MovementInputs.Add({Resolved, LastMovementInputTime});
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestMovementAction(EAcNativeMovementAction Action)
{
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	return GameplayCommands.Enqueue(Action);
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestAnimationEmote(uint32 Command)
{
	if (!AcCore::MotionCommand::IsAnimationEmote(Command))
	{
		return EAcNativeGameplayResult::Unsupported;
	}
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return EAcNativeGameplayResult::Unavailable;
	}
	return GameplayCommands.Enqueue(FAcNativeAnimationEmoteCommand{Command});
}

void FAcNativeSessionWorker::ApplyMovementAction(EAcNativeMovementAction Action, double Now)
{
	switch (Action)
	{
	case EAcNativeMovementAction::ToggleAutorun:
		SetPlayerAutorun(!bPlayerAutorun);
		break;
	case EAcNativeMovementAction::Stop:
		PlayerMovement.CancelRelativeTurn(Now);
		StopHeldMovement();
		break;
	case EAcNativeMovementAction::Ready:
		PlayerMovement.SetStance(AcCore::MotionCommand::Ready, Now);
		break;
	case EAcNativeMovementAction::Crouch:
		PlayerMovement.SetStance(AcCore::MotionCommand::Crouch, Now);
		break;
	case EAcNativeMovementAction::ToggleSit:
		PlayerMovement.SetStance(AcCore::MotionCommand::Sitting, Now, true);
		break;
	case EAcNativeMovementAction::Sleep:
		PlayerMovement.SetStance(AcCore::MotionCommand::Sleeping, Now);
		break;
	case EAcNativeMovementAction::InHeadTurnLeft:
	case EAcNativeMovementAction::InHeadTurnRight:
		PlayerMovement.TurnToRelativeHeading(Action == EAcNativeMovementAction::InHeadTurnRight ? 8.0f : -8.0f, Now);
		break;
	}
}

void FAcNativeSessionWorker::ApplyAnimationEmote(uint32 Command, double Now)
{
	if (PlayerMovement.PlayAnimationEmote(Command, Now) && Command != AcCore::MotionCommand::PointState)
	{
		StopHeldMovement();
	}
}

void FAcNativeSessionWorker::StopHeldMovement()
{
	// Retail's StopCompletely: keys held now stop moving the player until pressed again.
	SetPlayerAutorun(false);
	StopLatchButtons = HeldMovementButtons & StoppableButtons;
	StopLatchPluginButtons = AppliedPluginMotion & StoppableButtons;
	RynthDrive.LatchStop();
	bReapplyMovement = true;
}

void FAcNativeSessionWorker::SetPlayerAutorun(bool bOn)
{
	if (bPlayerAutorun == bOn)
	{
		return;
	}
	bPlayerAutorun = bOn;
	bReapplyMovement = true;
	// Retail's SetAutoRun says so on every change.
	PostGameplayNotice(bOn ? TEXT("AutoRun ON") : TEXT("AutoRun OFF"));
}

bool FAcNativeSessionWorker::IsAutorunActive()
{
	return bPlayerAutorun || (Decal && Decal->IsAutorunActive()) || RynthDrive.IsAutorunActive();
}

uint32 FAcNativeSessionWorker::GetRynthMotion(double Now)
{
	return RynthDrive.GetButtons(PlayerMovement.GetJumpCharge(Now), Now);
}

void FAcNativeSessionWorker::ApplyMovementInput(const FAcNativeMovementInput& Input, double Time)
{
	const uint32 Held = Input.bEnabled ? Input.Buttons : 0u;
	const uint32 Pressed = Held & ~HeldMovementButtons;
	// The run key turns the gait over either way; regaining the input is not a press of it.
	const bool bRunKey = Input.bEnabled && AppliedMovementInput.bEnabled && ((Held ^ HeldMovementButtons) & AC_IN_RUN) != 0;
	HeldMovementButtons = Held;
	StopLatchButtons &= Held;
	const bool bNewForwardMovement = (Pressed & (AC_IN_FORWARD | AC_IN_BACKWARD)) != 0;
	if (bNewForwardMovement)
	{
		// Retail's HandleNewForwardMovement: a new forward or backward press ends autorun.
		SetPlayerAutorun(false);
	}
	const bool bWasAutorun = bAppliedAutorun;
	AppliedMovementInput = Input;
	bAppliedAutorun = IsAutorunActive();
	AppliedPluginMotion = Decal ? Decal->GetPluginMotion() : 0u;
	StopLatchPluginButtons &= AppliedPluginMotion;
	AppliedRynthMotion = GetRynthMotion(Time);
	bReapplyMovement = false;
	const bool bWasServerControlled = PlayerMovement.GetSnapshot().bServerControlled;
	const AcCore::EPlayerMovementInputResult Result = PlayerMovement.ApplyInput(ToCoreMovementInput(Input,
		Held & ~StopLatchButtons, bAppliedAutorun, (AppliedPluginMotion & ~StopLatchPluginButtons) | AppliedRynthMotion), Time);
	RynthDrive.ObserveApplied(AppliedRynthMotion);
	// Every movement key takes control back in retail and with it ends the automatic attack: it cancels the attack and
	// pauses the repeat, which would otherwise turn the player back to the target for its next shot (#7431, #9712).
	// Retail does so on a key's release too, but there an attack has already stopped the held keys; ours keep going.
	constexpr uint32 MovementKeys = AC_IN_FORWARD | AC_IN_BACKWARD | AC_IN_TURN_LEFT | AC_IN_TURN_RIGHT |
		AC_IN_STRAFE_LEFT | AC_IN_STRAFE_RIGHT | AC_IN_JUMP;
	const bool bTookControl = bWasServerControlled && !PlayerMovement.GetSnapshot().bServerControlled;
	if ((Pressed & MovementKeys) || (bAppliedAutorun && !bWasAutorun) || bTookControl)
	{
		BreakOffFocusUse();
		NextCast.Drop(TEXT("the player moved"));
	}
	if ((Pressed & MovementKeys) || bRunKey || (bAppliedAutorun && !bWasAutorun))
	{
		Combat.AbortAutomaticAttack(TEXT("movement"));
	}
	else if (bTookControl)
	{
		Combat.AbortAutomaticAttack(TEXT("took_control"));
	}
	const uint32 JumpError = GetJumpError(Result);
	FString Notice;
	uint32 ChatType = 0;
	if (JumpError && AcFormatNativeWeenieError(JumpError, {}, Notice, ChatType))
	{
		PostGameplayNotice(*Notice, ChatType == 0x1Au);
	}
}

void FAcNativeSessionWorker::ResetMovementActions()
{
	bPlayerAutorun = false;
	bAppliedAutorun = false;
	AppliedPluginMotion = 0;
	StopLatchPluginButtons = 0;
	RynthDrive.Release();
	AppliedRynthMotion = 0;
	bReapplyMovement = false;
	HeldMovementButtons = 0;
	StopLatchButtons = 0;
	AppliedMovementInput = {};
	AppliedTeleportStamp = 0;
	AppliedServerTakeovers = 0;
	NextObjectVisibilityCheck = 0.0;
}

void FAcNativeSessionWorker::ObserveRemoteMovementLocked(const AcCore::FInboundMessage& Message,
	double Now, bool bAfterPhysics)
{
	uint64 CaptureGeneration = 0;
	AcNativeMotionCapture::CaptureRemoteMessage(PlayerMovement, RemoteMovement, Message, PlayerId, true, Now,
		CaptureGeneration);
	RemoteMovement.Observe(WorldState, Message, Now, bAfterPhysics);
	AcNativeMotionCapture::CaptureRemoteMessage(PlayerMovement, RemoteMovement, Message, PlayerId, false, Now,
		CaptureGeneration);
	std::optional<AcCore::FRemoteMovementSnapshot> Corpse = RemoteMovement.InitializeCorpsePose(WorldState, Message, Now);
	if (!Corpse)
	{
		return;
	}
	const auto Slot = std::lower_bound(RemoteMovementSnapshot.begin(), RemoteMovementSnapshot.end(), Corpse->ObjectId,
		[](const AcCore::FRemoteMovementSnapshot& Snapshot, uint32 Id) { return Snapshot.ObjectId < Id; });
	if (Slot != RemoteMovementSnapshot.end() && Slot->ObjectId == Corpse->ObjectId)
	{
		*Slot = std::move(*Corpse);
	}
	else
	{
		RemoteMovementSnapshot.insert(Slot, std::move(*Corpse));
	}
}

void FAcNativeSessionWorker::AdvanceMovement(double Now, bool bEndBeforeSmartBox)
{
	TArray<FTimedMovementInput> Inputs;
	{
		FScopeLock Lock(&UpdateMutex);
		if (LastMovementInput.bEnabled && Now - LastMovementInputTime >= MovementInputTimeoutSeconds)
		{
			LastMovementInput = {};
			MovementInputs.Reset();
			MovementInputs.Add({{}, Now});
		}
		Swap(Inputs, MovementInputs);
	}

	uint32 TapButtons = 0;
	uint32 RunningTapButtons = 0;
	for (const FTimedMovementInput& Input : Inputs)
	{
		if (Input.State.bEnabled)
		{
			// A complete press may span two game-thread publishes but no physics step.
			const uint32 ExplicitTaps = Input.State.TapButtons & MovementDirections;
			const uint32 Pressed = Input.State.Buttons & MovementDirections & ~HeldMovementButtons & ~ExplicitTaps;
			TapButtons |= ExplicitTaps | Pressed;
			RunningTapButtons &= ~(ExplicitTaps | Pressed);
			if (Input.State.bTapRun)
			{
				RunningTapButtons |= ExplicitTaps;
			}
			if (Input.State.Buttons & AC_IN_RUN)
			{
				RunningTapButtons |= Pressed;
			}
		}
		else
		{
			TapButtons = 0;
			RunningTapButtons = 0;
		}
		ApplyMovementInput(Input.State, Input.Time);
	}
	if (bReapplyMovement || IsAutorunActive() != bAppliedAutorun
		|| (Decal ? Decal->GetPluginMotion() : 0u) != AppliedPluginMotion || GetRynthMotion(Now) != AppliedRynthMotion)
	{
		ApplyMovementInput(AppliedMovementInput, Now);
	}
	const FAcNativeMovementInput HeldInput = AppliedMovementInput;
	TapButtons &= MovementDirections & ~HeldMovementButtons;
	if (TapButtons)
	{
		FAcNativeMovementInput TappedInput = HeldInput;
		TappedInput.Buttons = (HeldInput.Buttons & ~AC_IN_RUN) | TapButtons;
		if (RunningTapButtons & TapButtons)
		{
			TappedInput.Buttons |= AC_IN_RUN;
		}
		ApplyMovementInput(TappedInput, Now);
	}
	constexpr uint32 DisableHouseRestrictionEffects = 22u;
	TArray<AcCore::FPlayScriptType> HouseEffects;
	AcCore::FHouseRestrictionEffectSink RecordHouseEffect;
	if (PlayerState && !IsPlayerOptionEnabled(DisableHouseRestrictionEffects))
	{
		RecordHouseEffect = [&HouseEffects](const AcCore::FPlayScriptType& Effect) { HouseEffects.Add(Effect); };
	}
	const float ArrivalSlideOverride = CVarMeleeArrivalSlide.GetValueOnAnyThread();
	PlayerMovement.SetArrivalSlideScale(ArrivalSlideOverride >= 0.0f ? ArrivalSlideOverride : ArrivalSlideScale.load());
	PlayerMovement.Advance(WorldState, Now, bEndBeforeSmartBox, RecordHouseEffect);
	if (TapButtons)
	{
		ApplyMovementInput(HeldInput, Now);
	}
	if (!HouseEffects.IsEmpty())
	{
		FScopeLock Lock(&UpdateMutex);
		for (const AcCore::FPlayScriptType& Effect : HouseEffects)
		{
			PlayTypedScriptLocked(Effect, Now);
		}
	}
	const AcCore::FPlayerMovementSnapshot Snapshot = PlayerMovement.GetSnapshot();
	if (Snapshot.TeleportStamp != AppliedTeleportStamp || Snapshot.ServerTakeovers != AppliedServerTakeovers)
	{
		// Retail's PlayerTeleported and LoseControlToServer (a server move-to, #5803) end autorun. A teleport also
		// lets go of every key Rynth held (RynthLink); it presses them again where it wants to go.
		if (Snapshot.TeleportStamp != AppliedTeleportStamp)
		{
			RynthDrive.Release();
		}
		RynthDrive.SetAutorun(false);
		AppliedTeleportStamp = Snapshot.TeleportStamp;
		AppliedServerTakeovers = Snapshot.ServerTakeovers;
		SetPlayerAutorun(false);
	}
	RemoteMovement.SetServerStallHold(AcNativeServerPath::IsEnabled());
	AcNativeServerPath::ApplyDrawnMotions(RemoteMovement);
	const uint8 Separation = CreatureSeparation.load(std::memory_order_relaxed);
	RemoteMovement.SetCreatureSeparation(Separation <= static_cast<uint8>(AcCore::ERemoteCreatureSeparation::SoftServerGuided)
		? static_cast<AcCore::ERemoteCreatureSeparation>(Separation) : AcCore::ERemoteCreatureSeparation::Retail);
	RemoteMovement.SetSeparationTuning({SeparationGain.load(std::memory_order_relaxed),
		SeparationMaxSpeed.load(std::memory_order_relaxed), SeparationTolerance.load(std::memory_order_relaxed)});
	RemoteMovement.Advance(WorldState, Now);
	PlayHookSounds();
}

void FAcNativeSessionWorker::UpdateObjectVisibilityLocked(uint32 PlayerCell, double Now)
{
	if (!PlayerCell || (PlayerCell == MovementSnapshot.Position.CellId && Now < NextObjectVisibilityCheck))
	{
		return;
	}
	// Recheck late positions, closed windows and grace expiry between cell changes. In an enclosed cell a
	// creature walking into the stab list should not wait long to reappear.
	const bool bEnclosed = PlayerMovement.CopyEnclosedVisibleCells(PlayerCell, EnclosedVisibleCells);
	NextObjectVisibilityCheck = Now + (bEnclosed ? 0.25 : 1.0);
	const AcCore::FObjectVisibilityChanges Changes = WorldState.UpdateObjectVisibility(PlayerCell,
		ExternalContainer.GetOpenId(), Now, bEnclosed ? &EnclosedVisibleCells : nullptr);
	UE_CLOG(!Changes.Departed.empty() || !Changes.Returned.empty() || !Changes.Expired.empty(),
		LogAcNativeSession, Verbose, TEXT("Native visibility at cell 0x%08X: %zu departed, %zu returned, %zu expired"),
		PlayerCell, Changes.Departed.size(), Changes.Returned.size(), Changes.Expired.size());
	for (const uint32 Id : Changes.Departed)
	{
		RemoteMovement.ForgetObject(WorldState, Id, Now);
		if (SelectedObjectId == Id)
		{
			LoseSelectionLocked();
		}
		if (PreviousSelectedObjectId == Id)
		{
			PreviousSelectedObjectId = 0;
		}
	}
	for (const uint32 Id : Changes.Returned)
	{
		AcCore::FInboundMessage Restore{};
		Restore.ObjectId = Id;
		RemoteMovement.Observe(WorldState, Restore, Now, true);
	}
	ForgottenObjects.insert(ForgottenObjects.end(), Changes.Expired.begin(), Changes.Expired.end());
	for (const uint32 Id : Changes.Expired)
	{
		ConfirmedCombatDeaths.Remove(Id);
		// A corpse can still match its death pose if it returns during the reentry grace.
		CreatureDeath.ForgetObject(Id);
		if (RetainedAppraisals.Remove(Id) > 0)
		{
			++AppraisalRevision;
		}
	}
}

void FAcNativeSessionWorker::AnnounceForgottenObjects()
{
	// Retail's object maintenance destroys an object 25 s out of sight with no message, and the server, which forgot
	// it as well, sends no DeleteObject when it later decays. Decal's world and RynthLink's object list follow only
	// server messages, so each hears the release as an InventoryRemoveObject, which both take as "drop it". Without
	// it they kept every corpse left behind, and their plugins tried to loot it forever (#8615).
	for (const uint32 Id : ForgottenObjects)
	{
		const std::array<uint8_t, 8> Remove = AcCore::EncodeInventoryRemoveObject(Id);
		if (Decal)
		{
			Decal->Record(AC_MESSAGE_DIR_INBOUND, UiQueue, Remove.data(), static_cast<uint32>(Remove.size()));
		}
		if (RynthLink)
		{
			RynthLink->SendServerMessage(UiQueue, Remove.data(), Remove.size());
		}
	}
	ForgottenObjects.clear();
}

void FAcNativeSessionWorker::HandleWaitingMessage(const FQueuedSmartBoxMessage& Message, double Now)
{
	// A closing session still hears its UI messages: the server's logoff answer is one.
	const bool bUiMessage = Message.QueueId == UiQueue;
	if (bUiMessage || Phase == EAcNativeSessionPhase::InWorld)
	{
		HandleMessage(Message.Bytes.data(), Message.Bytes.size(), Message.DecalRecordSequence, Now, !bUiMessage,
			Message.StartupAdmission);
	}
}

void FAcNativeSessionWorker::PumpMovement(double Now)
{
	const bool bRanFrame = SmartBoxFrames.Pump(Now,
		[this, Now](bool bEndBeforeSmartBox) { AdvanceMovement(Now, bEndBeforeSmartBox); },
		[this, Now](const FQueuedSmartBoxMessage& Message) { HandleWaitingMessage(Message, Now); });
	if (!bRanFrame || Phase != EAcNativeSessionPhase::InWorld)
	{
		return;
	}
	AcCore::FPlayerMovementSnapshot Movement = PlayerMovement.GetSnapshot();
	if (Decal)
	{
		Decal->PublishPlayerPose(Movement.ObjectId, Movement.Position, Movement.bGrounded, Movement.RunRate);
	}
	{
		FScopeLock Lock(&UpdateMutex);
		bPlayerAirborne = !Movement.bGrounded;
		bPlayerInMidAir = Movement.bInMidAir;
		UpdateObjectVisibilityLocked(Movement.Position.CellId, Now);
	}
	AnnounceForgottenObjects();
	std::vector<AcCore::FRemoteMovementSnapshot> RemoteSnapshot;
	RemoteMovement.CollectSnapshots(RemoteSnapshot);
	if (Decal)
	{
		std::vector<uint32_t> HeldEthereal;
		PlayerMovement.CopyHeldEthereal(HeldEthereal);
		Decal->PublishSimulatedEthereal(WorldState, RemoteSnapshot, HeldEthereal);
	}
#if WITH_EDITOR
	TraceNativeMotionFrame(PlayerMovement, RemoteMovement, RemoteSnapshot);
#endif
	AcNativeMotionCapture::CaptureFrame(PlayerMovement, RemoteMovement, Now);
	AcNativeServerPath::PublishFrame(RemoteMovement, Now);
	std::vector<AcCore::FRemoteObjectAttachment> Attachments;
	RemoteMovement.CollectAttachments(WorldState, Attachments);
	TOptional<FAcNativeViewerPose> Viewer = ResolveViewer(Movement, RemoteSnapshot, Now);
	bool bTeleportComplete = false;
	{
		FScopeLock Lock(&UpdateMutex);
		bTeleportComplete = UpdateTeleportLocked(Now);
		if (Movement.Position.CellId && Movement.Position.CellId != MovementSnapshot.Position.CellId)
		{
			// The release rehearsal's player-path smoke reads this to see a scripted move move the player (#7371).
			UE_LOG(LogAcNativeSession, Log, TEXT("Native player cell 0x%08X"), Movement.Position.CellId);
		}
		if (Movement.ObjectId && Movement.PhysicsState != MovementSnapshot.PhysicsState)
		{
			// #8100: a Hidden (0x4000) or Frozen state the server leaves on the player stops its motion.
			UE_LOG(LogAcNativeSession, Log, TEXT("Native player physics state 0x%08X"), Movement.PhysicsState);
		}
		if (HiddenWatch.Observe(Movement.PhysicsState, PlayerMovement.GetPendingTeleport().has_value(), Now))
		{
			// A feedback report carries this line in its log excerpt.
			UE_LOG(LogAcNativeSession, Warning,
				TEXT("Native player stuck hidden: physics state 0x%08X for %.0f s with no teleport pending; the server has ")
				TEXT("not cleared its teleport Hidden state, so the player cannot move (#8100)"),
				Movement.PhysicsState, HiddenWatch.GetHiddenSeconds(Now));
		}
		const bool bTeleportPending = PlayerMovement.GetPendingTeleport().has_value();
		if (Movement.ObjectId && MotionStallWatch.Observe(Movement.Cursor, Movement.PlaybackGeneration, Movement.StepGate,
				bTeleportPending, Now))
		{
			// #8100: names the update gate that held the player's animation still. A feedback report carries this line.
			const AcCore::FDatMotionClip& Clip = Movement.Cursor->Clip;
			UE_LOG(LogAcNativeSession, Warning,
				TEXT("Native player motion stalled: clip 0x%08X frame %.2f at %.1f fps unchanged for %.0f s; gate=%s ")
				TEXT("physics state 0x%08X cell 0x%08X forward 0x%08X queued=%u (#8100)"),
				Clip.AnimationId, Movement.Cursor->Frame, static_cast<double>(Clip.FrameRate),
				MotionStallWatch.GetStalledSeconds(Now), FAcNativeMotionStallWatch::GetGateName(Movement.StepGate),
				Movement.PhysicsState, Movement.Position.CellId, Movement.Movement.Forward.Command,
				static_cast<uint32>(PlayerMovement.CopyQueuedClips().size()));
		}
		MovementSnapshot = MoveTemp(Movement);
		MovementSnapshotSeconds = Now;
		PublishedViewer = MoveTemp(Viewer);
		PlayDueScriptSoundsLocked(Now);
		PlayTerrainAmbienceLocked(Now);
		RemoteMovementSnapshot.swap(RemoteSnapshot);
		AttachmentSnapshot.swap(Attachments);
		PublishOriginalViewRoomRegistrations();
	}
	if (FlushMovementActions() && bTeleportComplete)
	{
		FScopeLock Lock(&UpdateMutex);
		TeleportHold.Reset();
	}
}

bool FAcNativeSessionWorker::FlushMovementActions()
{
	while (!bCloseRequested.load() && Phase == EAcNativeSessionPhase::InWorld)
	{
		const uint32 Sequence = LastActionSequence.load() + 1u;
		std::vector<uint8_t> Bytes = PlayerMovement.TakeAction(Sequence);
		if (Bytes.empty())
		{
			return true;
		}
#if WITH_EDITOR
		TraceNativeMotionMessage(Bytes);
#endif
		if (!Send(GameQueue, std::move(Bytes)))
		{
			return false;
		}
		LastActionSequence.store(Sequence);
	}
	return false;
}
