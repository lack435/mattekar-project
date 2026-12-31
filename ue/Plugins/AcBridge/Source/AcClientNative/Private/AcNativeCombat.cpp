#include "AcNativeCombat.h"

#include "AcCore/AcInboundMessages.h"
#include "AcCore/AcItemNames.h"
#include "AcCore/AcMotionInterpreter.h"
#include "AcCore/AcPlayerStateActions.h"
#include "AcCore/AcShadowState.h"
#include "AcNativeWireText.h"
#include "Logging/LogMacros.h"
#include "Math/UnrealMathUtility.h"

using AcCore::ECombatMode;

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeCombat, Log, All);

static constexpr double ModeWaitSeconds = 8.0;
// ACE answers a stance it refuses at once, or after the stance animation under way.
static constexpr double StanceRefusalWatchSeconds = 5.0;
static const TCHAR* const IncompatibleStanceNotice =
	TEXT("You cannot enter that combat mode with the items you are holding.");
static constexpr double AttackWaitSeconds = 15.0;
// GDLE answers the cancel of its repeat within 0.1 s, unless nothing was left to cancel.
static constexpr double RepeatCancelWaitSeconds = 1.0;
// AttackDone's status for a request the server is too busy to take (the retail error "You're too busy!").
static constexpr uint32 ActionsLockedError = 0x1Du;
static constexpr int32 MaximumRefusedAttacks = 5;
static constexpr uint64 AutoRepeatAttackOptionMask = uint64{1} << AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK;
static constexpr uint64 AdvancedCombatOptionMask = uint64{1} << AcCore::AdvancedCombatInterfaceOptionId;
static const TCHAR* const NoTargetNotice = TEXT("You must select a valid combat target before attacking");

// The server's errors that end an automatic attack in retail (ClientCombatSystem::AbortAutomaticAttack's callers).
static bool EndsAutomaticAttack(uint32 ErrorCode)
{
	return ErrorCode == 0x23u || ErrorCode == 0x36u || ErrorCode == 0x3Eu || ErrorCode == 0x43u || ErrorCode == 0x3F7u;
}

static bool IsPhysicalCombat(ECombatMode Mode)
{
	return Mode == ECombatMode::Melee || Mode == ECombatMode::Missile;
}

static FAcNativeCombatStep MakeAttackStep(
	const AcCore::FTargetedAttack& Attack, ECombatMode Mode, uint32 Sequence, double Now)
{
	const bool bMissile = Mode == ECombatMode::Missile;
	UE_LOG(LogAcNativeCombat, Display, TEXT("Attack sent kind=%s target=%08x height=%u power=%.3f sequence=%u"),
		bMissile ? TEXT("missile") : TEXT("melee"), Attack.TargetId, Attack.AttackHeight, Attack.Power, Sequence);
	return {bMissile ? AcCore::EncodeTargetedMissileAttack(Sequence, Attack) :
		AcCore::EncodeTargetedMeleeAttack(Sequence, Attack), nullptr,
		{Attack.TargetId, Sequence, Attack.AttackHeight, Attack.Power, bMissile, Now}};
}

const TCHAR* FAcNativeCombat::DrawAndAttack(const FAcNativeCombatInput& Input, const AcCore::FShadowState& World,
	const AcCore::FCombatMotionState& Motion, double Now)
{
	const ECombatMode Mode = AcCore::GetPlayerCombatMode(World);
	if (Mode == ECombatMode::NonCombat && RequestedMode == ECombatMode::Unknown)
	{
		if (const TCHAR* Refusal = ApplyInput({EAcNativeCombatInputKind::Toggle}, World, Motion, Input.TargetId, Now))
		{
			return Refusal;
		}
	}
	if (!IsPhysicalCombat(RequestedMode == ECombatMode::Unknown ? Mode : RequestedMode))
	{
		// A caster's opening spell is the session's to cast.
		return nullptr;
	}
	FAcNativeCombatInput Press = Input;
	Press.bDrawsWeapon = false;
	const TCHAR* Refusal = ApplyInput(Press, World, Motion, Input.TargetId, Now);
	if (!Refusal)
	{
		// Let go already. A Release of its own would drop it with the advanced interface, which waits for the stance.
		bInputHeld = false;
		WaitingAttack->bKeepsTarget = true;
	}
	return Refusal;
}

const TCHAR* FAcNativeCombat::ApplyInput(const FAcNativeCombatInput& Input, const AcCore::FShadowState& World,
	const AcCore::FCombatMotionState& Motion, uint32 Selection, double Now)
{
	const ECombatMode Mode = AcCore::GetPlayerCombatMode(World);
	switch (Input.Kind)
	{
	case EAcNativeCombatInputKind::Toggle:
	{
		ECombatMode From = Mode;
		if (RequestedMode != ECombatMode::Unknown)
		{
			// Retail's combatMode follows the change as it is sent, not the server's answer, so the key again turns a sent
			// change back. One still waiting for the stance to be ready is only asked for again.
			if (!bModeSent)
			{
				return nullptr;
			}
			UE_LOG(LogAcNativeCombat, Display, TEXT("Stance change turned back mode=%u target=%u"),
				static_cast<uint32>(Mode), static_cast<uint32>(RequestedMode));
			if (WaitingAttack && WaitingAttack->Mode == RequestedMode)
			{
				ClearAttackInput();
			}
			From = RequestedMode;
			RequestedMode = ECombatMode::Unknown;
		}
		const ECombatMode Target = From == ECombatMode::NonCombat ? AcCore::GetDefaultCombatMode(World) :
			ECombatMode::NonCombat;
		const EAcNativeStanceRequest Result = RequestMode(Target, World, Motion, Now);
		if (Result != EAcNativeStanceRequest::Accepted)
		{
			UE_LOG(LogAcNativeCombat, Display, TEXT("Stance toggle refused mode=%u target=%u pending=%u result=%u"),
				static_cast<uint32>(Mode), static_cast<uint32>(Target), static_cast<uint32>(RequestedMode),
				static_cast<uint32>(Result));
		}
		switch (Result)
		{
		case EAcNativeStanceRequest::InPortal:
			return TEXT("You can't enter combat mode while in portal space");
		case EAcNativeStanceRequest::Incompatible:
			// The key asks for the stance of what the player holds, so only a held item that is no caster refuses it.
			if (const AcCore::FShadowObject* Held = AcCore::FindReadiedItem(World))
			{
				StanceRefusal = FString::Printf(TEXT("You can't enter combat mode while wielding the %s"),
					*AcDecodeNativeWireText(AcCore::FormatItemDisplayName(Held->Description.Weenie)));
				return *StanceRefusal;
			}
			return nullptr;
		default:
			return nullptr;
		}
	}
	case EAcNativeCombatInputKind::Mode:
	{
		const ECombatMode Target = static_cast<ECombatMode>(Input.CombatMode);
		switch (RequestMode(Target, World, Motion, Now))
		{
		case EAcNativeStanceRequest::Pending:
			return TEXT("Wait for your stance to change.");
		case EAcNativeStanceRequest::InPortal:
			return TEXT("You can't enter combat mode while in portal space");
		case EAcNativeStanceRequest::Incompatible:
			return Target == ECombatMode::Magic ? TEXT("Wield a wand, staff or orb before entering magic combat mode.") :
				TEXT("You can't enter that combat mode with what you are wielding.");
		default:
			return nullptr;
		}
	}
	case EAcNativeCombatInputKind::Power:
		if (FMath::IsFinite(Input.Power) && Input.Power >= 0.0f && Input.Power <= 1.0f)
		{
			// The player's slider also sets the power of a repeat under way, a plugin's too.
			DesiredPower = Input.Power;
			AttackPower = Input.Power;
			bAttackAtSlider |= Input.bSetsHeldAttack && bInputHeld;
		}
		return nullptr;
	case EAcNativeCombatInputKind::Press:
	{
		if (Input.bDrawsWeapon)
		{
			return DrawAndAttack(Input, World, Motion, Now);
		}
		// A plugin's power belongs to the press right after it, accepted or not; the player's own press uses the slider.
		const float PressPower = PluginPower.value_or(DesiredPower);
		PluginPower.reset();
		const ECombatMode AttackMode = RequestedMode == ECombatMode::Unknown ? Mode : RequestedMode;
		if (!IsPhysicalCombat(AttackMode) || Motion.bInPortal)
		{
			return TEXT("Enter melee or missile combat mode before attacking.");
		}
		// A press during a commenced swing is kept and builds once the swing is done with, as retail's
		// StartAttackRequest does; under auto-repeat that is how a held key charges a repeat past the slider (#7147).
		if (bAttackReplyPending || (IsAttackPending() && !bRestartsRepeat))
		{
			UE_LOG(LogAcNativeCombat, Verbose, TEXT("Attack press refused reply_pending=%d building=%d waiting=%d"),
				bAttackReplyPending, Charge.IsBuilding(), WaitingAttack.has_value());
			return TEXT("Wait for the current attack to finish.");
		}
		// The advanced interface builds without a target and picks one when the attack goes
		// (ClientCombatSystem::StartAttackRequest skips the check, ExecuteAttack makes it).
		const uint32 Target = AcCore::ResolveCombatTarget(World, Selection);
		if ((!Target && !bAdvancedCombat) || Input.Height < AC_ATK_HEIGHT_HIGH || Input.Height > AC_ATK_HEIGHT_LOW)
		{
			return NoTargetNotice;
		}
		ClearRepeatRestart();
		AttackHeight = Input.Height;
		AttackPower = PressPower;
		bAttackAtSlider = false;
		std::optional<double> PressedDuringStanceChange;
		if (Input.StanceAttackPressedAt > 0.0 || RequestedMode != ECombatMode::Unknown)
		{
			PressedDuringStanceChange = Input.StanceAttackPressedAt > 0.0 ? Input.StanceAttackPressedAt : Now;
		}
		WaitingAttack = FWaitingAttack{Target, Input.Height, AttackMode, PressedDuringStanceChange};
		AttackDeadline = Now + AttackWaitSeconds;
		bInputHeld = true;
		return nullptr;
	}
	case EAcNativeCombatInputKind::Release:
		bInputHeld = false;
		Charge.Release(Now);
		// An advanced attack released before the stance was ready to build goes nowhere: retail executes it at
		// once and the stance refuses it (EndAttackRequest, ExecuteAttack).
		if (bAdvancedCombat)
		{
			WaitingAttack.reset();
		}
		return nullptr;
	case EAcNativeCombatInputKind::Height:
		if (Input.Height < AC_ATK_HEIGHT_HIGH || Input.Height > AC_ATK_HEIGHT_LOW)
		{
			return nullptr;
		}
		// With no target yet the bar shows it all the same: the next press goes there.
		AttackHeight = Input.Height;
		if (bInputHeld)
		{
			if (WaitingAttack)
			{
				WaitingAttack->Height = Input.Height;
			}
			Charge.SetHeight(Input.Height);
		}
		return nullptr;
	case EAcNativeCombatInputKind::Cancel:
		if (bAttackReplyPending || bAttackInProgress || IsRepeatingAttack() || Charge.IsBuilding() ||
			WaitingAttack.has_value())
		{
			QueueCancel(TEXT("cancel_input"));
		}
		ClearAttackInput();
		return nullptr;
	}
	return nullptr;
}

void FAcNativeCombat::RequestPluginAttackPower(float Power)
{
	if (FMath::IsFinite(Power) && Power >= 0.0f && Power <= 1.0f)
	{
		PluginPower = Power;
	}
}

void FAcNativeCombat::ObserveCombatMode(ECombatMode Mode, uint64 PlayerOptionBits)
{
	if (Mode != LatchedMode)
	{
		LatchedMode = Mode;
		bAdvancedCombat = (PlayerOptionBits & AdvancedCombatOptionMask) != 0;
	}
}

void FAcNativeCombat::ClearAttackInput()
{
	WaitingAttack.reset();
	Charge.Reset();
	SliderFollowUp.reset();
	PausedAttack.reset();
	bInputHeld = false;
	bRestartsRepeat = false;
}

void FAcNativeCombat::ClearRepeatRestart()
{
	if (bRestartsRepeat)
	{
		bRestartsRepeat = false;
		WaitingAttack.reset();
		Charge.Reset();
	}
}

void FAcNativeCombat::ClearRepeatAttack()
{
	RepeatMode = ECombatMode::Unknown;
	ClearRepeatRestart();
	SliderFollowUp.reset();
	bMeleeSwingInProgress = false;
	bRepeatCompletionPending = false;
	bRepeatPowerPending = false;
	bResendRefusedAttack = false;
	RepeatCharge.Reset();
	HeldRepeatCharge = 0.0f;
}

void FAcNativeCombat::QueueCancel(const TCHAR* Reason)
{
	if (!bCancelPending)
	{
		bCancelPending = true;
		CancelReason = Reason;
	}
}

void FAcNativeCombat::AbortAutomaticAttack(const TCHAR* Reason)
{
	// Kept back for the server's pause, this attack counts as sent.
	PausedAttack.reset();
	// Retail cancels only an attack the server has or repeats; a build still on the client is left to UseTime, which
	// restarts it once the stance is ready again.
	if (!bAttackResponsePending && !bAttackReplyPending && !bAttackInProgress && !IsRepeatingAttack() &&
		!SliderFollowUp)
	{
		return;
	}
	UE_LOG(LogAcNativeCombat, Display, TEXT("Attack aborted reason=%s repeat=%d in_progress=%d reply_pending=%d"),
		Reason, IsRepeatingAttack(), bAttackInProgress, bAttackReplyPending);
	QueueCancel(Reason);
	ClearRepeatAttack();
}

void FAcNativeCombat::ClearSentAttack()
{
	UnansweredAttackTarget = 0;
	bAttackReplyPending = false;
	bAttackInProgress = false;
	AttackStartedAt.reset();
	bMeleeSwingInProgress = false;
	bAttackResponsePending = false;
	SliderFollowUp.reset();
}

FAcNativeCombatStep FAcNativeCombat::CancelServerRepeat(uint32 Sequence, double Now)
{
	UE_LOG(LogAcNativeCombat, Verbose, TEXT("Repeat cancelled for the next attack pressed=%d sequence=%u"),
		WaitingAttack.has_value(), Sequence);
	ClearSentAttack();
	ClearRepeatAttack();
	bAttackResponsePending = true;
	ResponseDeadline = Now + RepeatCancelWaitSeconds;
	return {AcCore::EncodeCancelAttack(Sequence)};
}

EAcNativeStanceRequest FAcNativeCombat::RequestMode(ECombatMode Target, const AcCore::FShadowState& World,
	const AcCore::FCombatMotionState& Motion, double Now)
{
	if (RequestedMode != ECombatMode::Unknown)
	{
		return RequestedMode == Target ? EAcNativeStanceRequest::Accepted : EAcNativeStanceRequest::Pending;
	}
	const ECombatMode Mode = AcCore::GetPlayerCombatMode(World);
	if (Mode == Target)
	{
		return EAcNativeStanceRequest::Accepted;
	}
	if (Mode == ECombatMode::Unknown || !AcCore::IsCombatModeCompatible(World, Target))
	{
		return EAcNativeStanceRequest::Incompatible;
	}
	if (Motion.bInPortal)
	{
		return EAcNativeStanceRequest::InPortal;
	}
	RequestedMode = Target;
	RefusalWatchMode = ECombatMode::Unknown;
	bModeSent = false;
	ModeDeadline = Now + ModeWaitSeconds;
	UE_LOG(LogAcNativeCombat, Display,
		TEXT("Stance requested mode=%u target=%u available=%d pending_actions=%u style=%08x"),
		static_cast<uint32>(Mode), static_cast<uint32>(Target), Motion.bAvailable, Motion.PendingActionCount,
		Motion.Style);
	// The attack under way, or its repeat, would hold the stance out of the ready position until the deadline: the
	// change cancels it, as moving does, and is sent once the server has finished with it (#7431).
	AbortAutomaticAttack(TEXT("stance_change"));
	return EAcNativeStanceRequest::Accepted;
}

FAcNativeCombatStep FAcNativeCombat::ExpireTimedOutAttack(uint32 Sequence, double Now)
{
	if (bAttackInProgress && AttackStartedAt && Now >= *AttackStartedAt + StartedAttackSeconds)
	{
		// Only AttackDone ends a started attack, and item uses are refused until then. Should it never come, end the
		// attack here (#9623).
		UE_LOG(LogAcNativeCombat, Warning, TEXT("Attack ended without the server's AttackDone after %.1f s repeat=%d"),
			GetAttackSeconds(Now), IsRepeatingAttack());
		ClearSentAttack();
		ClearRepeatAttack();
		return {AcCore::EncodeCancelAttack(Sequence), TEXT("The server did not finish the attack.")};
	}
	return {};
}

void FAcNativeCombat::AdvanceAttackPause(double Now, double ServerAttackPause)
{
	AttackPause = ServerAttackPause;
	if (bAttackPauseStarts)
	{
		bAttackPauseStarts = false;
		// The server's own rule: a completion during a pause does not extend it.
		if (Now >= AttackPauseUntil)
		{
			AttackPauseUntil = Now + AttackPause;
		}
	}
}

bool FAcNativeCombat::RetryRefusedAttack()
{
	if (AttackPause <= 0.0 || bAdvancedCombat || RepeatMode == ECombatMode::Unknown ||
		++RefusedAttacks > MaximumRefusedAttacks)
	{
		return false;
	}
	UE_LOG(LogAcNativeCombat, Display, TEXT("Attack refused as busy, sent again after the pause refusals=%d"),
		RefusedAttacks);
	ClearSentAttack();
	bRepeatPowerPending = true;
	bResendRefusedAttack = true;
	return true;
}

FAcNativeCombatStep FAcNativeCombat::SendAttack(const AcCore::FTargetedAttack& Attack, ECombatMode Mode,
	bool bAutoRepeat, uint32 Sequence, double Now)
{
	AttackDeadline = Now + AttackWaitSeconds;
	UnansweredAttackTarget = Attack.TargetId;
	bAttackReplyPending = true;
	bAttackResponsePending = true;
	ResponseDeadline = Now + AttackWaitSeconds;
	const bool bServerQueues = AttackPause > 0.0;
	const bool bPreviousSwingInProgress = bAttackInProgress || bMeleeSwingInProgress ||
		(bServerQueues && RepeatMode != ECombatMode::Unknown);
	ClearRepeatAttack();
	RefusedAttacks = 0;
	RepeatMode = bAutoRepeat ? Mode : ECombatMode::Unknown;
	LastAttack = Attack;
	LastAttackLiveAt = Now;
	const bool bMissile = Mode == ECombatMode::Missile;
	// A server that queues attacks keeps a queued one when its fight ends early and would swing at that old target in
	// the next fight. A follow-up with every attack replaces it.
	// Where a request ends the attack under way, the power goes back to the slider at its AttackDone instead.
	const bool bFollowUp = bServerQueues ? bAutoRepeat :
		((bAutoRepeat || bMissile) && Attack.Power > AttackPower && !bRequestEndsSwing);
	if (bFollowUp && !bAdvancedCombat)
	{
		ESliderFollowUpStage Stage = ESliderFollowUpStage::WaitForChargedSwing;
		if (bServerQueues)
		{
			// Behind a swing under way this attack is itself the queued one, so the follow-up must not replace it yet.
			Stage = bPreviousSwingInProgress ? ESliderFollowUpStage::WaitForPreviousSwing : ESliderFollowUpStage::Ready;
		}
		else if (bMissile)
		{
			Stage = ESliderFollowUpStage::Ready;
		}
		else if (bPreviousSwingInProgress)
		{
			Stage = ESliderFollowUpStage::WaitForPreviousSwing;
		}
		SliderFollowUp = FSliderFollowUp{{Attack.TargetId, Attack.AttackHeight, AttackPower}, Mode, Stage};
	}
	return MakeAttackStep(Attack, Mode, Sequence, Now);
}

FAcNativeCombatStep FAcNativeCombat::Advance(const AcCore::FShadowState& World,
	const AcCore::FCombatMotionState& Motion, uint32 Selection, uint64 PlayerOptionBits, uint32 Sequence, double Now,
	const AcCore::FClientRuleProfile& Rules)
{
	AdvanceAttackPause(Now, Rules.AttackPause);
	bRequestEndsSwing = Rules.bRequestEndsSwing;
	const bool bAttackPaused = Now < AttackPauseUntil;
	using AcCore::IsCombatMotionReady;
	const ECombatMode Mode = AcCore::GetPlayerCombatMode(World);
	ObserveCombatMode(Mode, PlayerOptionBits);
	if (bAttackInProgress && !AttackStartedAt)
	{
		AttackStartedAt = Now;
	}
	if (bAttackReplyPending || bAttackInProgress || IsRepeatingAttack())
	{
		LastAttackLiveAt = Now;
	}
	const bool bSelectionChanged = ObservedSelection != Selection;
	ObservedSelection = Selection;
	const bool bAutoRepeat = (PlayerOptionBits & AutoRepeatAttackOptionMask) != 0;
	if (bRestartsRepeat && !bAutoRepeat)
	{
		ClearRepeatRestart();
	}
	if (RepeatMode != ECombatMode::Unknown && (!bAutoRepeat || Mode != RepeatMode || Motion.bInPortal))
	{
		UE_LOG(LogAcNativeCombat, Display, TEXT("Repeat stopped option=%d mode=%u repeat_mode=%u portal=%d"),
			bAutoRepeat, static_cast<uint32>(Mode), static_cast<uint32>(RepeatMode), Motion.bInPortal);
		ClearRepeatAttack();
	}
	const bool bCancelRepeat = bSelectionChanged && bAutoRepeat &&
		(bAttackReplyPending || bAttackInProgress || IsRepeatingAttack());
	if (bCancelPending || bCancelRepeat)
	{
		const TCHAR* Reason = bCancelPending ? CancelReason : TEXT("selection_changed");
		bCancelPending = false;
		ClearRepeatAttack();
		if (!Motion.bInPortal)
		{
			UE_LOG(LogAcNativeCombat, Display, TEXT("Attack cancel sent reason=%s sequence=%u"), Reason, Sequence);
			return {AcCore::EncodeCancelAttack(Sequence)};
		}
	}
	if (Motion.bInPortal || (Mode != ECombatMode::Unknown && !IsPhysicalCombat(Mode)))
	{
		ClearSentAttack();
	}
	if (FAcNativeCombatStep Expired = ExpireTimedOutAttack(Sequence, Now); !Expired.Bytes.empty())
	{
		return Expired;
	}
	if (RefusalWatchMode != ECombatMode::Unknown)
	{
		if (Now >= RefusalWatchDeadline || Motion.bInPortal)
		{
			RefusalWatchMode = ECombatMode::Unknown;
		}
		else if (Mode == ECombatMode::NonCombat && RequestedMode == ECombatMode::Unknown)
		{
			// Our sent mode confirmed the stance; the server's own CombatMode quality has now undone it.
			UE_LOG(LogAcNativeCombat, Warning, TEXT("Stance refused by the server target=%u"),
				static_cast<uint32>(RefusalWatchMode));
			RefusalWatchMode = ECombatMode::Unknown;
			ClearAttackInput();
			return {{}, IncompatibleStanceNotice};
		}
	}
	if (RequestedMode != ECombatMode::Unknown)
	{
		if (Mode == RequestedMode)
		{
			UE_LOG(LogAcNativeCombat, Display, TEXT("Stance confirmed mode=%u"), static_cast<uint32>(Mode));
			if (bModeSent && (Mode == ECombatMode::Magic || Mode == ECombatMode::Melee))
			{
				RefusalWatchMode = Mode;
				RefusalWatchDeadline = Now + StanceRefusalWatchSeconds;
			}
			RequestedMode = ECombatMode::Unknown;
		}
		else if (Now >= ModeDeadline || Motion.bInPortal ||
			!AcCore::IsCombatModeCompatible(World, RequestedMode))
		{
			UE_LOG(LogAcNativeCombat, Warning,
				TEXT("Stance request ended mode=%u target=%u sent=%d timed_out=%d portal=%d available=%d "
					"pending_actions=%u style=%08x forward_ready=%d maneuver_table=%d"),
				static_cast<uint32>(Mode), static_cast<uint32>(RequestedMode), bModeSent, Now >= ModeDeadline,
				Motion.bInPortal, Motion.bAvailable, Motion.PendingActionCount, Motion.Style,
				Motion.bForwardReady, Motion.bHasManeuverTable);
			if (WaitingAttack && WaitingAttack->Mode == RequestedMode)
			{
				ClearAttackInput();
			}
			RequestedMode = ECombatMode::Unknown;
			return {{}, TEXT("The combat mode change was not confirmed.")};
		}
		else if (!bModeSent && IsCombatMotionReady(Mode, Motion, false))
		{
			bModeSent = true;
			UE_LOG(LogAcNativeCombat, Display, TEXT("Stance sent mode=%u target=%u sequence=%u"),
				static_cast<uint32>(Mode), static_cast<uint32>(RequestedMode), Sequence);
			FAcNativeCombatStep Step;
			Step.Bytes = AcCore::EncodeChangeCombatMode(Sequence, static_cast<uint32>(RequestedMode));
			Step.SentMode = RequestedMode;
			return Step;
		}
	}
	if (UnansweredAttackTarget && Now >= AttackDeadline)
	{
		ClearSentAttack();
		ClearRepeatAttack();
		return {{}, TEXT("The server did not finish the attack.")};
	}
	if (SliderFollowUp && ((SliderFollowUp->Stage == ESliderFollowUpStage::Ready && !bAttackPaused) ||
		SliderFollowUp->Mode != Mode))
	{
		// A second melee order before the charged swing can stall it on GDLE (#7591). When we get AttackDone,
		// the repeat refresh below can restore the slider after completion.
		const FSliderFollowUp FollowUp = *SliderFollowUp;
		SliderFollowUp.reset();
		if (FollowUp.Mode == Mode)
		{
			LastAttack.Power = FollowUp.Attack.Power;
			return MakeAttackStep(FollowUp.Attack, Mode, Sequence, Now);
		}
	}
	if (bAttackInProgress && RepeatCharge.IsBuilding())
	{
		HeldRepeatCharge = FMath::Min(RepeatCharge.GetLevel(Now), LastAttack.Power);
		RepeatCharge.Reset();
	}
	if (bRepeatCompletionPending || bRepeatPowerPending)
	{
		const bool bCompleted = bRepeatCompletionPending;
		bRepeatCompletionPending = false;
		// The server queues the next swing. Retail starts a new meter build at
		// completion. A changed power can wait for motion readiness between swings.
		if (!bAdvancedCombat && !IsAttackPending() &&
			RequestedMode == ECombatMode::Unknown && IsCombatModeCompatible(World, Mode) &&
			AcCore::ResolveCombatTarget(World, Selection) == LastAttack.TargetId)
		{
			if (bCompleted && !bAttackInProgress)
			{
				RepeatCharge.Begin(LastAttack.TargetId, LastAttack.AttackHeight, Motion.Style, Now);
			}
			bRepeatPowerPending = bResendRefusedAttack || LastAttack.Power != AttackPower;
			if (bRepeatPowerPending && bRequestEndsSwing)
			{
				if (!bCompleted)
				{
					return {};
				}
				// Goes on as an attack tapped now, its charge running while the server answers the cancel.
				const FAcNativeCombatStep Cancel = CancelServerRepeat(Sequence, Now);
				WaitingAttack = FWaitingAttack{LastAttack.TargetId, LastAttack.AttackHeight, Mode, Now};
				AttackDeadline = Now + AttackWaitSeconds;
				bAttackAtSlider = false;
				bRestartsRepeat = true;
				return Cancel;
			}
			// A server with a pause takes the new power during its next swing, and refuses it before.
			const bool bServerTakesPower = AttackPause > 0.0 ? !bAttackPaused :
				(!bAttackInProgress && IsCombatMotionReady(Mode, Motion, true));
			if (bRepeatPowerPending && bServerTakesPower)
			{
				bRepeatPowerPending = false;
				bResendRefusedAttack = false;
				LastAttack.Power = AttackPower;
				return MakeAttackStep(LastAttack, Mode, Sequence, Now);
			}
		}
		else
		{
			bRepeatPowerPending = false;
		}
	}
	if (PausedAttack)
	{
		if (Mode == ECombatMode::Unknown || RequestedMode != ECombatMode::Unknown || !IsPhysicalCombat(Mode) ||
			Motion.bInPortal || !AcCore::IsCombatModeCompatible(World, Mode) ||
			(!bAdvancedCombat && AcCore::ResolveCombatTarget(World, Selection) != PausedAttack->TargetId))
		{
			ClearAttackInput();
			return {{}, TEXT("The attack could not be completed with the current target or stance.")};
		}
		if (bAttackPaused)
		{
			return {};
		}
		AcCore::FTargetedAttack Attack = *PausedAttack;
		PausedAttack.reset();
		if (bAdvancedCombat)
		{
			// The advanced interface attacks what is selected when the attack goes, and it goes only now.
			Attack.TargetId = AcCore::ResolveCombatTarget(World, bPausedAttackKeepsTarget ? Attack.TargetId : Selection);
			if (!Attack.TargetId)
			{
				bInputHeld = false;
				return {{}, NoTargetNotice};
			}
		}
		return SendAttack(Attack, Mode, bAutoRepeat, Sequence, Now);
	}
	if (!IsAttackPending())
	{
		return {};
	}
	const uint32 Target = WaitingAttack ? WaitingAttack->TargetId : Charge.GetTarget();
	const ECombatMode AttackMode = WaitingAttack ? WaitingAttack->Mode : Mode;
	const ECombatMode NextMode = RequestedMode == ECombatMode::Unknown ? Mode : RequestedMode;
	// The advanced interface takes its target when the attack goes, so a new selection meanwhile loses nothing.
	const bool bTargetLost = !bAdvancedCombat && AcCore::ResolveCombatTarget(World, Selection) != Target;
	// A cancel the server never finishes stops holding the press back once its own wait is over.
	if (bAttackResponsePending && !bAttackReplyPending && !bAttackInProgress && Now >= ResponseDeadline)
	{
		bAttackResponsePending = false;
	}
	// The deadline bounds the wait for a ready stance; a build already under way lasts as long as it is held, and a
	// press kept behind a swing waits for that swing's AttackDone however long it takes, its wait starting after.
	if (WaitingAttack && bAttackResponsePending)
	{
		AttackDeadline = Now + AttackWaitSeconds;
	}
	if (!IsPhysicalCombat(AttackMode) || AttackMode != NextMode || Motion.bInPortal ||
		!AcCore::IsCombatModeCompatible(World, AttackMode) || bTargetLost ||
		(Now >= AttackDeadline && !Charge.IsBuilding()))
	{
		const bool bPlayerAttack = !bRestartsRepeat;
		ClearAttackInput();
		if (!bPlayerAttack)
		{
			return {};
		}
		return {{}, TEXT("The attack could not be completed with the current target or stance.")};
	}
	if (RequestedMode != ECombatMode::Unknown)
	{
		return {};
	}
	// A server with a pause queues an attack sent during its repeat's swing, so a build goes on through the swing there.
	const bool bBuildsThroughSwing = AttackPause > 0.0 && Charge.IsBuilding() && RepeatMode != ECombatMode::Unknown;
	if (!bBuildsThroughSwing && !IsCombatMotionReady(Mode, Motion, true))
	{
		// Retail's UseTime: a build that loses the ready position starts over once ready again, and with auto-repeat on
		// it cancels the server's repeat, so the held key holds the shots until it comes up (#7147). The rebuild waits
		// for the cancel's AttackDone: a request the server queues before then is dropped with the cancelled swing.
		// With nothing of ours on the server (a first build, say, knocked out by a weapon swap) no AttackDone comes,
		// and retail's rebuild waits only on a sent attack's response, so ours does not wait either (#8087).
		if (Charge.IsBuilding())
		{
			WaitingAttack = FWaitingAttack{Charge.GetTarget(), Charge.GetHeight(), Mode, std::nullopt};
			Charge.Reset();
			AttackDeadline = Now + AttackWaitSeconds;
			if (bAutoRepeat)
			{
				const bool bServerAttack = RepeatMode != ECombatMode::Unknown || bAttackInProgress ||
					bAttackReplyPending || bAttackResponsePending;
				UE_LOG(LogAcNativeCombat, Verbose,
					TEXT("Attack build left the ready position: cancelling the repeat server_attack=%d"), bServerAttack);
				// A restarted repeat rebuilds as a pressed attack does.
				const bool bRestarts = bRestartsRepeat;
				bRestartsRepeat = false;
				ClearRepeatAttack();
				bRestartsRepeat = bRestarts;
				if (bServerAttack)
				{
					bAttackResponsePending = true;
					ResponseDeadline = Now + AttackWaitSeconds;
				}
				return {AcCore::EncodeCancelAttack(Sequence)};
			}
		}
		return {};
	}
	if (WaitingAttack && bAttackResponsePending)
	{
		return {};
	}
	if (WaitingAttack && bRequestEndsSwing && RepeatMode != ECombatMode::Unknown)
	{
		// The swing is over and the server charges its next one.
		return CancelServerRepeat(Sequence, Now);
	}
	if (WaitingAttack && bRequestEndsSwing && bAttackInProgress)
	{
		// A last swing with no repeat behind it is left to finish.
		return {};
	}
	// Let go already, such an attack is sent in this very step.
	const bool bKeepsTarget = WaitingAttack && WaitingAttack->bKeepsTarget;
	if (WaitingAttack)
	{
		// A manual build replaces the repeat meter (retail turns the automatic build into the manual one).
		RepeatCharge.Reset();
		HeldRepeatCharge = 0.0f;
		// An attack pressed while entering the stance charges from the press, even if already released; one released
		// before the stance was ready releases no charge, so it goes at the slider's power.
		const double PressedAt = WaitingAttack->PressedDuringStanceChange.value_or(Now);
		Charge.Begin(Target, WaitingAttack->Height, Motion.Style, PressedAt);
		WaitingAttack.reset();
		if (!bInputHeld)
		{
			Charge.Release(PressedAt);
		}
	}
	// Ordinary: the attack goes once released and charged to the slider's power. Advanced: on release, at the charge
	// reached, to whatever is selected then (ClientCombatSystem::EndAttackRequest, ExecuteAttack).
	std::optional<AcCore::FTargetedAttack> Attack =
		bAdvancedCombat ? Charge.TakeReleased() : Charge.TakeReady(Now, AttackPower, bAttackAtSlider);
	if (!Attack)
	{
		return {};
	}
	if (bAdvancedCombat)
	{
		Attack->TargetId = AcCore::ResolveCombatTarget(World, bKeepsTarget ? Attack->TargetId : Selection);
	}
	if (!Attack->TargetId)
	{
		bInputHeld = false;
		return {{}, NoTargetNotice};
	}
	if (bAttackPaused)
	{
		PausedAttack = *Attack;
		bPausedAttackKeepsTarget = bKeepsTarget;
		return {};
	}
	return SendAttack(*Attack, Mode, bAutoRepeat, Sequence, Now);
}

void FAcNativeCombat::ObserveMoveToObject(uint32 TargetId)
{
	// The server is handling this request. Keep the pending bar up until its combat event.
	if (UnansweredAttackTarget == TargetId)
	{
		UnansweredAttackTarget = 0;
	}
	// A server that walks the player to the target within a started attack (GDLE) is still at it.
	if (bAttackInProgress && LastAttack.TargetId == TargetId)
	{
		AttackStartedAt.reset();
	}
}

void FAcNativeCombat::Observe(const AcCore::FInboundMessage& Message, uint32 PlayerId)
{
	if (RepeatMode == ECombatMode::Melee)
	{
		// ACE starts the first swing with a server motion that sticks to the target and runs the swing as the
		// forward command. GDLE's one-shot action leaves the forward command Ready and uses AttackDone instead.
		if (const auto* Motion = std::get_if<AcCore::FUpdateMotion>(&Message.Payload);
			Motion && Motion->ObjectId == PlayerId && Motion->Update.AutonomousMovement == 0)
		{
			const auto* Movement = std::get_if<AcCore::FInterpretedMotionState>(&Motion->Update.Movement.Motion);
			if (Movement && Movement->StickyTargetId == LastAttack.TargetId)
			{
				const bool bForwardSwing = Movement->ForwardCommandIndex != static_cast<uint16>(AcCore::MotionCommand::Ready);
				bMeleeSwingInProgress |= bForwardSwing || !Movement->Actions.empty();
				if (bForwardSwing && SliderFollowUp && SliderFollowUp->Stage == ESliderFollowUpStage::WaitForChargedSwing)
				{
					SliderFollowUp->Stage = ESliderFollowUpStage::Ready;
				}
			}
		}
	}
	if (const auto* Communication = std::get_if<AcCore::FCommunicationEvent>(&Message.Payload);
		Communication && RepeatMode != ECombatMode::Unknown &&
		(!Communication->Envelope || Communication->Envelope->ObjectId == PlayerId))
	{
		const auto* Error = std::get_if<AcCore::FCommunicationError>(&Communication->Payload);
		if (Error && EndsAutomaticAttack(Error->ErrorCode))
		{
			AbortAutomaticAttack(TEXT("server_error"));
		}
	}
	const auto* Event = std::get_if<AcCore::FMagicCombatEvent>(&Message.Payload);
	if (!Event || (Event->Envelope && Event->Envelope->ObjectId != PlayerId))
	{
		return;
	}
	using AcCore::EMagicCombatEventType;
	switch (Event->Type)
	{
	case EMagicCombatEventType::CommenceAttack:
		UE_LOG(LogAcNativeCombat, Verbose, TEXT("Attack commenced repeat=%d held=%d"),
			RepeatMode != ECombatMode::Unknown, bInputHeld);
		bAttackInProgress = true;
		AttackStartedAt.reset();
		if (SliderFollowUp && SliderFollowUp->Stage == ESliderFollowUpStage::WaitForPreviousSwing)
		{
			break;
		}
		UnansweredAttackTarget = 0;
		bAttackReplyPending = false;
		if (SliderFollowUp)
		{
			SliderFollowUp->Stage = ESliderFollowUpStage::Ready;
		}
		break;
	case EMagicCombatEventType::AttackDone:
	{
		const auto* Done = std::get_if<AcCore::FAttackDone>(&Event->Payload);
		UE_LOG(LogAcNativeCombat, Verbose, TEXT("Attack done status=%u repeat=%d held=%d"),
			Done ? Done->WireStatus : 0u, RepeatMode != ECombatMode::Unknown, bInputHeld);
		bAttackPauseStarts = true;
		if (Done && Done->WireStatus == ActionsLockedError && RetryRefusedAttack())
		{
			break;
		}
		if (SliderFollowUp && SliderFollowUp->Stage == ESliderFollowUpStage::WaitForPreviousSwing &&
			Done && Done->WireStatus == 0)
		{
			// The server was already swinging when this charge went out. Keep the pending order and
			// wait for its own swing or completion before restoring the slider.
			bAttackInProgress = false;
			AttackStartedAt.reset();
			bMeleeSwingInProgress = false;
			// A server that queues has now taken this attack up, so the follow-up can go as soon as its pause ends.
			SliderFollowUp->Stage = AttackPause > 0.0 ? ESliderFollowUpStage::Ready :
				ESliderFollowUpStage::WaitForChargedSwing;
			break;
		}
		ClearSentAttack();
		if (bRestartsRepeat)
		{
			// The cancelled repeat's own end, whatever its status.
			break;
		}
		// Retail can abort the repeat on a failed completion before selection changes.
		if (Done && Done->WireStatus)
		{
			if (RepeatMode != ECombatMode::Unknown)
			{
				QueueCancel(TEXT("failed_completion"));
			}
			ClearRepeatAttack();
		}
		else
		{
			bRepeatCompletionPending = RepeatMode != ECombatMode::Unknown;
			RefusedAttacks = 0;
		}
		break;
	}
	case EMagicCombatEventType::PlayerDeath:
		if (!Event->IsDeathOf(PlayerId))
		{
			break;
		}
		ClearAttackInput();
		ClearSentAttack();
		ClearRepeatAttack();
		// The server puts the dead player in peace; a stance change still waiting has nothing left to wait for.
		RequestedMode = ECombatMode::Unknown;
		// ...and that peace is not a refusal of the stance the player just entered.
		RefusalWatchMode = ECombatMode::Unknown;
		break;
	default:
		break;
	}
}

AcCombatBar FAcNativeCombat::MakeBar(ECombatMode Mode, double Now, uint64 PlayerOptionBits,
	std::optional<float> JumpCharge) const
{
	AcCombatBar Bar{};
	if (JumpCharge)
	{
		Bar.power_bar_mode = AC_POWER_BAR_JUMP;
		Bar.charge_power = *JumpCharge;
		Bar.flags = AC_COMBAT_BAR_BUILDING | AC_COMBAT_BAR_REQUEST_HELD;
	}
	else if (IsPhysicalCombat(Mode))
	{
		Bar.attack_height = AttackHeight;
		// The advanced interface carries an attack on the separate power bar from its build until the server is done
		// with it, the meter holding the released power meanwhile (AttemptStartBuildingAttack, HandleCommenceAttackEvent).
		const bool bAdvancedAttack = bAdvancedCombat && (Charge.IsBuilding() || bAttackReplyPending || bAttackInProgress);
		Bar.power_bar_mode = bAdvancedAttack ? AC_POWER_BAR_ADVANCED_COMBAT : AC_POWER_BAR_COMBAT;
		Bar.desired_power = DesiredPower;
		const float RepeatLevel = RepeatCharge.IsBuilding() ?
			FMath::Min(RepeatCharge.GetLevel(Now), LastAttack.Power) : HeldRepeatCharge;
		const bool bManualCharge = Charge.IsBuilding();
		const float ManualLevel = bAttackAtSlider && !bAdvancedCombat ? FMath::Min(Charge.GetLevel(Now), AttackPower)
			: Charge.GetLevel(Now);
		Bar.charge_power = bManualCharge ? ManualLevel : (bAdvancedAttack ? LastAttack.Power : RepeatLevel);
		Bar.requested_power = AttackPower;
		const bool bAutoRepeat = (PlayerOptionBits & AutoRepeatAttackOptionMask) != 0;
		const bool bUseCharge = (PlayerOptionBits & (uint64{1} << AcCore::UseCombatChargeOptionId)) != 0;
		Bar.flags = ((bManualCharge || RepeatCharge.IsBuilding()) ? AC_COMBAT_BAR_BUILDING : 0) |
			(bAttackInProgress ? AC_COMBAT_BAR_ATTACK_IN_PROGRESS : 0) |
			(bAttackReplyPending ? AC_COMBAT_BAR_SERVER_PENDING : 0) |
			(bInputHeld ? AC_COMBAT_BAR_REQUEST_HELD : 0) |
			// #7443: a repeat is armed from its attack's send until it stops or pauses (a move, #7431).
			(IsRepeatingAttack() ? AC_COMBAT_BAR_REPEATING : 0) |
			(bAutoRepeat ? AC_COMBAT_BAR_AUTO_REPEAT_OPTION : 0) |
			(bUseCharge ? AC_COMBAT_BAR_USE_CHARGE_OPTION : 0);
	}
	return Bar;
}
