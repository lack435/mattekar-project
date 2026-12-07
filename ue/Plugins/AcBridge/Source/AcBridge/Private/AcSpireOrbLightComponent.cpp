#include "AcSpireOrbLightComponent.h"

#include "AcAssetLibrary.h"
#include "AcEffectsDomain.h"
#include "AcPrefabLightService.h"
#include "AcSanctuarySpireLightComponent.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerTypes.h"
#include "Algo/AnyOf.h"
#include "Components/PointLightComponent.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"

static constexpr uint32 SpireGalleryShape = 0x03D30000;
static constexpr uint32 SpireCrownShape = 0x03D30003;
static constexpr uint32 OrbSetup = 0x020005A8;
static constexpr uint32 BeamSetup = 0x020006B2;
// The orb stands on the gallery floor; the crown's key hangs 5.22 m above it (0905: the beam 5.12 m up, the key
// 10 cm over its apex), so the orb's key hangs where a crown's would.
static const FVector OrbKeyOffset(0.0, 0.0, 522.0);
// A copy's four cells are numbered together, the crown within three of the gallery.
static constexpr int32 CrownSearchSpan = 3;

UAcSpireOrbLightComponent::UAcSpireOrbLightComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = 0.05f;
}

/** Whether the gallery's crown, the copy's 0x03D30003 cell in the gallery's frame, hangs the retail beam. */
static bool CrownHangsBeam(uint32 FullCellId, const FAcEnvCell& Gallery, TFunctionRef<const FAcEnvCell*(uint32)> FindCell)
{
	const int32 Index = static_cast<int32>(FullCellId & 0xFFFFu);
	for (int32 Offset = -CrownSearchSpan; Offset <= CrownSearchSpan; ++Offset)
	{
		const int32 Other = Index + Offset;
		if (Offset == 0 || Other < 0 || Other > 0xFFFF)
		{
			continue;
		}
		const FAcEnvCell* Crown = FindCell((FullCellId & 0xFFFF0000u) | static_cast<uint32>(Other));
		if (Crown && Crown->ShapeKey == SpireCrownShape && Crown->AcPos.Equals(Gallery.AcPos, 0.01))
		{
			return Crown->Statics.ContainsByPredicate([](const FAcScenePlacement& Static) { return Static.ModelId == BeamSetup; });
		}
	}
	return false;
}

void UAcSpireOrbLightComponent::Attach(uint32 FullCellId, const FAcEnvCell& Cell,
	const TArray<TWeakObjectPtr<AActor>>& CellActors, TFunctionRef<const FAcEnvCell*(uint32)> FindCell,
	UAcAssetLibrary& Assets, UAcEffectsDomain& Effects, UAcPrefabLightService* PrefabLights)
{
	// A crown that hangs the beam carries the spire's key itself (UAcSanctuarySpireLightComponent).
	if (Cell.ShapeKey != SpireGalleryShape || CrownHangsBeam(FullCellId, Cell, FindCell))
	{
		return;
	}
	const TWeakObjectPtr<AActor>* OrbActor = CellActors.FindByPredicate([](const TWeakObjectPtr<AActor>& Actor)
	{
		return Actor.IsValid() && AcWorldStreamerPrivate::HasSourceModel(*Actor.Get(), OrbSetup);
	});
	AActor* Owner = OrbActor ? OrbActor->Get() : nullptr;
	if (!Owner || !Owner->GetRootComponent())
	{
		return;
	}
	UAcSpireOrbLightComponent* Fixture = NewObject<UAcSpireOrbLightComponent>(Owner);
	Fixture->CellId = FullCellId;
	Fixture->Assets = &Assets;
	Fixture->Effects = &Effects;
	Fixture->PrefabLights = PrefabLights;
	Owner->AddInstanceComponent(Fixture);
	Fixture->RegisterComponent();
}

void UAcSpireOrbLightComponent::SetApplied(bool bEnabled)
{
	if (bEnabled == bApplied || !Key)
	{
		return;
	}
	bApplied = bEnabled;
	if (UAcPrefabLightService* Service = PrefabLights.Get())
	{
		Service->SetSanctuarySpireKey(*Key, bEnabled, FPlatformTime::Seconds());
	}
	if (!bEnabled)
	{
		Key->SetVisibility(false);
	}
}

void UAcSpireOrbLightComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	const UAcAssetLibrary* Library = Assets.Get();
	const UAcEffectsDomain* Domain = Effects.Get();
	AActor* Owner = GetOwner();
	if (!Library || !Domain || !Owner->GetRootComponent())
	{
		DestroyComponent();
		return;
	}
	const bool bRemastered = UAcSanctuarySpireLightComponent::IsRemastered(*Library);
	if (bRemastered && !Key)
	{
		Key = UAcSanctuarySpireLightComponent::CreateKey(*Owner, *Owner->GetRootComponent(), OrbKeyOffset);
	}
	SetApplied(bRemastered);
	if (!bApplied)
	{
		return;
	}
	// The key lights the rooms under the crown, so it shows while the client draws any cell of the building.
	BuildingCells.Reset();
	if (const UAcPrefabLightService* Service = PrefabLights.Get())
	{
		Service->GetBuildingCells(CellId, BuildingCells);
	}
	BuildingCells.AddUnique(CellId);
	Key->SetVisibility(!Owner->IsHidden() &&
		Algo::AnyOf(BuildingCells, [Domain](uint32 Cell) { return Domain->IsParticleCellEligible(Cell); }));
}

void UAcSpireOrbLightComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	SetApplied(false);
	if (IsValid(Key))
	{
		Key->DestroyComponent();
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
