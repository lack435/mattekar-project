#include "AcWadingAudio.h"

#include "AcBridgeLog.h"
#include "AcWaterWadingWake.h"
#include "Async/Async.h"
#include "Components/AudioComponent.h"
#include "HAL/IConsoleManager.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

static TAutoConsoleVariable<float> CVarWadingVolume(TEXT("ac.audio.WadingVolume"), 1.0f,
	TEXT("Player wading on the World bus. Zero silences the strokes."));

// Each foot sounds its own splash. The next foot down fades the one before it this fast (#9831).
static constexpr float SplashFadeSeconds = 0.08f;
// A walk or a normal run splashes at full level. Feet landing closer together than this each splash more softly,
// so the fastest run does not run together into a roar.
static constexpr float SplashFullPaceSeconds = 0.26f;

bool FAcWadingStride::Advance(const FAcWaterWadingWakeV1& Wake, float DeltaSeconds, const FAcFootfall& Footfall)
{
	if (DeltaSeconds <= 0.0f)
	{
		return false;
	}
	const float Dt = FMath::Min(DeltaSeconds, 0.1f);
	const float Speed = Wake.GetSpeedCmPerSecond();
	const bool bWasMoving = bMoving;
	bMoving = Wake.IsWading() && Speed > (bWasMoving ? FAcWaterWadingWakeV1::StandingSpeedCmPerSecond : 35.0f);

	// The visual wake coasts after a stop. Hold through the short gaps between
	// position updates, then release the swish even if the wake is still moving.
	const FVector Surface = Wake.GetSurfaceAbsoluteCm();
	const bool bTravel = bMoving && (!bWasMoving || FVector::DistSquared2D(Surface, MotionAnchor) >= FMath::Square(3.0));
	if (bTravel)
	{
		MotionAnchor = Surface;
		SinceTravel = 0.0f;
	}
	else
	{
		SinceTravel += Dt;
	}

	const float Effort = FMath::Min(Speed / 480.0f, 1.0f);
	const float Depth = Wake.GetDepth01();
	const float Level = FMath::Sqrt(Effort) * FMath::SmoothStep(0.0f, 0.12f, Depth);
	const float Submerged = FMath::SmoothStep(0.07f, 0.86f, Depth);
	const float Target = IsPushing() ? Level * FMath::Lerp(0.24f, 0.63f, Submerged) : 0.0f;
	const float Response = Target > Push ? 0.075f : 0.105f;
	Push += (Target - Push) * (1.0f - FMath::Exp(-Dt / Response));
	if (Target == 0.0f && Push < 0.005f)
	{
		Push = 0.0f;
	}

	// Let the recording carry its own natural strokes at waist depth.
	Splash = Level * (1.0f - Submerged) * 0.55f;
	if (!bMoving || Footfall.bAirborne)
	{
		Phase = 0.0f;
		return false;
	}
	if (Footfall.bClocked)
	{
		Phase = 0.0f;
		if (Footfall.StepSeconds > 0.0f)
		{
			Splash *= FMath::Sqrt(FMath::Min(Footfall.StepSeconds / SplashFullPaceSeconds, 1.0f));
		}
		return Footfall.bPlant && Splash > 0.01f;
	}
	const float StepsPerSecond = FMath::Min(Speed / 100.0f, FMath::Lerp(0.9f, 1.5f, Effort));
	Phase = bWasMoving ? Phase + StepsPerSecond * Dt : 1.0f;
	if (!bTravel)
	{
		Phase = FMath::Min(Phase, 1.0f);
		return false;
	}
	if (Phase < 1.0f)
	{
		return false;
	}
	Phase -= 1.0f;
	return Splash > 0.01f;
}

void UAcWadingAudio::BeginLoad()
{
	Pending = Async(EAsyncExecution::ThreadPool, []()
	{
		FBank Bank;
		AcPreparedSounds::Load(AcPreparedSounds::ShippedDirectory(TEXT("Wading")), Bank.Sounds, Bank.Error);
		return Bank;
	});
}

void UAcWadingAudio::ConsumeBank()
{
	FBank Bank = Pending.Consume();
	for (AcPreparedSounds::FSound& Sound : Bank.Sounds)
	{
		UAcRuntimeSoundWave* Wave = NewObject<UAcRuntimeSoundWave>(this);
		Wave->InitializeFromRuntimeData(MoveTemp(Sound.Data), Sound.Role == TEXT("push")
			? EAcRuntimeSoundPlayback::Loop : EAcRuntimeSoundPlayback::OneShot);
		if (Sound.Role == TEXT("step"))
		{
			Steps.Add(Wave);
		}
		else if (Sound.Role == TEXT("push"))
		{
			Pushes.Add(Wave);
		}
	}
	if (Steps.IsEmpty() || Pushes.IsEmpty())
	{
		UE_LOG(LogAcAudio, Warning, TEXT("[audio] incomplete wading bank: %s"), *Bank.Error);
	}
}

static UAudioComponent* PlayWadingTake(const TArray<TObjectPtr<UAcRuntimeSoundWave>>& Takes,
	int32& Last, float Gain, UAcWadingAudio::FSpawn Spawn)
{
	if (Takes.IsEmpty())
	{
		return nullptr;
	}
	const int32 Index = Last == INDEX_NONE ? FMath::RandHelper(Takes.Num()) :
		(Last + FMath::RandRange(1, FMath::Max(1, Takes.Num() - 1))) % Takes.Num();
	UAudioComponent* Voice = Spawn(*Takes[Index], Gain);
	if (Voice)
	{
		Last = Index;
	}
	return Voice;
}

void UAcWadingAudio::Update(const FAcWaterWadingWakeV1& Wake, const FVector& Location,
	float DeltaSeconds, const FAcFootfall& Footfall, FSpawn Spawn)
{
	if (Pending.IsValid() && Pending.IsReady())
	{
		ConsumeBank();
	}
	const float Volume = CVarWadingVolume.GetValueOnGameThread();
	if (Volume <= 0.0f)
	{
		Stop();
		return;
	}

	const bool bSplash = Stride.Advance(Wake, DeltaSeconds, Footfall);
	UAudioComponent* Push = PushVoice.Get();
	if (Stride.GetPushGain() <= 0.0f)
	{
		if (Push)
		{
			Push->Stop();
			PushVoice.Reset();
		}
	}
	else
	{
		if (Stride.IsPushing() && (!Push || !Push->IsPlaying()))
		{
			Push = PlayWadingTake(Pushes, LastPush, 1.0f, Spawn);
			PushVoice = Push;
			if (Push)
			{
				Push->AdjustVolume(0.0f, 0.001f);
			}
		}
		if (Push)
		{
			// Keep the loop at the player's waterline as the camera passes
			// earlier steps. The bus owns distance falloff and occlusion.
			if (Wake.IsWading())
			{
				Push->SetWorldLocation(Location);
			}
			Push->AdjustVolume(0.035f, Volume * Stride.GetPushGain());
		}
	}
	if (bSplash)
	{
		if (UAudioComponent* Step = StepVoice.Get())
		{
			Step->FadeOut(SplashFadeSeconds, 0.0f);
		}
		StepVoice = PlayWadingTake(Steps, LastStep, Volume * Stride.GetSplashGain(), Spawn);
		if (AcFootstepDebugLevel() > 0)
		{
			UE_LOG(LogAcAudio, Log, TEXT("AC_FOOTSTEP audio splash take=%d started=%d step=%.3f gain=%.3f"),
				LastStep + 1, StepVoice.IsValid() ? 1 : 0, Footfall.StepSeconds, Stride.GetSplashGain());
		}
	}
}

void UAcWadingAudio::Stop()
{
	Stride = FAcWadingStride();
	if (UAudioComponent* Step = StepVoice.Get())
	{
		Step->Stop();
	}
	if (UAudioComponent* Push = PushVoice.Get())
	{
		Push->Stop();
	}
	StepVoice.Reset();
	PushVoice.Reset();
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWadingAudioTest, "Mattekar.Audio.Wading",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWadingAudioTest::RunTest(const FString& Parameters)
{
	FAcWaterWadingWakeV1 Wake;
	FAcWadingStride Stride;
	FAcWaterWadingSampleV1 Sample;
	Sample.bBodyValid = true;
	Sample.bWaterlineValid = true;
	Sample.bOverrideVelocity = true;
	Sample.Dt = 0.05f;
	const auto Tick = [&](float Depth, float Speed)
	{
		Sample.ClockSeconds += Sample.Dt;
		Sample.WaterlineAbsoluteCm = Depth;
		Sample.VelocityCmPerSecond = FVector(Speed, 0, 0);
		Sample.BodyAbsoluteCm.X += Speed * Sample.Dt;
		Wake.Update(Sample);
		return Stride.Advance(Wake, Sample.Dt);
	};

	TestFalse(TEXT("Dry movement is quiet"), Tick(0, 320));
	TestFalse(TEXT("Idle water rings stay quiet"), Tick(89, 0));
	TestFalse(TEXT("Idle body sway stays quiet"), Tick(89, 22));
	TestTrue(TEXT("First shallow step"), Tick(15, 130));
	TestTrue(TEXT("Shallows favour splashes"), Stride.GetSplashGain() > Stride.GetPushGain());
	TestFalse(TEXT("Standing stops new sounds"), Tick(89, 0));
	TestFalse(TEXT("No added step at waist depth"), Tick(89, 260));
	TestTrue(TEXT("Deep water brings the swish up"), Stride.GetPushGain() > Stride.GetSplashGain());
	for (int32 Index = 0; Index < 100; ++Index)
	{
		TestFalse(TEXT("Deep travel does not retrigger strokes"), Tick(89, 260));
		TestTrue(TEXT("Continuous movement keeps pushing"), Stride.IsPushing() && Stride.GetPushGain() > 0.1f);
	}
	const float WalkGain = Stride.GetPushGain();
	for (int32 Index = 0; Index < 40; ++Index)
	{
		TestFalse(TEXT("Deep sprint has no repeated attacks"), Tick(89, 1400));
	}
	const float RunGain = Stride.GetPushGain();
	TestTrue(TEXT("Walking is quieter than sprinting"), WalkGain < RunGain);
	TestFalse(TEXT("A brief pause has no new splash"), Tick(89, 0));
	TestTrue(TEXT("Swish fades instead of cutting off"), Stride.GetPushGain() > 0.0f && Stride.GetPushGain() < RunGain);
	Tick(89, 300);
	TestTrue(TEXT("Resume during the release"), Stride.IsPushing() && Stride.GetPushGain() > 0.0f);
	TestFalse(TEXT("Exiting water clears the stride"), Tick(0, 330));
	TestFalse(TEXT("Dry movement no longer drives the swish"), Stride.IsPushing());
	for (int32 Index = 0; Index < 15; ++Index)
	{
		Tick(0, 330);
	}
	TestEqual(TEXT("No sound left on land"), Stride.GetPushGain(), 0.0f);
	TestTrue(TEXT("Re-enter without waiting for a stride"), Tick(20, 170));
	int32 Walk = 0;
	int32 Run = 0;
	for (int32 Index = 0; Index < 100; ++Index)
	{
		Walk += Tick(20, 260) ? 1 : 0;
	}
	Tick(20, 0);
	TestTrue(TEXT("Start sprinting in the shallows"), Tick(20, 1400));
	float SinceStroke = 0.0f;
	for (int32 Index = 0; Index < 100; ++Index)
	{
		SinceStroke += Sample.Dt;
		if (Tick(20, 1400))
		{
			TestTrue(TEXT("Sprints leave time for the splash to finish"), SinceStroke >= 0.53f);
			SinceStroke = 0.0f;
			++Run;
		}
	}
	TestTrue(TEXT("Sprinting increases the cadence"), Walk > 0 && Run > Walk);

	// Feet on the animation's clock: every one splashes, and quicker feet splash more softly.
	FAcFootfall Plant;
	Plant.bClocked = true;
	Plant.bPlant = true;
	const auto Land = [&](float StepSeconds)
	{
		Plant.StepSeconds = StepSeconds;
		TestTrue(TEXT("Every foot splashes"), Stride.Advance(Wake, Sample.Dt, Plant));
		return Stride.GetSplashGain();
	};
	const float Walking = Land(0.267f);
	const float Running = Land(0.32f);
	const float Fastest = Land(0.108f);
	TestEqual(TEXT("A walk and a run splash alike"), Walking, Running);
	TestTrue(TEXT("The quickest feet splash more softly"), Fastest > 0.0f && Fastest < Running);

	// Use the real wake filter for a fast stop, including the decaying
	// velocity that outlasts the body motion.
	Sample.bOverrideVelocity = false;
	for (int32 Index = 0; Index < 20; ++Index)
	{
		Tick(89, 1400);
	}
	TestFalse(TEXT("No extra stroke on stopping"), Tick(89, 0));
	TestTrue(TEXT("Visual wake still moving"), Wake.GetSpeedCmPerSecond() > 330.0f);
	for (int32 Index = 0; Index < 20; ++Index)
	{
		TestFalse(TEXT("Settling wake stays quiet"), Tick(89, 0));
	}
	TestEqual(TEXT("Settling wake releases the loop"), Stride.GetPushGain(), 0.0f);
	Tick(89, 250);
	TestTrue(TEXT("Movement resumes after the stop"), Stride.IsPushing());
	return true;
}
#endif
