#include "AcHoltburgInteriors.h"
#include "AcAluvianPlaster.h"
#include "AcTownDecorationAssets.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

namespace AcHoltburgInteriors
{
bool IsSharedRoom(uint32 ShapeKey)
{
	switch (ShapeKey >> 16)
	{
	// The rooms Holtburg's own buildings are built from (#7845): the cottages' and the bronze
	// monument's, by the room shapes Holtburg places.
	case 0x033D:
		switch (ShapeKey & 0xFFFF)
		{
		case 0x01: case 0x03: case 0x05: case 0x06: case 0x07: case 0x0B: case 0x0D: case 0x0F: case 0x10: case 0x11:
			return true;
		default:
			return false;
		}
	case 0x0348: return (ShapeKey & 0xFFFF) <= 4;
	case 0x04C7: return (ShapeKey & 0xFFFF) <= 6;
	case 0x052A: return (ShapeKey & 0xFFFF) <= 2;
	case 0x02F8: return (ShapeKey & 0xFFFF) <= 6;
	case 0x02F9: return (ShapeKey & 0xFFFF) <= 16;
	case 0x02FA: return (ShapeKey & 0xFFFF) <= 8;
	case 0x02FB: return (ShapeKey & 0xFFFF) <= 7;
	case 0x034E: return (ShapeKey & 0xFFFF) <= 24;
	case 0x034F: return (ShapeKey & 0xFFFF) <= 16;
	default: return false;
	}
}

int32 SurfaceKind(uint32 Surface)
{
	switch (Surface)
	{
	case 0x0800032A: case 0x080006E8: return 0;
	case 0x08000371: return 1;
	case 0x0800074E: return 2;
	case 0x080001A5: return 3;
	case 0x0800074C: case 0x080002D2: case 0x08000753: case 0x080007D8: return 4;
	case 0x080006E7: case 0x080007E4: return 5;
	case 0x080007E3: case 0x080008DE: return 6;
	case 0x080007E5: return 7;
	case 0x080007E2: return 8;
	case 0x08000722: return 9;
	case 0x080007D6: return 10;
	case 0x08000372: return 11;
	case 0x0800011B: return 12;
	case 0x0800034F: return 13;
	case 0x08000724: return 14;
	case 0x08000723: return 15;
	case 0x08000188: return 16;
	case 0x080005AB: return 17;
	case 0x08000203: return 18;
	case 0x08000233: return 19;
	case 0x08000427: return 20;
	case 0x080006C8: return 21;
	case 0x08000725: return 22;
	case 0x08000909: return 23;
	// The barn's stone walls: Holtburg's copy wears 0x080011FC, most other copies 0x080006E6 (#3104).
	case 0x080011FC: case 0x080006E6: return 24;
	case 0x08000914: return 28;
	case 0x080008F3: return 29;
	case 0x08000426: return 30;
	case 0x080001F7: return 31;
	case 0x080006E3: return 32;
	case 0x0800073B: return 33;
	default: return INDEX_NONE;
	}
}

static void AttachRole(UStaticMeshComponent& Mesh, int32 Slot, int32 Kind)
{
	if (Slot == INDEX_NONE || Kind == INDEX_NONE) { return; }
	const TCHAR* Shared = nullptr;
	switch (Kind)
	{
	case 0: Shared = TEXT("Town/Remaster/M_Planks"); break;
	case 1: case 24: Shared = TEXT("Tavern/M_Surface_1"); break;
	case 2: Shared = TEXT("Town/GeneralStore/M_Plaster"); break;
	case 3: case 11: Shared = TEXT("Town/GeneralStore/M_StoneFloor"); break;
	case 4: case 15: Shared = TEXT("Town/Remaster/M_Joinery"); break;
	case 5: Shared = TEXT("Tavern/M_Surface_5"); break;
	case 17: Shared = TEXT("Town/GeneralStore/M_Rug"); break;
	default: break;
	}
	FString Name = FString::Printf(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/MI_Interior_%d"), Kind);
	if (Shared) { Name = FString(TEXT("/Game/Mattekar/Rendition/Holtburg/")) + Shared; }
	else if (Kind == 6 || Kind == 7 || Kind == 8 || Kind == 9 || Kind == 10 ||
		Kind == 13 || Kind == 14 || Kind == 26 || Kind == 27)
	{
		Name = FString::Printf(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/M_Panel_%d"), Kind);
	}
	if (UMaterialInterface* Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(*Name))
	{
		UAcHoltburgPresentationComponent::AddSurface(Mesh, Slot, Material);
	}
}

static void AttachShared(UStaticMeshComponent& Mesh, int32 Slot, const TCHAR* Relative);

void AttachCell(UStaticMeshComponent& Mesh, uint32 ShapeKey, const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces)
{
	const bool bTailor = (ShapeKey >> 16) == 0x02F9;
	const bool bTailorDoor = ShapeKey == 0x02F90006 || ShapeKey == 0x02F9000B || ShapeKey == 0x02F90010;
	const bool bMage = (ShapeKey >> 16) == 0x02FA;
	const bool bSmith = (ShapeKey >> 16) == 0x034F;
	const bool bSmithUpper = ShapeKey == 0x034F0001 || ShapeKey == 0x034F0005;
	for (const auto& Slot : Slots)
	{
		if (Surfaces.IsValidIndex(Slot.Value))
		{
			const uint32 Surface = Surfaces[Slot.Value];
			if (bMage)
			{
				const TCHAR* Finish = nullptr;
				if ((ShapeKey == 0x02FA0002 || ShapeKey == 0x02FA0003) && Surface == 0x08000371)
				{
					Finish = TEXT("Town/Remaster/M_MageDoorStone");
				}
				if (Surface == 0x080006E8) { Finish = TEXT("Town/Remaster/M_MageBoards"); }
				if (Surface == 0x080007D6) { Finish = TEXT("Town/Remaster/M_MageWalls"); }
				if (Surface == 0x0800074E)
				{
					Finish = ShapeKey == 0x02FA0006 ? TEXT("Town/Remaster/M_MageAttic") : TEXT("Town/Remaster/M_Joinery");
				}
				if (ShapeKey == 0x02FA0007 && (Surface == 0x080006E8 || Surface == 0x080007D6))
				{
					Finish = TEXT("Town/Remaster/M_Joinery");
				}
				if (ShapeKey == 0x02FA0008 && Surface == 0x08000371) { Finish = TEXT("Town/Remaster/M_Joinery"); }
				if (Finish)
				{
					AttachShared(Mesh, Mesh.GetMaterialIndex(Slot.Key), Finish);
					continue;
				}
			}
			if (bTailorDoor && Surface == 0x080007D6)
			{
				AttachShared(Mesh, Mesh.GetMaterialIndex(Slot.Key), TEXT("Town/Remaster/M_Joinery"));
				continue;
			}
			if (bTailor && (Surface == 0x0800032A || Surface == 0x080007D6 || Surface == 0x0800074E))
			{
				AttachShared(Mesh, Mesh.GetMaterialIndex(Slot.Key), Surface == 0x0800032A
					? TEXT("Town/Remaster/M_TailorBoards") : TEXT("Town/Remaster/M_TailorWalls"));
				continue;
			}
			if (ShapeKey == 0x02FB0004 && Surface == 0x0800032A)
			{
				AttachShared(Mesh, Mesh.GetMaterialIndex(Slot.Key), TEXT("Town/Remaster/M_FletcherFloor"));
				continue;
			}
			if ((ShapeKey == 0x02FB0005 || ShapeKey == 0x02FB0006) && Surface == 0x08000371)
			{
				// The front soffit has no height variation for the wall projection.
				// Its bounded cell-space finish keeps the original opening/collision.
				AttachShared(Mesh, Mesh.GetMaterialIndex(Slot.Key), TEXT("Town/Remaster/M_FletcherDoorStone"));
				continue;
			}
			if (bSmith && Surface == 0x0800032A)
			{
				AttachShared(Mesh, Mesh.GetMaterialIndex(Slot.Key), TEXT("Town/Remaster/M_SmithBoards"));
				continue;
			}
			if (bSmithUpper && (Surface == 0x080007E2 || Surface == 0x080007E3 || Surface == 0x0800074E))
			{
				AttachShared(Mesh, Mesh.GetMaterialIndex(Slot.Key), TEXT("Town/GeneralStore/M_Plaster"));
				continue;
			}
			if (bSmith && Surface == 0x08000371)
			{
				AttachShared(Mesh, Mesh.GetMaterialIndex(Slot.Key), TEXT("Town/Remaster/M_SmithWalls"));
				continue;
			}
			AttachRole(Mesh, Mesh.GetMaterialIndex(Slot.Key), SurfaceKind(Surfaces[Slot.Value]));
		}
	}
	if (bMage && Mesh.GetStaticMesh() && !Mesh.ComponentHasTag(TEXT("MageFraming")))
	{
		const TCHAR* Name = nullptr;
		switch (ShapeKey & 0xFFFF)
		{
		case 1: Name = TEXT("MageGround"); break;
		case 5: Name = TEXT("MageMiddle"); break;
		case 6: Name = TEXT("MageAttic"); break;
		default: break;
		}
		if (Name)
		{
			const FString Path = FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/SM_")) + Name;
			if (UAcHoltburgPresentationComponent::AddMesh(Mesh, Mesh, AcTownDecorationAssets::Resolve<UStaticMesh>(*Path), EAcPresentationLighting::RetainSource))
			{
				Mesh.ComponentTags.Add(TEXT("MageFraming"));
			}
		}
	}
	if (bTailor && Mesh.GetStaticMesh() && !Mesh.ComponentHasTag(TEXT("TailorFraming")))
	{
		const TCHAR* Name = nullptr;
		switch (ShapeKey & 0xFFFF)
		{
		case 2: Name = TEXT("TailorGroundWing"); break;
		case 3: Name = TEXT("TailorGroundMain"); break;
		case 7: Name = TEXT("TailorUpperNorth"); break;
		case 8: Name = TEXT("TailorWing"); break;
		case 9: Name = TEXT("TailorWingRoof"); break;
		case 10: Name = TEXT("TailorUpperSouth"); break;
		default: break;
		}
		if (Name)
		{
			const FString Path = FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/SM_")) + Name;
			if (UAcHoltburgPresentationComponent::AddMesh(Mesh, Mesh, AcTownDecorationAssets::Resolve<UStaticMesh>(*Path), EAcPresentationLighting::RetainSource))
			{
				Mesh.ComponentTags.Add(TEXT("TailorFraming"));
			}
		}
	}
	if (bSmithUpper && Mesh.GetStaticMesh() && !Mesh.ComponentHasTag(TEXT("SmithUpperFraming")))
	{
		const TCHAR* Path = ShapeKey == 0x034F0001
			? TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/SM_SmithUpperMain")
			: TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/SM_SmithUpperWing");
		if (UAcHoltburgPresentationComponent::AddMesh(Mesh, Mesh, AcTownDecorationAssets::Resolve<UStaticMesh>(Path), EAcPresentationLighting::RetainSource))
		{
			Mesh.ComponentTags.Add(TEXT("SmithUpperFraming"));
		}
	}
	if (ShapeKey == 0x02FB0004 && Mesh.GetStaticMesh() && !Mesh.ComponentHasTag(TEXT("FletcherUpperFraming")))
	{
		if (UAcHoltburgPresentationComponent::AddMesh(Mesh, Mesh, AcTownDecorationAssets::Resolve<UStaticMesh>(
			TEXT("/Game/Mattekar/Rendition/Holtburg/Town/Remaster/SM_FletcherUpper")), EAcPresentationLighting::RetainSource))
		{
			Mesh.ComponentTags.Add(TEXT("FletcherUpperFraming"));
		}
	}
}

static void AttachNamedSurface(UStaticMeshComponent& Mesh, uint32 Surface)
{
	const FName Name(*FString::Printf(TEXT("surface_0x%08X"), Surface));
	AttachRole(Mesh, Mesh.GetMaterialIndex(Name), SurfaceKind(Surface));
}

static void AttachShared(UStaticMeshComponent& Mesh, int32 Slot, const TCHAR* Relative)
{
	if (Slot == INDEX_NONE) { return; }
	const FString Path = FString(TEXT("/Game/Mattekar/Rendition/Holtburg/")) + Relative;
	if (UMaterialInterface* Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(*Path))
	{
		UAcHoltburgPresentationComponent::AddSurface(Mesh, Slot, Material);
	}
}

bool IsMageDoorBrace(const FAcScenePlacement& Brace, const TArray<FAcScenePlacement>& Placements)
{
	if (Brace.ModelId != 0x01000AEF) { return false; }
	// Only this support, of the four along the mage building's front, crosses the fitted front jamb. Other
	// placements keep their full width. AC metres in the building's frame.
	for (const FAcScenePlacement& Building : Placements)
	{
		if (Building.ModelId == 0x0100082E &&
			Building.AcRot.UnrotateVector(Brace.AcPos - Building.AcPos).Equals(FVector(-2.0, -4.93, 1.99), 0.05))
		{
			return true;
		}
	}
	return false;
}

bool IsStructure(uint32 SetupId)
{
	switch (SetupId)
	{
	case 0x01000AEF: case 0x02000279: case 0x020003C7: case 0x0200040B: case 0x01000C20:
	case 0x0200020E: case 0x0100081A: case 0x01000C16:
		return true;
	default:
		return false;
	}
}

void AttachStructure(UStaticMeshComponent& Mesh, uint32 SetupId)
{
	if (SetupId == 0x01000AEF)
	{
		// This diagonal support uses the post oak with grain along its slope.
		AttachShared(Mesh, Mesh.GetMaterialIndex(TEXT("surface_0x080002D2")), Mesh.ComponentHasTag(MageDoorBraceTag)
			? TEXT("Town/Remaster/M_MageDoorBrace") : TEXT("Town/Remaster/M_KneeBrace"));
		return;
	}
	if (SetupId == 0x02000279)
	{
		AttachShared(Mesh, 0, TEXT("Town/Remaster/M_Joinery"));
		return;
	}
	if (SetupId == 0x020003C7 || SetupId == 0x0200040B)
	{
		// Keep the carved bands; refresh the plain column and plinth stone.
		for (uint32 Surface : {0x080001F7u, 0x08000426u})
		{
			AttachShared(Mesh, Mesh.GetMaterialIndex(*FString::Printf(TEXT("surface_0x%08X"), Surface)),
				TEXT("Town/Remaster/M_CarvedStone"));
		}
		return;
	}
	if (SetupId == 0x01000C20)
	{
		AttachShared(Mesh, Mesh.GetMaterialIndex(TEXT("surface_0x080006E6")), TEXT("Town/Remaster/M_ForgeStone"));
		AttachShared(Mesh, Mesh.GetMaterialIndex(TEXT("surface_0x080006E7")), TEXT("Town/Remaster/M_ForgeStone"));
		return;
	}
    if (SetupId != 0x0200020E &&
		SetupId != 0x0100081A && SetupId != 0x01000C16) { return; }
	AttachNamedSurface(Mesh, 0x080002D2);
	if (SetupId == 0x0200020E) { return; }
	AttachNamedSurface(Mesh, 0x0800032A);
	AttachNamedSurface(Mesh, 0x08000753);
}

void AttachExterior(UStaticMeshComponent& Mesh, uint32 ModelId)
{
	const TArray<FName> Columns = {TEXT("surface_0x080001F7"), TEXT("surface_0x08000233"),
		TEXT("surface_0x08000426"), TEXT("surface_0x08000427")};
	if (Mesh.GetMaterialSlotNames() == Columns)
	{
		for (uint32 Surface : {0x080001F7u, 0x08000233u, 0x08000426u, 0x08000427u})
		{
			AttachNamedSurface(Mesh, Surface);
		}
	}
	if (!Mesh.ComponentHasTag(TEXT("HoltburgBuildingShell"))) { return; }
	TInlineComponentArray<UStaticMeshComponent*> Components(Mesh.GetOwner());
	for (UStaticMeshComponent* Detail : Components)
	{
		if (!Detail->ComponentHasTag(TEXT("HoltburgBuildingDetail"))) { continue; }
		if (ModelId != 0x01000C17)
		{
			for (uint32 Surface : {0x08000370u, 0x08000371u, 0x080001A5u, 0x080006E6u})
			{
				const bool bSmithForge = ModelId == 0x01000C1E && (Surface == 0x08000370 || Surface == 0x080006E6);
				AttachShared(*Detail, Mesh.GetMaterialIndex(*FString::Printf(TEXT("surface_0x%08X"), Surface)),
					bSmithForge ? TEXT("Town/Remaster/M_ForgeStone") : TEXT("Tavern/M_Exterior_1"));
			}
			AttachShared(*Detail, Mesh.GetMaterialIndex(TEXT("surface_0x08000660")), TEXT("Town/Remaster/M_Roof"));
			AttachShared(*Detail, Mesh.GetMaterialIndex(TEXT("surface_0x08000742")), TEXT("Town/Remaster/M_Thatch"));
			AttachShared(*Detail, Mesh.GetMaterialIndex(TEXT("surface_0x080006E8")), TEXT("Tavern/M_Exterior_0"));
			AttachShared(*Detail, Mesh.GetMaterialIndex(TEXT("surface_0x080007E4")), TEXT("Tavern/M_Surface_5"));
			for (uint32 Surface : {0x0800074Eu, 0x080007E2u, 0x080007E3u, 0x080007E5u})
			{
				const int32 Slot = Mesh.GetMaterialIndex(*FString::Printf(TEXT("surface_0x%08X"), Surface));
				if (Slot == INDEX_NONE) { continue; }
				if (UMaterialInterface* Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(AcAluvianPlaster::NativeSurfacePath(Surface)))
				{
					UAcHoltburgPresentationComponent::AddSurface(*Detail, Slot, Material);
				}
			}
			// The generated framing follows the source material slots.
			AttachShared(*Detail, Mesh.GetNumMaterials(), TEXT("Town/Remaster/M_Joinery"));
		}
		AttachRole(*Detail, Mesh.GetMaterialIndex(TEXT("surface_0x080007EC")), 25);
		for (uint32 Surface : {0x080007D6u, 0x08000B21u})
		{
			const int32 Slot = Mesh.GetMaterialIndex(*FString::Printf(TEXT("surface_0x%08X"), Surface));
			if (Slot == INDEX_NONE) { continue; }
			if (UMaterialInterface* Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(AcAluvianPlaster::NativeSurfacePath(Surface)))
			{
				UAcHoltburgPresentationComponent::AddSurface(*Detail, Slot, Material);
			}
		}
	}
}
}
