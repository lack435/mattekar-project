#include "AcWinterAudio.h"

#include "AcBridgeLog.h"
#include "AcSpringPetalDomain.h"
#include "AudioDevice.h"
#include "Components/AudioComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Sound/SoundClass.h"
#include "Util/AcWindGust.h"

static TAutoConsoleVariable<float> CVarMoundRustleVolume(TEXT("ac.audio.MoundRustleVolume"), 1.0f,
	TEXT("Soft leaf rustle when moving through DarkMoss leafy mounds (#9844). Zero silences it."));

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace
{
	// A whole stand shares one voice. Let the nearest lively crown carry it.
	struct FCanopyGust
	{
		static constexpr float RangeCm = 1800.0f;
		FVector Location = FVector::ZeroVector;
		float Level = 0.0f;
		bool bStrong = false;

		void Consider(const FVector& Crown, float Distance, float WindStrength, float Speed)
		{
			// The same passing front that releases leaves. Steady air alone stays quiet.
			constexpr float Steady = AcWindGust::SteadyAirCmPerSecond;
			constexpr float Pulse = AcWindGust::GustAirCmPerSecond;
			if (Distance >= RangeCm || WindStrength <= 0.20f || Speed < WindStrength * (Steady + 0.60f * Pulse))
			{
				return;
			}
			const float Pressure = FMath::Clamp(Speed / (Steady + Pulse), 0.0f, 1.0f);
			const float Proximity = 1.0f - FMath::SmoothStep(650.0f, RangeCm, Distance);
			const float Gain = 0.05f * Pressure * Proximity;
			if (Gain > Level)
			{
				Level = Gain;
				Location = Crown;
				bStrong = WindStrength >= 0.8f && Pressure >= 0.68f;
			}
		}
	};

	// Per-stride leafy bush swishes over a very quiet brushing bed, with one shared crowd budget (#9844).
	struct FMoundRustleMix
	{
		static constexpr float RangeCm = 1600.0f;
		static constexpr float StopSpeedCmPerSecond = 45.0f;
		static constexpr float RunSpeedCmPerSecond = 550.0f;
		static constexpr int32 MaxBushSwishVoices = 2;

		FVector Location = FVector::ZeroVector;
		float PeakBed = 0.0f;
		float ExtraBed = 0.0f;
		float PeakSpeed = 0.0f;

		bool bHasPlayerStride = false;
		FVector PlayerStrideLocation = FVector::ZeroVector;
		float PlayerStrideLevel = 0.0f;
		float PlayerStrideSpeed = 0.0f;

		bool bHasCreatureStride = false;
		FVector CreatureStrideLocation = FVector::ZeroVector;
		float CreatureStrideLevel = 0.0f;
		float CreatureStrideSpeed = 0.0f;

		static float SpeedFactor(float SpeedCmPerSecond)
		{
			return FMath::Clamp(
				(SpeedCmPerSecond - StopSpeedCmPerSecond) / (RunSpeedCmPerSecond - StopSpeedCmPerSecond), 0.0f, 1.0f);
		}

		static float StrideGain(float SpeedCmPerSecond, float RadiusCm, float DistanceCm)
		{
			if (DistanceCm >= RangeCm || SpeedCmPerSecond < StopSpeedCmPerSecond)
			{
				return 0.0f;
			}
			const float Speed01 = SpeedFactor(SpeedCmPerSecond);
			const float Proximity = 1.0f - FMath::SmoothStep(350.0f, RangeCm, DistanceCm);
			const float SizeScale = FMath::Clamp(RadiusCm / 38.0f, 0.72f, 1.25f);
			// Clearly audible leafy swish over ambience, beneath footsteps and combat.
			return FMath::Lerp(0.45f, 0.95f, FMath::Pow(Speed01, 0.85f)) * Proximity * SizeScale;
		}

		static float StridePitch(float SpeedCmPerSecond)
		{
			return FMath::Lerp(0.93f, 1.07f, SpeedFactor(SpeedCmPerSecond));
		}

		static int32 PickNextTake(int32 Count, int32 LastIndex, int32 RandomStep)
		{
			if (Count <= 1)
			{
				return 0;
			}
			if (LastIndex < 0 || LastIndex >= Count)
			{
				return FMath::Abs(RandomStep) % Count;
			}
			return (LastIndex + 1 + (FMath::Abs(RandomStep) % (Count - 1))) % Count;
		}

		void Consider(const FVector& BodyLocation, float SpeedCmPerSecond, float RadiusCm, float DistanceCm,
			bool bIsPlayer = false, bool bStrideEvent = false)
		{
			if (DistanceCm >= RangeCm || SpeedCmPerSecond < StopSpeedCmPerSecond)
			{
				return;
			}
			const float Speed01 = SpeedFactor(SpeedCmPerSecond);
			const float Proximity = 1.0f - FMath::SmoothStep(350.0f, RangeCm, DistanceCm);
			const float SizeScale = FMath::Clamp(RadiusCm / 38.0f, 0.72f, 1.25f);
			// Very quiet continuous brushing bed underneath the crisp per-stride swishes.
			const float Bed = FMath::Lerp(0.06f, 0.14f, Speed01) * Proximity * SizeScale;
			if (Bed > PeakBed)
			{
				ExtraBed += PeakBed;
				PeakBed = Bed;
				Location = BodyLocation;
				PeakSpeed = SpeedCmPerSecond;
			}
			else
			{
				ExtraBed += Bed;
			}
			if (!bStrideEvent)
			{
				return;
			}
			const float Swish = StrideGain(SpeedCmPerSecond, RadiusCm, DistanceCm);
			if (Swish <= 0.0f)
			{
				return;
			}
			if (bIsPlayer)
			{
				if (!bHasPlayerStride || Swish > PlayerStrideLevel)
				{
					bHasPlayerStride = true;
					PlayerStrideLocation = BodyLocation;
					PlayerStrideLevel = Swish;
					PlayerStrideSpeed = SpeedCmPerSecond;
				}
			}
			else if (!bHasCreatureStride || Swish > CreatureStrideLevel)
			{
				bHasCreatureStride = true;
				CreatureStrideLocation = BodyLocation;
				CreatureStrideLevel = Swish;
				CreatureStrideSpeed = SpeedCmPerSecond;
			}
		}

		float BedLevel() const
		{
			if (PeakBed <= 0.0f)
			{
				return 0.0f;
			}
			return FMath::Min(PeakBed * 1.25f, PeakBed + 0.22f * ExtraBed);
		}
	};
}

static UAudioComponent* CreatePooledMoundVoice(UWorld& World, USoundClass* Bus, USoundWave& Sound)
{
	if (!GEngine || !GEngine->UseSound() || !World.bAllowAudioPlayback || World.IsNetMode(NM_DedicatedServer))
	{
		return nullptr;
	}
	FAudioDevice::FCreateComponentParams Params(&World);
	Params.bAutoDestroy = false;
	UAudioComponent* Voice = FAudioDevice::CreateComponent(&Sound, Params);
	if (!Voice)
	{
		return nullptr;
	}
	Voice->SoundClassOverride = Bus;
	Voice->bIsUISound = false;
	Voice->bAllowSpatialization = true;
	Voice->bOverrideAttenuation = true;
	Voice->AttenuationOverrides.AttenuationShape = EAttenuationShape::Sphere;
	Voice->AttenuationOverrides.AttenuationShapeExtents = FVector(400.0f, 0.0f, 0.0f);
	Voice->AttenuationOverrides.FalloffDistance = 1800.0f;
	Voice->AttenuationOverrides.dBAttenuationAtMax = -42.0f;
	return Voice;
}

void UAcWinterAudio::DestroyMoundAudioPool()
{
	if (MoundBedVoice)
	{
		MoundBedVoice->Stop();
		MoundBedVoice->DestroyComponent();
		MoundBedVoice = nullptr;
	}
	bMoundBedPlaying = false;
	NextMoundBedUpdate = 0.0;
	for (TObjectPtr<UAudioComponent>& Comp : MoundSwishComponents)
	{
		if (Comp)
		{
			Comp->Stop();
			Comp->DestroyComponent();
		}
	}
	MoundSwishComponents.Reset();
	for (int32 Index = 0; Index < MoundSwishPoolSize; ++Index)
	{
		MoundSwishIsPlayer[Index] = false;
		MoundSwishStarted[Index] = 0.0;
		MoundSwishEnds[Index] = 0.0;
	}
	NextCreatureSwishSeconds = 0.0;
}

void UAcWinterAudio::StopMoundRustle()
{
	if (MoundBedVoice && bMoundBedPlaying)
	{
		MoundBedVoice->FadeOut(0.15f, 0.0f);
	}
	bMoundBedPlaying = false;
	NextMoundBedUpdate = 0.0;
	for (int32 Index = 0; Index < MoundSwishComponents.Num(); ++Index)
	{
		if (MoundSwishComponents[Index] && MoundSwishEnds[Index] > 0.0)
		{
			MoundSwishComponents[Index]->FadeOut(0.08f, 0.0f);
			MoundSwishEnds[Index] = 0.0;
		}
	}
	NextCreatureSwishSeconds = 0.0;
}

void UAcWinterAudio::UpdateMoundRustle(UWorld& World, USoundClass* Bus, TConstArrayView<FAcMoundBodyContact> Contacts,
	const FVector& Listener)
{
	// Fast zero-cost exit when nobody is in a mound and no mound voices are active.
	if (Contacts.IsEmpty() && !bMoundBedPlaying && MoundSwishEnds[0] == 0.0 && MoundSwishEnds[1] == 0.0)
	{
		return;
	}
	ConsumeBank();
	const float Trim = FMath::Max(0.0f, CVarMoundRustleVolume.GetValueOnGameThread());
	if (!Bus || Trim <= 0.0f || Contacts.IsEmpty() || (BushSwishes.IsEmpty() && Rustles.IsEmpty()))
	{
		StopMoundRustle();
		return;
	}
	if ((MoundBedVoice && MoundBedVoice->GetWorld() != &World) ||
		(!MoundSwishComponents.IsEmpty() && MoundSwishComponents[0] && MoundSwishComponents[0]->GetWorld() != &World))
	{
		DestroyMoundAudioPool();
	}
	FMoundRustleMix Mix;
	for (const FAcMoundBodyContact& Contact : Contacts)
	{
		const float Distance = static_cast<float>(FVector::Dist(Contact.LocationUe, Listener));
		Mix.Consider(Contact.LocationUe + FVector(0.0, 0.0, 65.0), Contact.SpeedCmPerSecond, Contact.RadiusCm,
			Distance, Contact.bIsPlayer, Contact.bStrideEvent);
	}
	const double Now = World.GetTimeSeconds();

	// Expire finished stride slots by tracked duration (avoids audio-thread queries every frame).
	for (int32 Index = 0; Index < MoundSwishPoolSize; ++Index)
	{
		if (MoundSwishEnds[Index] > 0.0 && Now >= MoundSwishEnds[Index])
		{
			MoundSwishEnds[Index] = 0.0;
		}
	}

	auto TryPlaySwish = [&](const FVector& At, float BaseLevel, float Speed, bool bIsPlayer)
	{
		if (BushSwishes.IsEmpty() || BaseLevel <= 0.0f)
		{
			return;
		}
		if (!bIsPlayer && Now < NextCreatureSwishSeconds)
		{
			return;
		}
		int32 Chosen = INDEX_NONE;
		for (int32 Index = 0; Index < MoundSwishPoolSize; ++Index)
		{
			if (MoundSwishEnds[Index] == 0.0)
			{
				Chosen = Index;
				break;
			}
		}
		if (Chosen == INDEX_NONE && bIsPlayer)
		{
			// Shared crowd voice cap: player strides may evict the oldest creature voice, never vice versa.
			double Oldest = Now + 1.0;
			for (int32 Index = 0; Index < MoundSwishPoolSize; ++Index)
			{
				if (!MoundSwishIsPlayer[Index] && MoundSwishStarted[Index] < Oldest)
				{
					Oldest = MoundSwishStarted[Index];
					Chosen = Index;
				}
			}
		}
		if (Chosen == INDEX_NONE)
		{
			return;
		}
		LastBushSwish = FMoundRustleMix::PickNextTake(BushSwishes.Num(), LastBushSwish, FMath::RandHelper(1024));
		UAcRuntimeSoundWave* Wave = BushSwishes[LastBushSwish];
		if (!Wave)
		{
			return;
		}
		if (MoundSwishComponents.Num() <= Chosen)
		{
			MoundSwishComponents.SetNumZeroed(MoundSwishPoolSize);
		}
		UAudioComponent* Voice = MoundSwishComponents[Chosen];
		if (!Voice)
		{
			Voice = CreatePooledMoundVoice(World, Bus, *Wave);
			if (!Voice)
			{
				return;
			}
			MoundSwishComponents[Chosen] = Voice;
		}
		const float Level = BaseLevel * Trim * FMath::FRandRange(0.88f, 1.12f);
		const float Pitch = FMoundRustleMix::StridePitch(Speed) * FMath::FRandRange(0.95f, 1.06f);
		Voice->SetSound(Wave);
		Voice->SetWorldLocation(At);
		Voice->SetVolumeMultiplier(Level);
		Voice->SetPitchMultiplier(Pitch);
		Voice->Play(0.0f);
		MoundSwishIsPlayer[Chosen] = bIsPlayer;
		MoundSwishStarted[Chosen] = Now;
		MoundSwishEnds[Chosen] = Now + (FMath::Max(0.18f, Wave->Duration) / FMath::Max(0.5f, Pitch));
		if (!bIsPlayer)
		{
			NextCreatureSwishSeconds = Now + 0.14;
		}
		UE_LOG(LogAcAudio, Verbose, TEXT("[audio] Mound bush swish player=%d take=%d speed=%.0f gain=%.3f pitch=%.2f slot=%d"),
			bIsPlayer ? 1 : 0, LastBushSwish + 1, Speed, Level, Pitch, Chosen);
	};

	// Player strides take priority over creature strides within the shared crowd pool.
	if (Mix.bHasPlayerStride)
	{
		TryPlaySwish(Mix.PlayerStrideLocation, Mix.PlayerStrideLevel, Mix.PlayerStrideSpeed, true);
	}
	if (Mix.bHasCreatureStride)
	{
		TryPlaySwish(Mix.CreatureStrideLocation, Mix.CreatureStrideLevel, Mix.CreatureStrideSpeed, false);
	}

	// Quiet continuous brushing bed underneath the stride swishes (single pooled voice, ~8 Hz updates).
	const float TargetBed = Mix.BedLevel() * Trim;
	if (TargetBed <= 0.0f || Rustles.IsEmpty())
	{
		if (MoundBedVoice && bMoundBedPlaying)
		{
			MoundBedVoice->FadeOut(0.15f, 0.0f);
		}
		bMoundBedPlaying = false;
		NextMoundBedUpdate = 0.0;
		return;
	}
	if (MoundBedVoice && bMoundBedPlaying && MoundBedVoice->IsPlaying())
	{
		if (Now >= NextMoundBedUpdate)
		{
			MoundBedVoice->SetWorldLocation(Mix.Location);
			MoundBedVoice->AdjustVolume(0.12f, TargetBed);
			NextMoundBedUpdate = Now + 0.12;
		}
		return;
	}
	LastRustle = FMoundRustleMix::PickNextTake(Rustles.Num(), LastRustle, FMath::RandHelper(1024));
	UAcRuntimeSoundWave* BedWave = Rustles[LastRustle];
	if (!BedWave)
	{
		return;
	}
	if (!MoundBedVoice)
	{
		MoundBedVoice = CreatePooledMoundVoice(World, Bus, *BedWave);
		if (!MoundBedVoice)
		{
			return;
		}
	}
	MoundBedVoice->SetSound(BedWave);
	MoundBedVoice->SetWorldLocation(Mix.Location);
	MoundBedVoice->SetVolumeMultiplier(1.0f);
	MoundBedVoice->Play(0.0f);
	MoundBedVoice->AdjustVolume(0.0f, FMath::Max(TargetBed, 0.001f));
	bMoundBedPlaying = true;
	NextMoundBedUpdate = Now + 0.12;
}

void UAcWinterAudio::StopRustle()
{
	if (UAudioComponent* Voice = RustleVoice.Get())
	{
		Voice->Stop();
		Voice->DestroyComponent();
	}
	RustleVoice.Reset();
	NextRustleSearch = 0.0;
}

void UAcWinterAudio::UpdateRustle(UWorld& World, UAcSpringPetalDomain* Trees, const AcWindGust::FState& Wind,
	const FVector& Listener, float Weight, TFunctionRef<UAudioComponent*(USoundWave&, const FVector&, float)> Spawn)
{
	const float Strength = static_cast<float>(Wind.Wind.Size());
	if (!Trees || Weight <= 0.0f || Strength <= 0.20f)
	{
		StopRustle();
		return;
	}
	if (UAudioComponent* Voice = RustleVoice.Get())
	{
		if (FVector::DistSquared(Listener, Voice->GetComponentLocation()) > FMath::Square(FCanopyGust::RangeCm))
		{
			Voice->FadeOut(0.25f, 0.0f);
			RustleVoice.Reset();
		}
	}
	const double Now = World.GetTimeSeconds();
	if (Now < NextRustleSearch || Rustles.IsEmpty())
	{
		return;
	}
	NextRustleSearch = Now + 0.20;
	const FVector Origin(World.OriginLocation);
	FCanopyGust Gust;
	Trees->VisitLeafHosts(World, Listener, [&](const UStaticMeshComponent& Tree, const FTransform& Transform, int32)
	{
		const UStaticMesh& Mesh = *Tree.GetStaticMesh();
		FBox Bounds = Mesh.GetBoundingBox();
		Bounds.Min += Mesh.GetNegativeBoundsExtension();
		Bounds.Max -= Mesh.GetPositiveBoundsExtension();
		// Place the source among the low branches on the listener's side. A
		// source on the trunk can be muffled by its own tree's collision.
		const FVector Extent = Bounds.GetExtent();
		const FVector Centre = Bounds.GetCenter() + FVector::UpVector * (0.12 * Extent.Z);
		FVector Offset = Transform.InverseTransformPosition(Listener) - Centre;
		Offset.Z = 0.0;
		Offset = Offset.GetClampedToMaxSize(0.65 * FMath::Min(Extent.X, Extent.Y));
		const FVector Crown = Transform.TransformPosition(Centre + Offset);
		const float Distance = static_cast<float>(FVector::Dist(Crown, Listener));
		if (Distance < FCanopyGust::RangeCm)
		{
			// Wind phase is sampled at the tree root, as in the falling-leaf simulation.
			const FVector2D Root(Origin + Transform.GetLocation());
			const float Speed = static_cast<float>(AcWindGust::AirVelocity(Wind, Root, Now).Size());
			Gust.Consider(Crown, Distance, Strength, Speed);
		}
	});
	if (Gust.Level <= 0.0f)
	{
		return;
	}

	const bool bStrong = Gust.bStrong && !StrongRustles.IsEmpty();
	const TArray<TObjectPtr<UAcRuntimeSoundWave>>& Takes = bStrong ? StrongRustles : Rustles;
	int32& Last = bStrong ? LastStrongRustle : LastRustle;
	Last = Last == INDEX_NONE ? FMath::RandHelper(Takes.Num()) :
		(Last + FMath::RandRange(1, FMath::Max(1, Takes.Num() - 1))) % Takes.Num();
	RustleVoice = Spawn(*Takes[Last], Gust.Location, Weight * Gust.Level);
	NextRustleSearch = Now + 8.0;
	UE_LOG(LogAcAudio, Verbose, TEXT("[audio] Autumn canopy strong=%d wind=%.2f gain=%.4f playing=%d"),
		bStrong, Strength, Weight * Gust.Level, RustleVoice.IsValid());
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAutumnCanopyTest, "Mattekar.Audio.Autumn.Canopy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAutumnCanopyTest::RunTest(const FString&)
{
	FCanopyGust Gust;
	const FVector Near(100.0, 0.0, 300.0);
	Gust.Consider(Near, 320.0f, 0.9f, 180.0f);
	Gust.Consider(FVector(2500.0, 0.0, 500.0), 2550.0f, 1.0f, 500.0f);
	TestEqual(TEXT("Steady air and distant crowns are silent"), Gust.Level, 0.0f);
	Gust.Consider(Near, 320.0f, 0.35f, 155.0f);
	const float Ordinary = Gust.Level;
	TestTrue(TEXT("Soft passage for an ordinary crest"), Ordinary > 0.0f && !Gust.bStrong);
	Gust.Consider(FVector(1600.0, 0.0, 0.0), 1600.0f, 0.35f, 170.0f);
	TestTrue(TEXT("The nearer crown keeps the voice"), Gust.Location == Near);
	Gust.Consider(Near, 320.0f, 0.75f, 370.0f);
	TestTrue(TEXT("A lively front alone cannot select a storm take"), !Gust.bStrong && Gust.Level > Ordinary);
	Gust.Consider(Near, 320.0f, 0.95f, 460.0f);
	TestTrue(TEXT("High wind can approach the full preview"), Gust.bStrong && Gust.Level > 2.5f * Ordinary);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMoundRustleTest, "Mattekar.Audio.Autumn.MoundRustle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMoundRustleTest::RunTest(const FString&)
{
	FMoundRustleMix Still;
	Still.Consider(FVector(100.0, 0.0, 60.0), 0.0f, 38.0f, 120.0f, true, true);
	Still.Consider(FVector(120.0, 0.0, 60.0), 30.0f, 38.0f, 120.0f, false, true);
	TestEqual(TEXT("Standing still in a mound is silent"), Still.BedLevel(), 0.0f);
	TestFalse(TEXT("Standing still triggers no stride swish"), Still.bHasPlayerStride || Still.bHasCreatureStride);

	FMoundRustleMix Walk;
	Walk.Consider(FVector(100.0, 0.0, 60.0), 190.0f, 38.0f, 150.0f, true, true);
	TestTrue(TEXT("Walking triggers a soft stride swish over a quiet bed"),
		Walk.bHasPlayerStride && Walk.PlayerStrideLevel > 0.35f && Walk.BedLevel() > 0.0f &&
		Walk.BedLevel() < Walk.PlayerStrideLevel * 0.35f);

	FMoundRustleMix Run;
	Run.Consider(FVector(100.0, 0.0, 60.0), 540.0f, 38.0f, 150.0f, true, true);
	TestTrue(TEXT("Running stride swish is louder and higher-pitched than walking"),
		Run.bHasPlayerStride && Run.PlayerStrideLevel > Walk.PlayerStrideLevel * 1.4f &&
		FMoundRustleMix::StridePitch(540.0f) > FMoundRustleMix::StridePitch(190.0f));

	FMoundRustleMix ThreeBodies;
	ThreeBodies.Consider(FVector(100.0, 0.0, 60.0), 540.0f, 38.0f, 150.0f, true, true);
	ThreeBodies.Consider(FVector(180.0, 40.0, 60.0), 480.0f, 38.0f, 220.0f, false, true);
	ThreeBodies.Consider(FVector(210.0, -50.0, 60.0), 420.0f, 38.0f, 260.0f, false, true);
	TestTrue(TEXT("Three bodies combine bed sub-linearly and keep separate player/creature stride priority"),
		ThreeBodies.BedLevel() > Run.BedLevel() && ThreeBodies.BedLevel() <= Run.BedLevel() * 1.26f &&
		ThreeBodies.bHasPlayerStride && ThreeBodies.bHasCreatureStride);

	int32 Last = INDEX_NONE;
	for (int32 Draw = 0; Draw < 60; ++Draw)
	{
		const int32 Next = FMoundRustleMix::PickNextTake(6, Last, Draw * 17 + 3);
		TestTrue(TEXT("Never picks the same bush take twice in a row"), Next >= 0 && Next < 6 && Next != Last);
		Last = Next;
	}

	FMoundRustleMix Far;
	Far.Consider(FVector(2000.0, 0.0, 60.0), 540.0f, 38.0f, 2000.0f, true, true);
	TestEqual(TEXT("Distant mounds stay silent"), Far.BedLevel(), 0.0f);
	TestFalse(TEXT("Distant mounds emit no swish"), Far.bHasPlayerStride);
	return true;
}
#endif
