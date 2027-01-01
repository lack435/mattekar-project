#include "AcHilltopTorchesComponent.h"
#include "AcAncientSanctuary.h"
#include "AcDungeonAmbientChannels.h"
#include "AcFixtureLight.h"
#include "AcGlowCardLightComponent.h"
#include "AcHilltopTorchLayout.h"
#include "AcFireComponent.h"
#include "AcFireProfiles.h"
#include "AcPrimitiveDataSlots.h"
#include "AcSetupLightService.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldPortalComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcMeshCollision.h"

UAcHilltopTorchesComponent::UAcHilltopTorchesComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
}

void UAcHilltopTorchesComponent::Attach(UStaticMeshComponent& SourceMesh)
{
	AActor* Owner = SourceMesh.GetOwner();
	if (!Owner || Owner->FindComponentByClass<UAcHilltopTorchesComponent>()) { return; }
	TArray<UStaticMesh*> Assets;
	for (const TCHAR* Role : {TEXT("wood"), TEXT("iron"), TEXT("twine"), TEXT("flame")})
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
			FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_")) + Role);
		if (!Mesh) { return; }
		Assets.Add(Mesh);
	}
	UAcHilltopTorchesComponent* Component = NewObject<UAcHilltopTorchesComponent>(Owner);
	Component->Source = &SourceMesh;
	Component->Lights = NewObject<UAcSetupLightService>(Component);
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const FTransform Mount = AcHilltopTorchLayout::Mount(Index);
		for (UStaticMesh* Asset : Assets)
		{
			UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Owner);
			Owner->AddInstanceComponent(Part);
			Part->SetupAttachment(&SourceMesh);
			Part->SetMobility(EComponentMobility::Movable);
			Part->SetRelativeTransform(Mount);
			Part->SetStaticMesh(Asset);
			Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Part->SetGenerateOverlapEvents(false);
			Part->SetCanEverAffectNavigation(false);
			Part->SetCastShadow(false);
			Part->SetVisibility(false);
			Part->ComponentTags.Add(TEXT("HilltopBasementTorch"));
			AcUtil::OptOutOfCameraCollision(*Part);
			AcDungeonAmbientChannels::SelectProp(*Part);
			Part->RegisterComponent();
			Component->Parts.Add(Part);
			// Mounted in the basement this actor is: its ceiling stops the smoke.
			if (Asset == Assets.Last())
			{
				UAcFireComponent::ReplaceFlame(*Part, AcFire::WallTorch(), EAcFireCeiling::IncludingOwner);
			}
		}
		UPointLightComponent* Light = NewObject<UPointLightComponent>(Owner);
		Owner->AddInstanceComponent(Light);
		Light->SetupAttachment(&SourceMesh);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetRelativeLocation(Mount.TransformPosition(FVector(0, 28, 58)));
		Light->SetVisibility(false);
		Light->ComponentTags.Add(TEXT("HilltopBasementTorch"));
		Component->Lights->RegisterAuthoredLight(*Light, FLinearColor(1, .36f, .075f), /*bOutdoor*/ false);
		Light->RegisterComponent();
		Component->Flames.Add(Light);
	}
	Owner->AddInstanceComponent(Component);
	Component->RegisterComponent();
}

void UAcHilltopTorchesComponent::AttachBunkerTrial(UStaticMeshComponent& SourceMesh, const FTransform& Mount,
	const FBox& RoomBounds, bool bStandDownForPortal, bool bFixedWallMount)
{
	AActor* Owner = SourceMesh.GetOwner();
	if (!Owner || Owner->FindComponentByClass<UAcHilltopTorchesComponent>()) { return; }
	TArray<UStaticMesh*> Assets;
	for (const TCHAR* Role : {TEXT("wood"), TEXT("iron"), TEXT("twine"), TEXT("flame")})
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
			FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_")) + Role);
		if (!Mesh) { return; }
		Assets.Add(Mesh);
	}
	static const AcFixtureLight::FProfile BunkerTorchLook = []()
	{
		AcFixtureLight::FProfile Profile;
		Profile.SourceRadiusCm = 6.0f;
		Profile.Room.RangeM = 6.5f;
		Profile.Room.FalloffExponent = 2.1f;
		Profile.Room.IntensityScale = 0.40f;
		return Profile;
	}();
	UAcHilltopTorchesComponent* Component = NewObject<UAcHilltopTorchesComponent>(Owner);
	Component->Source = &SourceMesh;
	Component->Lights = NewObject<UAcSetupLightService>(Component);
	Component->bBunkerTrial = true;
	Component->bBunkerStandDownForPortal = bStandDownForPortal;
	Component->bBunkerFixedWallMount = bFixedWallMount;
	Component->BunkerMount = Mount;
	Component->ActiveBunkerMount = Mount;
	Component->BunkerRoomBounds = RoomBounds;
	for (UStaticMesh* Asset : Assets)
	{
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Owner);
		Owner->AddInstanceComponent(Part);
		Part->SetupAttachment(&SourceMesh);
		Part->SetMobility(EComponentMobility::Movable);
		Part->SetRelativeTransform(Mount);
		Part->SetStaticMesh(Asset);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		Part->SetCastShadow(false);
		Part->SetVisibility(false);
		Part->ComponentTags.Add(TEXT("HilltopBasementTorch"));
		AcUtil::OptOutOfCameraCollision(*Part);
		AcDungeonAmbientChannels::SelectProp(*Part);
		Part->RegisterComponent();
		Component->Parts.Add(Part);
		if (Asset == Assets.Last())
		{
			UAcFireComponent::ReplaceFlame(*Part, AcFire::WallTorch(), EAcFireCeiling::IncludingOwner);
		}
	}
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Owner);
	Owner->AddInstanceComponent(Light);
	Light->SetupAttachment(&SourceMesh);
	Light->SetMobility(EComponentMobility::Movable);
	Light->SetRelativeLocation(Mount.TransformPosition(FVector(0, 28, 58)));
	Light->SetVisibility(false);
	Light->ComponentTags.Add(TEXT("HilltopBasementTorch"));
	Component->Lights->RegisterAuthoredLight(*Light, FLinearColor(1.0f, 0.38f, 0.085f), /*bOutdoor*/ false, 6.5f, 0, &BunkerTorchLook);
	Light->RegisterComponent();
	Component->Flames.Add(Light);
	Owner->AddInstanceComponent(Component);
	Component->RegisterComponent();
}

static bool DoesLightCoverBunkerBay(const AActor& Actor, const UPointLightComponent& Light,
	const FVector& LocalLightPos, const FTransform& Mount, bool bStandDownForPortal)
{
	if (!Light.IsVisible()) { return false; }
	if (Light.GetFName() == TEXT("AcLightningFlash") ||
		Light.ComponentHasTag(TEXT("HilltopBasementTorch")) ||
		Actor.FindComponentByClass<UAcGlowCardLightComponent>() != nullptr)
	{
		return false;
	}
	const bool bPortal = UAcWorldPortalComponent::IsPortalLight(Light);
	if (bPortal)
	{
		// 050E0002's third mount stands down when a portal occupies that bay; 050E0000/050E0001 ignore portals.
		return bStandDownForPortal;
	}
	// Only a real room torch, lamp or brazier that actually reaches this bay stands the mount down;
	// small candles, short accent sconces and glow cards do not count.
	if (Light.AttenuationRadius < 500.0f || Light.Intensity < 150.0f) { return false; }
	const float ReachCm = FMath::Min(Light.AttenuationRadius * 0.85f, 520.0f);
	return FVector::Dist(LocalLightPos, Mount.GetLocation()) <= ReachCm;
}

uint8 UAcHilltopTorchesComponent::Scan(FTransform* OutBunkerMount) const
{
	if (!IsValid(Source)) { return 0; }
	const FTransform WorldToRoom = Source->GetComponentTransform().Inverse();
	const FBox Room = (bBunkerTrial ? BunkerRoomBounds : AcHilltopTorchLayout::RoomBounds()).ExpandBy(5);
	const FBox WorldRoom = Room.TransformBy(Source->GetComponentTransform());
	TArray<FBox> BunkerObstacles;
	uint8 Clear = bBunkerTrial ? 1 : 15;
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		AActor& Actor = **It;
		if (&Actor == GetOwner()) { continue; }
		// Walking characters and their attached equipment are not room furnishings.
		bool bCharacter = false;
		for (const AActor* Parent = &Actor; Parent; Parent = Parent->GetAttachParentActor())
		{
			bCharacter |= Parent->ActorHasTag(TEXT("AcCharacterMover"));
		}
		if (bCharacter) { continue; }
		// Hidden/meshless DAT helpers still reserve an already lit basement. A spot
		// light derives from point light, so this also covers authored spot fixtures.
		TInlineComponentArray<UPointLightComponent*> ExistingLights(&Actor);
		for (const UPointLightComponent* Light : ExistingLights)
		{
			const FVector LocalPos = WorldToRoom.TransformPosition(Light->GetComponentLocation());
			if (!Room.IsInsideOrOn(LocalPos)) { continue; }
			if (bBunkerTrial)
			{
				if (DoesLightCoverBunkerBay(Actor, *Light, LocalPos, BunkerMount, bBunkerStandDownForPortal)) { return 0; }
			}
			else if (Light->GetFName() != TEXT("AcLightningFlash") &&
				!Light->ComponentHasTag(TEXT("HilltopBasementTorch")))
			{
				return 0;
			}
		}
		if (bBunkerFixedWallMount) { continue; }
		if (Actor.IsHidden() || Actor.ActorHasTag(TEXT("AcTerrainSurface"))) { continue; }
		TInlineComponentArray<UMeshComponent*> Components(&Actor);
		for (const UMeshComponent* Mesh : Components)
		{
			if (!Mesh->IsVisible() || Mesh->bHiddenInGame ||
				(!Cast<UStaticMeshComponent>(Mesh) && !Cast<USkeletalMeshComponent>(Mesh))) { continue; }
			// Translucent VFX/dark-volume proxy meshes (e.g. M_AcDarkVolume on /Engine/BasicShapes/Sphere)
			// have no collision and cast no shadows; they are not physical furnishings blocking a wall mount.
			if (bBunkerTrial && !Mesh->CastShadow &&
				Mesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision)
			{
				if (const UStaticMeshComponent* StaticMesh = Cast<UStaticMeshComponent>(Mesh))
				{
					if (StaticMesh->GetStaticMesh() &&
						StaticMesh->GetStaticMesh()->GetPathName().StartsWith(TEXT("/Engine/")))
					{
						continue;
					}
				}
			}
			if (const UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(Mesh))
			{
				if (!Instances->GetStaticMesh()) { continue; }
				for (int32 Index : Instances->GetInstancesOverlappingBox(WorldRoom, true))
				{
					FTransform Pose = FTransform::Identity;
					if (!Instances->GetInstanceTransform(Index, Pose, true)) { continue; }
					Pose = Pose * WorldToRoom;
					if (Room.IsInsideOrOn(Pose.GetTranslation()))
					{
						const FBox Obst = Instances->GetStaticMesh()->GetBoundingBox().TransformBy(Pose);
						if (bBunkerTrial) { BunkerObstacles.Add(Obst); }
						else { Clear = AcHilltopTorchLayout::Unblocked(Clear, Obst); }
					}
				}
			}
			else if (Room.IsInsideOrOn(WorldToRoom.TransformPosition(Mesh->GetComponentLocation())))
			{
				const FBox Obst = Mesh->Bounds.GetBox().TransformBy(WorldToRoom);
				if (bBunkerTrial) { BunkerObstacles.Add(Obst); }
				else { Clear = AcHilltopTorchLayout::Unblocked(Clear, Obst); }
			}
		}
	}
	if (bBunkerTrial)
	{
		// If a furnishing occupies the default mount, slide along the same wall rather than dropping the torch,
		// staying within the bay wall's span with margin from the corners.
		static constexpr float WallOffsetsCm[] = {0.0f, 120.0f, -120.0f, 200.0f, -200.0f, 280.0f, -280.0f, 360.0f, -360.0f, 440.0f, -440.0f};
		const FVector WallTangent = BunkerMount.GetUnitAxis(EAxis::X);
		const FBox WallSpan = BunkerRoomBounds.ExpandBy(1.0f);
		for (float OffsetCm : WallOffsetsCm)
		{
			FTransform Candidate = BunkerMount;
			Candidate.SetLocation(BunkerMount.GetLocation() + WallTangent * OffsetCm);
			if (OffsetCm != 0.0f &&
				(!WallSpan.IsInsideOrOn(Candidate.GetLocation() + WallTangent * 55.0f) ||
				 !WallSpan.IsInsideOrOn(Candidate.GetLocation() - WallTangent * 55.0f)))
			{
				continue;
			}
			const FBox CandidateClear = FBox(FVector(-35, 0, -15), FVector(35, 60, 100)).TransformBy(Candidate);
			bool bBlocked = false;
			for (const FBox& Obst : BunkerObstacles)
			{
				if (CandidateClear.Intersect(Obst))
				{
					bBlocked = true;
					break;
				}
			}
			if (!bBlocked)
			{
				if (OutBunkerMount) { *OutBunkerMount = Candidate; }
				return 1;
			}
		}
		return 0;
	}
	return Clear;
}

void UAcHilltopTorchesComponent::ApplyBunkerMount(const FTransform& Mount)
{
	if (Mount.Equals(ActiveBunkerMount, 0.5f)) { return; }
	ActiveBunkerMount = Mount;
	for (UStaticMeshComponent* Part : Parts)
	{
		if (IsValid(Part)) { Part->SetRelativeTransform(Mount); }
	}
	if (Flames.IsValidIndex(0) && IsValid(Flames[0]))
	{
		Flames[0]->SetRelativeLocation(Mount.TransformPosition(FVector(0, 28, 58)));
	}
}

void UAcHilltopTorchesComponent::Show(uint8 Mask)
{
	VisibleMask = Mask;
	for (int32 Index = 0; Index < Flames.Num(); ++Index)
	{
		const bool bVisible = (Mask & (1 << Index)) != 0;
		Flames[Index]->SetVisibility(bVisible);
		for (int32 Part = Index * 4; Part < Index * 4 + 4; ++Part) { Parts[Part]->SetVisibility(bVisible); }
	}
}

void UAcHilltopTorchesComponent::TickComponent(float DeltaTime, ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	bool bEnabled = false;
	const UGameInstance* Game = GetWorld()->GetGameInstance();
	if (const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr)
	{
		for (const auto& Family : Rendition->GetStatusSnapshotRef().Families)
		{
			if (Family.Family == EMattekarRenditionFamily::WorldArt)
			{
				bEnabled = Family.Effective == EMattekarRenditionChoiceV1::Remastered;
			}
		}
	}
	bEnabled &= IsValid(Source) && !GetOwner()->IsHidden();
	if (bBunkerTrial)
	{
		bEnabled &= AcAncientSanctuary::IsTrialEnabled();
	}
	if (!bEnabled)
	{
		if (VisibleMask) { Show(0); }
		PreviousClear = 0;
		SinceScan = 2.0f;
		return;
	}
	if (UAcAssetLibrary* Assets = SurfaceTier.BeginRefresh(*this))
	{
		for (UStaticMeshComponent* Part : Parts)
		{
			SurfaceTier.RefreshMesh(*Part, *Assets);
		}
	}
	SinceScan += DeltaTime;
	const float ScanInterval = bBunkerTrial ? 0.5f : 2.0f;
	if (SinceScan >= ScanInterval)
	{
		SinceScan = 0;
		bool bRoomRecentlyRendered = bBunkerTrial && Source->WasRecentlyRendered(3.0f);
		for (const USceneComponent* Child : Source->GetAttachChildren())
		{
			if (const UPrimitiveComponent* Visual = Cast<UPrimitiveComponent>(Child))
			{
				bRoomRecentlyRendered |= Visual->ComponentHasTag(TEXT("CragstoneAuthored")) && Visual->WasRecentlyRendered(3.0f);
			}
		}
		if (bRoomRecentlyRendered)
		{
			FTransform ChosenMount = BunkerMount;
			const uint8 Mask = AcHilltopTorchLayout::StableMask(Scan(&ChosenMount), PreviousClear);
			if (bBunkerTrial && Mask) { ApplyBunkerMount(ChosenMount); }
			Show(Mask);
		}
	}
	const TArray<float>& Data = Source->GetCustomPrimitiveData().Data;
	for (UStaticMeshComponent* Part : Parts)
	{
		Part->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::InteriorAmbient, Data.IsValidIndex(AcPrimitiveDataSlots::InteriorAmbient) ? Data[AcPrimitiveDataSlots::InteriorAmbient] : 0);
	}
	if (VisibleMask) { Lights->UpdateSpawnedLights(); }
}

void UAcHilltopTorchesComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	for (UPointLightComponent* Light : Flames) { if (IsValid(Light)) { Light->DestroyComponent(); } }
	for (UStaticMeshComponent* Part : Parts)
	{
		if (IsValid(Part))
		{
			UAcFireComponent::Retire(*Part);
			Part->DestroyComponent();
		}
	}
	if (Lights) { Lights->Reset(); }
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}
