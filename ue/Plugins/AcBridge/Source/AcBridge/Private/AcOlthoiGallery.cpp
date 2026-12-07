#include "AcOlthoiGallery.h"
#include "AcOlthoiCeiling.h"
#include "AcOlthoiHive.h"
#include "AcOlthoiTunnel.h"
#include "AcOlthoiTunnelProfiles.h"
#include "AcOlthoiLightOrganComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Util/AcMeshCollision.h"

namespace
{
struct FGalleryPiece
{
	FName Group;
	const TCHAR* Mesh;
	bool bTissue = false;
};
}

static const FGalleryPiece GalleryPieces[] = {
#include "AcOlthoiGalleryData.inl"
};

static FString GalleryAsset(const TCHAR* Name)
{
	return FString(TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiGallery/")) + Name;
}

TArray<FSoftObjectPath> AcOlthoiGallery::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const FGalleryPiece& Piece : GalleryPieces)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(GalleryAsset(Piece.Mesh)));
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(GalleryAsset(TEXT("M_ceiling"))));
	Result.Append(UAcOlthoiCeiling::AssetPaths());
	return Result;
}

UMaterialInterface* AcOlthoiGallery::CeilingMaterial()
{
	return AcTownDecorationAssets::Resolve<UMaterialInterface>(GalleryAsset(TEXT("M_ceiling")));
}

bool AcOlthoiGallery::AreAssetsReady()
{
	if (!CeilingMaterial() || !UAcOlthoiLightOrganComponent::AreAssetsReady() || !UAcOlthoiCeiling::AreAssetsReady())
	{
		return false;
	}
	for (const FGalleryPiece& Piece : GalleryPieces)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(GalleryAsset(Piece.Mesh));
		if (!Mesh || Mesh->GetNumLODs() != 4 || Mesh->GetStaticMaterials().IsEmpty() ||
			Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }))
		{
			return false;
		}
	}
	return true;
}

bool AcOlthoiGallery::Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, FName Group,
	TArray<UStaticMeshComponent*>& OutAdded)
{
	TArray<UStaticMeshComponent*> Added;
	if (Group.IsNone())
	{
		return true;
	}
	if (!AreAssetsReady())
	{
		return false;
	}
	const auto Rollback = [&Added]()
	{
		for (UStaticMeshComponent* Component : Added)
		{
			Component->DestroyComponent();
		}
	};
	for (const FGalleryPiece& Piece : GalleryPieces)
	{
		if (Piece.Group != Group)
		{
			continue;
		}
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(GalleryAsset(Piece.Mesh));
		UStaticMeshComponent* Component = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Mesh,
			EAcPresentationLighting::SourceProxy);
		if (!Component)
		{
			Rollback();
			return false;
		}
		Added.Add(Component);
		Component->ComponentTags.Add(TEXT("MattekarOlthoiGallery"));
		AcUtil::OptOutOfCameraCollision(*Component);
		if (Piece.bTissue)
		{
			Component->ComponentTags.Add(TEXT("MattekarOlthoiGalleryTissue"));
			if (UMaterialInstanceDynamic* Material = Component->CreateDynamicMaterialInstance(0))
			{
				Material->SetScalarParameterValue(TEXT("TissueTime"), 0.f);
			}
			else
			{
				Rollback();
				return false;
			}
		}
	}
	if (!Added.IsEmpty() && !UAcOlthoiLightOrganComponent::Attach(Shell, Cell,
		FName(*(TEXT("gallery_") + Group.ToString()))))
	{
		Rollback();
		return false;
	}
	if (!UAcOlthoiCeiling::Attach(Shell, Group, Added))
	{
		Rollback();
		return false;
	}
	OutAdded.Append(Added);
	return true;
}

FName AcOlthoiGallery::CeilingGroup(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const AcOlthoiTunnel::FProfile* Profile = AcOlthoiTunnel::FindProfile(Cell);
	if (!Profile || Profile->Name != TEXT("arm_y") || Profile->Repetitions != 1)
	{
		return NAME_None;
	}
	FName Result = NAME_None;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (!Other)
		{
			continue;
		}
		const FName Group = AcOlthoiHive::Select(*Other, FindCell);
		if (Group != TEXT("MouthA") && Group != TEXT("MouthB"))
		{
			continue;
		}
		const bool bSecond = Group == TEXT("MouthB");
		const FQuat Rotation(-Other->AcRot.X, Other->AcRot.Y, -Other->AcRot.Z, Other->AcRot.W);
		const FVector Delta = Rotation.UnrotateVector((Cell.AcPos - Other->AcPos) * FVector(100, -100, 100));
		const FQuat Current(-Cell.AcRot.X, Cell.AcRot.Y, -Cell.AcRot.Z, Cell.AcRot.W);
		const FQuat Expected = Rotation * FQuat(FVector::UpVector, bSecond ? -UE_PI / 2 : 0);
		if (!Delta.Equals(bSecond ? FVector(-1000, 0, 0) : FVector(0, -1000, 0), .2) ||
			Expected.AngularDistance(Current) > .002)
		{
			continue;
		}
		const FName Match(bSecond ? TEXT("CeilingB") : TEXT("CeilingA"));
		if (!Result.IsNone() && Result != Match)
		{
			return NAME_None;
		}
		Result = Match;
	}
	return Result;
}
