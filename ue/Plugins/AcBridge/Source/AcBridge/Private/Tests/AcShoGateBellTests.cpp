#if WITH_DEV_AUTOMATION_TESTS
#include "AcPreparedSounds.h"
#include "AcShoGate.h"
#include "AcShoGateBellAudio.h"
#include "AcShoGateBells.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

namespace
{
	struct FAcBellRun
	{
		int32 Strikes = 0;
		int32 Contacts = 0;
		float Strongest = 0.0f;
		float ShortestGap = 1.0e9f;
	};
}

// One bell (the lower-hung bell_0's 37 cm pendulum) followed for Seconds at Fps, from Start.
static FAcBellRun RunAcBell(const AcShoGateBells::FWind& Wind, float Seconds, float Fps, float Start = 0.0f,
	int32 Seed = 7)
{
	AcShoGateBells::FStrikeDetector Detector(Seed);
	FAcBellRun Run;
	float Last = -1.0e9f;
	const FVector2D Pivot{4201200.0, -1635600.0};
	const int32 Steps = FMath::RoundToInt(Seconds * Fps);
	for (int32 Step = 0; Step <= Steps; ++Step)
	{
		const float Time = Start + Step / Fps;
		AcShoGateBells::FStrike Strike;
		if (Detector.Advance(AcShoGateBells::ClapperSwing(Wind, Pivot, 37.0f, Time), Time, Strike))
		{
			++Run.Strikes;
			Run.Contacts += Strike.bContact ? 1 : 0;
			Run.Strongest = FMath::Max(Run.Strongest, Strike.Strength);
			Run.ShortestGap = FMath::Min(Run.ShortestGap, Time - Last);
			Last = Time;
		}
	}
	return Run;
}

static AcShoGateBells::FWind MakeAcBellWind(float Strength, float Reduced = 0.0f)
{
	AcShoGateBells::FWind Wind;
	Wind.Wind = FVector2D(0.6, 0.8) * Strength;
	Wind.Reduced = Reduced;
	return Wind;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoGateBellStrikeTest,
	"Mattekar.Audio.ShoGateBells.StrikesFollowTheWind",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoGateBellStrikeTest::RunTest(const FString&)
{
	constexpr float Minutes = 10.0f * 60.0f;
	TestEqual(TEXT("Calm is silent"), RunAcBell(MakeAcBellWind(0.0f), Minutes, 60.0f).Strikes, 0);
	TestEqual(TEXT("Reduced motion stills the bells and silences them"),
		RunAcBell(MakeAcBellWind(1.0f, 1.0f), Minutes, 60.0f).Strikes, 0);

	const FAcBellRun Breeze = RunAcBell(MakeAcBellWind(0.35f), Minutes, 60.0f);
	TestTrue(TEXT("A breeze gives occasional tinks"), Breeze.Strikes >= 3);
	TestTrue(TEXT("but no more than one every ten seconds"), Breeze.Strikes <= 60);
	TestEqual(TEXT("A breeze never swings the clapper to the shell"), Breeze.Contacts, 0);
	TestTrue(TEXT("so its tinks are soft"), Breeze.Strongest < 0.35f);

	const FAcBellRun Storm = RunAcBell(MakeAcBellWind(1.0f), Minutes, 60.0f);
	TestTrue(TEXT("Full storm wind swings the clapper into the shell"), Storm.Contacts > 0);
	TestTrue(TEXT("and rings far more often than a breeze"), Storm.Strikes > 10 * Breeze.Strikes);
	TestTrue(TEXT("with harder strikes"), Storm.Strongest > 0.5f);
	TestTrue(TEXT("A bell never restrikes within its cooldown"), Storm.ShortestGap >= 0.12f - 0.001f);

	const FAcBellRun Coarse = RunAcBell(MakeAcBellWind(1.0f), Minutes, 20.0f);
	TestTrue(TEXT("A slow frame rate rings about as often"),
		FMath::Abs(Coarse.Strikes - Storm.Strikes) <= Storm.Strikes / 4);

	// A storm that falls calm: once the wind drops the bell is still at once and stays silent.
	AcShoGateBells::FStrikeDetector Detector(3);
	const FVector2D Pivot{4201200.0, -1635600.0};
	int32 AfterCalm = 0;
	for (int32 Step = 0; Step < 120 * 60; ++Step)
	{
		const float Time = Step / 60.0f;
		const AcShoGateBells::FWind Wind = MakeAcBellWind(Time < 60.0f ? 1.0f : 0.0f);
		AcShoGateBells::FStrike Strike;
		if (Detector.Advance(AcShoGateBells::ClapperSwing(Wind, Pivot, 37.0f, Time), Time, Strike) && Time >= 61.0f)
		{
			++AfterCalm;
		}
	}
	TestEqual(TEXT("Calm after a storm settles to silence"), AfterCalm, 0);

	// A clapper first seen against the shell, or met again after a gap, has not just struck it.
	AcShoGateBells::FStrikeDetector Gap(5);
	AcShoGateBells::FStrike Strike;
	TestFalse(TEXT("The first sample only baselines"), Gap.Advance(0.3f, 10.0f, Strike));
	TestFalse(TEXT("A swing back from the shell is no strike"), Gap.Advance(0.0f, 10.016f, Strike));
	TestFalse(TEXT("A jump across a gap only re-baselines"), Gap.Advance(0.3f, 11.0f, Strike));
	TestFalse(TEXT("Time stepping back only re-baselines"), Gap.Advance(0.0f, 10.5f, Strike));
	TestTrue(TEXT("A real swing out to the shell strikes"), Gap.Advance(0.25f, 10.516f, Strike) && Strike.bContact);
	TestFalse(TEXT("A clock that restarts only re-baselines"), Gap.Advance(0.0f, 1.0f, Strike));
	TestTrue(TEXT("and the cooldown does not carry into the new timeline"),
		Gap.Advance(0.25f, 1.016f, Strike) && Strike.bContact);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoGateBellSoundsTest,
	"Mattekar.Audio.ShoGateBells.ShippedTakes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoGateBellSoundsTest::RunTest(const FString&)
{
	TArray<AcPreparedSounds::FSound> Sounds;
	FString Error;
	if (!TestTrue(TEXT("The shipped bell takes load"),
		AcPreparedSounds::Load(AcPreparedSounds::ShippedDirectory(TEXT("ShoGateBells")), Sounds, Error)))
	{
		AddError(Error);
		return false;
	}
	int32 Lower = 0;
	int32 Upper = 0;
	for (const AcPreparedSounds::FSound& Sound : Sounds)
	{
		Lower += Sound.Role == TEXT("bell_0") ? 1 : 0;
		Upper += Sound.Role == TEXT("bell_1") ? 1 : 0;
		const float Seconds = static_cast<float>(Sound.Data.FrameCount) / FMath::Max(1, Sound.Data.SampleRate);
		TestEqual(TEXT("A placed strike is mono"), Sound.Data.NumChannels, 1);
		TestTrue(TEXT("with a short natural ring"), Seconds > 0.5f && Seconds < 5.0f);
	}
	TestTrue(TEXT("Each bell has more than one take"), Lower >= 2 && Upper >= 2);
	TestEqual(TEXT("and there are no others"), Lower + Upper, Sounds.Num());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcShoGateBellAudioTest,
	"Mattekar.Audio.ShoGateBells.RingOnlyWhilePresented",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcShoGateBellAudioTest::RunTest(const FString&)
{
	// Attach admits only a resident bundle; the streamer preloads it in game.
	for (const FSoftObjectPath& Path : AcShoGate::AssetPaths())
	{
		if (!TestNotNull(*Path.ToString(), Path.TryLoad()))
		{
			return false;
		}
	}
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	AActor* Actor = World->SpawnActor<AActor>();
	UStaticMeshComponent* Source = NewObject<UStaticMeshComponent>(Actor);
	Actor->AddInstanceComponent(Source);
	Actor->SetRootComponent(Source);
	Source->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	Source->RegisterComponent();
	Source->SetWorldTransform(FTransform(FRotator(0, 37, 0), FVector(7100, -6500, 1500)));
	AcShoGate::Attach(*Source, AcShoGate::Identity);
	TArray<UStaticMeshComponent*> Bells;
	AcShoGate::ForEachBell(*World, [&Bells](UStaticMeshComponent& Bell, int32) { Bells.Add(&Bell); });
	if (!TestEqual(TEXT("The saved gate presents two bells"), Bells.Num(), 2))
	{
		World->DestroyWorld(false);
		return false;
	}
	for (UStaticMeshComponent* Bell : Bells)
	{
		Bell->SetVisibility(true);
	}

	UAcShoGateBellAudio* Audio = NewObject<UAcShoGateBellAudio>();
	Audio->BeginLoadSounds();
	const FVector Near = Source->GetComponentLocation() + FVector(300.0, 0.0, 200.0);
	TArray<FVector> Strikes;
	const auto Ring = [&](const AcShoGateBells::FWind& Wind, const FVector& Listener, float Start, float Seconds)
	{
		Strikes.Reset();
		for (int32 Step = 0; Step <= FMath::RoundToInt(Seconds * 60.0f); ++Step)
		{
			Audio->Update(*World, Wind, Start + Step / 60.0f, Listener,
				[&Strikes](USoundWave&, const FVector& Location, float Volume) -> UAudioComponent*
				{
					Strikes.Add(Location);
					return nullptr;
				});
		}
		return Strikes.Num();
	};
	const double Deadline = FPlatformTime::Seconds() + 10.0;
	while (!Audio->HasSounds() && FPlatformTime::Seconds() < Deadline)
	{
		Ring(MakeAcBellWind(0.0f), Near, 0.0f, 0.0f);
		FPlatformProcess::Sleep(0.01f);
	}
	TestTrue(TEXT("The bell takes load in the background"), Audio->HasSounds());

	TestTrue(TEXT("A storm rings the presented bells"), Ring(MakeAcBellWind(1.0f), Near, 100.0f, 60.0f) > 0);
	bool bAtClappers = Strikes.Num() > 0;
	for (const FVector& Location : Strikes)
	{
		bAtClappers &= Bells.ContainsByPredicate([&Location](const UStaticMeshComponent* Bell)
		{
			return FVector::Dist(Location, Bell->GetComponentLocation()) < 1000.0;
		});
	}
	TestTrue(TEXT("each strike sounds at its gate's bell"), bAtClappers);
	TestEqual(TEXT("A calm gate is silent"), Ring(MakeAcBellWind(0.0f), Near, 200.0f, 30.0f), 0);
	TestEqual(TEXT("Reduced motion is silent"), Ring(MakeAcBellWind(1.0f, 1.0f), Near, 300.0f, 30.0f), 0);
	const FVector Far = Near + FVector(10000.0, 0.0, 0.0);
	TestEqual(TEXT("Out of range is silent"), Ring(MakeAcBellWind(1.0f), Far, 400.0f, 30.0f), 0);
	for (UStaticMeshComponent* Bell : Bells)
	{
		Bell->SetVisibility(false);
	}
	TestEqual(TEXT("Hidden bells (Classic) are silent"), Ring(MakeAcBellWind(1.0f), Near, 500.0f, 30.0f), 0);
	for (UStaticMeshComponent* Bell : Bells)
	{
		Bell->SetVisibility(true);
	}
	TestTrue(TEXT("and ring again when shown"), Ring(MakeAcBellWind(1.0f), Near, 600.0f, 60.0f) > 0);
	Actor->Destroy();
	TestEqual(TEXT("An unloaded gate is silent"), Ring(MakeAcBellWind(1.0f), Near, 700.0f, 30.0f), 0);
	Audio->Stop();
	World->DestroyWorld(false);
	return true;
}
#endif
