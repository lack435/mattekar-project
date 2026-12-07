// UAcCharacterPreviewStage's figure under the pointer: the ray through a point of the preview, the part it meets,
// and retail's part selection lighting (gmPaperDollUI ApplyPartSelectionLighting) on the parts the paper doll names.

#include "AcCharacterPreviewStage.h"

#include "AcParticlePresentation.h"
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
	const FAcRuntimeSkeletalBoundsBasis* Basis = SkeletalCache.FindBoundsBasis(Asset);
	if (Basis == nullptr || Basis->BoneBoxes.Num() != Asset.GetRefSkeleton().GetNum())
	{
		return;
	}
	for (int32 Bone = 0; Bone < Basis->BoneBoxes.Num(); ++Bone)
	{
		if (Basis->BoneBoxes[Bone].IsValid && !Mesh->IsBoneHidden(Bone))
		{
			OutParts.Add(FBox(Basis->BoneBoxes[Bone]).TransformBy(Mesh->GetBoneTransform(Bone)));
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
		const FAcRuntimeSkeletalBoundsBasis* Basis = SkeletalCache.FindBoundsBasis(Asset);
		if (Basis != nullptr && Basis->BoneBoxes.Num() == Asset.GetRefSkeleton().GetNum())
		{
			for (int32 Bone = 1; Bone < Basis->BoneBoxes.Num(); ++Bone)
			{
				if (Basis->BoneBoxes[Bone].IsValid && !Mesh->IsBoneHidden(Bone))
				{
					Consider(MakeFigurePickBox(FBox(Basis->BoneBoxes[Bone]), Mesh->GetBoneTransform(Bone)), Bone - 1);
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
	// part, so no material of the figure's own can light one part alone).
	if (bLit && Mesh != nullptr && HighlightMaterial != nullptr && HighlightMesh == nullptr)
	{
		HighlightMesh = NewObject<UPoseableMeshComponent>(Actor, TEXT("AcPreviewHighlight"));
		HighlightMesh->SetSkinnedAssetAndUpdate(Mesh->GetSkeletalMeshAsset());
		HighlightMesh->SetCastShadow(false);
		HighlightMesh->SetupAttachment(Mesh);
		HighlightMesh->RegisterComponent();
		for (int32 MaterialIndex = 0; MaterialIndex < HighlightMesh->GetNumMaterials(); ++MaterialIndex)
		{
			HighlightMesh->SetMaterial(MaterialIndex, HighlightMaterial);
		}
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

void UAcCharacterPreviewStage::RefreshHighlightPose()
{
	USkeletalMeshComponent* Mesh = FigureMesh(Actor);
	if (HighlightMesh == nullptr || Mesh == nullptr || !HighlightMesh->IsVisible())
	{
		return;
	}
	if (HighlightMesh->GetSkinnedAsset() != Mesh->GetSkeletalMeshAsset())
	{
		HighlightMesh->SetSkinnedAssetAndUpdate(Mesh->GetSkeletalMeshAsset());
	}
	HighlightMesh->CopyPoseFromSkeletalComponent(Mesh);
	// Every part bone is the root's child, so a part scaled to nothing takes no other part with it. A part an
	// armour piece covers is hidden on the figure: the piece's overlay lights it instead.
	for (int32 Bone = 1; Bone < HighlightMesh->BoneSpaceTransforms.Num(); ++Bone)
	{
		if (!HighlightParts.Contains(Bone - 1) || Mesh->IsBoneHidden(Bone))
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
		if (Mesh == HighlightMesh || Mesh->IsA<UAcParticlePrimitive>())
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
	// A figure standing again (or dressed anew) is lit again as asked.
	bHighlightDirty = !HighlightParts.IsEmpty();
}
