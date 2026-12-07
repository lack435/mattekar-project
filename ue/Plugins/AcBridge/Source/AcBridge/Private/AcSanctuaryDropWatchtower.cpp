#include "AcSanctuaryDropWatchtower.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

namespace
{
struct FDropWatchtowerPart
{
	uint32 Identity = 0;
	const TCHAR* Name = nullptr;
};
}

static constexpr const TCHAR* DropRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryDropWatchtower/");
static constexpr const TCHAR* CoastalPath = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Watchtower/M_Coastal");
static constexpr const TCHAR* ShaftPath = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Hilltop/M_1");
static constexpr const TCHAR* MaskPath = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/Sanctuary/M_NativeHidden");
static const FDropWatchtowerPart DropParts[] = {
	{0x01003131, TEXT("drop_exterior")}, {0x057C0000, TEXT("drop_lining")}, {0x057C0001, TEXT("drop_shaft")},
	{0x057C0002, TEXT("basement_wall0")}, {0x057C0002, TEXT("basement_wall1")},
	{0x057C0002, TEXT("basement_wall2")}, {0x057C0002, TEXT("basement_wall3")},
	{0x057C0002, TEXT("basement_shell")}
};

bool AcSanctuaryDropWatchtower::IsSupported(uint32 Identity)
{
	return Identity == 0x01003131 || (Identity >= 0x057C0000 && Identity <= 0x057C0003);
}

TArray<FSoftObjectPath> AcSanctuaryDropWatchtower::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const FDropWatchtowerPart& Part : DropParts)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(DropRoot) + TEXT("SM_") + Part.Name));
	}
	for (const TCHAR* Path : {CoastalPath, ShaftPath, MaskPath,
		TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Tower/M_Stone")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(Path));
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(FString(DropRoot) + TEXT("M_Basement")));
	return Result;
}

TArray<UStaticMeshComponent*> AcSanctuaryDropWatchtower::Attach(UMeshComponent& Source, uint32 Identity,
	const TArray<uint32>* Surfaces)
{
	if (!IsSupported(Identity) || !Source.GetOwner() || Source.ComponentHasTag(TEXT("CragstoneAuthoredBound"))) { return {}; }
	const bool bRoom = Identity != 0x01003131;
	static const TArray<uint32> Expected = {0x080004D4, 0x080001F7, 0x08000232, 0x080001C9, 0x080000DF, 0x080000DF};
	if (bRoom && (!Surfaces || *Surfaces != Expected)) { return {}; }
	UMaterialInterface* Coastal = AcTownDecorationAssets::Resolve<UMaterialInterface>(CoastalPath);
	UMaterialInterface* Shaft = AcTownDecorationAssets::Resolve<UMaterialInterface>(ShaftPath);
	UMaterialInterface* Mask = AcTownDecorationAssets::Resolve<UMaterialInterface>(MaskPath);
	UMaterialInterface* Basement = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(DropRoot) + TEXT("M_Basement"));
	if (!Coastal || !Shaft || !Mask || !Basement) { return {}; }
	TArray<UStaticMesh*> Selected;
	// Admit the complete family before altering any native owner, including the
	// landing, which has no added mesh. Resolution consumes the async preload only.
	for (const FDropWatchtowerPart& Part : DropParts)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(DropRoot) + TEXT("SM_") + Part.Name);
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() || Mesh->GetStaticMaterials().ContainsByPredicate(
			[](const FStaticMaterial& Finish) { return !Finish.MaterialInterface; })) { return {}; }
		if (Part.Identity == Identity) { Selected.Add(Mesh); }
	}
	const int32 FloorSlot = Identity == 0x057C0002 ? Source.GetMaterialIndex(TEXT("surface_0x080001F7")) : INDEX_NONE;
	if (Identity == 0x057C0002 && FloorSlot == INDEX_NONE) { return {}; }
	TArray<UStaticMeshComponent*> Result;
	for (UStaticMesh* Mesh : Selected)
	{
		// The unchanged native envelope is the intentional coarse GI proxy under
		// this shallow cladding. Each room retains its own streaming and camera owner.
		UStaticMeshComponent* Piece = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh,
			EAcPresentationLighting::RetainSource);
		if (!Piece) { return {}; }
		Piece->ComponentTags.Add(TEXT("SanctuaryDropWatchtowerAuthored"));
		Result.Add(Piece);
	}
	if (bRoom)
	{
		UMaterialInterface* Finish = Identity == 0x057C0002 ? Basement : (Identity == 0x057C0001 ? Shaft : Coastal);
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Slot == FloorSlot ? Mask : Finish);
		}
	}
	else
	{
		UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	}
	Source.ComponentTags.Add(TEXT("CragstoneAuthoredBound"));
	return Result;
}
