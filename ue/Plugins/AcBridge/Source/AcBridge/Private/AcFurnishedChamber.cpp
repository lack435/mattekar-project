#include "AcFurnishedChamber.h"
#include "AcAuthoredPropComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcDungeonAmbientChannels.h"
#include "AcPrimitiveDataSlots.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Util/AcMeshCollision.h"

static constexpr uint32 AcChamberPlaster = 0x08000374;
static constexpr uint32 AcChamberSlate = 0x08000373;
// The academy corridors share plaster and slate but add a stone surface the room finish lacks.
static constexpr uint32 AcChamberCorridorStone = 0x08000539;
static constexpr uint32 AcChamberCapCeiling = 0x0800037F;
// A floor inlay some academy rooms carry (8C0401F5): under the kit's floor it shows only
// through the flagstone joints, so it takes the floor backing like the slate.
static constexpr uint32 AcChamberFloorInlay = 0x080000DD;
// The upper storey over a double-height room: rough walls under its own ceiling.
static constexpr uint32 AcChamberUpperWall = 0x0800037C;
// The kit's ceiling is fitted under a 6 m room; an upper storey is 4 m tall.
static constexpr float AcChamberRoomHeightCm = 600.0f;
static constexpr float AcChamberUpperHeightCm = 400.0f;
static constexpr float AcChamberFitToleranceMeters = 0.1f;

/** A centred opening the side modules are cut for. */
struct FAcChamberOpening
{
	const TCHAR* Name;
	float WidthMeters;
	float HeightMeters;
};
static const FAcChamberOpening ChamberOpenings[] = {{TEXT("Arch"), 5.34f, 3.75f}, {TEXT("Narrow"), 3.34f, 3.0f}};

static const TCHAR* const ChamberRoomPieces[] = {TEXT("Floor")};
static const TCHAR* const ChamberCeilingPieces[] = {TEXT("CeilingBoards"), TEXT("CeilingBeams")};
// The sides art-lab academy-junction-v1 generates (its VARIANTS); a room needing another
// stays native.
static const TCHAR* const ChamberSideModules[] = {
	TEXT("SideSolidCC"), TEXT("SideSolidCS"), TEXT("SideSolidSC"), TEXT("SideSolidCO"), TEXT("SideSolidOC"),
	TEXT("SideSolidOO"), TEXT("SideSolidSS"), TEXT("SideArchCC"), TEXT("SideArchCS"), TEXT("SideArchSC"),
	TEXT("SideArchOO"), TEXT("SideNarrowSC"), TEXT("SideNarrowOC")};
static const TCHAR* const ChamberCornerPost = TEXT("CornerPost");
// Upper storey: academy-dungeon-upper-v1 plates on the storey line and an academy-junction-v1
// braced post that runs from the ground room's floor to under the upper ceiling.
static const TCHAR* const ChamberPlateModules[] = {
	TEXT("PlateCC"), TEXT("PlateCS"), TEXT("PlateSC"), TEXT("PlateCO"), TEXT("PlateOC"), TEXT("PlateOO"), TEXT("PlateSS")};
static const TCHAR* const ChamberTallCornerPost = TEXT("TallCornerPost");
// Generated dungeon dressing's course strips (art-lab academy-junction-v1): lengths x variants.
static const TCHAR* const ChamberStrips[] = {
	TEXT("Strip160A"), TEXT("Strip160B"), TEXT("Strip200A"), TEXT("Strip200B"), TEXT("Strip240A"), TEXT("Strip240B")};
static const TCHAR* const ChamberHearthPieces[] = {
	TEXT("HearthMortar"), TEXT("HearthHearth"), TEXT("HearthStone"), TEXT("HearthHood"), TEXT("HearthSoot"),
	TEXT("HearthAsh"), TEXT("HearthChar"), TEXT("HearthEmber"), TEXT("HearthOak"), TEXT("HearthFlame")};
static const TCHAR* const ChamberShellFinishes[] = {TEXT("EarthenPlaster"), TEXT("FloorBacking")};
// Each door piece rides on the native door part it was fitted to (pieces.json native_part).
static const TPair<const TCHAR*, const TCHAR*> ChamberDoorPieces[] = {
	{TEXT("DoorPost0"), TEXT("Part00")}, {TEXT("DoorPier0"), TEXT("Part00")}, {TEXT("DoorHeader"), TEXT("Part01")},
	{TEXT("DoorPost2"), TEXT("Part02")}, {TEXT("DoorPier2"), TEXT("Part02")}, {TEXT("DoorLeaf3"), TEXT("Part03")},
	{TEXT("DoorLeaf4"), TEXT("Part04")}};
// A static this flat, this close to the native floor, is a decoration laid on it.
static constexpr double AcChamberFlatDecorationCm = 2.0;

static bool HasRegionCeiling(const FAcEnvCell& Cell)
{
	return Cell.Regions.ContainsByPredicate([&Cell](const FAcEnvCellRegion& Region)
	{
		return Region.Kind == 2 && Cell.Surfaces.IsValidIndex(Region.Slot) && Cell.Surfaces[Region.Slot] == AcChamberCapCeiling;
	});
}

/** Per cell-local side: the UE yaw that turns the canonical -X module onto it, and its L and R ends. */
struct FAcChamberSideFrame
{
	AcDungeonSpaces::ESide Side;
	float YawDegrees;
	AcDungeonSpaces::ESide LeftEnd;
	AcDungeonSpaces::ESide RightEnd;
};
// The modules are authored in UE local space, where the AC cell frame's Y is flipped.
static const FAcChamberSideFrame ChamberSideFrames[] = {
	{AcDungeonSpaces::ESide::MinusX, 0.0f, AcDungeonSpaces::ESide::PlusY, AcDungeonSpaces::ESide::MinusY},
	{AcDungeonSpaces::ESide::PlusY, 90.0f, AcDungeonSpaces::ESide::PlusX, AcDungeonSpaces::ESide::MinusX},
	{AcDungeonSpaces::ESide::PlusX, 180.0f, AcDungeonSpaces::ESide::MinusY, AcDungeonSpaces::ESide::PlusY},
	{AcDungeonSpaces::ESide::MinusY, 270.0f, AcDungeonSpaces::ESide::MinusX, AcDungeonSpaces::ESide::PlusX}};

static FString ChamberAsset(const TCHAR* Prefix, const TCHAR* Name)
{
	return FString(AcFurnishedChamber::AssetRoot) + Prefix + Name;
}

static FString ChamberModule(const TCHAR* Name)
{
	return FString(AcFurnishedChamber::AssetRoot) + TEXT("Modules/SM_") + Name;
}

bool AcFurnishedChamber::IsPlasterRoom(const TArray<uint32>& Surfaces)
{
	return Surfaces.Contains(AcChamberPlaster) && Surfaces.Contains(AcChamberSlate) &&
		!Surfaces.Contains(AcChamberCorridorStone);
}

bool AcFurnishedChamber::IsUpperStorey(const TArray<uint32>& Surfaces)
{
	return Surfaces.Contains(AcChamberUpperWall) && Surfaces.Contains(AcChamberCapCeiling) &&
		!Surfaces.Contains(AcChamberPlaster);
}

bool AcFurnishedChamber::IsCeilingCap(const FAcEnvCell& Cell)
{
	return Cell.Statics.IsEmpty() && !Cell.Surfaces.IsEmpty() &&
		!Cell.Surfaces.ContainsByPredicate([](uint32 Surface) { return Surface != AcChamberCapCeiling; });
}

static const TCHAR* ChamberOpeningName(const AcDungeonSpaces::FSideEdge& Edge)
{
	if (Edge.Kind == AcDungeonSpaces::EEdge::Solid)
	{
		return TEXT("Solid");
	}
	for (const FAcChamberOpening& Opening : ChamberOpenings)
	{
		if (FMath::Abs(Edge.WidthMeters - Opening.WidthMeters) < AcChamberFitToleranceMeters &&
			FMath::Abs(Edge.HeightMeters - Opening.HeightMeters) < AcChamberFitToleranceMeters &&
			FMath::Abs(Edge.BottomMeters) < AcChamberFitToleranceMeters &&
			FMath::Abs(Edge.CenterMeters) < AcChamberFitToleranceMeters)
		{
			return Opening.Name;
		}
	}
	return nullptr;
}

static TCHAR ChamberEndCode(AcDungeonSpaces::EWallEnd End)
{
	switch (End)
	{
	case AcDungeonSpaces::EWallEnd::Corner: return TEXT('C');
	case AcDungeonSpaces::EWallEnd::Continue: return TEXT('S');
	default: return TEXT('O');
	}
}

/** Lay a module on each walled side; false when a side has an opening the set is not cut for. */
static bool PlanSides(const FAcEnvCell& Cell, const AcDungeonSpaces::FCellEdges& Edges, const TCHAR* Prefix,
	bool bOpenings, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	TFunctionRef<bool(const FAcEnvCell&)> InSpace, AcFurnishedChamber::FRoomPlan& OutPlan)
{
	using namespace AcDungeonSpaces;
	for (const FAcChamberSideFrame& Frame : ChamberSideFrames)
	{
		const FSideEdge& Edge = Edges.Side(Frame.Side);
		if (Edge.Kind == EEdge::Open)
		{
			continue;
		}
		const TCHAR* Opening = bOpenings ? ChamberOpeningName(Edge) : (Edge.Kind == EEdge::Solid ? TEXT("") : nullptr);
		if (!Opening)
		{
			return false; // an opening the modules are not cut for
		}
		const EWallEnd Left = WallEnd(Cell, Edges, Frame.Side, Frame.LeftEnd, FindCell, InSpace);
		const EWallEnd Right = WallEnd(Cell, Edges, Frame.Side, Frame.RightEnd, FindCell, InSpace);
		AcFurnishedChamber::FRoomPlan::FSide& Side = OutPlan.Sides.AddDefaulted_GetRef();
		Side.Module = FName(FString::Printf(TEXT("%s%s%c%c"), Prefix, Opening, ChamberEndCode(Left), ChamberEndCode(Right)));
		Side.YawDegrees = Frame.YawDegrees;
		// Each inside corner is the L end of exactly one of its two walls.
		if (Left == EWallEnd::Corner)
		{
			OutPlan.CornerYawDegrees.Add(Frame.YawDegrees);
		}
	}
	return true;
}

/** A hanging pinned beside a corner keeps its whole picture: the posts are the kit's, not retail's. */
static void ClearHangingCorners(const FAcEnvCell& Cell, TArray<float>& InOutCornerYawDegrees)
{
	constexpr uint32 ScarletHanging = 0x01000EBAu;
	constexpr double PostMeters = 4.8;
	constexpr double ReachMeters = 1.3; // half the 2 m cloth and half the post
	for (const FAcScenePlacement& Static : Cell.Statics)
	{
		if (Static.ModelId != ScarletHanging)
		{
			continue;
		}
		const FVector Hanging = Cell.AcRot.UnrotateVector(Static.AcPos - Cell.AcPos);
		InOutCornerYawDegrees.RemoveAll([&Hanging](float YawDegrees)
		{
			// The module frame's Y is flipped against the cell's.
			const FVector Post = FRotator(0.0, YawDegrees, 0.0).RotateVector(FVector(-PostMeters, -PostMeters, 0.0));
			return FVector2D::Distance(FVector2D(Hanging), FVector2D(Post.X, -Post.Y)) < ReachMeters;
		});
	}
}

// This timber surface is shared across dungeons. Only the two Academy hall layouts
// below it take the starting room's boards and beams.
static bool IsAcademyHallCap(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Cell.ShapeKey != 0x00CA0000 || Cell.Surfaces.Num() != 1 || Cell.Surfaces[0] != 0x0800011F)
	{
		return false;
	}
	if (Cell.Portals.Num() == 1)
	{
		const FAcEnvCell* Hall = FindCell(Cell.Portals[0].OtherCell);
		static const TArray<uint32> HallFinish = {0x080000DC, 0x080000DA, 0x08000034};
		return Hall && Hall->ShapeKey == 0x01D30000 && Hall->Surfaces == HallFinish;
	}
	if (Cell.Portals.Num() != 7)
	{
		return false;
	}
	static const TArray<uint32> BayFinish = {0x080000DA, 0x0800016F, 0x080000DC, 0x080000DD, 0x080000DA};
	uint32 BayParts = 0;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Bay = FindCell(Portal.OtherCell);
		if (!Bay || Bay->ShapeKey < 0x00960000 || Bay->ShapeKey > 0x00960006 || Bay->Surfaces != BayFinish)
		{
			return false;
		}
		BayParts |= 1u << (Bay->ShapeKey - 0x00960000);
	}
	return BayParts == 0x7F;
}

bool AcFurnishedChamber::Plan(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	FRoomPlan& OutPlan)
{
	OutPlan = FRoomPlan();
	if (IsAcademyHallCap(Cell, FindCell))
	{
		OutPlan.bFloor = false;
		OutPlan.bClosedCeiling = true;
		OutPlan.CeilingHeightCm = 0.0f; // the cap's origin is already at ceiling height
		return true;
	}
	using namespace AcDungeonSpaces;
	const bool bRoom = IsPlasterRoom(Cell.Surfaces);
	if (!bRoom && !IsUpperStorey(Cell.Surfaces))
	{
		return false;
	}
	const FCellEdges Edges = Classify(Cell);
	if (Edges.bUnclassified)
	{
		return false;
	}
	if (bRoom)
	{
		if (Edges.bFloorLink)
		{
			return false;
		}
		const FAcEnvCell* Above = Edges.CeilingCell ? FindCell(Edges.CeilingCell) : nullptr;
		OutPlan.bClosedCeiling = Above && IsCeilingCap(*Above);
		OutPlan.bRegionCeiling = Above && HasRegionCeiling(*Above);
		// Inside corners take a post under a closed ceiling, and one running up through the upper
		// storey of a double-height room.
		if (OutPlan.bClosedCeiling)
		{
			OutPlan.CornerModule = ChamberCornerPost;
		}
		else if (Above && IsUpperStorey(Above->Surfaces))
		{
			OutPlan.CornerModule = ChamberTallCornerPost;
		}
		if (!PlanSides(Cell, Edges, TEXT("Side"), true, FindCell,
			[](const FAcEnvCell& Neighbour) { return IsPlasterRoom(Neighbour.Surfaces); }, OutPlan))
		{
			return false;
		}
		ClearHangingCorners(Cell, OutPlan.CornerYawDegrees);
		return true;
	}
	// An upper storey over a dressed room: plaster walls with the oak plate on the storey line, the
	// kit ceiling under its own top, no floor of its own.
	const FAcEnvCell* Below = Edges.bFloorLink ? FindCell(Edges.FloorCell) : nullptr;
	if (!Below || !IsPlasterRoom(Below->Surfaces))
	{
		return false;
	}
	OutPlan.bUpperStorey = true;
	OutPlan.bFloor = false;
	OutPlan.bClosedCeiling = Edges.CeilingCell == 0;
	OutPlan.bRegionCeiling = HasRegionCeiling(Cell);
	OutPlan.CeilingHeightCm = AcChamberUpperHeightCm;
	if (!PlanSides(Cell, Edges, TEXT("Plate"), false, FindCell,
		[](const FAcEnvCell& Neighbour) { return IsUpperStorey(Neighbour.Surfaces); }, OutPlan))
	{
		return false;
	}
	OutPlan.CornerYawDegrees.Reset(); // the ground room's post runs up through this corner
	return true;
}

TArray<FSoftObjectPath> AcFurnishedChamber::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (TConstArrayView<const TCHAR*> Pieces : {MakeArrayView(ChamberRoomPieces), MakeArrayView(ChamberCeilingPieces)})
	{
		for (const TCHAR* Name : Pieces)
		{
			Result.Add(AcTownDecorationAssets::ObjectPath(ChamberAsset(TEXT("SM_"), Name)));
		}
	}
	for (const TCHAR* Name : ChamberSideModules)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(ChamberModule(Name)));
	}
	for (const TCHAR* Name : ChamberPlateModules)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(ChamberModule(Name)));
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(ChamberModule(ChamberCornerPost)));
	Result.Add(AcTownDecorationAssets::ObjectPath(ChamberModule(ChamberTallCornerPost)));
	for (const TCHAR* Name : ChamberShellFinishes)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(ChamberAsset(TEXT("M_"), Name)));
	}
	Result.Append(StripPaths());
	// The room's fixtures load with it, so its door and hearth do not pop in after the walls.
	Result.Append(HearthAssetPaths());
	for (const TPair<FSoftObjectPath, FName>& Piece : DoorPieces())
	{
		Result.Add(Piece.Key);
	}
	return Result;
}

TArray<FSoftObjectPath> AcFurnishedChamber::StripPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const TCHAR* Name : ChamberStrips)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(ChamberModule(Name)));
	}
	return Result;
}

TArray<FSoftObjectPath> AcFurnishedChamber::HearthAssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const TCHAR* Name : ChamberHearthPieces)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(ChamberAsset(TEXT("SM_"), Name)));
	}
	return Result;
}

TArray<TPair<FSoftObjectPath, FName>> AcFurnishedChamber::DoorPieces(uint32 SetupId)
{
	TArray<TPair<FSoftObjectPath, FName>> Result;
	if (SetupId == MembraneDoorSetupId)
	{
		for (int32 Index = 0; Index < 13; ++Index)
		{
			const FString Name = FString::Printf(TEXT("Part%02d"), Index);
			Result.Emplace(AcTownDecorationAssets::ObjectPath(
				TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiMembraneDoor/SM_") + Name), FName(*Name));
		}
		return Result;
	}
	const FString RivetedRoot = FString(AssetRoot) + TEXT("RivetedDoor/SM_");
	if (SetupId == MetalDoorSetupId)
	{
		const TCHAR* const Names[] = {TEXT("MetalPost0"), TEXT("MetalHeader"), TEXT("MetalPost2"), TEXT("Leaf3"), TEXT("Leaf4")};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Names); ++Index)
		{
			Result.Emplace(AcTownDecorationAssets::ObjectPath(RivetedRoot + Names[Index]),
				FName(*FString::Printf(TEXT("Part%02d"), Index)));
		}
		return Result;
	}
	if (SetupId != DoorSetupId)
	{
		return Result;
	}
	for (const TPair<const TCHAR*, const TCHAR*>& Piece : ChamberDoorPieces)
	{
		const FString Name(Piece.Key);
		const FString Path = Name == TEXT("DoorLeaf3") ? RivetedRoot + TEXT("Leaf3")
			: Name == TEXT("DoorLeaf4") ? RivetedRoot + TEXT("Leaf4") : ChamberAsset(TEXT("SM_"), Piece.Key);
		Result.Emplace(AcTownDecorationAssets::ObjectPath(Path), FName(Piece.Value));
	}
	return Result;
}

static bool IsChamberAvailable()
{
	// Native presentation stays whole if any part of the kit is absent.
	for (const FSoftObjectPath& Path : AcFurnishedChamber::AssetPaths())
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

// The kit dresses a native shell that stays drawn with its finishes and stays the room's Lumen
// proxy, so its pieces (and a lifted floor copy) add no distance field or cards of their own (#4127).
static void AddChamberPiece(UStaticMeshComponent& Source, const FString& Path, float YawDegrees = 0.0f,
	const FVector& Offset = FVector::ZeroVector)
{
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Path);
	if (UStaticMeshComponent* Piece = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::SourceProxy, NAME_None,
		FTransform(FRotator(0.0, YawDegrees, 0.0), Offset)))
	{
		Piece->ComponentTags.Add(TEXT("FurnishedChamberAuthored"));
	}
}

bool AcFurnishedChamber::AttachRoom(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const FRoomPlan& Plan,
	const TMap<FName, int32>& Slots)
{
	if (!Shell.GetOwner() || !Shell.GetStaticMesh() || Shell.ComponentHasTag(RoomTag) || !IsChamberAvailable())
	{
		return false;
	}
	for (const FRoomPlan::FSide& Side : Plan.Sides)
	{
		if (!AcTownDecorationAssets::Resolve<UStaticMesh>(ChamberModule(*Side.Module.ToString())))
		{
			return false; // a side the module set does not include keeps the whole room native
		}
	}
	// The native shell keeps its geometry and collision; its plaster and slate take the kit's finishes,
	// chosen by the cell's actual surface in each slot, never by the slot's representative name.
	UMaterialInterface* Plaster = AcTownDecorationAssets::Resolve<UMaterialInterface>(ChamberAsset(TEXT("M_"), TEXT("EarthenPlaster")));
	UMaterialInterface* Backing = AcTownDecorationAssets::Resolve<UMaterialInterface>(ChamberAsset(TEXT("M_"), TEXT("FloorBacking")));
	for (const TPair<FName, int32>& Slot : Slots)
	{
		const int32 MaterialIndex = Shell.GetMaterialIndex(Slot.Key);
		if (MaterialIndex == INDEX_NONE || !Cell.Surfaces.IsValidIndex(Slot.Value))
		{
			continue;
		}
		const uint32 Surface = Cell.Surfaces[Slot.Value];
		if (Surface == AcChamberPlaster || (Plan.bUpperStorey && Surface == AcChamberUpperWall))
		{
			UAcHoltburgPresentationComponent::AddSurface(Shell, MaterialIndex, Plaster);
		}
		else if (Surface == AcChamberSlate || Surface == AcChamberFloorInlay)
		{
			UAcHoltburgPresentationComponent::AddSurface(Shell, MaterialIndex, Backing);
		}
	}
	if (Plan.bFloor)
	{
		for (const TCHAR* Name : ChamberRoomPieces)
		{
			AddChamberPiece(Shell, ChamberAsset(TEXT("SM_"), Name));
		}
	}
	for (const FRoomPlan::FSide& Side : Plan.Sides)
	{
		AddChamberPiece(Shell, ChamberModule(*Side.Module.ToString()), Side.YawDegrees);
	}
	if (Plan.bClosedCeiling && !Plan.bRegionCeiling)
	{
		// The ceiling is fitted under a 6 m room; a lower room's ceiling drops with its top.
		const FVector Drop(0.0, 0.0, Plan.CeilingHeightCm - AcChamberRoomHeightCm);
		for (const TCHAR* Name : ChamberCeilingPieces)
		{
			AddChamberPiece(Shell, ChamberAsset(TEXT("SM_"), Name), 0.0f, Drop);
		}
	}
	if (!Plan.CornerModule.IsNone())
	{
		for (const float Yaw : Plan.CornerYawDegrees)
		{
			AddChamberPiece(Shell, ChamberModule(*Plan.CornerModule.ToString()), Yaw);
		}
	}
	if (Plan.bUpperStorey)
	{
		Shell.SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::UpperStorey, 1.0f);
	}
	Shell.ComponentTags.Add(RoomTag);
	return true;
}

bool AcFurnishedChamber::AttachFloorDecoration(UStaticMeshComponent& Static, double FloorZ, double LiftCm)
{
	UStaticMesh* Mesh = Static.GetStaticMesh();
	if (!Mesh || !Static.GetOwner() || Static.ComponentHasTag(TEXT("FurnishedChamberLifted")))
	{
		return false;
	}
	const FBoxSphereBounds Bounds = Static.Bounds;
	if (Bounds.BoxExtent.Z > AcChamberFlatDecorationCm ||
		FMath::Abs(Bounds.Origin.Z - FloorZ) > AcChamberFlatDecorationCm)
	{
		return false;
	}
	// A placed prop already draws this decoration (the Gharu'ndim rug): it rises onto the kit floor itself. A retail
	// copy lifted over it showed through the thin authored rug.
	if (UAcAuthoredPropComponent::LiftResting(Static, LiftCm))
	{
		Static.ComponentTags.Add(TEXT("FurnishedChamberLifted"));
		return true;
	}
	// A presentation copy lifted onto the kit's floor; the native static keeps its collision and
	// draws again in Classic.
	const FVector Lift = Static.GetComponentTransform().InverseTransformVector(FVector(0.0, 0.0, LiftCm));
	UStaticMeshComponent* Copy = UAcHoltburgPresentationComponent::AddMesh(Static, Static, Mesh, EAcPresentationLighting::SourceProxy, NAME_None, FTransform(Lift));
	if (!Copy)
	{
		return false;
	}
	// The raised copy is the visible receiver. Keep authored floor art on
	// the prop ambient channel even when the native component is hidden.
	AcDungeonAmbientChannels::SelectPropIfAuthored(*Copy, *Mesh);
	for (int32 Slot = 0; Slot < Static.GetNumMaterials(); ++Slot)
	{
		Copy->SetMaterial(Slot, Static.GetMaterial(Slot));
	}
	AcUtil::OptOutOfCameraCollision(*Copy);
	UAcHoltburgPresentationComponent::ReplaceSource(Static, nullptr, EAcPresentationLighting::SourceProxy);
	Static.ComponentTags.Add(TEXT("FurnishedChamberLifted"));
	return true;
}
