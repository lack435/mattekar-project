// UAcCharacterPreviewStage's figure under the pointer: the ray through a point of the preview, the part it meets,
// and retail's part selection lighting (gmPaperDollUI ApplyPartSelectionLighting) on the parts the paper doll names.

#include "AcCharacterPreviewStage.h"

#include "AcCharacterPresentationDomain.h"
#include "AcGarmentSeams.h"
#include "AcParticlePresentation.h"
#include "AcRestoredOutfits.h"
#include "AcPartFollowerComponent.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcRuntimeSkeletalMesh.h"
#include "AcWorldPick.h"
#include "AcWorldStreamer.h"
#include "Util/AcSurfaceMath.h"

#include "Animation/SkeletalMeshActor.h"
#include "Components/PoseableMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

/** The lit parts' look (AcPreviewHighlightAssetGen): additive light over the figure, brightest at its edges. */
static const TCHAR* const GAcPreviewHighlightMaterialPath = TEXT("/Game/Mattekar/UI/M_PreviewHighlight.M_PreviewHighlight");

static USkeletalMeshComponent* FigureMesh(AActor* Actor)
{
	const ASkeletalMeshActor* Skeletal = Cast<ASkeletalMeshActor>(Actor);
	USkeletalMeshComponent* Mesh = Skeletal != nullptr ? Skeletal->GetSkeletalMeshComponent() : nullptr;
	return Mesh != nullptr && Mesh->GetSkeletalMeshAsset() != nullptr ? Mesh : nullptr;
}

/** The part a mesh bone moves: a Restored outfit's hinges move plates on the pelvis, its seam ghosts cloth of the part they serve (FAcGarmentSeams). */
static int32 FindBonePart(const USkeletalMesh& Mesh, int32 Bone)
{
	const int32 Rig = AcRigBoneCount(Mesh);
	if (Bone < Rig)
	{
		return Bone - 1;
	}
	const UAcGarmentSeamData* Data = const_cast<USkeletalMesh&>(Mesh).GetAssetUserData<UAcGarmentSeamData>();
	const TSharedPtr<const FAcGarmentSeams> Seams = Data ? Data->GetSeams() : nullptr;
	if (Seams && Seams->Hinges.IsValidIndex(Bone - Rig))
	{
		return Seams->Hinges[Bone - Rig].PelvisBone - 1;
	}
	const int32 Ghost = Seams ? Bone - Rig - Seams->Hinges.Num() : INDEX_NONE;
	return Seams && Seams->Ghosts.IsValidIndex(Ghost) ? Seams->Ghosts[Ghost].Island - 1 : INDEX_NONE;
}

/** Where each part's box lives: a Classic rig's in the skeletal cache, an outfit's with the outfits. */
static const FAcRuntimeSkeletalBoundsBasis* FindFigureBasis(const UAcRuntimeSkeletalCacheDomain& SkeletalCache,
	const UAcCharacterPresentationDomain* Characters, const USkeletalMesh& Mesh)
{
	const FAcRuntimeSkeletalBoundsBasis* Basis = SkeletalCache.FindBoundsBasis(Mesh);
	return Basis || !Characters ? Basis : Characters->FindRestoredBoundsBasis(Mesh);
}

static AcWorldPick::FPickBox MakeFigurePickBox(const FBox& LocalBox, const FTransform& Transform)
{
	AcWorldPick::FPickBox Box;
	Box.Center = Transform.TransformPosition(LocalBox.GetCenter());
	Box.Rotation = Transform.GetRotation();
	Box.Extent = LocalBox.GetExtent() * Transform.GetScale3D().GetAbs();
	return Box;
}

bool UAcCharacterPreviewStage::DeprojectToRay(const FVector2D& Uv, FVector& OutOrigin, FVector& OutDirection) const
{
	const USceneCaptureComponent2D* Component = Capture != nullptr ? Capture->GetCaptureComponent2D() : nullptr;
	if (Component == nullptr || Target == nullptr || Target->SizeX <= 0 || Target->SizeY <= 0)
	{
		return false;
	}
	// The field of view is horizontal: the view spans TanHalf across either side of its middle at unit depth, and
	// its height in the target's proportion.
	const FTransform& View = Component->GetComponentTransform();
	const double TanHalf = FMath::Tan(FMath::DegreesToRadians(0.5 * Component->FOVAngle));
	const double Aspect = static_cast<double>(Target->SizeX) / static_cast<double>(Target->SizeY);
	const double Across = (2.0 * Uv.X - 1.0) * TanHalf;
	const double Up = (1.0 - 2.0 * Uv.Y) * TanHalf / Aspect;
	OutOrigin = View.GetLocation();
	OutDirection = (View.GetUnitAxis(EAxis::X) + View.GetUnitAxis(EAxis::Y) * Across + View.GetUnitAxis(EAxis::Z) * Up)
		.GetSafeNormal();
	return !OutDirection.IsNearlyZero();
}

void UAcCharacterPreviewStage::CollectPosedFigureParts(const UAcRuntimeSkeletalCacheDomain& SkeletalCache,
	TArray<FBox>& OutParts) const
{
	OutParts.Reset();
	USkeletalMeshComponent* Mesh = FigureMesh(Actor);
	if (Mesh == nullptr)
	{
		return;
	}
	const USkeletalMesh& Asset = *Mesh->GetSkeletalMeshAsset();
	const FAcRuntimeSkeletalBoundsBasis* Basis = FindFigureBasis(SkeletalCache, Characters.Get(), Asset);
	if (Basis == nullptr || Basis->GetFigureBoxes().Num() != Asset.GetRefSkeleton().GetNum())
	{
		return;
	}
	for (int32 Bone = 0; Bone < Basis->GetFigureBoxes().Num(); ++Bone)
	{
		if (Basis->GetFigureBoxes()[Bone].IsValid && !Mesh->IsBoneHidden(Bone))
		{
			OutParts.Add(FBox(Basis->GetFigureBoxes()[Bone]).TransformBy(Mesh->GetBoneTransform(Bone)));
		}
	}
	Actor->ForEachComponent<UAcPartFollowerComponent>(true, [&OutParts](const UAcPartFollowerComponent* Follower)
	{
		if (Follower->IsVisible() && Follower->GetStaticMesh() != nullptr)
		{
			OutParts.Add(Follower->GetStaticMesh()->GetBoundingBox().TransformBy(Follower->GetComponentTransform()));
		}
	});
}

int32 UAcCharacterPreviewStage::PickPart(const FVector2D& Uv, const UAcRuntimeSkeletalCacheDomain& SkeletalCache) const
{
	FVector Origin = FVector::ZeroVector;
	FVector Direction = FVector::ZeroVector;
	if (Actor == nullptr || !DeprojectToRay(Uv, Origin, Direction))
	{
		return INDEX_NONE;
	}
	double BestDistance = TNumericLimits<double>::Max();
	int32 BestPart = INDEX_NONE;
	const auto Consider = [&](const AcWorldPick::FPickBox& Box, int32 Part)
	{
		double Distance = 0.0;
		if (AcWorldPick::IntersectRayBox(Origin, Direction, Box, Distance) && Distance < BestDistance)
		{
			BestDistance = Distance;
			BestPart = Part;
		}
	};
	// The runtime rig: bone 0 is its root and bone i + 1 part i, each part riding its bone alone. A part an armour
	// piece covers is hidden, and the piece answers for it.
	if (USkeletalMeshComponent* Mesh = FigureMesh(Actor))
	{
		const USkeletalMesh& Asset = *Mesh->GetSkeletalMeshAsset();
		const FAcRuntimeSkeletalBoundsBasis* Basis = FindFigureBasis(SkeletalCache, Characters.Get(), Asset);
		if (Basis != nullptr && Basis->GetFigureBoxes().Num() == Asset.GetRefSkeleton().GetNum())
		{
			for (int32 Bone = 1; Bone < Basis->GetFigureBoxes().Num(); ++Bone)
			{
				if (Basis->GetFigureBoxes()[Bone].IsValid && !Mesh->IsBoneHidden(Bone))
				{
					Consider(MakeFigurePickBox(FBox(Basis->GetFigureBoxes()[Bone]), Mesh->GetBoneTransform(Bone)), FindBonePart(Asset, Bone));
				}
			}
		}
	}
	Actor->ForEachComponent<UAcPartFollowerComponent>(true, [&Consider](const UAcPartFollowerComponent* Follower)
	{
		if (Follower->SlotIndex >= 0 && Follower->IsVisible() && Follower->GetStaticMesh() != nullptr)
		{
			Consider(MakeFigurePickBox(Follower->GetStaticMesh()->GetBoundingBox(), Follower->GetComponentTransform()),
				Follower->SlotIndex);
		}
	});
	return BestPart;
}

void UAcCharacterPreviewStage::SetHighlight(const TArray<int32>& Parts, float Intensity)
{
	TArray<int32> Sorted;
	for (const int32 Part : Parts)
	{
		Sorted.AddUnique(Part);
	}
	Sorted.Sort();
	const float Clamped = Sorted.IsEmpty() ? 0.0f : FMath::Max(Intensity, 0.0f);
	if (Sorted == HighlightParts && FMath::IsNearlyEqual(Clamped, HighlightIntensity))
	{
		return;
	}
	HighlightParts = MoveTemp(Sorted);
	HighlightIntensity = Clamped;
	bHighlightDirty = true;
	bCaptureRequested = true;
}

void UAcCharacterPreviewStage::ApplyHighlight()
{
	bHighlightDirty = false;
	USkeletalMeshComponent* Mesh = FigureMesh(Actor);
	const bool bLit = HighlightIntensity > 0.0f && !HighlightParts.IsEmpty();
	if (bLit && HighlightMaterial == nullptr)
	{
		if (UMaterialInterface* Look = LoadObject<UMaterialInterface>(nullptr, GAcPreviewHighlightMaterialPath))
		{
			HighlightMaterial = UMaterialInstanceDynamic::Create(Look, this);
		}
	}
	if (HighlightMaterial != nullptr)
	{
		HighlightMaterial->SetScalarParameterValue(TEXT("Intensity"), HighlightIntensity);
	}
	// The figure's own parts: a copy of it posed as it stands that shows only the lit ones (one mesh carries every
	// part, so no material of the figure's own can light one part alone). A garment has a copy to itself.
	if (bLit && Mesh != nullptr && HighlightMaterial != nullptr && HighlightMesh == nullptr)
	{
		HighlightMesh = CreateHighlightMesh(*Mesh, TEXT("AcPreviewHighlight"));
		GarmentHighlightMesh = CreateHighlightMesh(*Mesh, TEXT("AcPreviewGarmentHighlight"));
	}
	if (HighlightMesh != nullptr)
	{
		HighlightMesh->SetVisibility(bLit && Mesh != nullptr);
	}
	RefreshHighlightPose();
	// An armour piece is its own mesh: an overlay lights it whole.
	for (const TWeakObjectPtr<UMeshComponent>& Weak : HighlightOverlays)
	{
		if (UMeshComponent* Overlaid = Weak.Get())
		{
			Overlaid->SetOverlayMaterial(nullptr);
		}
	}
	HighlightOverlays.Reset();
	if (bLit && HighlightMaterial != nullptr && Actor != nullptr)
	{
		Actor->ForEachComponent<UAcPartFollowerComponent>(true, [this](UAcPartFollowerComponent* Follower)
		{
			if (HighlightParts.Contains(Follower->SlotIndex))
			{
				Follower->SetOverlayMaterial(HighlightMaterial);
				HighlightOverlays.Add(Follower);
			}
		});
	}
}

UPoseableMeshComponent* UAcCharacterPreviewStage::CreateHighlightMesh(USkeletalMeshComponent& Mesh, const TCHAR* Name)
{
	UPoseableMeshComponent* Copy = NewObject<UPoseableMeshComponent>(Actor, Name);
	Copy->SetCastShadow(false);
	Copy->SetVisibility(false);
	Copy->SetupAttachment(&Mesh);
	Copy->RegisterComponent();
	return Copy;
}

bool UAcCharacterPreviewStage::PoseHighlightMesh(UPoseableMeshComponent& Copy, const USkeletalMeshComponent& Mesh,
	int32 FirstSlot, int32 EndSlot)
{
	if (Copy.GetSkinnedAsset() != Mesh.GetSkeletalMeshAsset())
	{
		// Every slot glows: an outfit has more of them than its rig.
		Copy.SetSkinnedAssetAndUpdate(Mesh.GetSkeletalMeshAsset());
		for (int32 MaterialIndex = 0; MaterialIndex < Copy.GetNumMaterials(); ++MaterialIndex)
		{
			Copy.SetMaterial(MaterialIndex, HighlightMaterial);
		}
	}
	Copy.SetForcedLOD(1);
	// The pose the figure is drawn in, not its bone-space transforms: a figure that was just given another body holds
	// older ones.
	const TArray<FTransform>& Drawn = Mesh.GetComponentSpaceTransforms();
	if (Drawn.Num() != Copy.BoneSpaceTransforms.Num() || Drawn.IsEmpty())
	{
		return false;
	}
	Copy.BoneSpaceTransforms[0] = Drawn[0];
	for (int32 Bone = 1; Bone < Drawn.Num(); ++Bone)
	{
		Copy.BoneSpaceTransforms[Bone] = Drawn[Bone].GetRelativeTransform(Drawn[0]);
	}
	for (int32 MaterialIndex = 0; MaterialIndex < Copy.GetNumMaterials(); ++MaterialIndex)
	{
		const bool bShow = MaterialIndex >= FirstSlot && MaterialIndex < EndSlot;
		if (Copy.IsMaterialSectionShown(MaterialIndex, 0) != bShow)
		{
			Copy.ShowMaterialSection(MaterialIndex, INDEX_NONE, bShow, 0);
		}
	}
	return true;
}

void UAcCharacterPreviewStage::RefreshHighlightPose()
{
	USkeletalMeshComponent* Mesh = FigureMesh(Actor);
	if (HighlightMesh == nullptr || GarmentHighlightMesh == nullptr || Mesh == nullptr)
	{
		return;
	}
	const FAcRestoredOutfitCompose* Outfit = HighlightMesh->IsVisible() && Characters.IsValid()
		? Characters->FindRestoredOutfit(*Mesh->GetSkeletalMeshAsset()) : nullptr;
	const int32 FirstGarmentSlot = Outfit && Outfit->FirstGarmentSlot != INDEX_NONE ? Outfit->FirstGarmentSlot : MAX_int32;
	const bool bGarmentLit = FirstGarmentSlot != MAX_int32 && HighlightParts.ContainsByPredicate([Outfit](int32 Part)
	{
		return Part >= 0 && Part < 64 && (Outfit->GarmentParts & (uint64(1) << Part)) != 0;
	});
	GarmentHighlightMesh->SetVisibility(bGarmentLit);
	if (!HighlightMesh->IsVisible())
	{
		return;
	}
	// The same level as the figure's: a coarser one lies under the finer one's cloth.
	Mesh->SetForcedLOD(1);
	// A garment is one skin that also hangs from parts it does not cover: with any of them scaled away its cloth sinks
	// into the figure. So it is lit whole, by its own surfaces, on the whole pose.
	if (bGarmentLit && PoseHighlightMesh(*GarmentHighlightMesh, *Mesh, FirstGarmentSlot, MAX_int32))
	{
		GarmentHighlightMesh->MarkRefreshTransformDirty();
		GarmentHighlightMesh->RefreshBoneTransforms();
	}
	if (!PoseHighlightMesh(*HighlightMesh, *Mesh, 0, FirstGarmentSlot))
	{
		return;
	}
	// Every bone is the root's child, so a part scaled to nothing takes no other part with it. A part an
	// armour piece covers is hidden on the figure: the piece's overlay lights it instead.
	for (int32 Bone = 1; Bone < HighlightMesh->BoneSpaceTransforms.Num(); ++Bone)
	{
		const int32 Part = FindBonePart(*Mesh->GetSkeletalMeshAsset(), Bone);
		if (!HighlightParts.Contains(Part) || Mesh->IsBoneHidden(Bone))
		{
			HighlightMesh->BoneSpaceTransforms[Bone].SetScale3D(FVector::ZeroVector);
		}
	}
	HighlightMesh->MarkRefreshTransformDirty();
	HighlightMesh->RefreshBoneTransforms();
}

void UAcCharacterPreviewStage::IsolateFigureMaterials()
{
	if (Actor == nullptr)
	{
		return;
	}
	// The figure stands in no weather: the values an indoor actor takes (UAcCharacterPresentationDomain's
	// ApplyDynamicSurfaceWeatherState), with no snow kept on it.
	const float Response = AcSurfaceMath::LocalActorSurfaceResponse(true, 1.0f);
	const float SnowMode = static_cast<float>(AcSurfaceMath::LocalActorSnowMode(true, 0));
	Actor->ForEachComponent<UMeshComponent>(true, [this, Response, SnowMode](UMeshComponent* Mesh)
	{
		if (Mesh == HighlightMesh || Mesh == GarmentHighlightMesh || Mesh->IsA<UAcParticlePrimitive>())
		{
			return;
		}
		for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
		{
			UMaterialInterface* Shared = Mesh->GetMaterial(Slot);
			// A component-owned instance is the figure's own already (the world's weather leaves those alone too).
			if (Shared == nullptr || UAcWorldStreamer::IsComponentOwnedMaterial(Shared))
			{
				continue;
			}
			// A copy, not a child: a child would still follow what the world writes onto the shared instance later.
			UMaterialInstance* SharedInstance = Cast<UMaterialInstance>(Shared);
			UMaterialInterface* Parent = SharedInstance != nullptr && SharedInstance->Parent != nullptr
				? SharedInstance->Parent.Get() : Shared;
			UMaterialInstanceDynamic* Own = UMaterialInstanceDynamic::Create(Parent, Mesh);
			if (Own == nullptr)
			{
				continue;
			}
			if (SharedInstance != nullptr && SharedInstance->Parent != nullptr)
			{
				Own->CopyParameterOverrides(SharedInstance);
			}
			Own->SetScalarParameterValue(TEXT("SurfaceResponseStrength"), Response);
			Own->SetScalarParameterValue(TEXT("SurfaceSnowHistory"), 0.0f);
			Own->SetScalarParameterValue(TEXT("SurfaceSnowHistoryMode"), SnowMode);
			Mesh->SetMaterial(Slot, Own);
		}
	});
}

void UAcCharacterPreviewStage::ClearHighlight()
{
	for (const TWeakObjectPtr<UMeshComponent>& Weak : HighlightOverlays)
	{
		if (UMeshComponent* Overlaid = Weak.Get())
		{
			Overlaid->SetOverlayMaterial(nullptr);
		}
	}
	HighlightOverlays.Reset();
	if (HighlightMesh != nullptr)
	{
		HighlightMesh->DestroyComponent();
		HighlightMesh = nullptr;
	}
	if (GarmentHighlightMesh != nullptr)
	{
		GarmentHighlightMesh->DestroyComponent();
		GarmentHighlightMesh = nullptr;
	}
	// A figure standing again (or dressed anew) is lit again as asked.
	bHighlightDirty = !HighlightParts.IsEmpty();
}
