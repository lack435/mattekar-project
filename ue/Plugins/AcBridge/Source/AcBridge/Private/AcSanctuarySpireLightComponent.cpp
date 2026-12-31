#include "AcSanctuarySpireLightComponent.h"

#include "AcRemasterSourceMaterials.h"
#include "AcAssetLibrary.h"
#include "AcDefaultAnimatedSceneryComponent.h"
#include "AcEffectsDomain.h"
#include "AcPrefabLightService.h"
#include "AcWorldStreamerHelpers.h"
#include "Algo/AnyOf.h"
#include "Algo/Find.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#include "MattekarPlayerSettings.h"

static constexpr uint32 BeamSetup = 0x020006B2;

/** How the shafts' lights reach the floor under one EnvCell family's crown (#3281). */
struct FAcSpireCrownFit
{
	uint32 Family = 0;
	float KeyLumens = 0.f;
	float KeyRadiusCm = 0.f;
	float SpotLumens = 0.f;
	float SpotRadiusCm = 0.f;
	/** The key lights the floor below: else only the spots do, and when they are off (Reduce Environmental Motion)
	 *  the crown's retail light marker lights the room again, as the prefab light service already counts it. */
	bool bKeyReachesFloor = true;
};

// The round spire room (0x03D3), where the look was accepted at 0905: its key hangs 5.2 m over the gallery floor.
// A Gharu'ndim house's dome (0x03B1, AD7D) and a tower's roof (0x03A7, 376A) hang the same beam 12-13 m over theirs.
// There the key (unshadowed, so it would light through the roof and walls if it reached the floor) keeps the 0905
// reach and lights only the crown, and the seven shadowed spots, which follow the shafts down, carry the light to
// the floor where the beams land.
static constexpr FAcSpireCrownFit CrownFits[] = {
	{0x03D3, 29500.f, 760.f, 240.f, 940.f, true},
	{0x03B1, 29500.f, 760.f, 1200.f, 1800.f, false},
	{0x03A7, 29500.f, 760.f, 1200.f, 1800.f, false},
};

// The retail dressing the shafts and key stand in for in a crown: the glow, flare and crackle sprites (0x020005B3 and
// its sibling 0x020005B2, 0x0200069D and 0x0200069E, 0x020006A2 and 0x0200069F) and the bare light marker whose
// light the key and spots replace (RetailLightMarkers). A crown carries some of them.
static constexpr uint32 RetailSprites[] = {0x020005B3, 0x020005B2, 0x0200069D, 0x0200069E, 0x020006A2, 0x0200069F};
// 0x02000361 at 0905, 0x02000833 at BC11, 0x02000834 at AD7D, 0x020007F8 at 376A.
static constexpr uint32 RetailLightMarkers[] = {0x02000361, 0x02000833, 0x02000834, 0x020007F8};

static bool IsAnySource(const AActor& Actor, TConstArrayView<uint32> SetupIds)
{
	return Algo::AnyOf(SetupIds, [&Actor](uint32 SetupId) { return AcWorldStreamerPrivate::HasSourceModel(Actor, SetupId); });
}

static const FAcSpireCrownFit* FindCrownFit(uint32 ShapeKey)
{
	return Algo::FindByPredicate(CrownFits, [ShapeKey](const FAcSpireCrownFit& Fit) { return Fit.Family == ShapeKey >> 16; });
}
static constexpr int32 RayCount = 7;
static const FSoftObjectPath ShaftMaterialPath(TEXT(
	"/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Spire/M_SanctuarySpireShafts.M_SanctuarySpireShafts"));

UAcSanctuarySpireLightComponent::UAcSanctuarySpireLightComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = 0.05f;
}

void UAcSanctuarySpireLightComponent::Attach(uint32 FullCellId, uint32 ShapeKey,
	const TArray<TWeakObjectPtr<AActor>>& CellActors, UAcAssetLibrary& Assets, UAcEffectsDomain& Effects,
	UAcPrefabLightService* PrefabLights)
{
	// Every crown that hangs the retail beam takes the accepted 0905 treatment, fitted to its family's height.
	const FAcSpireCrownFit* Fit = FindCrownFit(ShapeKey);
	if (!Fit)
	{
		return;
	}
	const TWeakObjectPtr<AActor>* BeamActor = CellActors.FindByPredicate([](const TWeakObjectPtr<AActor>& Actor)
	{
		return Actor.IsValid() && AcWorldStreamerPrivate::HasSourceModel(*Actor.Get(), BeamSetup);
	});
	AActor* Owner = BeamActor ? BeamActor->Get() : nullptr;
	UAcDefaultAnimatedSceneryComponent* Beam = Owner ? Owner->FindComponentByClass<UAcDefaultAnimatedSceneryComponent>() : nullptr;
	if (!Beam || Beam->GetNumMaterials() == 0)
	{
		return;
	}
	TArray<TWeakObjectPtr<AActor>> Fixtures;
	TArray<bool> Markers;
	for (const TWeakObjectPtr<AActor>& Actor : CellActors)
	{
		const AActor* Candidate = Actor.Get();
		const bool bMarker = Candidate && IsAnySource(*Candidate, RetailLightMarkers);
		if (Candidate && (bMarker || IsAnySource(*Candidate, RetailSprites)))
		{
			Fixtures.Add(Actor);
			Markers.Add(bMarker);
		}
	}
	UAcSanctuarySpireLightComponent* Fixture = NewObject<UAcSanctuarySpireLightComponent>(Owner);
	Fixture->CellId = FullCellId;
	Fixture->ShapeKey = ShapeKey;
	Fixture->bKeyReachesFloor = Fit->bKeyReachesFloor;
	Fixture->NativeFixtureIsMarker = MoveTemp(Markers);
	Fixture->BeamSource = Beam;
	Fixture->Assets = &Assets;
	Fixture->Effects = &Effects;
	Fixture->PrefabLights = PrefabLights;
	Fixture->NativeFixtures = MoveTemp(Fixtures);
	Owner->AddInstanceComponent(Fixture);
	Fixture->RegisterComponent();
}

UPointLightComponent* UAcSanctuarySpireLightComponent::CreateKey(AActor& Owner, USceneComponent& Parent,
	const FVector& WorldOffset)
{
	return CreateKey(Owner, Parent, WorldOffset, CrownFits[0].KeyLumens, CrownFits[0].KeyRadiusCm);
}

UPointLightComponent* UAcSanctuarySpireLightComponent::CreateKey(AActor& Owner, USceneComponent& Parent,
	const FVector& WorldOffset, float Lumens, float RadiusCm)
{
	UPointLightComponent* Light = NewObject<UPointLightComponent>(&Owner, TEXT("SanctuarySpireKey"));
	Owner.AddInstanceComponent(Light);
	Light->SetupAttachment(&Parent);
	Light->SetMobility(EComponentMobility::Movable);
	Light->SetRelativeLocation(Parent.GetComponentTransform().InverseTransformVector(WorldOffset));
	Light->SetIntensityUnits(ELightUnits::Lumens);
	Light->SetIntensity(Lumens);
	Light->SetAttenuationRadius(RadiusCm);
	Light->SetSourceRadius(22.f);
	Light->SetLightColor(FLinearColor::FromSRGBColor(FColor(255, 201, 140)));
	Light->SetCastShadows(false);
	Light->SetVolumetricScatteringIntensity(0.f);
	Light->bAffectTranslucentLighting = false;
	Light->SetVisibility(false);
	Light->RegisterComponent();
	return Light;
}

bool UAcSanctuarySpireLightComponent::IsRemastered(const UAcAssetLibrary& Library)
{
	return Library.GetRequestedWorldArtTerrainRendition() == 2 && Library.GetRequestedEffectsRendition() == 2;
}

bool UAcSanctuarySpireLightComponent::PrepareLighting(UAcDefaultAnimatedSceneryComponent& Beam)
{
	ShaftMaterial = Cast<UMaterialInterface>(ShaftMaterialPath.ResolveObject());
	if (!ShaftMaterial)
	{
		return false;
	}
	for (int32 Ray = 1; Ray <= RayCount; ++Ray)
	{
		if (Beam.GetBoneIndex(FName(FString::Printf(TEXT("Part%02d"), Ray))) == INDEX_NONE)
		{
			return false;
		}
	}

	const FAcSpireCrownFit* Fit = FindCrownFit(ShapeKey);
	if (!Fit)
	{
		return false;
	}
	AActor* Owner = GetOwner();
	// The tested key sits just above the shafts' apex, at the original glow's light center.
	Key = CreateKey(*Owner, Beam, FVector(1.3, -0.1, 10.3), Fit->KeyLumens, Fit->KeyRadiusCm);

	// Each triangular shaft has the same local axis from its apex to the center of its far edge.
	// A socket attachment takes the native pose all the way to the light's render transform.
	const FVector RayAxis = FVector(10., 50., -1500.).GetSafeNormal();
	constexpr float OuterConeDegrees = 7.63f;
	for (int32 Ray = 1; Ray <= RayCount; ++Ray)
	{
		const FName Bone(FString::Printf(TEXT("Part%02d"), Ray));
		const FName SpotName(FString::Printf(TEXT("SanctuarySpireSpot_%02d"), Ray));
		USpotLightComponent* Spot = NewObject<USpotLightComponent>(Owner, SpotName);
		Owner->AddInstanceComponent(Spot);
		Spot->SetupAttachment(&Beam, Bone);
		Spot->SetMobility(EComponentMobility::Movable);
		Spot->SetRelativeLocationAndRotation(RayAxis * 50., RayAxis.Rotation());
		Spot->SetAttenuationRadius(Fit->SpotRadiusCm);
		Spot->SetOuterConeAngle(OuterConeDegrees);
		Spot->SetInnerConeAngle(OuterConeDegrees * 0.37f);
		Spot->SetLightColor(FLinearColor(1.f, 0.78f, 0.49f), false);
		Spot->SetIntensityUnits(ELightUnits::Lumens);
		Spot->SetIntensity(Fit->SpotLumens);
		Spot->SetSourceRadius(6.f);
		Spot->SetCastShadows(true);
		Spot->SetVolumetricScatteringIntensity(0.f);
		Spot->SetVisibility(false);
		Spot->RegisterComponent();
		Spots.Add(Spot);
	}
	return true;
}

void UAcSanctuarySpireLightComponent::ApplyPresentation(UAcDefaultAnimatedSceneryComponent& Beam)
{
	OriginalOverrides.SetNum(Beam.GetNumMaterials());
	AcRemasterSourceMaterials::Visit(Beam, [this, &Beam](int32 Slot)
	{
		OriginalOverrides[Slot] = Beam.OverrideMaterials.IsValidIndex(Slot) ? Beam.OverrideMaterials[Slot].Get() : nullptr;
		Beam.SetMaterial(Slot, ShaftMaterial);
	});
	NativeFixtureHidden.Reset(NativeFixtures.Num());
	for (const TWeakObjectPtr<AActor>& Fixture : NativeFixtures)
	{
		AActor* Actor = Fixture.Get();
		NativeFixtureHidden.Add(Actor && Actor->IsHidden());
		if (Actor)
		{
			Actor->SetActorHiddenInGame(true);
		}
	}
	if (UAcPrefabLightService* Service = PrefabLights.Get())
	{
		Service->SetSanctuarySpireKey(*Key, true, FPlatformTime::Seconds());
	}
	bApplied = true;
}

void UAcSanctuarySpireLightComponent::RestorePresentation()
{
	if (!bApplied)
	{
		return;
	}
	if (UAcDefaultAnimatedSceneryComponent* Animated = BeamSource.Get())
	{
		AcRemasterSourceMaterials::Visit(*Animated, [this, Animated](int32 Slot)
		{
			if (OriginalOverrides.IsValidIndex(Slot)
				&& AcRemasterSourceMaterials::MatchesInstalledMaterial(Animated->GetMaterial(Slot), ShaftMaterial))
			{
				Animated->SetMaterial(Slot, OriginalOverrides[Slot]);
			}
		});
		Animated->SetPoseNeededByLights(false);
	}
	OriginalOverrides.Reset();
	for (int32 Index = 0; Index < NativeFixtures.Num(); ++Index)
	{
		if (AActor* Actor = NativeFixtures[Index].Get())
		{
			Actor->SetActorHiddenInGame(NativeFixtureHidden[Index]);
		}
	}
	if (UAcPrefabLightService* Service = PrefabLights.Get())
	{
		Service->SetSanctuarySpireKey(*Key, false, FPlatformTime::Seconds());
	}
	bApplied = false;
}

void UAcSanctuarySpireLightComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* TickFunction)
{
	Super::TickComponent(DeltaTime, TickType, TickFunction);
	UAcDefaultAnimatedSceneryComponent* Animated = BeamSource.Get();
	const UAcAssetLibrary* Library = Assets.Get();
	const UAcEffectsDomain* Domain = Effects.Get();
	if (!Animated || !Library || !Domain)
	{
		DestroyComponent();
		return;
	}
	const bool bRemastered = IsRemastered(*Library);
	if (bRemastered && !MaterialLoad.IsRequested())
	{
		MaterialLoad.Request({ShaftMaterialPath});
	}
	if (bRemastered && !bPrepared && MaterialLoad.IsComplete())
	{
		bPrepared = true;
		if (!PrepareLighting(*Animated))
		{
			DestroyComponent();
			return;
		}
	}
	if (!bPrepared)
	{
		return;
	}
	if (bRemastered && !bApplied)
	{
		ApplyPresentation(*Animated);
	}
	else if (!bRemastered && bApplied)
	{
		RestorePresentation();
	}

	// The key lights the rooms under the crown, so it shows while the client draws any cell of the building.
	BuildingCells.Reset();
	if (const UAcPrefabLightService* Service = PrefabLights.Get())
	{
		Service->GetBuildingCells(CellId, BuildingCells);
	}
	BuildingCells.AddUnique(CellId);
	const bool bLightVisible = bApplied && !GetOwner()->IsHidden() &&
		Algo::AnyOf(BuildingCells, [Domain](uint32 Cell) { return Domain->IsParticleCellEligible(Cell); });
	Key->SetVisibility(bLightVisible);
	const bool bShowSweep = bLightVisible && !UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion();
	if (bShowSweep != bSweepVisible)
	{
		bSweepVisible = bShowSweep;
		Animated->SetPoseNeededByLights(bShowSweep);
		for (USpotLightComponent* Spot : Spots)
		{
			Spot->SetVisibility(bShowSweep);
		}
	}
	// Where only the spots reach the floor, the retail light marker lights the room while they are off.
	if (bApplied && !bKeyReachesFloor)
	{
		for (int32 Index = 0; Index < NativeFixtures.Num(); ++Index)
		{
			AActor* Actor = NativeFixtures[Index].Get();
			const bool bHidden = !NativeFixtureIsMarker[Index] || bShowSweep || NativeFixtureHidden[Index];
			if (Actor && Actor->IsHidden() != bHidden)
			{
				Actor->SetActorHiddenInGame(bHidden);
			}
		}
	}
}

void UAcSanctuarySpireLightComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	RestorePresentation();
	if (IsValid(Key))
	{
		Key->DestroyComponent();
	}
	for (USpotLightComponent* Spot : Spots)
	{
		if (IsValid(Spot))
		{
			Spot->DestroyComponent();
		}
	}
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
