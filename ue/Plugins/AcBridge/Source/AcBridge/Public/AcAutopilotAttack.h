#pragma once

#include "CoreTypes.h"
#include "Containers/UnrealString.h"
#include "Math/Vector.h"

/**
 * The autopilot's attack loop for creature shots (#2892 P2; docs/camera.md "Character autopilot"):
 * fight one creature the way a player does, through the same input a player uses. Each frame it
 * keeps the creature selected, draws the weapon once if the character is at peace, runs in to
 * reach, faces the creature and works the combat bar: press, hold while the bar charges to the
 * requested power, release, then wait for the swing to finish before the next press (with retail's
 * auto-repeat on, the client keeps swinging by itself and the loop just waits). The client and
 * server stay authoritative for every swing, hit and death.
 *
 * Pure over its inputs (the domain fills FAcAutopilotAttackView from the mirrored frame and the UI
 * model) so it is testable without a client.
 */

enum class EAcAutopilotStance : uint8
{
	/** Peace, or no combat bar yet. */
	None,
	Melee,
	Missile,
	/** The character wields a caster: the bar is the spell bar, so there is nothing to swing. */
	Magic,
};

struct ACBRIDGE_API FAcAutopilotAttackSettings
{
	/** AcAttackHeight: 1 high, 2 medium, 3 low. */
	uint32 Height = 2;
	/** Hold each press until the bar has charged this far, in [0, 1]; the client swings at this or its slider, whichever is higher. */
	float Power = 1.0f;
	/** Stop after this long; 0 fights until the creature dies or leaves. */
	double Seconds = 0.0;
	/** How close (edge to edge) to run in before swinging, cm; 0 takes the stance's own reach. */
	double ReachCm = 0.0;
	bool bRun = true;
	/** Face the creature while in reach. Off leaves the heading to the client and server, as a player who only presses attack. */
	bool bSteer = true;

	/** Parse `key=value` arguments (height=high|medium|low power=.. seconds=.. reach_cm=.. gait=run|walk steer=on|off). */
	bool ParseArguments(const TArray<FString>& Arguments, FString& OutError);
};

/** What the loop sees this frame. Positions are absolute world cm. */
struct FAcAutopilotAttackView
{
	double NowSeconds = 0.0;
	FVector Player{FVector::ZeroVector};
	/** The creature is in this frame's object table. */
	bool bTargetPresent = false;
	/** Its mirrored actor was found, so Target holds its place. */
	bool bTargetLocated = false;
	FVector Target{FVector::ZeroVector};
	/** The creature's horizontal half-size, cm: a big creature is in reach from further off. */
	double TargetRadiusCm = 0.0;
	bool bTargetSelected = false;
	bool bTargetHealthValid = false;
	float TargetHealth = 1.0f;
	EAcAutopilotStance Stance = EAcAutopilotStance::None;
	/** The combat bar is charging, swinging, waiting on the server, queued or repeating. */
	bool bBarBusy = false;
};

/** This frame's command. */
struct FAcAutopilotAttackCommand
{
	/** AcInputButtons to hold (FORWARD/RUN while running in, ATTACK while charging). */
	uint32 Buttons = 0;
	/** The heading that faces the creature (AC degrees); valid with bSteer. */
	bool bSteer = false;
	float HeadingDeg = 0.0f;
	/** Ask the client to select the creature this frame. */
	bool bSelect = false;
	/** Pulse the combat/peace toggle this frame (draw the weapon). */
	bool bToggleStance = false;
	bool bFinished = false;
	bool bFailed = false;
	/** Why it finished or failed (target_dead, target_gone, time, no_combat_stance, ...). */
	FString Reason;
};

class ACBRIDGE_API FAcAutopilotAttack
{
public:
	/** Melee reach past the creature's own size (the character's radius and a little): inside it ACE swings without a move-to. */
	static constexpr double MeleeReachCm = 150.0;
	static constexpr double MissileReachCm = 2500.0;

	void Start(const FAcAutopilotAttackSettings& InSettings, double NowSeconds);
	FAcAutopilotAttackCommand Tick(const FAcAutopilotAttackView& View);
	/** The input refused this frame's stance toggle (its lock was busy): ask again next frame. */
	void RetryStanceToggle() { bToggled = false; }

	int32 GetSwings() const { return Swings; }
	/** stance|approach|charge|recover|wait, for the status line. */
	const TCHAR* GetPhaseName() const;
	/** Seconds-based progress in [0, 1] when Seconds is set, else 0 until it finishes. */
	double GetProgress(double NowSeconds) const;

private:
	enum class EPhase : uint8
	{
		Wait,
		Stance,
		Approach,
		Charge,
		Recover,
	};

	FAcAutopilotAttackSettings Settings;
	EPhase Phase = EPhase::Wait;
	double StartSeconds = 0.0;
	double LastSelectSeconds = -1.0e9;
	bool bToggled = false;
	double ToggledSeconds = 0.0;
	bool bApproaching = false;
	/** The closest the character could get, once a run-in stalled against the creature. */
	double BlockedReachCm = 0.0;
	double BestDistanceCm = 0.0;
	double LastCloserSeconds = 0.0;
	double PressSeconds = 0.0;
	double ReleaseSeconds = -1.0e9;
	int32 Swings = 0;
	float LastHeadingDeg = 0.0f;
};
