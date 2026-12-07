#include "AcGharundimCave.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Util/AcMeshCollision.h"

bool AcGharundimCave::IsRoom(uint32 Identity)
{
	return Identity >= 0x03F20000 && Identity <= 0x03F20004;
}

bool AcGharundimCave::IsSupported(uint32 Identity)
{
	return Identity == ExteriorId || Identity == BoulderId || IsRoom(Identity);
}

TArray<FSoftObjectPath> AcGharundimCave::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const TCHAR* Name : {TEXT("SM_Exterior"), TEXT("SM_Boulder"), TEXT("SM_Fragments"),
		TEXT("SM_BottomJoins"), TEXT("SM_TopLedges"), TEXT("SM_LeftFillet"), TEXT("SM_PortalFillets"),
		TEXT("M_Exterior"), TEXT("M_Interior"), TEXT("M_Native")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + Name));
	}
	return Result;
}

static bool IsCaveAvailable()
{
	for (const FSoftObjectPath& Path : AcGharundimCave::AssetPaths())
	{
		UObject* Asset = Path.ResolveObject();
		if (!Asset) { return false; }
		if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Asset); Mesh &&
			(Mesh->GetStaticMaterials().IsEmpty() || Mesh->GetStaticMaterials().ContainsByPredicate(
				[](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; })))
		{
			return false;
		}
	}
	return true;
}

static bool AddCaveMesh(UStaticMeshComponent& Source, const TCHAR* Name, bool bCameraBody)
{
	UStaticMesh* Asset = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcGharundimCave::AssetRoot) + Name);
	if (UStaticMeshComponent* Visual = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Asset, EAcPresentationLighting::RetainSource))
	{
		// Gameplay collision stays in the authoritative client. A replaced exterior or boulder is
		// the only thing left to stop the camera (#3682); a room's talus and inset fillets lie on
		// its still-drawn native shell, which keeps blocking.
		if (!bCameraBody) { AcUtil::OptOutOfCameraCollision(*Visual); }
		Visual->ComponentTags.Add(TEXT("GharundimCaveAuthored"));
		return true;
	}
	return false;
}

bool AcGharundimCave::Attach(UStaticMeshComponent& Source, uint32 Identity)
{
	if (!IsSupported(Identity) || !Source.GetOwner() || !Source.GetStaticMesh() ||
		Source.ComponentHasTag(TEXT("GharundimCaveBound")) || !IsCaveAvailable())
	{
		return false;
	}
	if (Identity == ExteriorId || Identity == BoulderId)
	{
		if (!AddCaveMesh(Source, Identity == ExteriorId ? TEXT("SM_Exterior") : TEXT("SM_Boulder"), true))
		{
			return false;
		}
		UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	}
	else
	{
		// Keep rooms visible: their visibility also owns the native torch lifecycle.
		const bool bCarvedRoom = Identity == 0x03F20000 || Identity == 0x03F20001;
		UMaterialInterface* Finish = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AssetRoot) +
			(bCarvedRoom ? TEXT("M_Native") : TEXT("M_Interior")));
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Finish);
		}
		if (Identity == 0x03F20000)
		{
			AddCaveMesh(Source, TEXT("SM_Fragments"), false);
			AddCaveMesh(Source, TEXT("SM_LeftFillet"), false);
			AddCaveMesh(Source, TEXT("SM_PortalFillets"), false);
		}
		if (Identity == 0x03F20001) { AddCaveMesh(Source, TEXT("SM_BottomJoins"), false); }
		if (Identity == 0x03F20002) { AddCaveMesh(Source, TEXT("SM_TopLedges"), false); }
	}
	Source.ComponentTags.Add(TEXT("GharundimCaveBound"));
	return true;
}
