#include "AcAncientSanctuary.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Util/AcMeshCollision.h"

static constexpr const TCHAR* SanctuaryRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Sanctuary/");

TArray<const TCHAR*> AcAncientSanctuary::MeshNames(uint32 Model)
{
	switch (Model)
	{
	case ExteriorId:
		return {TEXT("base"), TEXT("west_wall"), TEXT("east_wall"), TEXT("rear"), TEXT("entrance_wall"), TEXT("crown")};
	case 0x03D60001:
		return {TEXT("interior_floor_seal"), TEXT("interior_ceiling_seal"),
			TEXT("interior_ceiling_lining"), TEXT("interior_spiral_relief")};
	case 0x020003C7: case 0x02000D73: case 0x01000F68: return {TEXT("freestanding_pier")};
	case 0x0200040B: case 0x02000D72: case 0x01000F66: return {TEXT("half_pier")};
	case 0x020003C8: case 0x02000D71: case 0x01000FC9: return {TEXT("broken_tall_pier")};
	case 0x020003CA: case 0x02000D70: case 0x01000FC8: return {TEXT("broken_medium_pier")};
	case 0x020003C9: case 0x01000FC7: return {TEXT("broken_short_pier")};
	default: return {};
	}
}

bool AcAncientSanctuary::IsSupported(uint32 ModelOrShape)
{
	return ModelOrShape == 0x03D60000 || ModelOrShape == 0x03D60001 || !MeshNames(ModelOrShape).IsEmpty();
}

bool AcAncientSanctuary::AttachExterior(UStaticMeshComponent& Source, uint32 Model,
	TArray<UStaticMeshComponent*>* OutParts)
{
	const TArray<const TCHAR*> Names = MeshNames(Model);
	if (Names.IsEmpty()) { return false; }
	if (!Source.GetOwner() || !Source.GetStaticMesh() || Source.ComponentHasTag(TEXT("AncientSanctuary"))) { return true; }
	// Resolve the entire bundle before hiding anything. A missing asset leaves the original intact.
	TArray<UStaticMesh*> Meshes;
	for (const TCHAR* Name : Names)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(SanctuaryRoot) + TEXT("SM_") + Name);
		if (!Mesh) { return true; }
		Meshes.Add(Mesh);
	}
	for (UStaticMesh* Mesh : Meshes)
	{
		UStaticMeshComponent* Part = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource);
		if (Part && OutParts) { OutParts->Add(Part); }
	}
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	Source.ComponentTags.Add(TEXT("AncientSanctuary"));
	return true;
}

void AcAncientSanctuary::AttachRoom(UStaticMeshComponent& Source, uint32 Shape)
{
	if (Shape != 0x03D60000 && Shape != 0x03D60001) { return; }
	if (!Source.GetOwner() || !Source.GetStaticMesh() || Source.ComponentHasTag(TEXT("AncientSanctuaryRoom"))) { return; }
	UMaterialInterface* Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(SanctuaryRoot) + TEXT("M_Interior"));
	if (!Material) { return; }
	for (const TCHAR* Name : MeshNames(ExteriorId))
	{
		if (!AcTownDecorationAssets::Resolve<UStaticMesh>(FString(SanctuaryRoot) + TEXT("SM_") + Name)) { return; }
	}
	TArray<UStaticMesh*> Decorations;
	const TArray<const TCHAR*> Names = MeshNames(Shape);
	for (const TCHAR* Name : Names)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(SanctuaryRoot) + TEXT("SM_") + Name);
		if (!Mesh) { return; }
		Decorations.Add(Mesh);
	}
	if (Shape == 0x03D60001)
	{
		// A presentation copy blocks sunlight through exterior masonry joints. The
		// original room keeps native traversal/collision and restores in Classic.
		UStaticMeshComponent* Room = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Source.GetStaticMesh(), EAcPresentationLighting::RetainSource);
		if (!Room) { return; }
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot) { Room->SetMaterial(Slot, Material); }
		Room->SetCastShadow(true);
		Room->bCastShadowAsTwoSided = true;
		for (int32 Index = 0; Index < Decorations.Num(); ++Index)
		{
			const bool bRelief = Index == 3;
			const int32 Count = bRelief ? 4 : 1;
			for (int32 Copy = 0; Copy < Count; ++Copy)
			{
				const FVector Offset = bRelief ? FVector(Copy < 2 ? -190 : 190, 0, Copy % 2 ? 800 : 400) : FVector::ZeroVector;
				UStaticMeshComponent* Part = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Decorations[Index], EAcPresentationLighting::RetainSource, NAME_None, FTransform(Offset));
				if (!Part) { continue; }
				AcUtil::OptOutOfCameraCollision(*Part);
				Part->SetCastShadow(Index == 2 || bRelief);
				Part->bCastShadowAsTwoSided = Index == 2;
			}
		}
	}
	// The doorway's saved jambs/soffit/threshold replace only its native skin.
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	Source.ComponentTags.Add(TEXT("AncientSanctuaryRoom"));
}
