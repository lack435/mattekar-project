#include "AcAutopilotAttack.h"

#include "AcAutopilotPath.h"
#include "Math/UnrealMathUtility.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// A re-select is asked for at most this often while the client has not taken the last one.
static constexpr double AttackSelectRetrySeconds = 1.0;
// Drawing a weapon takes about a second; a character that has not settled by then has nothing to draw.
static constexpr double AttackStanceSeconds = 5.0;
// The bridge reads the held button on the client's own frame: hold a press long enough to be seen.
static constexpr double AttackMinimumHoldSeconds = 0.1;
// Retail's bar charges from empty to full in this long (re/offsets/combat-bar.md), so a hold of
// Power times it releases at that power; the client swings at max(charge, its slider).
static constexpr double AttackFullChargeSeconds = 0.8;
// After a release the bar takes a moment to show the swing; do not read it idle before then.
static constexpr double AttackRecoverSeconds = 0.5;
// Run in until this much inside reach, so a creature that shuffles does not toggle running every frame.
static constexpr double AttackReachHysteresisCm = 50.0;
// A run-in that stops closing on the creature by this much for this long has met something.
static constexpr double AttackStuckProgressCm = 25.0;
static constexpr double AttackStuckSeconds = 4.0;
// A run-in that stalls this close (in reaches) is against the creature's body, not a wall.
static constexpr double AttackBlockedReachFactor = 2.0;

bool FAcAutopilotAttackSettings::ParseArguments(const TArray<FString>& Arguments, FString& OutError)
{
	for (const FString& Argument : Arguments)
	{
		FString Key;
		FString Value;
		if (!Argument.Split(TEXT("="), &Key, &Value) || Value.IsEmpty())
		{
			OutError = FString::Printf(TEXT("expected key=value, not '%s'"), *Argument);
			return false;
		}
		if (Key == TEXT("height"))
		{
			if (Value == TEXT("high")) { Height = AC_ATK_HEIGHT_HIGH; }
			else if (Value == TEXT("medium")) { Height = AC_ATK_HEIGHT_MEDIUM; }
			else if (Value == TEXT("low")) { Height = AC_ATK_HEIGHT_LOW; }
			else
			{
				OutError = FString::Printf(TEXT("height must be high, medium or low, not '%s'"), *Value);
				return false;
			}
		}
		else if (Key == TEXT("gait"))
		{
			if (Value != TEXT("run") && Value != TEXT("walk"))
			{
				OutError = FString::Printf(TEXT("gait must be run or walk, not '%s'"), *Value);
				return false;
			}
			bRun = Value == TEXT("run");
		}
		else if (Key == TEXT("steer"))
		{
			if (Value != TEXT("on") && Value != TEXT("off"))
			{
				OutError = FString::Printf(TEXT("steer must be on or off, not '%s'"), *Value);
				return false;
			}
			bSteer = Value == TEXT("on");
		}
		else if (Key == TEXT("power") || Key == TEXT("seconds") || Key == TEXT("reach_cm"))
		{
			const double Number = FCString::Atod(*Value);
			if (!Value.IsNumeric() || !FMath::IsFinite(Number) || Number < 0.0)
			{
				OutError = FString::Printf(TEXT("%s must be a number of at least 0, not '%s'"), *Key, *Value);
				return false;
			}
			if (Key == TEXT("power"))
			{
				if (Number > 1.0)
				{
					OutError = FString::Printf(TEXT("power must be 0-1, not '%s'"), *Value);
					return false;
				}
				Power = static_cast<float>(Number);
			}
			else if (Key == TEXT("seconds"))
			{
				Seconds = Number;
			}
			else
			{
				ReachCm = Number;
			}
		}
		else
		{
			OutError = FString::Printf(TEXT("unknown argument '%s' (height, power, seconds, reach_cm, gait, steer)"), *Key);
			return false;
		}
	}
	return true;
}

void FAcAutopilotAttack::Start(const FAcAutopilotAttackSettings& InSettings, double NowSeconds)
{
	*this = FAcAutopilotAttack();
	Settings = InSettings;
	StartSeconds = NowSeconds;
}

const TCHAR* FAcAutopilotAttack::GetPhaseName() const
{
	switch (Phase)
	{
	case EPhase::Stance:
		return TEXT("stance");
	case EPhase::Approach:
		return TEXT("approach");
	case EPhase::Charge:
		return TEXT("charge");
	case EPhase::Recover:
		return TEXT("recover");
	case EPhase::Wait:
	default:
		return TEXT("wait");
	}
}

double FAcAutopilotAttack::GetProgress(double NowSeconds) const
{
	return Settings.Seconds > 0.0 ? FMath::Clamp((NowSeconds - StartSeconds) / Settings.Seconds, 0.0, 1.0) : 0.0;
}

FAcAutopilotAttackCommand FAcAutopilotAttack::Tick(const FAcAutopilotAttackView& View)
{
	FAcAutopilotAttackCommand Command;
	const double Now = View.NowSeconds;
	auto Finish = [&Command](const TCHAR* Reason, bool bFailed)
	{
		Command.Buttons = 0;
		Command.bFinished = !bFailed;
		Command.bFailed = bFailed;
		Command.Reason = Reason;
		return Command;
	};
	// A creature that dies leaves the object table (its corpse is a new object); one the server
	// reports at no health is dead already.
	if (!View.bTargetPresent)
	{
		return Finish(TEXT("target_gone"), false);
	}
	if (View.bTargetSelected && View.bTargetHealthValid && View.TargetHealth <= 0.0f)
	{
		return Finish(TEXT("target_dead"), false);
	}
	if (Settings.Seconds > 0.0 && Now - StartSeconds >= Settings.Seconds)
	{
		return Finish(TEXT("time"), false);
	}
	if (View.Stance == EAcAutopilotStance::Magic)
	{
		return Finish(TEXT("magic_stance"), true);
	}

	if (!View.bTargetSelected && Now - LastSelectSeconds >= AttackSelectRetrySeconds)
	{
		Command.bSelect = true;
		LastSelectSeconds = Now;
	}

	const bool bInStance = View.Stance == EAcAutopilotStance::Melee || View.Stance == EAcAutopilotStance::Missile;
	if (!bInStance)
	{
		if (!bToggled)
		{
			Command.bToggleStance = true;
			bToggled = true;
			ToggledSeconds = Now;
		}
		else if (Now - ToggledSeconds > AttackStanceSeconds)
		{
			return Finish(TEXT("no_combat_stance"), true);
		}
	}

	if (!View.bTargetLocated)
	{
		// Present but not yet mirrored: hold still rather than steer blind.
		Phase = EPhase::Wait;
		return Command;
	}
	const FVector Offset = (View.Target - View.Player) * FVector(1.0, 1.0, 0.0);
	const double DistanceCm = Offset.Size();
	if (DistanceCm > 1.0)
	{
		LastHeadingDeg = AcAutopilotHeadingForDirection(Offset);
	}
	Command.bSteer = true;
	Command.HeadingDeg = LastHeadingDeg;

	const double ReachCm = FMath::Max(BlockedReachCm, View.TargetRadiusCm + (Settings.ReachCm > 0.0 ? Settings.ReachCm
		: View.Stance == EAcAutopilotStance::Missile ? MissileReachCm : MeleeReachCm));
	if (!bApproaching && DistanceCm > ReachCm && Phase != EPhase::Charge)
	{
		bApproaching = true;
		BestDistanceCm = DistanceCm;
		LastCloserSeconds = Now;
	}
	else if (bApproaching && DistanceCm <= FMath::Max(ReachCm - AttackReachHysteresisCm, ReachCm * 0.5))
	{
		bApproaching = false;
	}
	if (bApproaching)
	{
		Phase = EPhase::Approach;
		if (DistanceCm < BestDistanceCm - AttackStuckProgressCm)
		{
			BestDistanceCm = DistanceCm;
			LastCloserSeconds = Now;
		}
		else if (Now - LastCloserSeconds > AttackStuckSeconds)
		{
			if (DistanceCm > AttackBlockedReachFactor * ReachCm)
			{
				return Finish(TEXT("stuck_approaching"), true);
			}
			// Pressed against a creature bigger than its bounds say: this is as close as it gets.
			BlockedReachCm = DistanceCm + AttackReachHysteresisCm;
			bApproaching = false;
		}
		if (bApproaching)
		{
			Command.Buttons = AC_IN_FORWARD | (Settings.bRun ? AC_IN_RUN : 0u);
			return Command;
		}
	}

	// In reach, steer=off leaves the heading alone: a turn is player input, which ends a server move-to (#7283).
	Command.bSteer = Settings.bSteer;
	if (!bInStance || !View.bTargetSelected)
	{
		Phase = bInStance ? EPhase::Wait : EPhase::Stance;
		return Command;
	}
	if (Phase == EPhase::Charge)
	{
		if (Now - PressSeconds < FMath::Max(AttackMinimumHoldSeconds, Settings.Power * AttackFullChargeSeconds))
		{
			Command.Buttons = AC_IN_ATTACK;
			return Command;
		}
		// Releasing is the swing.
		++Swings;
		ReleaseSeconds = Now;
		Phase = EPhase::Recover;
		return Command;
	}
	// With retail's auto-repeat on, the client keeps swinging on its own; the bar stays busy and
	// the next press waits for it.
	if (Now - ReleaseSeconds < AttackRecoverSeconds || View.bBarBusy)
	{
		Phase = EPhase::Recover;
		return Command;
	}
	Phase = EPhase::Charge;
	PressSeconds = Now;
	Command.Buttons = AC_IN_ATTACK;
	return Command;
}
