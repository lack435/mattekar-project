#pragma once

#include "AcAutopilotAttack.h"
#include "AcAutopilotPath.h"
#include "AcDomain.h"
#include "AcAutopilotDomain.generated.h"

class UAcBridgeSubsystem;
class UAcObjectMirror;

/**
 * The character autopilot for marketing capture (#2892 P2; docs/camera.md "Character autopilot").
 * `ac.Auto.Play <path>` walks the player character through a JSON waypoint path the way a player
 * would: each frame it publishes forward (and run) with a mouse-look heading toward the next
 * waypoint, through UAcBridgeInput, so the authoritative client moves the character and nothing
 * new crosses the protocol. Steering reads this frame's mirrored player pose.
 *
 * `ac.Auto.Record start` samples the character's track while a person plays it (a point every
 * couple of metres); `ac.Auto.Record stop <path>` writes it as a world-anchored path to replay,
 * for walks that are easier to play than to script (doorways, the Holtburg tavern).
 *
 * `ac.Auto.Attack <nearest|selected|0xIID> [height=..] [power=..] [seconds=..] [reach_cm=..] [gait=..]`
 * fights one creature through the same input (FAcAutopilotAttack): select it, draw the weapon, run in,
 * work the combat bar, until it dies or leaves, or the seconds run out. It reads the selection, the
 * combat bar and the nameplate roster from UAcUiModel, which registers later, so those are a frame
 * old; a swing is a second long, so that does not matter.
 *
 * `ac.Auto.Status` prints `AC_AUTO state=idle|starting|playing|done|failed mode=walk|attack
 * waypoint=i/n progress=.. remaining_cm=.. endpoint_cm=.. target=.. swings=.. phase=.. recording=0|1
 * reason=.. file=..`; progress is how far along the path the character is (an attack's share of its
 * seconds), the clock the shot director keys cues to; endpoint_cm is where a finished walk settled,
 * measured from its last point. A character that stops closing on its waypoint for a few
 * seconds (a wall, a closed door) fails rather than running forever, and leaving the world, the
 * bridge going away, or Stop always hands the character back.
 */
UCLASS()
class ACBRIDGE_API UAcAutopilotDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/** Load and start a path file (absolute path). False with OutError when it cannot start. */
	bool Play(const FString& PathFile, FString& OutError);
	/** Fight one creature: Target is nearest, selected or an object id. False with OutError when it cannot start. */
	bool Attack(const FString& Target, const FAcAutopilotAttackSettings& Settings, FString& OutError);
	/** Stop walking or fighting and hand the character back. */
	void Stop();
	/** Start sampling the character's track. False when not in world. */
	bool StartRecording(FString& OutError);
	/** Stop sampling and write the track to an absolute path. */
	bool StopRecording(const FString& OutFile, FString& OutError);
	/** The status line ac.Auto.Status prints. */
	FString DescribeStatus() const;

private:
	void Release();
	void Fail(const FString& Reason);
	/** The character's absolute location and frame (x its front) this tick; false without a pose. */
	bool ResolvePlayer(const FAcFrameContextV2& Ctx, FVector& OutLocation, FTransform& OutFrame) const;
	/** The creature an attack names, from this frame; 0 when there is none. */
	uint32 ResolveAttackTarget(const FAcFrameContextV2& Ctx) const;
	void TickAttack(const FAcFrameContextV2& Ctx, const FVector& Player);
	/** An attack ending with its creature alive deselects it, which stops retail's auto-repeat. */
	void AbortAttack();

	enum class EMode : uint8
	{
		Walk,
		Attack,
	};

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror = nullptr;

	EAcAutopilotState State = EAcAutopilotState::Idle;
	EMode Mode = EMode::Walk;
	/** nearest, selected or an object id, resolved on the first tick. */
	FString AttackTargetSpec;
	uint32 AttackTarget = 0;
	FAcAutopilotAttackSettings AttackSettings;
	FAcAutopilotAttack AttackLoop;
	double AttackNowSeconds = 0.0;
	FAcAutopilotPath Path;
	FString PathFile;
	bool bPendingStart = false;
	double PlaySeconds = 0.0;
	FVector Start{FVector::ZeroVector};
	TArray<FVector> Points;
	FAcAutopilotStep LastStep;
	/** A finished walk's distance from its last point, measured until the next play (#3948). */
	double EndpointCm = 0.0;
	double BestRemainingCm = 0.0;
	double LastImprovementSeconds = 0.0;
	FString Reason;

	bool bInWorld = false;
	bool bRecording = false;
	TArray<FVector> Recorded;
};
