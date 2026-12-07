#include "AcShoSmith.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

bool AcShoSmith::IsDoor(uint32 Identity)
{
	return Identity == 0x02000310 || Identity == 0x02000312 || Identity == 0x02000313;
}

FString AcShoSmith::DoorAsset(uint32 Identity)
{
	return Identity == 0x02000310 ? FString(InteriorRoot) + TEXT("SM_fixture_02000310")
		: FString(AssetRoot) + TEXT("SM_door");
}

bool AcShoSmith::MatchesCorner(const FVector& Position)
{
	// Building-local anchors, including the native duplicate at one upper corner.
	for (const double X : {-1150.0, 75.0, 1150.0})
	{
		for (const double Y : {-1150.0, 1150.0})
		{
			if (Position.Equals(FVector(X, Y, X == 1150.0 ? 290.0 : 540.0), 1.0))
			{
				return true;
			}
		}
	}
	return false;
}

bool AcShoSmith::IsSmithCorner(const FAcScenePlacement& Prop, const TArray<FAcScenePlacement>& Placements)
{
	if (Prop.ModelId != CornerId)
	{
		return false;
	}
	for (const FAcScenePlacement& Building : Placements)
	{
		if (Building.ModelId == ExteriorId && Building.Scale > 0)
		{
			const FVector Local = Building.AcRot.UnrotateVector(Prop.AcPos - Building.AcPos) * (100.0 / Building.Scale);
			if (MatchesCorner(FVector(Local.X, -Local.Y, Local.Z)))
			{
				return true;
			}
		}
	}
	return false;
}

TArray<FSoftObjectPath> AcShoSmith::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const TCHAR* Name : {TEXT("SM_exterior"), TEXT("SM_door"), TEXT("M_hidden")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + Name));
	}
	return Result;
}

bool AcShoSmith::IsReady()
{
	for (const FSoftObjectPath& Path : AssetPaths())
	{
		UObject* Asset = Path.ResolveObject();
		if (!Asset)
		{
			return false;
		}
		if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Asset); Mesh &&
			(Mesh->GetStaticMaterials().IsEmpty() || Mesh->GetStaticMaterials().ContainsByPredicate(
				[](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; })))
		{
			return false;
		}
	}
	return true;
}

void AcShoSmith::AttachExterior(UMeshComponent& Source, uint32 Identity)
{
	if (Identity != ExteriorId || !Source.GetOwner() || Source.ComponentHasTag(TEXT("ShoSmithBound")) || !IsReady())
	{
		return;
	}
	for (const uint32 Surface : {0x08000762u, 0x08000767u, 0x0800083Fu, 0x08000841u,
		0x08000842u, 0x08000843u, 0x08000849u, 0x08000B6Eu})
	{
		if (Source.GetMaterialIndex(FName(*FString::Printf(TEXT("surface_0x%08X"), Surface))) == INDEX_NONE)
		{
			return;
		}
	}
	UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source,
		AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_exterior")), EAcPresentationLighting::RetainSource);
	if (!Detail)
	{
		return;
	}
	Detail->ComponentTags.Add(TEXT("ShoSmithAuthored"));
	// Leave the shared upper terrace top/soffit surfaces 080001C5/080001C7.
	for (const uint32 Surface : {0x08000762u, 0x08000767u, 0x0800083Fu, 0x08000841u,
		0x08000842u, 0x08000843u, 0x08000849u, 0x08000B6Eu})
	{
		const FName Slot(*FString::Printf(TEXT("surface_0x%08X"), Surface));
		const int32 Index = Source.GetMaterialIndex(Slot);
		if (Index != INDEX_NONE)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Index,
				AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AssetRoot) + TEXT("M_hidden")));
		}
	}
	Source.ComponentTags.Add(TEXT("ShoSmithBound"));
}
