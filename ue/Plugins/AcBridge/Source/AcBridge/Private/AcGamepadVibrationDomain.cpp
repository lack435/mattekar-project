#include "AcGamepadVibrationDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterModel.h"
#include "AcFootfallClock.h"
#include "AcFrameContext.h"
#include "AcGamepad.h"
#include "AcTeleportGate.h"
#include "AcUiModel.h"

#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/PlatformTime.h"

/** A smaller share of health lost is a scratch: nothing. */
static constexpr float SmallestHit = 0.02f;
/** A hit this large shakes as hard as any. */
static constexpr float LargestHit = 0.35f;
/** Of the target's health, for a hit that is no critical one. */
static constexpr float HeavyHit = 0.25f;
/** The server tells of a landing's damage this long after it, at most. */
static constexpr float LandingSeconds = 1.0f;
/** Health lost this near a hit is that hit's. */
static constexpr float HitSeconds = 0.5f;
static constexpr float SampleSeconds = 0.18f;

float FAcGamepadVibration::FPulse::GetLevel() const
{
	return Seconds > 0.0f && Age < Seconds ? 1.0f - FMath::Frac(Age / Seconds * Beats) : 0.0f;
}

void FAcGamepadVibration::Play(const FPulse& Next)
{
	const float Level = Pulse.GetLevel();
	if (FMath::Max(Next.Peak.Large, Next.Peak.Small) >= FMath::Max(Pulse.Peak.Large, Pulse.Peak.Small) * Level)
	{
		Pulse = Next;
	}
}

FAcGamepadVibration::FPulse FAcGamepadVibration::MakeHit(float ShareOfHealth)
{
	const float Force = FMath::GetMappedRangeValueClamped(FVector2f(SmallestHit, LargestHit), FVector2f(0.25f, 1.0f), ShareOfHealth);
	return {{0.8f * Force, 0.5f * Force}, 0.12f + 0.13f * Force};
}

void FAcGamepadVibration::TakeHit(float ShareOfHealth)
{
	SinceHit = 0.0f;
	if (ShareOfHealth >= SmallestHit)
	{
		Play(MakeHit(ShareOfHealth));
	}
}

void FAcGamepadVibration::TakeVitalChange(const FAcUiVitalChange& Change, int32 HealthMax)
{
	if (Change.bOutgoing || Change.bRestore || Change.Vital != EAcUiVital::Health || HealthMax <= 0)
	{
		return;
	}
	// One that ticks (a poison) says so once a few seconds, which would only annoy; one that names nobody is the player's
	// own spell, paid for in health. Neither is a hit, nor a landing.
	const bool bHit = !Change.bPeriodic && !Change.Name.IsEmpty();
	TakeHit(bHit ? static_cast<float>(Change.Amount) / HealthMax : 0.0f);
}

void FAcGamepadVibration::LandHit(float ShareOfHealth, bool bCritical)
{
	if (bCritical)
	{
		Play({{0.3f, 0.5f}, 0.14f});
	}
	else if (ShareOfHealth >= HeavyHit)
	{
		Play({{0.0f, 0.45f}, 0.1f});
	}
}

FAcGamepadVibration::FMotors FAcGamepadVibration::Update(const FInputs& Inputs, float DeltaSeconds)
{
	SinceFall = Inputs.bFalling ? 0.0f : SinceFall + DeltaSeconds;
	SinceHit += DeltaSeconds;
	// A maximum that drops, as when a spell runs out, takes health with it and hurts nobody.
	const int32 Lost = Inputs.HealthMax > 0 && (Inputs.HealthMax == LastHealthMax || Inputs.Health <= 0)
		? LastHealth - Inputs.Health : 0;
	if (Lost > 0 && Inputs.Health <= 0)
	{
		Play({{0.8f, 0.4f}, 0.8f});
	}
	else if (const float Share = static_cast<float>(Lost) / FMath::Max(Inputs.HealthMax, 1);
		Share >= SmallestHit && !Inputs.bFalling && SinceFall <= LandingSeconds && SinceHit > HitSeconds)
	{
		Play(MakeHit(Share));
		SinceFall = LandingSeconds + 1.0f;
	}
	if (LastLevel > 0 && Inputs.Level > LastLevel)
	{
		Play({{0.15f, 0.4f}, 0.45f, 2});
	}
	LastHealth = Inputs.HealthMax > 0 ? Inputs.Health : 0;
	LastHealthMax = Inputs.HealthMax;
	LastLevel = Inputs.Level;

	if (!Inputs.bPlays || Inputs.Strength <= 0.0f || !AcGamepad::IsEnabled())
	{
		Stop();
		return {};
	}
	const float Level = Pulse.GetLevel() * FMath::Min(Inputs.Strength, 1.0f);
	const FMotors Now{Pulse.Peak.Large * Level, Pulse.Peak.Small * Level};
	Pulse.Age += DeltaSeconds;
	return Now;
}

FAcGamepadVibration::FMotors FAcGamepadVibration::GetSample(float Strength)
{
	const float Level = AcGamepad::IsEnabled() ? FMath::Clamp(Strength, 0.0f, 1.0f) : 0.0f;
	const FMotors Peak = MakeHit(LargestHit).Peak;
	return {Peak.Large * Level, Peak.Small * Level};
}

void UAcGamepadVibrationDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	UiModel = Owner.GetUiModel();
	TeleportGate = Owner.GetDomain<UAcTeleportGate>();
	if (UiModel)
	{
		UiModel->OnCombatHit.AddUniqueDynamic(this, &UAcGamepadVibrationDomain::HandleCombatHit);
		VitalChangeHandle = UiModel->OnVitalChange.AddUObject(this, &UAcGamepadVibrationDomain::HandleVitalChange);
	}
	DeviceChangeHandle = IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().AddUObject(
		this, &UAcGamepadVibrationDomain::HandleDeviceChange);
}

void UAcGamepadVibrationDomain::Deinitialize()
{
	OnBridgeLost();
	IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().Remove(DeviceChangeHandle);
	if (UiModel)
	{
		UiModel->OnCombatHit.RemoveDynamic(this, &UAcGamepadVibrationDomain::HandleCombatHit);
		UiModel->OnVitalChange.Remove(VitalChangeHandle);
	}
	TeleportGate = nullptr;
	UiModel = nullptr;
	Subsystem = nullptr;
}

void UAcGamepadVibrationDomain::OnBridgeLost()
{
	Vibration = {};
	Send({});
}

void UAcGamepadVibrationDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const UAcBridgeInput* const Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (!Ctx.bInWorld || !Input || !UiModel)
	{
		OnBridgeLost();
		return;
	}
	const FAcUiVitals& Vitals = UiModel->GetVitals();
	const UAcCharacterModel* const Character = Subsystem->GetCharacterModel();
	const FAcAnimatedObjectPresentationFrameV1* const Self = Ctx.PresentationFrame().FindObject(Ctx.PlayerGuid);
	FAcGamepadVibration::FInputs Now;
	// Off while the game does not take the pad's buttons: a menu, a text field, another program in front.
	Now.bPlays = Input->GetLastInputDevice() == EAcInputDevice::Gamepad && Input->CanUseGamepadCrosses() &&
		!(TeleportGate && TeleportGate->IsHolding());
	Now.Health = Vitals.bValid ? Vitals.HealthCurrent : 0;
	Now.HealthMax = Vitals.bValid ? Vitals.HealthMax : 0;
	Now.Level = Character && Character->IsValid() ? Character->GetLevel() : 0;
	Now.bFalling = Self && FAcFootfallClock::IsAirborneMotion(Self->Object.anim_state);
	Now.Strength = Input->GetGamepadSettings().VibrationStrength;
	Send(Vibration.Update(Now, Dt));
}

void UAcGamepadVibrationDomain::HandleCombatHit(const FAcUiCombatHit& Hit)
{
	if (Hit.bEvasion || Hit.Amount <= 0 || Hit.Vital != EAcUiVital::Health)
	{
		return;
	}
	if (Hit.bOutgoing)
	{
		Vibration.LandHit(Hit.HealthFraction, Hit.bCritical);
	}
	else if (UiModel && UiModel->GetVitals().HealthMax > 0)
	{
		Vibration.TakeHit(static_cast<float>(Hit.Amount) / UiModel->GetVitals().HealthMax);
	}
}

void UAcGamepadVibrationDomain::HandleVitalChange(const FAcUiVitalChange& Change)
{
	if (UiModel)
	{
		Vibration.TakeVitalChange(Change, UiModel->GetVitals().HealthMax);
	}
}

void UAcGamepadVibrationDomain::HandleDeviceChange(EInputDeviceConnectionState, FPlatformUserId, FInputDeviceId)
{
	Vibration.Stop();
	Send({});
	PlaySample(0.0f);
}

void UAcGamepadVibrationDomain::PlaySample(float Strength)
{
	APlayerController* const Controller = FindPlayer();
	if (!Controller)
	{
		return;
	}
	Sample = FAcGamepadVibration::GetSample(Strength);
	SampleEndSeconds = FPlatformTime::Seconds() + SampleSeconds;
	const EDynamicForceFeedbackAction::Type Action = Sample.Large > 0.0f
		? EDynamicForceFeedbackAction::Start : EDynamicForceFeedbackAction::Stop;
	LargeSampleHandle = Controller->PlayDynamicForceFeedback(Sample.Large, SampleSeconds, true, false, true, false, Action,
		LargeSampleHandle);
	SmallSampleHandle = Controller->PlayDynamicForceFeedback(Sample.Small, SampleSeconds, false, true, false, true, Action,
		SmallSampleHandle);
}

FAcGamepadVibration::FMotors UAcGamepadVibrationDomain::GetMotors() const
{
	return FPlatformTime::Seconds() < SampleEndSeconds
		? FAcGamepadVibration::FMotors{FMath::Max(Motors.Large, Sample.Large), FMath::Max(Motors.Small, Sample.Small)} : Motors;
}

APlayerController* UAcGamepadVibrationDomain::FindPlayer()
{
	const UWorld* const World = Subsystem ? Subsystem->GetWorld() : nullptr;
	APlayerController* const First = World ? World->GetFirstPlayerController() : nullptr;
	if (Player != First)
	{
		if (APlayerController* const Previous = Player.Get())
		{
			for (const uint64 Handle : {LargeHandle, SmallHandle, LargeSampleHandle, SmallSampleHandle})
			{
				if (Handle != 0)
				{
					Previous->PlayDynamicForceFeedback(0.0f, 0.0f, true, true, true, true, EDynamicForceFeedbackAction::Stop, Handle);
				}
			}
		}
		Player = First;
		LargeHandle = SmallHandle = LargeSampleHandle = SmallSampleHandle = 0;
	}
	return Player.Get();
}

void UAcGamepadVibrationDomain::Send(const FAcGamepadVibration::FMotors& Now)
{
	const bool bPlays = Now.Large > 0.0f || Now.Small > 0.0f;
	const bool bPlayed = Motors.Large > 0.0f || Motors.Small > 0.0f;
	Motors = Now;
	if (!bPlays && !bPlayed)
	{
		return;
	}
	if (APlayerController* const Controller = FindPlayer())
	{
		const auto Drive = [Controller, bPlays](float Intensity, bool bLarge, uint64& Handle)
		{
			const EDynamicForceFeedbackAction::Type Action = !bPlays ? EDynamicForceFeedbackAction::Stop
				: Handle == 0 ? EDynamicForceFeedbackAction::Start : EDynamicForceFeedbackAction::Update;
			Handle = Controller->PlayDynamicForceFeedback(Intensity, -1.0f, bLarge, !bLarge, bLarge, !bLarge, Action, Handle);
			Handle = bPlays ? Handle : 0;
		};
		Drive(Now.Large, true, LargeHandle);
		Drive(Now.Small, false, SmallHandle);
	}
}
