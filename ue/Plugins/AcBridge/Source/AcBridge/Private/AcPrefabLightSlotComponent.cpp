#include "AcPrefabLightSlotComponent.h"

#include "AcAssetLibrary.h"
#include "AcAuthoredPropComponent.h"
#include "AcDungeonAmbientChannels.h"
#include "AcDungeonChandelierFit.h"
#include "AcFireComponent.h"
#include "AcFlameFlicker.h"
#include "AcPropFireProfiles.h"
#include "AcBridgeLog.h"
#include "AcEffectsDomain.h"
#include "AcGharundimF38.h"
#include "AcGlowSphere.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcParticleGlowCard.h"
#include "AcSetupLightService.h"
#include "AcStaticParticles.h"
#include "AcFixtureLight.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerTypes.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcMeshCollision.h"

// A slot whose assets are still loading retries at this interval.
static constexpr float AcSlotBuildRetrySeconds = 0.25f;
// A ghost slot: the engine's unlit translucent debug material, tinted pale blue (its alpha is the opacity).
// Unlit, so it reads in a dark room; bright enough to pick out against stone and timber.
static const TCHAR* AcSlotGhostMaterialPath = TEXT("/Engine/EngineDebugMaterials/M_SimpleUnlitTranslucent.M_SimpleUnlitTranslucent");
static const FLinearColor AcSlotGhostColor(0.8f, 1.4f, 2.4f, 0.65f);

static const TArray<FSoftObjectPath>& QuartzPocketMeshes()
{
	static const TArray<FSoftObjectPath> Paths{
		AcTownDecorationAssets::ObjectPath(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/Quartz/SM_shell")),
		AcTownDecorationAssets::ObjectPath(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/Quartz/SM_inclusion"))
	};
	return Paths;
}

static bool IsOilLamp(EAcLightSlotKind Kind)
{
	return Kind == EAcLightSlotKind::PassageOilLamp || Kind == EAcLightSlotKind::RoomOilLamp ||
		Kind == EAcLightSlotKind::GratedRoomOilLamp;
}

static float OilLampIntensity(EAcLightSlotKind Kind)
{
	return Kind == EAcLightSlotKind::PassageOilLamp ? 255.f : 395.f;
}

UAcPrefabLightSlotComponent::UAcPrefabLightSlotComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

UAcPrefabLightSlotComponent* UAcPrefabLightSlotComponent::Create(UStaticMeshComponent& Anchor, uint32 CellId,
	const FAcLightSlot& Slot, bool bGhost, UAcAssetLibrary* InAssets, UAcEffectsDomain* InEffects)
{
	AActor* Owner = Anchor.GetOwner();
	if (!Owner) { return nullptr; }
	UAcPrefabLightSlotComponent* Component = NewObject<UAcPrefabLightSlotComponent>(Owner);
	Component->SlotId = Slot.Id;
	Component->Kind = Slot.Kind;
	Component->Mount = Slot.Mount;
	Component->FixtureSetup = Slot.FixtureSetup;
	Component->bRock = Slot.bRock;
	Component->bStoryTorch = Slot.bStoryTorch;
	Component->Chain = Slot.Chain;
	Component->bBroadChandelier = Slot.bBroadChandelier;
	Component->AnchorCellId = CellId;
	Component->bGhost = bGhost;
	Component->AnchorMesh = &Anchor;
	Component->Assets = InAssets;
	Component->Effects = InEffects;
	// The torch's flame light follows the shared flicker policy every frame; a fixture's light is the
	// effects domain's, so the fixture owner (and a ghost, which has no light) only needs prompt visibility.
	Component->PrimaryComponentTick.TickInterval =
		Slot.Kind != EAcLightSlotKind::Fixture && Slot.Kind != EAcLightSlotKind::QuartzPocket && !bGhost ? 0.0f : 0.25f;
	Owner->AddInstanceComponent(Component);
	Component->RegisterComponent();
	if (!Component->TryBuild() && Slot.Kind == EAcLightSlotKind::QuartzPocket)
	{
		// A light-only recipe can match even in a block with no EarthTunnel architecture kit loaded.
		// Build while the async request still owns the meshes; the mounted components then retain them.
		auto Loaded = FStreamableDelegate::CreateWeakLambda(Component, [Component]()
		{
			Component->bFailed = !Component->TryBuild();
		});
		if (!UAssetManager::GetStreamableManager().RequestAsyncLoad(QuartzPocketMeshes(), MoveTemp(Loaded)))
		{
			Component->bFailed = true;
		}
	}
	return Component;
}

UAcPrefabLightSlotComponent* UAcPrefabLightSlotComponent::CreateFitted(UStaticMeshComponent& Anchor, uint32 CellId,
	const FAcLightSlot& Slot, UAcAssetLibrary* Assets, UAcEffectsDomain* Effects, const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	UAcPrefabLightSlotComponent* Component = Create(Anchor, CellId, Slot, false, Assets, Effects);
	if (Component && Slot.Kind == EAcLightSlotKind::Fixture && AcAuthoredProp::Role(Slot.FixtureSetup) == AcAuthoredProp::ERole::Chandelier)
	{
		const FVector Mount = Slot.Mount.GetLocation();
		const double Rise = AcChandelierChain::PlateAboveMountCm + AcChandelierChain::SectionCm * AcChandelierChain::Sections(Slot.Chain);
		const FVector LocalPlate(Mount.X, -Mount.Y, Mount.Z + Rise);
		const FVector Plate = Cell.AcPos + Cell.AcRot.GetNormalized().RotateVector(LocalPlate / 100.0);
		AcDungeonChandelierFit::Bind(*Component, Plate, Slot.FixtureSetup, FindCell);
	}
	return Component;
}

bool UAcPrefabLightSlotComponent::Matches(const FAcLightSlot& Slot, bool bAsGhost) const
{
	return bAsGhost == bGhost && Slot.Kind == Kind && Slot.FixtureSetup == FixtureSetup && Slot.bRock == bRock &&
		Slot.Chain == Chain && Slot.bBroadChandelier == bBroadChandelier && Slot.bStoryTorch == bStoryTorch &&
		Slot.Mount.Equals(Mount, 0.05);
}

void UAcPrefabLightSlotComponent::MakeGhost(UStaticMeshComponent& Mesh)
{
	if (!GhostMaterial)
	{
		if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, AcSlotGhostMaterialPath))
		{
			GhostMaterial = UMaterialInstanceDynamic::Create(Base, this);
			GhostMaterial->SetVectorParameterValue(TEXT("Color"), AcSlotGhostColor);
		}
	}
	for (int32 Index = 0; GhostMaterial && Index < Mesh.GetNumMaterials(); ++Index) { Mesh.SetMaterial(Index, GhostMaterial); }
	Mesh.SetCastShadow(false);
}

bool UAcPrefabLightSlotComponent::TryBuild()
{
	if (bBuilt || bFailed) { return bBuilt; }
	if (!IsValid(AnchorMesh)) { return false; }
	bBuilt = Kind == EAcLightSlotKind::Fixture ? BuildFixture(*AnchorMesh) : BuildWallTorch(*AnchorMesh);
	return bBuilt;
}

bool UAcPrefabLightSlotComponent::BuildWallTorch(UStaticMeshComponent& Anchor)
{
	TArray<UStaticMesh*> Parts;
	const bool bGratedRoom = Kind == EAcLightSlotKind::GratedRoomOilLamp;
	const bool bOilLamp = IsOilLamp(Kind);
	const bool bQuartz = Kind == EAcLightSlotKind::QuartzPocket;
	const uint32 MineralSeed = HashCombineFast(AnchorCellId, GetTypeHash(SlotId));
	const FLinearColor MineralTint = (MineralSeed & 1u)
		? FLinearColor(1.f, .81f, .56f) : FLinearColor(.72f, .84f, 1.f);
	if (bQuartz)
	{
		for (const FSoftObjectPath& Path : QuartzPocketMeshes())
		{
			UStaticMesh* Part = Cast<UStaticMesh>(Path.ResolveObject());
			if (!Part) { return false; }
			Parts.Add(Part);
		}
	}
	else if (bOilLamp)
	{
		for (const TCHAR* Role : {TEXT("OilLamp"), TEXT("Wicks")})
		{
			UStaticMesh* Part = AcTownDecorationAssets::Resolve<UStaticMesh>(
				FString(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/TombOfTheDead/Passage/Meshes/SM_")) + Role);
			if (!Part) { return false; }
			Parts.Add(Part);
		}
	}
	else
	{
		// A torch held from rock swaps the iron backplate for an arm driven into the stone.
		for (const TCHAR* Role : {TEXT("wood"), bRock ? TEXT("rock_iron") : TEXT("iron"), TEXT("twine"), TEXT("flame")})
		{
			UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
				FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_")) + Role);
			if (!Mesh) { return false; }
			Parts.Add(Mesh);
		}
	}
	AActor* Owner = Anchor.GetOwner();
	for (UStaticMesh* Part : Parts)
	{
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Owner);
		Owner->AddInstanceComponent(Mesh);
		Mesh->SetupAttachment(&Anchor);
		Mesh->SetMobility(Anchor.GetMobility());
		// A streamed room is static: the pose must precede registration.
		Mesh->SetRelativeTransform(Mount);
		Mesh->SetStaticMesh(Part);
		if (bQuartz && !bGhost)
		{
			if (UMaterialInstanceDynamic* Finish = Mesh->CreateDynamicMaterialInstance(0))
			{
				Finish->SetVectorParameterValue(TEXT("MineralTint"), MineralTint);
			}
		}
		// The small housing must not swallow its own flame light, nor catch the camera on a wall.
		Mesh->SetCastShadow(false);
		Mesh->SetGenerateOverlapEvents(false);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		AcUtil::OptOutOfCameraCollision(*Mesh);
		AcDungeonAmbientChannels::SelectProp(*Mesh);
		Mesh->SetVisibility(false);
		Mesh->ComponentTags.Add(TEXT("MattekarPrefabLightSlot"));
		if (bGhost) { MakeGhost(*Mesh); }
		Mesh->RegisterComponent();
		TorchMeshes.Add(Mesh);
		// Mounted on the room it lights: the room's own ceiling stops the smoke.
		if (!bGhost && !bQuartz && Part == Parts.Last())
		{
			if (bOilLamp)
			{
				// Both flame shapes share one mesh. Seat a kit wick on each lip of the bowl.
				AcFire::FProfile Wick = AcFire::OilLampFlame();
				for (const double OffsetX : {-18.5, 18.5})
				{
					Wick.Base = AcFire::OilLampFlame().Base + FVector(OffsetX, 15, 50.7);
					UAcFireComponent::ReplaceFlame(*Mesh, Wick, EAcFireCeiling::IncludingOwner);
				}
			}
			else
			{
				UAcFireComponent::ReplaceFlame(*Mesh, AcFire::WallTorch(), EAcFireCeiling::IncludingOwner);
			}
		}
	}
	if (bGhost) { return true; }
	TorchLight = NewObject<UPointLightComponent>(Owner);
	Owner->AddInstanceComponent(TorchLight);
	TorchLight->SetupAttachment(&Anchor);
	TorchLight->SetMobility(EComponentMobility::Movable);
	TorchLight->SetRelativeLocation(Mount.TransformPosition(bQuartz ? AcQuartzGlowOffset : AcWallTorchFlameOffset));
	TorchLight->SetVisibility(false);
	TorchLight->ComponentTags.Add(TEXT("MattekarPrefabLightSlot"));
	if (bQuartz)
	{
		TorchLight->SetUseInverseSquaredFalloff(false);
		TorchLight->SetIntensityUnits(ELightUnits::Unitless);
		TorchLight->SetIntensity(100.f);
		TorchLight->SetLightFalloffExponent(2.4f);
		TorchLight->SetAttenuationRadius(920.f);
		TorchLight->SetSourceRadius(12.f);
		TorchLight->SetLightColor(MineralTint, false);
		TorchLight->SetCastShadows(true);
	}
	else if (bStoryTorch)
	{
		TorchLight->SetUseInverseSquaredFalloff(false);
		TorchLight->SetIntensityUnits(ELightUnits::Unitless);
		const bool bPassageLamp = Kind == EAcLightSlotKind::PassageOilLamp;
		const float Intensity = bOilLamp ? OilLampIntensity(Kind) : 240.f;
		TorchLight->SetIntensity(Intensity);
		TorchLight->SetLightFalloffExponent(bGratedRoom ? 3.f : 4.8f);
		const float RoomRadius = bGratedRoom ? 1820.f : 1150.f;
		TorchLight->SetAttenuationRadius(bOilLamp ? (bPassageLamp ? 730.f : RoomRadius) : 850.f);
		TorchLight->SetSourceRadius(10.f);
		TorchLight->SetLightColor(FLinearColor(1.f, .74f, .50f), false);
		TorchLight->SetCastShadows(true);
	}
	else
	{
		TorchLightService = NewObject<UAcSetupLightService>(this);
		TorchLightService->RegisterAuthoredLight(*TorchLight, AcWallTorchFlameColor, /*bOutdoor*/ false, 7.5f, 0,
			&AcFixtureLight::SlotWallTorch());
	}
	TorchLight->RegisterComponent();
	if (bQuartz)
	{
		QuartzHaze = AcGlowSphere::Create(*Owner, *TorchLight);
		if (QuartzHaze)
		{
			QuartzHaze->SetAbsolute(false, false, true);
			QuartzHaze->SetVisibility(false);
			AcGlowSphere::SetShape(*QuartzHaze, 70.f, MineralTint * .085f, static_cast<float>(MineralSeed % 1024u) / 64.f);
			QuartzHaze->RegisterComponent();
		}
	}
	return true;
}

bool UAcPrefabLightSlotComponent::BuildFixture(UStaticMeshComponent& Anchor)
{
	bool bPending = false;
	UStaticMesh* Mesh = Assets ? Assets->ResolveStreamedMesh(FixtureSetup, &bPending) : nullptr;
	if (!Mesh)
	{
		if (!bPending)
		{
			bFailed = true;
			UE_LOG(LogAcBridge, Warning, TEXT("Prefab light slot %s: fixture setup 0x%08X has no mesh"),
				*SlotId, FixtureSetup);
		}
		return false;
	}
	UWorld* World = GetWorld();
	if (!World) { return false; }
	FTransform Placement = Mount * Anchor.GetComponentTransform();
	Placement.SetScale3D(FVector::OneVector);
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), Placement, Params);
	if (!Actor) { return false; }
	UStaticMeshComponent* Root = NewObject<UStaticMeshComponent>(Actor);
	Actor->SetRootComponent(Root);
	Actor->SetActorTransform(Placement);
	Root->SetMobility(EComponentMobility::Static);
	Root->SetStaticMesh(Mesh);
	// Presentation only: the retail world has no such object, so nothing may collide with it.
	Root->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Root->SetGenerateOverlapEvents(false);
	Root->SetCanEverAffectNavigation(false);
	AcUtil::OptOutOfCameraCollision(*Root);
	if (AcDungeonAmbientChannels::IsAuthoredArt(*Mesh)) { AcDungeonAmbientChannels::SelectProp(*Root); }
	AcWorldStreamerPrivate::TagSourceModel(*Root, FixtureSetup);
	Root->ComponentTags.Add(TEXT("MattekarPrefabLightSlot"));
	if (bGhost) { MakeGhost(*Root); }
	Root->RegisterComponent();
	if (!bGhost)
	{
		UAcAuthoredPropComponent::Attach(*Root, FixtureSetup);
		if (bBroadChandelier) { Actor->Tags.Add(AcFixtureLight::BroadChandelierTag); }
		// A medium or long chain lowers the chandelier from its plate (#4281) and burns warmer: tuned in a
		// dungeon, where the retail light's yellow turned a plank ceiling green.
		if (Chain != EAcChandelierChain::Short && AcAuthoredProp::Role(FixtureSetup) == AcAuthoredProp::ERole::Chandelier)
		{
			UAcAuthoredPropComponent::SetChainSections(*Root, AcChandelierChain::Sections(Chain));
			Actor->Tags.Add(AcFixtureLight::WarmChandelierTag);
		}
	}
	if (Effects && !bGhost)
	{
		Effects->AttachSetupLights(Actor, FixtureSetup, /*bActive*/ true, /*OutComponents*/ nullptr,
			/*bOutdoor*/ false, /*bFixtureHousing*/ true);
		// The setup's own particle program is its visible flame (a chandelier's candles, which the
		// authored replacement restyles): placed furniture gets it from the streamer, so must this.
		if (UAcStaticParticleComponent* Program = Effects->AttachStaticParticleProgram(Actor, FixtureSetup, AnchorCellId))
		{
			// The slot's fixture exists only in Mattekar's presentation; Original View draws retail's world.
			Program->MarkRemasteredOnly();
			AcGharundimF38::AttachFixture(*Program, Anchor);
		}
	}
	Actor->SetActorHiddenInGame(true);
	FixtureActor = Actor;
	return true;
}

bool UAcPrefabLightSlotComponent::IsRemastered() const
{
	const UWorld* World = GetWorld();
	const UGameInstance* Game = World ? World->GetGameInstance() : nullptr;
	const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	if (!Rendition) { return false; }
	for (const auto& Family : Rendition->GetStatusSnapshotRef().Families)
	{
		if (Family.Family == EMattekarRenditionFamily::WorldArt)
		{
			return Family.Effective == EMattekarRenditionChoiceV1::Remastered;
		}
	}
	return false;
}

void UAcPrefabLightSlotComponent::Present(bool bEnabled)
{
	if (bEnabled == bPresented) { return; }
	bPresented = bEnabled;
	for (UStaticMeshComponent* Mesh : TorchMeshes)
	{
		if (IsValid(Mesh)) { Mesh->SetVisibility(bEnabled); }
	}
	if (IsValid(TorchLight)) { TorchLight->SetVisibility(bEnabled); }
	if (IsValid(FixtureActor)) { FixtureActor->SetActorHiddenInGame(!bEnabled); }
}

void UAcPrefabLightSlotComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!bBuilt && !bFailed)
	{
		BuildRetrySeconds -= DeltaTime;
		if (BuildRetrySeconds > 0.0f || !TryBuild())
		{
			if (BuildRetrySeconds <= 0.0f) { BuildRetrySeconds = AcSlotBuildRetrySeconds; }
			return;
		}
	}
	if (!bBuilt) { return; }
	// Shown with the room it lights: Remastered World Art, and the shell drawn, itself or by the authored
	// mesh that replaces it (#3640).
	const bool bEnabled = IsRemastered() && IsValid(AnchorMesh) && UAcHoltburgPresentationComponent::IsDrawn(*AnchorMesh) &&
		!GetOwner()->IsHidden();
	Present(bEnabled);
	if (QuartzHaze)
	{
		const bool bShowHaze = bEnabled && Assets && !AcGlowCard::AreShown(Assets->GetRequestedEffectsRendition());
		QuartzHaze->SetVisibility(bShowHaze);
		if (bShowHaze)
		{
			AcGlowSphere::SetDrift(*QuartzHaze, GetWorld()->GetTimeSeconds() * .65);
		}
	}
	if (bEnabled && TorchLight && IsOilLamp(Kind))
	{
		const uint32 Seed = HashCombineFast(AnchorCellId, GetTypeHash(Mount.GetLocation()));
		if ((GFrameCounter + Seed) % AcFlameFlicker::Stride() == 0)
		{
			const float Phase = static_cast<float>(Seed % 65536u) / 256.f;
			const float Wave = AcFlameFlicker::Wave(GetWorld()->GetTimeSeconds(), Phase);
			TorchLight->SetIntensity(OilLampIntensity(Kind) * (1.f + AcFlameFlicker::Strength() * Wave));
		}
	}
	if (IsValid(FixtureActor) && !bGhost && AcAuthoredProp::Role(FixtureSetup) == AcAuthoredProp::ERole::Chandelier)
	{
		AcDungeonChandelierFit::SetReady(*this, bEnabled && UAcAuthoredPropComponent::HasVisibleReplacement(
			*FixtureActor, FixtureSetup, FixtureActor->GetActorLocation()));
	}
	if (TorchLightService) { TorchLightService->UpdateSpawnedLights(); }
}

void UAcPrefabLightSlotComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	AcDungeonChandelierFit::Release(*this);
	for (UStaticMeshComponent* Mesh : TorchMeshes)
	{
		if (IsValid(Mesh))
		{
			UAcFireComponent::Retire(*Mesh);
			Mesh->DestroyComponent();
		}
	}
	TorchMeshes.Reset();
	if (IsValid(QuartzHaze)) { QuartzHaze->DestroyComponent(); }
	QuartzHaze = nullptr;
	if (IsValid(TorchLight)) { TorchLight->DestroyComponent(); }
	TorchLight = nullptr;
	if (TorchLightService) { TorchLightService->Reset(); }
	if (IsValid(FixtureActor)) { FixtureActor->Destroy(); }
	FixtureActor = nullptr;
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
