#include "AcPlacedSleep.h"

#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterPresentationDomain.h"
#include "AcItemReplacementComponent.h"
#include "Async/ParallelFor.h"
#include "Components/ActorComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Hash/CityHash.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "MattekarRenditionSubsystem.h"

static TAutoConsoleVariable<int32> CVarPlacedSleep(TEXT("ac.placed.Sleep"), 1,
	TEXT("Placed components with nothing to follow stop ticking until something they read changes. 0 wakes them all, for comparisons."),
	ECVF_Default);

// A sleeper ticks once this often whatever its signature says, so state no signature carries still arrives.
static constexpr double AcSleepRefreshSeconds = 10.0;

uint32 AcPlacedSleep::Combine(uint32 Hash, const void* Pointer)
{
	return HashCombineFast(Hash, PointerHash(Pointer));
}

uint32 AcPlacedSleep::Combine(uint32 Hash, uint32 Value)
{
	return HashCombineFast(Hash, GetTypeHash(Value));
}

uint32 AcPlacedSleep::HashSource(const UMeshComponent& Source)
{
	const AActor* Owner = Source.GetOwner();
	const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(&Source);
	const USkeletalMeshComponent* Skeletal = Static ? nullptr : Cast<USkeletalMeshComponent>(&Source);
	uint32 Hash = Combine(0, Static ? static_cast<const void*>(Static->GetStaticMesh())
		: Skeletal ? static_cast<const void*>(Skeletal->GetSkeletalMeshAsset()) : nullptr);
	const uint32 Flags = (Source.GetVisibleFlag() ? 1u : 0u) | (Source.bHiddenInGame ? 2u : 0u) |
		(Owner && Owner->IsHidden() ? 4u : 0u) | (Source.bRenderInMainPass ? 8u : 0u) | (Source.CastShadow ? 16u : 0u) |
		(static_cast<uint32>(GetLightingChannelMaskForStruct(Source.LightingChannels)) << 16);
	Hash = Combine(Hash, Flags);
	Hash = Combine(Hash, static_cast<uint32>(Owner ? Owner->GetComponents().Num() : 0));
	const FTransform& Transform = Source.GetComponentTransform();
	Hash = Combine(Hash, GetTypeHash(Transform.GetLocation()));
	if (Source.Mobility != EComponentMobility::Static)
	{
		Hash = Combine(Hash, GetTypeHash(Transform.GetRotation().Euler()));
		Hash = Combine(Hash, GetTypeHash(Transform.GetScale3D()));
	}
	const TArray<float>& Data = Source.GetCustomPrimitiveData().Data;
	return Data.IsEmpty() ? Hash
		: Combine(Hash, CityHash32(reinterpret_cast<const char*>(Data.GetData()), Data.Num() * sizeof(float)));
}

UAcPlacedSleepSubsystem* FAcPlacedSleeper::FindSubsystem(const UActorComponent& Component)
{
	const UWorld* World = CVarPlacedSleep.GetValueOnGameThread() != 0 ? Component.GetWorld() : nullptr;
	return World ? World->GetSubsystem<UAcPlacedSleepSubsystem>() : nullptr;
}

void FAcPlacedSleeper::SleepWhenIdle(UActorComponent& Component, bool bIdle)
{
	const bool bIdleBefore = bWasIdle;
	const uint32 PreviousSignature = LastSignature;
	const uint32 PreviousSettings = LastSettings;
	Remember(Component, bIdle);
	if (bIdleBefore && bWasIdle && PreviousSignature == LastSignature && PreviousSettings == LastSettings)
	{
		FindSubsystem(Component)->Sleep(Component, *this);
	}
}

void FAcPlacedSleeper::Remember(const UActorComponent& Component, bool bIdle)
{
	UAcPlacedSleepSubsystem* Subsystem = bIdle ? FindSubsystem(Component) : nullptr;
	bWasIdle = Subsystem != nullptr;
	if (!Subsystem) { return; }
	LastSignature = GetSleepSignature();
	LastSettings = Subsystem->GetSettings();
	RefreshSeconds = Component.GetWorld()->GetTimeSeconds() + AcSleepRefreshSeconds;
}

bool FAcPlacedSleeper::IsUnchanged(const UActorComponent& Component) const
{
	UAcPlacedSleepSubsystem* Subsystem = bWasIdle ? FindSubsystem(Component) : nullptr;
	return Subsystem && LastSettings == Subsystem->GetSettings() && Component.GetWorld()->GetTimeSeconds() < RefreshSeconds &&
		LastSignature == GetSleepSignature();
}

bool UAcPlacedSleepSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UAcPlacedSleepSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UAcPlacedSleepSubsystem, STATGROUP_Tickables);
}

uint32 UAcPlacedSleepSubsystem::GetSettings()
{
	if (SettingsFrame != GFrameCounter)
	{
		SettingsFrame = GFrameCounter;
		Settings = ReadSettings();
	}
	return Settings;
}

uint32 UAcPlacedSleepSubsystem::ReadSettings()
{
	using namespace AcPlacedSleep;
	uint32 Hash = 0;
	const UGameInstance* Game = GetWorld()->GetGameInstance();
	if (const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr)
	{
		for (const FMattekarRenditionFamilyStatus& Family : Rendition->GetStatusSnapshotRef().Families)
		{
			Hash = Combine(Hash, static_cast<uint32>(Family.Family) | static_cast<uint32>(Family.Effective) << 8 |
				static_cast<uint32>(Family.Requested) << 16);
		}
	}
	// The domains are found once: the search walks the whole roster.
	if (!Assets.IsValid() || !Characters.IsValid())
	{
		const UAcBridgeSubsystem* Bridge = GetWorld()->GetSubsystem<UAcBridgeSubsystem>();
		Assets = Bridge ? Bridge->GetDomain<UAcAssetLibrary>() : nullptr;
		Characters = Bridge ? Bridge->GetDomain<UAcCharacterPresentationDomain>() : nullptr;
	}
	if (const UAcAssetLibrary* Library = Assets.Get())
	{
		Hash = Combine(Hash, static_cast<uint32>(Library->GetRequestedWorldArtTerrainRendition()) |
			static_cast<uint32>(Library->GetRequestedEffectsRendition()) << 8);
		Hash = Combine(Hash, GetTypeHash(Library->GetAuthoredSurfaceMaterialGeneration()));
	}
	const UAcCharacterPresentationDomain* CharacterDomain = Characters.Get();
	return Combine(Hash, (CharacterDomain && CharacterDomain->IsCreatureReplacementRemastered() ? 1u : 0u) |
		(AcRemasteredItemsReviewedOff() ? 2u : 0u));
}

void UAcPlacedSleepSubsystem::Sleep(UActorComponent& Component, FAcPlacedSleeper& Sleeper)
{
	const double Now = GetWorld()->GetTimeSeconds();
	FEntry& Entry = Entries.AddDefaulted_GetRef();
	Entry.Component = &Component;
	Entry.Sleeper = &Sleeper;
	Entry.Serial = ++Sleeper.SleepSerial;
	Entry.IntervalSeconds = Component.GetComponentTickInterval();
	// Components that fell asleep together are checked, and refreshed, in different frames.
	Entry.NextCheckSeconds = Now + Entry.IntervalSeconds * FMath::FRand();
	Entry.RefreshSeconds = Now + AcSleepRefreshSeconds * FMath::FRandRange(.8, 1.2);
	Component.SetComponentTickEnabled(false);
}

void UAcPlacedSleepSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	TRACE_CPUPROFILER_EVENT_SCOPE(AcPlacedSleep);
	const double Now = GetWorld()->GetTimeSeconds();
	const uint32 Current = GetSettings();
	const bool bWakeAll = CVarPlacedSleep.GetValueOnGameThread() == 0;
	// The checks only read, and most of their time is waiting on memory: worker threads share them. Everything that
	// changes a component follows on this thread.
	Checks.SetNumUninitialized(Entries.Num(), EAllowShrinking::No);
	ParallelFor(TEXT("AcPlacedSleep.Check"), Entries.Num(), 64, [this, Now, Current, bWakeAll](int32 Index)
	{
		Checks[Index] = bWakeAll ? ECheck::Wake : Check(Entries[Index], Now, Current);
	});
	for (int32 Index = Entries.Num() - 1; Index >= 0; --Index)
	{
		if (Checks[Index] == ECheck::Sleep) { continue; }
		const FEntry& Entry = Entries[Index];
		UActorComponent* Component = Entry.Component.Get();
		if (Component && Entry.Serial == Entry.Sleeper->SleepSerial) { Component->SetComponentTickEnabled(true); }
		Entries.RemoveAtSwap(Index, EAllowShrinking::No);
	}
}

UAcPlacedSleepSubsystem::ECheck UAcPlacedSleepSubsystem::Check(FEntry& Entry, double Now, uint32 Current)
{
	if (Now < Entry.NextCheckSeconds) { return ECheck::Sleep; }
	const UActorComponent* Component = Entry.Component.Get();
	// Gone, or already woken by a call to it (and perhaps asleep again under a later entry).
	if (!Component || Component->IsComponentTickEnabled() || Entry.Serial != Entry.Sleeper->SleepSerial)
	{
		return ECheck::Wake;
	}
	if (Now >= Entry.RefreshSeconds || Current != Entry.Sleeper->LastSettings ||
		Entry.Sleeper->GetSleepSignature() != Entry.Sleeper->LastSignature)
	{
		return ECheck::Wake;
	}
	Entry.NextCheckSeconds = Now + Entry.IntervalSeconds;
	return ECheck::Sleep;
}
