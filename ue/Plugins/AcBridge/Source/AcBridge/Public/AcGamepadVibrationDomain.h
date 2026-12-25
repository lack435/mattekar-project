#pragma once

#include "AcDomain.h"
#include "AcGamepadVibrationDomain.generated.h"

class UAcBridgeSubsystem;
class UAcTeleportGate;
class UAcUiModel;
enum class EInputDeviceConnectionState : uint8;
struct FAcUiCombatHit;
struct FAcUiVitalChange;

/** What the pad's motors do, from what happens to the player (#9506), apart from the world so it can be tested. */
class ACBRIDGE_API FAcGamepadVibration final
{
public:
	/** Each 0 to 1. */
	struct FMotors
	{
		/** The left grip's, slow and heavy. */
		float Large = 0.0f;
		/** The right grip's, quick and light. */
		float Small = 0.0f;
	};

	struct FInputs
	{
		/** The player is playing with the pad: not in a menu, in another program, behind a portal or on the keyboard. */
		bool bPlays = false;
		/** Zero while unknown, as is the level. */
		int32 Health = 0;
		int32 HealthMax = 0;
		int32 Level = 0;
		bool bFalling = false;
		/** FAcGamepadSettings::VibrationStrength. */
		float Strength = 1.0f;
	};

	/** The player lost ShareOfHealth (0 to 1) to an attack. */
	void TakeHit(float ShareOfHealth);
	/** The game told of a change to a vital outside a weapon's hit: a spell that takes the player's health is a hit. */
	void TakeVitalChange(const FAcUiVitalChange& Change, int32 HealthMax);
	/** The player's attack took ShareOfHealth of its target's. */
	void LandHit(float ShareOfHealth, bool bCritical);
	/** The motors now. Nothing plays, and nothing waits to, while the player does not play with the pad or it is off. */
	FMotors Update(const FInputs& Inputs, float DeltaSeconds);
	void Stop() { Pulse = {}; }
	/** The hardest hit at Strength, for a player who sets it. */
	static FMotors GetSample(float Strength);

private:
	struct FPulse
	{
		FMotors Peak;
		float Seconds = 0.0f;
		/** Each beat starts at the peak and fades out. */
		int32 Beats = 1;
		float Age = 0.0f;

		float GetLevel() const;
	};
	/** One at a time: a weaker one never cuts a stronger one short. */
	void Play(const FPulse& Next);
	static FPulse MakeHit(float ShareOfHealth);

	FPulse Pulse;
	int32 LastHealth = 0;
	int32 LastHealthMax = 0;
	int32 LastLevel = 0;
	/** Since the player last fell, and last took a hit the game told of. */
	float SinceFall = 1000.0f;
	float SinceHit = 1000.0f;
};

/**
 * #9506: vibrates the pad for a hit taken, a heavy one landed, a landing that hurts, death and a new level, by Settings >
 * Gamepad's strength. Only what the client already shows decides; nothing is sent. After the teleport gate, and after the
 * UI model and the character, all of which it reads.
 */
UCLASS()
class ACBRIDGE_API UAcGamepadVibrationDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/** One short shake at Strength, on any screen: a menu does not stop it. None at 0. */
	void PlaySample(float Strength);
	/** What the pad does now (the simulated pad's readout). */
	FAcGamepadVibration::FMotors GetMotors() const;

private:
	UFUNCTION() void HandleCombatHit(const FAcUiCombatHit& Hit);
	void HandleVitalChange(const FAcUiVitalChange& Change);
	void HandleDeviceChange(EInputDeviceConnectionState State, FPlatformUserId User, FInputDeviceId Device);
	void Send(const FAcGamepadVibration::FMotors& Now);
	class APlayerController* FindPlayer();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiModel> UiModel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcTeleportGate> TeleportGate = nullptr;
	FAcGamepadVibration Vibration;
	FAcGamepadVibration::FMotors Motors;
	/** The engine's own force feedback, one for each motor; 0 while still. */
	TWeakObjectPtr<class APlayerController> Player;
	uint64 LargeHandle = 0;
	uint64 SmallHandle = 0;
	/** The engine ends a sample by itself. */
	uint64 LargeSampleHandle = 0;
	uint64 SmallSampleHandle = 0;
	FAcGamepadVibration::FMotors Sample;
	double SampleEndSeconds = 0.0;
	FDelegateHandle VitalChangeHandle;
	FDelegateHandle DeviceChangeHandle;
};
