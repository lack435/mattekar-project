#include "AcShoGateBellAudio.h"

#include "AcBridgeLog.h"
#include "AcPreparedSounds.h"
#include "AcShoGate.h"
#include "Async/Async.h"
#include "Components/AudioComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include <cmath>
#include "AcWindField.ush"

static TAutoConsoleVariable<float> CVarShoGateBellVolume(
	TEXT("ac.audio.ShoGateBellVolume"), 1.0f,
	TEXT("Level of the Sho gate bell strikes (#3452), 0 silences them. Applies to strikes after the change."),
	ECVF_Default);

// A bell farther than this from the listener does not ring; the World bus falloff has nearly faded it there.
static constexpr double BellAudibleRadiusCm = 4500.0;
// Only the nearest bells ring: one gate's pair and its nearest neighbour's.
static constexpr int32 BellMaxRinging = 4;
// A bell's own overlapping rings; a new strike past this stops its oldest.
static constexpr int32 BellMaxVoices = 2;
// The hardest strike's level before the World bus and the player's volume; a graze is a quarter of it.
static constexpr float BellStrikeLevel = 0.6f;

void UAcShoGateBellAudio::BeginLoadSounds()
{
	if (PendingSounds.IsValid() || HasSounds())
	{
		return;
	}
	PendingSounds = Async(EAsyncExecution::ThreadPool, []()
	{
		FLoadedTakes Loaded;
		TArray<AcPreparedSounds::FSound> Sounds;
		if (!AcPreparedSounds::Load(AcPreparedSounds::ShippedDirectory(TEXT("ShoGateBells")), Sounds, Loaded.Error))
		{
			return Loaded;
		}
		for (AcPreparedSounds::FSound& Sound : Sounds)
		{
			if (Sound.Role == TEXT("bell_0"))
			{
				Loaded.Lower.Add(MoveTemp(Sound.Data));
			}
			else if (Sound.Role == TEXT("bell_1"))
			{
				Loaded.Upper.Add(MoveTemp(Sound.Data));
			}
			else
			{
				Loaded.Error = FString::Printf(TEXT("unknown bell sound role: %s"), *Sound.Role);
				break;
			}
		}
		if (Loaded.Error.IsEmpty() && (Loaded.Lower.IsEmpty() || Loaded.Upper.IsEmpty()))
		{
			Loaded.Error = TEXT("bell sound manifest needs takes for both bell_0 and bell_1");
		}
		if (!Loaded.Error.IsEmpty())
		{
			Loaded.Lower.Reset();
			Loaded.Upper.Reset();
		}
		return Loaded;
	});
}

bool UAcShoGateBellAudio::HasSounds() const
{
	return !LowerBellTakes.IsEmpty() && !UpperBellTakes.IsEmpty();
}

void UAcShoGateBellAudio::ConsumeLoadedSounds()
{
	if (!PendingSounds.IsValid() || !PendingSounds.IsReady())
	{
		return;
	}
	const FLoadedTakes Loaded = PendingSounds.Consume();
	if (!Loaded.Error.IsEmpty())
	{
		UE_LOG(LogAcAudio, Warning, TEXT("[audio] Sho gate bell sounds unavailable, the bells stay silent: %s"),
			*Loaded.Error);
		return;
	}
	for (const FAcRuntimeSoundData& Take : Loaded.Lower)
	{
		UAcRuntimeSoundWave* Wave = NewObject<UAcRuntimeSoundWave>(this);
		Wave->InitializeFromRuntimeData(Take, EAcRuntimeSoundPlayback::OneShot);
		LowerBellTakes.Add(Wave);
	}
	for (const FAcRuntimeSoundData& Take : Loaded.Upper)
	{
		UAcRuntimeSoundWave* Wave = NewObject<UAcRuntimeSoundWave>(this);
		Wave->InitializeFromRuntimeData(Take, EAcRuntimeSoundPlayback::OneShot);
		UpperBellTakes.Add(Wave);
	}
	UE_LOG(LogAcAudio, Log, TEXT("[audio] Sho gate bell sounds loaded: bell_0=%d bell_1=%d takes"),
		LowerBellTakes.Num(), UpperBellTakes.Num());
}

AcShoGateBells::FWind UAcShoGateBellAudio::ReadWind(const UWorld& World, const UMaterialParameterCollection* Collection)
{
	AcShoGateBells::FWind Wind;
	const UMaterialParameterCollectionInstance* Instance =
		Collection ? World.GetParameterCollectionInstance(Collection) : nullptr;
	if (!Instance)
	{
		return Wind;
	}
	FLinearColor Value = FLinearColor::Transparent;
	if (Instance->GetVectorParameterValue(TEXT("BiomeWind"), Value))
	{
		Wind.Wind = FVector2D(Value.R, Value.G);
	}
	if (Instance->GetVectorParameterValue(TEXT("WindPhaseOffset"), Value))
	{
		Wind.PhaseOffset = FVector2D(Value.R, Value.G);
	}
	Instance->GetScalarParameterValue(TEXT("SnowWindBlend"), Wind.SnowBlend);
	Instance->GetScalarParameterValue(TEXT("BiomeReducedMotion"), Wind.Reduced);
	return Wind;
}

static void StopBellVoice(const TWeakObjectPtr<UAudioComponent>& Voice)
{
	// Stop() alone never reaps a one-shot (bAutoDestroy fires only on natural completion), so destroy it too.
	if (UAudioComponent* Component = Voice.Get())
	{
		Component->Stop();
		Component->DestroyComponent();
	}
}

void UAcShoGateBellAudio::Silence(FBell& Bell)
{
	for (const TWeakObjectPtr<UAudioComponent>& Voice : Bell.Voices)
	{
		StopBellVoice(Voice);
	}
	Bell.Voices.Reset();
}

void UAcShoGateBellAudio::ReadFinish(FBell& Bell)
{
	// The finish the bell wears is what moves it: BellMotion and its pivots are saved on M_bell_0/1, and a
	// finish without them (a fallback, another tier) draws the bell still.
	UStaticMeshComponent* Mesh = Bell.Mesh.Get();
	UMaterialInterface* Material = Mesh ? Mesh->GetMaterial(0) : nullptr;
	if (Material && Material == Bell.Material.Get())
	{
		return;
	}
	Bell.Material = Material;
	Bell.bMoves = false;
	float Motion = 0.0f;
	FLinearColor Pivot = FLinearColor::Transparent;
	FLinearColor ClapperPivot = FLinearColor::Transparent;
	if (Material &&
		Material->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("BellMotion")), Motion) && Motion >= 0.5f &&
		Material->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("BellPivot")), Pivot) &&
		Material->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("ClapperPivot")), ClapperPivot))
	{
		Bell.bMoves = true;
		Bell.Pivot = FVector(Pivot.R, Pivot.G, Pivot.B);
		Bell.ClapperPivot = FVector(ClapperPivot.R, ClapperPivot.G, ClapperPivot.B);
	}
}

void UAcShoGateBellAudio::Update(const UWorld& World, const AcShoGateBells::FWind& Wind, float Time,
	const FVector& Listener, FSpawnStrike Spawn)
{
	ConsumeLoadedSounds();
	if (!HasSounds())
	{
		Stop();
		return;
	}
	for (FBell& Bell : Bells)
	{
		Bell.bSeen = false;
	}
	AcShoGate::ForEachBell(World, [this](UStaticMeshComponent& Mesh, int32 Index)
	{
		FBell* Bell = Bells.FindByPredicate([&Mesh](const FBell& Known) { return Known.Mesh.Get() == &Mesh; });
		if (!Bell)
		{
			Bell = &Bells.Emplace_GetRef();
			Bell->Mesh = &Mesh;
			Bell->Index = Index;
			Bell->Detector = AcShoGateBells::FStrikeDetector(NextSeed++);
		}
		Bell->bSeen = true;
	});
	// A bell whose gate unloaded stops ringing with it.
	for (int32 Slot = Bells.Num() - 1; Slot >= 0; --Slot)
	{
		if (!Bells[Slot].bSeen)
		{
			Silence(Bells[Slot]);
			Bells.RemoveAtSwap(Slot);
		}
	}

	TArray<TPair<double, int32>, TInlineAllocator<8>> Near;
	for (int32 Slot = 0; Slot < Bells.Num(); ++Slot)
	{
		FBell& Bell = Bells[Slot];
		Bell.Voices.RemoveAllSwap([](const TWeakObjectPtr<UAudioComponent>& Voice)
		{
			return !Voice.IsValid() || !Voice->IsPlaying();
		});
		const UStaticMeshComponent* Mesh = Bell.Mesh.Get();
		const AActor* Owner = Mesh->GetOwner();
		if (!Mesh->IsRegistered() || !Mesh->IsVisible() || (Owner && Owner->IsHidden()))
		{
			// Classic or a hidden replacement: the bell is gone, so is its ring.
			Silence(Bell);
			Bell.Detector.Reset();
			continue;
		}
		ReadFinish(Bell);
		if (!Bell.bMoves)
		{
			// A finish that draws the bell still stops its ring with its motion.
			Silence(Bell);
			Bell.Detector.Reset();
			continue;
		}
		const double Distance = FVector::DistSquared(Mesh->GetComponentTransform().TransformPosition(Bell.Pivot), Listener);
		if (Distance > FMath::Square(BellAudibleRadiusCm))
		{
			// Out of range: a ring already sounding fades with distance on its own.
			Bell.Detector.Reset();
			continue;
		}
		Near.Emplace(Distance, Slot);
	}
	Near.Sort([](const TPair<double, int32>& A, const TPair<double, int32>& B) { return A.Key < B.Key; });

	const float Level = BellStrikeLevel * FMath::Max(0.0f, CVarShoGateBellVolume.GetValueOnGameThread());
	for (int32 Rank = 0; Rank < Near.Num(); ++Rank)
	{
		FBell& Bell = Bells[Near[Rank].Value];
		if (Rank >= BellMaxRinging)
		{
			Bell.Detector.Reset();
			continue;
		}
		const FTransform& Transform = Bell.Mesh->GetComponentTransform();
		// The material reads the pivot in absolute world XY, so a world rebase does not move the gusts.
		const FVector Absolute = Transform.TransformPosition(Bell.Pivot) + FVector(World.OriginLocation);
		const float Swing = AcShoGateBells::ClapperSwing(Wind, FVector2D(Absolute.X, Absolute.Y),
			AcWindBellLength(Bell.Pivot.Z, Bell.ClapperPivot.Z), Time);
		AcShoGateBells::FStrike Strike;
		if (!Bell.Detector.Advance(Swing, Time, Strike) || Level <= 0.0f)
		{
			continue;
		}
		const TArray<TObjectPtr<UAcRuntimeSoundWave>>& Takes = Bell.Index == 0 ? LowerBellTakes : UpperBellTakes;
		// Any take but the last one, so two strikes in a row never sound identical.
		int32 Take = FMath::RandRange(0, Takes.Num() - 1);
		if (Takes.Num() > 1 && Take == Bell.LastTake)
		{
			Take = (Take + 1) % Takes.Num();
		}
		Bell.LastTake = Take;
		const FVector Clapper = Transform.TransformPosition(Bell.ClapperPivot);
		if (UAudioComponent* Voice = Spawn(*Takes[Take], Clapper, Level * FMath::Lerp(0.25f, 1.0f, Strike.Strength)))
		{
			++StrikesRendered;
			UE_LOG(LogAcAudio, Verbose, TEXT("[audio] Sho gate bell_%d %s %.2f take %d at %.0f m (%llu rung)"),
				Bell.Index, Strike.bContact ? TEXT("strike") : TEXT("graze"), Strike.Strength, Take,
				FVector::Dist(Clapper, Listener) / 100.0, StrikesRendered);
			Bell.Voices.Add(Voice);
			if (Bell.Voices.Num() > BellMaxVoices)
			{
				StopBellVoice(Bell.Voices[0]);
				Bell.Voices.RemoveAt(0);
			}
		}
	}
}

void UAcShoGateBellAudio::Stop()
{
	for (FBell& Bell : Bells)
	{
		Silence(Bell);
	}
	Bells.Reset();
}
