#include "AcArcanum.h"
#include "AcAluvianPlaster.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

static constexpr const TCHAR* ArcanumRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Arcanum/");
static constexpr const TCHAR* TownRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Town/");

TArray<FString> AcArcanum::Geometry(uint32 Identity)
{
	TArray<FString> Result;
	if (IsExterior(Identity))
	{
		const TArray<const TCHAR*> Finishes = Identity == 0x01002383 ?
			TArray<const TCHAR*>{TEXT("oak"), TEXT("stone"), TEXT("brick"), TEXT("straw"), TEXT("foliage")} :
			Identity == 0x0100222F ? TArray<const TCHAR*>{TEXT("oak"), TEXT("slate"), TEXT("footing")} :
			TArray<const TCHAR*>{TEXT("oak"), TEXT("stone"), TEXT("slate"), TEXT("footing"), TEXT("mortar")};
		for (const TCHAR* Finish : Finishes)
		{
			Result.Add(FString::Printf(TEXT("SM_%08X_%s"), Identity, Finish));
		}
	}
	else
	{
		switch (Identity)
		{
		case 0x04C60000: case 0x04C60003:
		case 0x04EC0006: case 0x04EC0008: case 0x04EC0009: case 0x04EC000A:
		case 0x04EC000D: case 0x04EC000F: case 0x04EC0010: case 0x04EC0011:
		case 0x04EC0012: case 0x04EC0019: case 0x04EC001A: case 0x04D00002: case 0x04D00005:
			Result.Add(FString::Printf(TEXT("SM_%08X_oak"), Identity)); break;
		default: break;
		}
	}
	return Result;
}

static FString SurfaceMaterial(uint32 Identity, uint32 Surface)
{
	if (Identity == 0x01002383 && (Surface == 0x08000722 || Surface == 0x080008DE))
	{
		return AcAluvianPlaster::MaterialPath(AcAluvianPlaster::ELayout::Wall);
	}
	if (Identity == 0x0100222F || (Identity >= 0x04C60000 && Identity <= 0x04C60006))
	{
		// The same building-local frame anchors all room and connector floor boards.
		// Existing glass surfaces are replaced; empty apertures receive no panes.
		switch (Surface)
		{
		case 0x08000909: return FString(ArcanumRoot) + TEXT("M_teal");
		case 0x08000753: case 0x080008EC: return FString(TownRoot) + TEXT("TowerHouse/M_oak");
		case 0x080008DD: case 0x080008E3: case 0x08000722: case 0x080008DE:
			return TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/M_ExteriorPlaster");
		case 0x080008E0: return FString(ArcanumRoot) + TEXT("M_CragstoneGlass");
		case 0x080008F3: return FString(TownRoot) + TEXT("TowerHouse/M_mortar");
		case 0x0800090A: return FString(ArcanumRoot) + TEXT("M_mask");
		case 0x0800032A: return FString(ArcanumRoot) + TEXT("M_CragstoneFloor");
		case 0x0800037F: return FString(ArcanumRoot) + TEXT("M_ceiling");
		case 0x08000723: return FString(TownRoot) + TEXT("Remaster/M_Joinery");
		case 0x080001A5: return FString(TownRoot) + TEXT("GeneralStore/M_BasementWall");
		case 0x08000372: return FString(TownRoot) + TEXT("GeneralStore/M_StoneFloor");
		default: return FString();
		}
	}
	const bool bExterior = AcArcanum::IsExterior(Identity);
	const bool bSmall = Identity == 0x0100228B || (Identity >> 16) == 0x04D0;
	const TCHAR* Local = nullptr;
	const TCHAR* Shared = nullptr;
	switch (Surface)
	{
	case 0x08000711: case 0x08000914: Local = TEXT("mask"); break;
	case 0x08000722: case 0x080008DE:
		Local = bExterior && bSmall ? TEXT("plaster_slope") : TEXT("plaster");
		if (Identity == 0x04EC0019 || Identity == 0x04EC001A || Identity == 0x04D00005) { Local = TEXT("mask"); }
		else if (Identity == 0x04EC0003 || Identity == 0x04EC000C || Identity == 0x04EC0013) { Local = TEXT("door_x"); }
		else if (Identity == 0x04EC0004 || Identity == 0x04EC0007 || Identity == 0x04EC000B ||
			Identity == 0x04EC000E || Identity == 0x04EC0014) { Local = TEXT("door_y"); }
		break;
	case 0x08000723:
		if (bExterior) { Local = TEXT("timber"); }
		else if (Identity == 0x04D00002 || Identity == 0x04D00006) { Local = TEXT("ceiling"); }
		else if (Identity == 0x04D00001) { Local = TEXT("window_joinery"); }
		else { Shared = TEXT("Remaster/M_Joinery"); }
		break;
	case 0x080008E0: case 0x08000724: Local = TEXT("glass"); break;
	case 0x080008F4: Local = TEXT("courtyard"); break;
	case 0x080008F3: Shared = TEXT("TowerHouse/M_mortar"); break;
	case 0x08000909:
		if (bExterior) { Local = TEXT("teal"); }
		else { Shared = TEXT("TowerHouse/M_interior_stone"); }
		break;
	case 0x0800032A: Shared = TEXT("Remaster/M_Planks"); break;
	case 0x08000908: case 0x080001A5: Shared = TEXT("GeneralStore/M_BasementWall"); break;
	case 0x08000372: Shared = TEXT("GeneralStore/M_StoneFloor"); break;
	default: break;
	}
	return Local ? FString(ArcanumRoot) + TEXT("M_") + Local : Shared ? FString(TownRoot) + Shared : FString();
}

TArray<FSoftObjectPath> AcArcanum::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	TArray<uint32> Identities{0x01002383, 0x0100228B, 0x0100222F};
	for (uint32 Identity = 0x04C60000; Identity <= 0x04C60006; ++Identity) { Identities.Add(Identity); }
	for (uint32 Identity = 0x04EC0000; Identity <= 0x04EC001B; ++Identity) { Identities.Add(Identity); }
	for (uint32 Identity = 0x04D00000; Identity <= 0x04D00007; ++Identity) { Identities.Add(Identity); }
	for (uint32 Identity : Identities)
	{
		for (const FString& Name : Geometry(Identity))
		{
			Result.AddUnique(AcTownDecorationAssets::ObjectPath(FString(ArcanumRoot) + Name));
		}
		for (uint32 Surface : {0x08000711u, 0x08000722u, 0x08000723u, 0x08000724u, 0x080008DEu,
			0x080008F4u, 0x080008F3u, 0x08000909u, 0x0800032Au, 0x08000908u, 0x08000372u,
			0x08000753u, 0x080008ECu, 0x080008DDu, 0x080008E3u, 0x080008E0u, 0x0800090Au, 0x0800037Fu})
		{
			const FString Path = SurfaceMaterial(Identity, Surface);
			if (!Path.IsEmpty()) { Result.AddUnique(AcTownDecorationAssets::ObjectPath(Path)); }
		}
	}
	return Result;
}

static void AttachBundle(UStaticMeshComponent& Source, uint32 Identity, const TMap<int32, uint32>& Surfaces)
{
	if (!Source.GetOwner() || !Source.GetStaticMesh() || Source.ComponentHasTag(TEXT("ArcanumPresentation"))) { return; }
	TArray<UStaticMesh*> Meshes;
	for (const FString& Name : AcArcanum::Geometry(Identity))
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(ArcanumRoot) + Name);
		if (!Mesh) { return; }
		Meshes.Add(Mesh);
	}
	TArray<TPair<int32, UMaterialInterface*>> Materials;
	for (const TPair<int32, uint32>& Entry : Surfaces)
	{
		const FString Path = SurfaceMaterial(Identity, Entry.Value);
		if (Path.IsEmpty()) { continue; }
		UMaterialInterface* Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(Path);
		if (!Material) { return; }
		Materials.Emplace(Entry.Key, Material);
	}
	// Resolve the complete bundle before masking any retained source surface.
	for (UStaticMesh* Mesh : Meshes) { UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource); }
	for (const TPair<int32, UMaterialInterface*>& Entry : Materials)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, Entry.Key, Entry.Value);
	}
	Source.ComponentTags.Add(TEXT("ArcanumPresentation"));
}

bool AcArcanum::AttachExterior(UStaticMeshComponent& Source, uint32 Identity)
{
	if (!IsExterior(Identity)) { return false; }
	TMap<int32, uint32> Surfaces;
	for (FName Slot : Source.GetMaterialSlotNames())
	{
		const FString Name = Slot.ToString();
		if (Name.StartsWith(TEXT("surface_0x")))
		{
			Surfaces.Add(Source.GetMaterialIndex(Slot), static_cast<uint32>(FCString::Strtoui64(*Name.Right(8), nullptr, 16)));
		}
	}
	AttachBundle(Source, Identity, Surfaces);
	return true;
}

void AcArcanum::AttachRoom(UStaticMeshComponent& Source, uint32 Identity,
	const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces)
{
	if (!IsRoom(Identity)) { return; }
	TMap<int32, uint32> Resolved;
	for (const TPair<FName, int32>& Slot : Slots)
	{
		if (Surfaces.IsValidIndex(Slot.Value)) { Resolved.Add(Source.GetMaterialIndex(Slot.Key), Surfaces[Slot.Value]); }
	}
	AttachBundle(Source, Identity, Resolved);
}
