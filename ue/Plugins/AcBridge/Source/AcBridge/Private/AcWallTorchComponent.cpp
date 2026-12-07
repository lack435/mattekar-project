#include "AcWallTorchComponent.h"

#include "AcAssetLibrary.h"
#include "AcBridgeReaderTypes.h"
#include "AcDungeonAmbientChannels.h"
#include "AcEffectsDomain.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcRetailFlame.h"
#include "AcStaticParticles.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldTeardownHelpers.h"
#include "Algo/AnyOf.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshCollision.h"

static const FVector WallTorchLight(0, 28, 58);
// The setup pivot stands 17 cm in front of its mounting face. Seat the authored
// plate a further 2.5 mm into that face to accommodate native placement rounding.
static const FVector WallTorchMountOffset(0, -17.25, 0);
static const FString WallTorchRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_");
// The retail torch with a light of its own; 0x0200111F is the same torch without one.
static constexpr uint32 TorchLitTwinSetupId = 0x020001EB;

FVector UAcWallTorchComponent::MountOffset()
{
	return WallTorchMountOffset;
}

UAcWallTorchComponent::UAcWallTorchComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = 0.05f;
}

bool UAcWallTorchComponent::IsWallTorchSetup(uint32 SetupId)
{
	// The same retail torch (model 0x01000938): lit, each with its own reach (01EB, 01E8, 01EA, 026D,
	// 026E), or without a setup light of its own (111F). 0x020001E5 is the fort torch, an authored prop.
	static const TSet<uint32> Torches{TorchLitTwinSetupId, 0x020001E8, 0x020001EA, 0x0200026D, 0x0200026E, 0x0200111F};
	return Torches.Contains(SetupId);
}

void UAcWallTorchComponent::Attach(UAcStaticParticleComponent& Program, uint32 SetupId)
{
	if (!IsWallTorchSetup(SetupId)) { return; }
	AActor* Actor = Program.GetOwner();
	if (!Actor) { return; }
	if (UAcWallTorchComponent* Existing = Actor->FindComponentByClass<UAcWallTorchComponent>())
	{
		if (Existing->Source == &Program) { return; }
		Existing->DestroyComponent();
	}
	UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Actor->GetRootComponent());
	if (!Mesh) { return; }
	UAcWallTorchComponent* Component = NewObject<UAcWallTorchComponent>(Actor);
	Component->Source = &Program;
	Component->SourceMesh = Mesh;
	Component->SetupId = SetupId;
	Actor->AddInstanceComponent(Component);
	Component->RegisterComponent();
	Component->AddTickPrerequisiteComponent(&Program);
}

bool UAcWallTorchComponent::IsServerTorch(const AcObject& Object)
{
	// The server's Torch (wcid 3644) on the lit torch 0x0200026D, hung on dungeon and town walls. Another weenie on a
	// torch's setup is fitted only once someone looks at it: a creature wears the fort torch's.
	struct FServerTorch
	{
		uint32 WeenieClassId;
		uint32 SetupId;
	};
	static constexpr FServerTorch Torches[] = {{3644, 0x0200026D}};
	if (Object.flags & (AC_OBJ_IS_PLAYER | AC_OBJ_IS_CREATURE)) { return false; }
	return Algo::AnyOf(Torches, [&Object](const FServerTorch& Torch)
	{
		return Torch.WeenieClassId == Object.weenie_class_id && Torch.SetupId == Object.setup_id;
	});
}

void UAcWallTorchComponent::ReconcileMirror(UStaticMeshComponent& Mesh, const AcObject& Object, bool bResting,
	const UAcAssetLibrary* Assets)
{
	AActor* Actor = Mesh.GetOwner();
	if (!Actor) { return; }
	// A held or pending torch keeps its retail model, as a placed prop's does (CanPresentAuthoredFixture).
	const bool bWanted = bResting && Actor->GetRootComponent() == &Mesh && IsServerTorch(Object);
	UAcWallTorchComponent* Torch = Actor->FindComponentByClass<UAcWallTorchComponent>();
	if (Torch && (!bWanted || Torch->Source || Torch->SourceMesh.Get() != &Mesh || Torch->ObjectId != Object.object_id ||
		Torch->SetupId != Object.setup_id))
	{
		Torch->DestroyComponent();
		Torch = nullptr;
	}
	if (!bWanted) { return; }
	if (!Torch)
	{
		Torch = NewObject<UAcWallTorchComponent>(Actor);
		Torch->ObjectId = Object.object_id;
		Torch->SetupId = Object.setup_id;
		Torch->SourceMesh = &Mesh;
		Torch->MirrorAssets = Assets;
		Actor->AddInstanceComponent(Torch);
		Torch->RegisterComponent();
	}
	Torch->CellId = Object.cell_id;
}

const UAcAssetLibrary* UAcWallTorchComponent::GetAssets() const
{
	return IsValid(Source) ? Source->Assets.Get() : MirrorAssets.Get();
}

TArray<FSoftObjectPath> UAcWallTorchComponent::PresentationAssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (const TCHAR* Role : {TEXT("wood"), TEXT("iron"), TEXT("twine"), TEXT("flame")})
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(WallTorchRoot + Role));
	}
	Paths.Append(UAcFireComponent::AssetPaths());
	return Paths;
}

bool UAcWallTorchComponent::LoadPresentation()
{
	if (!SourceMesh.IsValid()) { return false; }
	TArray<UStaticMesh*> Shapes;
	for (const TCHAR* Role : {TEXT("wood"), TEXT("iron"), TEXT("twine"), TEXT("flame")})
	{
		UStaticMesh* Shape = AcTownDecorationAssets::Resolve<UStaticMesh>(WallTorchRoot + Role);
		if (!Shape) { return false; }
		Shapes.Add(Shape);
	}
	for (int32 Index = 0; Index < Shapes.Num(); ++Index)
	{
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(Part);
		Part->SetupAttachment(SourceMesh.Get());
		Part->SetRelativeLocation(WallTorchMountOffset);
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetStaticMesh(Shapes[Index]);
		// The drawn torch stops the camera (#2804); its flame is light, not a surface.
		AcUtil::PrepareCameraBody(*Part);
		if (Index == 3) { AcUtil::OptOutOfCameraCollision(*Part); }
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		Part->SetCastShadow(false);
		// A thin housing on a wall: its coarse distance field draws a dark rim on the wall (#4135).
		Part->SetAffectDistanceFieldLighting(false);
		Part->SetAffectDynamicIndirectLighting(false);
		// Keep the small housing from swallowing its own setup light.
		Part->ComponentTags.Add(TEXT("MattekarLampGlow"));
		AcDungeonAmbientChannels::SelectProp(*Part);
		Part->SetVisibility(false);
		Part->RegisterComponent();
		Parts.Add(Part);
	}
	// The kit's fire burns in place of the flame part while this owner shows it.
	UAcFireComponent::ReplaceFlame(*Parts[3], AcFire::WallTorch());
	return true;
}

void UAcWallTorchComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if ((!ObjectId && !IsValid(Source)) || !SourceMesh.IsValid()) { DestroyComponent(); return; }
	const UAcAssetLibrary* Assets = GetAssets();
	const bool bWorld = Assets && Assets->GetRequestedWorldArtTerrainRendition() == 2;
	const bool bEffects = Assets && Assets->GetRequestedEffectsRendition() == 2;
	if (bWorld && !PresentationLoad.IsRequested())
	{
		PresentationLoad.Request(PresentationAssetPaths());
	}
	if (bWorld && !bLoadAttempted && PresentationLoad.IsComplete())
	{
		bLoadAttempted = true;
		bReady = LoadPresentation();
	}
	UpdatePresentation(bWorld && bReady, bEffects);
}

void UAcWallTorchComponent::UpdatePresentation(bool bEnabled, bool bEffects)
{
	if (!SourceMesh.IsValid()) { return; }
	FVector Camera = FVector::ZeroVector;
	const bool bCamera = UAcParticleComponent::SampleViewCamera(GetWorld(), Camera);
	bool bFlame = false;
	const auto IsFlameDrawn = [&](const UAcParticleComponent& Emitter)
	{
		return Emitter.IsLit() && bCamera && !Emitter.IsBeyondViewDistance(Camera);
	};
	if (IsValid(Source))
	{
		for (const auto& Pair : Source->Emitters)
		{
			if (UAcParticleComponent* Emitter = Pair.Value.Component; IsValid(Emitter))
			{
				bFlame |= IsFlameDrawn(*Emitter);
				Emitter->SetPresentationReplaced(bEnabled && bEffects);
			}
		}
		Present(bEnabled, bEffects, Source->IsCellEligible(), bFlame);
		return;
	}
	// A server torch: the mirror's own emitters until the client's census owns them, then its native rows only.
	TInlineComponentArray<UAcParticleComponent*> Emitters(GetOwner());
	for (const UAcParticleComponent* Emitter : Emitters) { bFlame |= IsFlameDrawn(*Emitter); }
	const UAcEffectsDomain* Effects = UAcEffectsDomain::Find(*this);
	bFlame |= Effects && Effects->DrawsNativeRows(ObjectId);
	Present(bEnabled, bEffects, Effects && Effects->IsParticleCellEligible(CellId), bFlame);
}

void UAcWallTorchComponent::Present(bool bEnabled, bool bEffects, bool bCellEligible, bool bFlameDrawn)
{
	UStaticMeshComponent* Mesh = SourceMesh.Get();
	if (!Mesh) { return; }
	if (bEnabled && !bApplied)
	{
		bOriginalHidden = Mesh->bHiddenInGame;
		Mesh->SetHiddenInGame(true);
		bApplied = true;
	}
	else if (!bEnabled && bApplied)
	{
		Mesh->SetHiddenInGame(bOriginalHidden);
		bApplied = false;
	}
	const bool bDraw = bEnabled && !bOriginalHidden && Mesh->GetVisibleFlag() && !GetOwner()->IsHidden() && bCellEligible;
	if (ObjectId != 0)
	{
		// A server torch hands retail's flame over only while its kit draws in its place: a hidden (NODRAW) or
		// ineligible torch leaves both to the client's own drawing.
		const bool bReplaced = bDraw && bEffects;
		TInlineComponentArray<UAcParticleComponent*> Emitters(GetOwner());
		for (UAcParticleComponent* Emitter : Emitters) { Emitter->SetPresentationReplaced(bReplaced); }
		AcRetailFlame::SetPresenting(*this, bReplaced);
	}
	// A setup with no light of its own (0x0200111F) brings its lit twin's; any other light on the owner
	// then belongs to someone else (the glow card stand-in), not to this torch.
	const bool bOwnLight = FAcFixtureOwnLight::IsNeeded(GetAssets(), SetupId);
	if (bEnabled && !bOwnLight)
	{
		if (!SourceLight.IsValid())
		{
			if (UPointLightComponent* Light = GetOwner()->FindComponentByClass<UPointLightComponent>())
			{
				SourceLight = Light;
				OriginalLightLocation = Light->GetRelativeLocation();
			}
		}
		if (UPointLightComponent* Light = SourceLight.Get())
		{
			Light->SetWorldLocation(Mesh->GetComponentTransform().TransformPosition(WallTorchMountOffset + WallTorchLight));
		}
	}
	else { RestoreLight(); }
	OwnLight.Show(bOwnLight && bDraw, *Mesh, WallTorchMountOffset + WallTorchLight, GetAssets(), SetupId,
		TorchLitTwinSetupId);
	// Its flicker follows the shared policy every frame.
	if (OwnLight.Get()) { SetComponentTickInterval(0.f); }
	// Retail burns a server torch's flame whether or not the server lit its light.
	const bool bLit = ObjectId != 0 || (SourceLight.IsValid() && SourceLight->IsVisible()) || OwnLight.IsLit();
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		AcUtil::SetDrawnWithCameraBody(*Parts[Index], bDraw && (Index != 3 || (bEffects && bFlameDrawn && bLit)));
	}
}

void UAcWallTorchComponent::RestoreLight()
{
	if (UPointLightComponent* Light = SourceLight.Get()) { Light->SetRelativeLocation(OriginalLightLocation); }
	SourceLight.Reset();
}

void UAcWallTorchComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	PresentationLoad.Reset();
	if (AcWorldTeardown::IsWorldTearingDown(GetWorld()))
	{
		Parts.Reset();
		Super::OnComponentDestroyed(bDestroyingHierarchy);
		return;
	}
	if (SourceMesh.IsValid() && bApplied) { SourceMesh->SetHiddenInGame(bOriginalHidden); }
	RestoreLight();
	OwnLight.Retire();
	if (IsValid(Source))
	{
		for (const auto& Pair : Source->Emitters)
		{
			if (IsValid(Pair.Value.Component)) { Pair.Value.Component->SetPresentationReplaced(false); }
		}
	}
	else if (ObjectId)
	{
		TInlineComponentArray<UAcParticleComponent*> Emitters(GetOwner());
		for (UAcParticleComponent* Emitter : Emitters) { Emitter->SetPresentationReplaced(false); }
		AcRetailFlame::SetPresenting(*this, false);
	}
	for (UStaticMeshComponent* Part : Parts)
	{
		if (IsValid(Part))
		{
			UAcFireComponent::Retire(*Part);
			Part->DestroyComponent();
		}
	}
	Parts.Reset();
	PresentationLoad.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
