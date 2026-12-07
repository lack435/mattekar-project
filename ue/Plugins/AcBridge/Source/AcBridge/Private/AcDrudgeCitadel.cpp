#include "AcDrudgeCitadel.h"
#include "AcDrudgeArmory.h"
#include "AcDrudgePassageFit.h"
#include "AcAuthoredPropPolicy.h"
#include "AcDrudgeHall.h"
#include "AcDrudgeGallery.h"
#include "AcDungeonAmbientChannels.h"
#include "AcDrudgeOculusComponent.h"
#include "AcEnvCellProfile.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWallTorchComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Util/AcMeshCollision.h"

namespace
{
struct FDrudgePiece
{
	FName Name;
	FBox Bounds = FBox(EForceInit::ForceInit);
	TArray<AcEnvCellProfile::FFace> Faces;
	TArray<FBox> Openings;
	bool bMirrored = false;
	bool bOpenFloor = false;
	int32 AcQuarterTurns = 0;
};

struct FDrudgeFit
{
	const FDrudgePiece* Piece = nullptr;
	bool bMirrored = false;
};

struct FDrudgeLining
{
	UStaticMesh* Mesh = nullptr;
	FTransform Placement = FTransform::Identity;
	bool bBacking = false;
};
}

static const FName StraightRamp(TEXT("ramp_straight"));
static const FName RampLower(TEXT("ramp_lower"));
static const FName RampUpper(TEXT("ramp_upper"));
static const FName RampLanding(TEXT("ramp_landing"));
static const FName StraightPassage(TEXT("passage_straight"));
static const FName TurningPassage(TEXT("passage_main"));
static const FName ShortPassage(TEXT("passage_branch"));
static const FName PassageEnd(TEXT("passage_end"));
static const FName DoorBay(TEXT("passage_door_bay"));
static const FName TightBend(TEXT("passage_tight_bend"));
static const FName BendEntry(TEXT("passage_bend_entry"));
static const FName BendMiddle(TEXT("passage_bend_middle"));
static const FName BendExit(TEXT("passage_bend_exit"));
static const FName BendLink(TEXT("passage_bend_link"));
static const FName BendReturn(TEXT("passage_bend_return"));
static const FName BendMouth(TEXT("passage_bend_mouth"));
static const FName TeePassage(TEXT("passage_tee"));
static const FName CrossPassage(TEXT("passage_cross"));
static const FName ReverseBranch(TEXT("passage_reverse_branch"));
static const FString JoinedStraightFloor(TEXT("passage_straight_floor_joined"));
static const FString JoinedStraightStone(TEXT("passage_straight_stone_joined"));
static const FString JoinedTurnFloor(TEXT("passage_main_floor_joined"));
static const FString JoinedTurnStone(TEXT("passage_main_stone_joined"));
static const FString JambBack(TEXT("passage_jamb_back"));
static const FString JunctionJoint(TEXT("passage_junction_joint"));
static const FString SecretDoorFacingName(TEXT("secret_door_facing"));
static const FName PassageRoofTag(TEXT("MattekarDrudgePassageRoof"));

/** Two 3 m rises over one 3.33 m bay each, turning on a level bay. Build the profile in the
 * cell's local AC frame; Matches takes its bounds (only) in the reflected shell frame. */
static FDrudgePiece MakeRampPiece(FName Name, bool bMirrored = false)
{
	constexpr double Half = 5.0 / 3.0;
	const double Side = bMirrored ? -1.0 : 1.0;
	const bool bLower = Name == RampLower;
	const bool bUpper = Name == RampUpper;
	const FVector Slope = bLower ? FVector(.9 * Side, 0, 1) : bUpper ? FVector(0, -.9, 1) : FVector(0, 0, 1);
	const FVector FloorNormal = Slope.GetSafeNormal();
	const double FloorDistance = FVector::DotProduct(FloorNormal, FVector(Side * Half, Half, -3));
	const double FloorArea = 4 * Half * Half * Slope.Size();
	FDrudgePiece Result{};
	Result.Name = Name;
	Result.bMirrored = bMirrored;
	Result.Faces = {{0x08000167, FloorNormal, FloorDistance, FloorArea},
		{0x0800016C, -FloorNormal, -FloorDistance - 3 * FloorNormal.Z, FloorArea}};
	const FVector WallA = bLower ? FVector(0, 1, 0) : FVector(Side, 0, 0);
	const FVector WallB = bLower || bUpper ? -WallA : FVector(0, 1, 0);
	for (const FVector& Wall : {WallA, WallB})
	{
		Result.Faces.Add({0x08000168, Wall, -Half, 5});
		Result.Faces.Add({0x0800016B, Wall, -Half, 5});
	}
	const auto AcrossX = [](double X, double Z)
	{
		return FBox(FVector(X, -Half, Z), FVector(X, Half, Z + 3));
	};
	const auto AcrossY = [](double Y, double Z)
	{
		return FBox(FVector(-Half, Y, Z), FVector(Half, Y, Z + 3));
	};
	Result.Openings = {bUpper ? AcrossY(Half, -3) : AcrossX(Side * Half, -3),
		bLower ? AcrossX(Side * 5, -6) : bUpper ? AcrossY(5, 0) : AcrossY(Half, -3)};
	for (const FBox& Opening : Result.Openings)
	{
		Result.Bounds += Opening.Min * FVector(1, -1, 1);
		Result.Bounds += Opening.Max * FVector(1, -1, 1);
	}
	return Result;
}

static const TArray<FDrudgePiece> DrudgePieces = {
#include "AcDrudgeCitadelData.inl"
	MakeRampPiece(RampLower), MakeRampPiece(RampLower, true), MakeRampPiece(RampUpper),
	MakeRampPiece(RampLanding), MakeRampPiece(RampLanding, true),
};

static const FName DrudgeBoundTag(TEXT("MattekarDrudgeCitadelBound"));
static const FName DrudgeLiningTag(TEXT("MattekarDrudgeCitadel"));
static const FName DrudgeRoof(TEXT("room_roof"));
static const FName OpenRoof(TEXT("open_roof"));
static const FName OpenCollar(TEXT("open_collar"));
// A mouth's local AC quarter turn from north. Hall-side paving is chosen in world axes.
static const TCHAR* const MouthSides[] = {TEXT("north"), TEXT("west"), TEXT("south"), TEXT("east")};

static const TCHAR* const DrudgeRoomShell = TEXT("room_shell_");

/** A lower room: its name ends in the sides that have a doorway (room_shell_wen). */
static bool IsRoomShell(FName Piece)
{
	return Piece.ToString().StartsWith(DrudgeRoomShell);
}

/** The room's roof and doorway mouths: the same cells whatever the room's doorways. */
static bool IsRoomPart(FName Piece)
{
	return Piece.ToString().StartsWith(TEXT("room_")) && !IsRoomShell(Piece);
}

/** The saved meshes that line one piece. Surfaces are split so no mesh passes the importer's size cap. */
static TArray<FString> PieceMeshes(const FDrudgePiece& Fit)
{
	const FName Piece = Fit.Name;
	if (IsRoomShell(Piece))
	{
		// The floor is shared; each side takes its wall with a doorway or without, carved in place.
		const FString Doorways = Piece.ToString().RightChop(FCString::Strlen(DrudgeRoomShell));
		const FString Floor = Fit.bOpenFloor ? TEXT("room_shaft_floor_") : TEXT("room_shell_floor_");
		TArray<FString> Result{Floor + TEXT("a"), Floor + TEXT("b")};
		for (const TCHAR Side : {TEXT('w'), TEXT('e'), TEXT('n'), TEXT('s')})
		{
			int32 Found = INDEX_NONE;
			Result.Add(FString::Printf(TEXT("room_shell_wall_%c_%s"), Side,
				Doorways.FindChar(Side, Found) ? TEXT("door") : TEXT("solid")));
		}
		return Result;
	}
	if (Piece == DrudgeRoof)
	{
		return {TEXT("room_roof_timber"), TEXT("room_roof_ceiling"), TEXT("room_roof_iron"), TEXT("room_roof_rest")};
	}
	if (Piece == OpenRoof)
	{
		return {TEXT("room_roof_timber"), TEXT("room_open_roof"), TEXT("room_roof_iron")};
	}
	if (Piece == OpenCollar) { return {TEXT("room_open_collar")}; }
	if (Piece == StraightRamp)
	{
		return {TEXT("ramp_straight_floor"), TEXT("ramp_straight_west"), TEXT("ramp_straight_east"), TEXT("ramp_straight_trim")};
	}
	const FString Name = Piece.ToString();
	if (Piece == DoorBay)
	{
		return {TEXT("passage_branch_floor"), TEXT("door_bay_stone"), TEXT("door_bay_timber")};
	}
	if (Piece == PassageEnd)
	{
		return {TEXT("passage_branch_floor"), TEXT("passage_end_stone"), TEXT("passage_end_timber"), TEXT("passage_end_posts")};
	}
	if (Piece == TeePassage || Piece == CrossPassage)
	{
		return {JoinedStraightFloor, Name + TEXT("_stone"), TEXT("passage_straight_timber")};
	}
	if (Piece == ReverseBranch)
	{
		return {TEXT("passage_branch_floor"), TEXT("passage_arm_stone"), TEXT("passage_branch_timber")};
	}
	if (Name.StartsWith(TEXT("passage_")))
	{
		// A hallway piece: its laid floor, its dressed stone, and its timber (wall plates, beams, boards and iron).
		return {Name + TEXT("_floor"), Name + TEXT("_stone"), Name + TEXT("_timber")};
	}
	// A doorway mouth is one mesh, named as its piece.
	return {Name};
}

/** Bedding is shared by joined variants of the same carving. */
static FString BackingMesh(FName Piece)
{
	if (Piece == DrudgeRoof || Piece == OpenRoof) { return TEXT("room_roof_rest_backing"); }
	if (IsRoomPart(Piece)) { return Piece.ToString() + TEXT("_backing"); }
	if (Piece == ReverseBranch) { Piece = ShortPassage; }
	if (Piece == StraightPassage || Piece == TurningPassage || Piece == ShortPassage || Piece == TeePassage || Piece == CrossPassage)
	{
		return Piece.ToString() + TEXT("_stone_backing");
	}
	return {};
}

/** How far the kit's ceiling timber reaches under the ceiling's top: boards, beams and wall plates
 *  (the passage timber's own depth). */
static constexpr double CeilingTimberDepth = 57.0;

/** The slab is as deep as the ceiling timber under the ceiling's top, which runs from the high end (-Y,
 *  the trim's top) down the floor's full fall (the trim's lowest point, as the floor stands at 0 at the
 *  high end) to +Y. */
FKBoxElem AcDrudgeCitadel::RampCeilingCameraCore(const UStaticMesh& Trim)
{
	const FBox Bounds = Trim.GetBoundingBox();
	const FVector High(Bounds.GetCenter().X, Bounds.Min.Y, Bounds.Max.Z);
	const FVector Low(Bounds.GetCenter().X, Bounds.Max.Y, Bounds.Max.Z + Bounds.Min.Z);
	const FVector Along = (Low - High).GetSafeNormal();
	const FVector Up(0.0, -Along.Z, Along.Y);
	const double Thickness = CeilingTimberDepth * Up.Z;
	FKBoxElem Core(Bounds.GetSize().X, FVector::Distance(High, Low), Thickness);
	Core.Center = (High + Low) / 2.0 - Up * (Thickness / 2.0);
	Core.Rotation = FRotationMatrix::MakeFromYZ(Along, Up).Rotator();
	return Core;
}

// A room entered through its floor has no north doorway. Its solid north wall
// and the two corner seats use the south carving turned through 180 degrees.
static const FString NorthSolidWall(TEXT("room_shell_wall_n_solid"));

static FString DrudgeMesh(const FString& Name)
{
	const FString Prefix = FString(AcDrudgeCitadel::AssetRoot) + TEXT("SM_");
	if (Name.StartsWith(NorthSolidWall))
	{
		return Prefix + TEXT("room_shell_wall_s_solid") + Name.RightChop(NorthSolidWall.Len());
	}
	return Prefix + Name;
}

static const FDrudgePiece* FindPiece(const FAcEnvCell& Cell)
{
	// Every piece wears one of the two wall finishes; most cells in the world wear neither.
	if (!Cell.Surfaces.Contains(0x08000166) && !Cell.Surfaces.Contains(0x08000168))
	{
		return nullptr;
	}
	return DrudgePieces.FindByPredicate([&Cell](const FDrudgePiece& Piece)
	{
		return AcEnvCellProfile::Matches(Cell, Piece.Faces, Piece.Bounds, Piece.Openings);
	});
}

/** The joined paving is authored at the straight's -Y end, against the turn's -X mouth.
 * A half turn fits the other end. If both ends face turns, prefer -Y on both owners. */
static const FAcEnvCell* JoinedTurn(const FAcEnvCell& Straight, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	bool& bOutRotate, bool bJunction = false)
{
	const FAcEnvCell* PositiveEnd = nullptr;
	for (const FAcEnvCellPortal& Portal : Straight.Portals)
	{
		const FAcEnvCell* Turn = FindCell(Portal.OtherCell);
		const FDrudgePiece* Piece = Turn ? FindPiece(*Turn) : nullptr;
		if (!Piece || Piece->Name != TurningPassage)
		{
			continue;
		}
		// The T and crossing use the joined paving turned clockwise, with its woven end at -X.
		if (bJunction && (!Portal.bHasBounds || !FMath::IsNearlyEqual(Portal.Max.X, -5., .002)))
		{
			continue;
		}
		const double End = bJunction ? Portal.Min.X : Portal.Min.Y;
		const FVector Axis = bJunction ? FVector::XAxisVector : FVector::YAxisVector;
		const FVector Forward = Straight.AcRot.RotateVector(Axis * FMath::Sign(End));
		const FVector TurnFacing = Turn->AcRot.RotateVector(FVector::XAxisVector);
		const FAcEnvCellPortal* Back = Turn->Portals.FindByPredicate([&](const FAcEnvCellPortal& Opening)
		{
			return FMath::IsNearlyEqual(Opening.Min.X, -5., .002) &&
				FMath::IsNearlyEqual(Opening.Max.X, -5., .002) && FindCell(Opening.OtherCell) == &Straight;
		});
		if (!Back || !TurnFacing.Equals(Forward, .0002) ||
			!Straight.AcRot.GetUpVector().Equals(Turn->AcRot.GetUpVector(), .0002) ||
			!(Straight.AcPos + Forward * 10.).Equals(Turn->AcPos, .002))
		{
			continue;
		}
		if (End < 0)
		{
			bOutRotate = false;
			return Turn;
		}
		PositiveEnd = Turn;
	}
	bOutRotate = !!PositiveEnd;
	return PositiveEnd;
}

/** Whether Cell opens onto a cell for which Accepts holds. */
static bool HasNeighbour(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	TFunctionRef<bool(const FAcEnvCell&)> Accepts)
{
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (Other && Accepts(*Other))
		{
			return true;
		}
	}
	return false;
}

/** Roofs and lower rooms share a surface table. Only faces drawn by the lower room count here. */
static bool DrawsRoomFinishes(const FAcEnvCell& Room, uint32 Wall, uint32 Floor)
{
	bool bWall = false;
	bool bFloor = false;
	for (const FAcEnvCellPatch& Patch : Room.Patches)
	{
		if (!Room.Surfaces.IsValidIndex(Patch.Slot)) { continue; }
		const uint32 Finish = Room.Surfaces[Patch.Slot];
		bWall |= Finish == Wall && FMath::Abs(Patch.Normal.Z) < .01;
		bFloor |= Finish == Floor && Patch.Normal.Z > .99;
	}
	return bWall && bFloor;
}

/** The cells within one elbow or corner ramp share its placement frame. */
static bool SamePieceFrame(const FAcEnvCell& First, const FAcEnvCell& Second)
{
	return First.AcPos.Equals(Second.AcPos, .002) && First.AcRot.Equals(Second.AcRot, .0001);
}

/** An open vault has a square stone throat leading to the next storey. Its parts share the room frame. */
static bool IsLinedRoom(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, bool bAllowOpenRoof = true)
{
	const FDrudgePiece* Piece = FindPiece(Cell);
	return Piece && IsRoomShell(Piece->Name) && HasNeighbour(Cell, FindCell, [&](const FAcEnvCell& Other)
	{
		const FDrudgePiece* Roof = FindPiece(Other);
		if (!Roof) { return false; }
		if (Roof->Name == DrudgeRoof) { return true; }
		return bAllowOpenRoof && Roof->Name == OpenRoof && SamePieceFrame(Cell, Other) &&
			HasNeighbour(Other, FindCell, [&](const FAcEnvCell& Throat)
			{
				const FDrudgePiece* Collar = FindPiece(Throat);
				return Collar && Collar->Name == OpenCollar && SamePieceFrame(Cell, Throat);
			});
	});
}

static const FAcEnvCell* ElbowPartner(const FAcEnvCell& Cell, FName Name, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (Other && SamePieceFrame(Cell, *Other))
		{
			const FDrudgePiece* Piece = FindPiece(*Other);
			if (Piece && Piece->Name == Name) { return Other; }
		}
	}
	return nullptr;
}

static bool MeetsJoinedStraight(const FAcEnvCell& Main, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	return HasNeighbour(Main, FindCell, [&](const FAcEnvCell& Other)
	{
		const FDrudgePiece* Piece = FindPiece(Other);
		bool bRotate = false;
		const bool bJunction = Piece && (Piece->Name == TeePassage || Piece->Name == CrossPassage);
		return Piece && (Piece->Name == StraightPassage || bJunction) && JoinedTurn(Other, FindCell, bRotate, bJunction) == &Main;
	});
}

/** The short arm owns the overlap only at a collinear end of a T or crossing. */
static bool MeetsJunctionEnd(const FAcEnvCell& Arm, bool bReverse, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const double Sign = bReverse ? -1.0 : 1.0;
	const FVector Facing = Sign * Arm.AcRot.GetAxisY();
	for (const FAcEnvCellPortal& Portal : Arm.Portals)
	{
		if (!Portal.bHasBounds || !FMath::IsNearlyEqual(Portal.Min.Y, Sign * 5., .002)) { continue; }
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (!Other || !Other->AcPos.Equals(Arm.AcPos + Facing * 10., .002) ||
			!Other->AcRot.GetUpVector().Equals(Arm.AcRot.GetUpVector(), .0002) ||
			FMath::Abs(FVector::DotProduct(Other->AcRot.GetAxisX(), Facing)) < .99999) { continue; }
		const FDrudgePiece* Piece = FindPiece(*Other);
		if (Piece && (Piece->Name == TeePassage || Piece->Name == CrossPassage)) { return true; }
	}
	return false;
}

/** Two complete elbows join short arm to short arm. Each keeps its own carved walls;
 * one arm extends its flags into the other. Select the same arm from either side. */
static bool FitsDoubleTurn(const FAcEnvCell& Cell, FName Name, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, bool& bOutExtend)
{
	const FAcEnvCell* Main = Name == TurningPassage ? &Cell : ElbowPartner(Cell, TurningPassage, FindCell);
	const FAcEnvCell* Branch = Name == ShortPassage ? &Cell : ElbowPartner(Cell, ShortPassage, FindCell);
	if (!Main || !Branch || MeetsJoinedStraight(*Main, FindCell)) { return false; }
	const FVector Facing = Branch->AcRot.GetAxisY();
	for (const FAcEnvCellPortal& Portal : Branch->Portals)
	{
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (!Other || !Portal.bHasBounds || !FMath::IsNearlyEqual(Portal.Min.Y, 5., .002) ||
			!Other->AcPos.Equals(Branch->AcPos + 10. * Facing, .002) || !Other->AcRot.GetAxisY().Equals(-Facing, .0002) ||
			!Other->AcRot.GetUpVector().Equals(Branch->AcRot.GetUpVector(), .0002))
		{
			continue;
		}
		const FDrudgePiece* Piece = FindPiece(*Other);
		const FAcEnvCell* FarMain = Piece && Piece->Name == ShortPassage ? ElbowPartner(*Other, TurningPassage, FindCell) : nullptr;
		if (FarMain && !MeetsJoinedStraight(*FarMain, FindCell) && HasNeighbour(*Other, FindCell, [Branch](const FAcEnvCell& Back) { return &Back == Branch; }))
		{
			bOutExtend = FMath::Abs(Facing.Y) > .5 ? Facing.Y > 0 : Facing.X > 0;
			return true;
		}
	}
	return false;
}

bool AcDrudgeCitadel::UsesInnerCornerTorch(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FDrudgePiece* Piece = FindPiece(Cell);
	bool bExtend = false;
	return Piece && Piece->Name == TurningPassage && FitsDoubleTurn(Cell, Piece->Name, FindCell, bExtend) && bExtend;
}

static const FDrudgePiece* CompleteRamp(const FAcEnvCell& Landing, const FDrudgePiece& Piece,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	bool bLower = false;
	bool bUpper = false;
	for (const FAcEnvCellPortal& Portal : Landing.Portals)
	{
		const FAcEnvCell* Flight = FindCell(Portal.OtherCell);
		if (!Flight || !SamePieceFrame(*Flight, Landing))
		{
			return nullptr;
		}
		const FDrudgePiece* Part = FindPiece(*Flight);
		const FAcEnvCellPortal* Inner = Flight->Portals.FindByPredicate([](const FAcEnvCellPortal& Opening)
		{
			return FMath::IsNearlyEqual(Opening.Min.Z, -3., .002);
		});
		const FAcEnvCell* Return = Inner ? FindCell(Inner->OtherCell) : nullptr;
		if (!Part || !Return || !SamePieceFrame(*Return, Landing) || FindPiece(*Return) != &Piece)
		{
			return nullptr;
		}
		const bool bAcrossX = FMath::IsNearlyEqual(Portal.Min.X, Portal.Max.X, .002);
		bLower |= bAcrossX && Part->Name == RampLower && Part->bMirrored == Piece.bMirrored;
		bUpper |= !bAcrossX && Part->Name == RampUpper;
	}
	return bLower && bUpper ? &Piece : nullptr;
}

/** The piece that lines Cell, or none. A room is lined whole or not at all: its lower part needs its roof,
 *  and its roof and doorway mouths need a lower room that has one. The roof and mouths are the same cells
 *  wherever the room stands, whatever its lower part wears, and half a room is worse than none. */
static FDrudgeFit FindLinedPiece(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FDrudgePiece* Piece = FindPiece(Cell);
	if (!Piece)
	{
		return {};
	}
	if (Piece->Name == RampLanding)
	{
		return {CompleteRamp(Cell, *Piece, FindCell), Piece->bMirrored};
	}
	if (Piece->Name == RampLower || Piece->Name == RampUpper)
	{
		for (const FAcEnvCellPortal& Portal : Cell.Portals)
		{
			if (!FMath::IsNearlyEqual(Portal.Min.Z, -3., .002))
			{
				continue;
			}
			const FAcEnvCell* Landing = FindCell(Portal.OtherCell);
			const FDrudgePiece* Part = Landing ? FindPiece(*Landing) : nullptr;
			if (Part && Part->Name == RampLanding && SamePieceFrame(Cell, *Landing)
				&& (Piece->Name == RampUpper || Piece->bMirrored == Part->bMirrored) && CompleteRamp(*Landing, *Part, FindCell))
			{
				return {Piece, Part->bMirrored};
			}
		}
		return {};
	}
	if (IsRoomShell(Piece->Name))
	{
		return {IsLinedRoom(Cell, FindCell) ? Piece : nullptr};
	}
	if ((Piece->Name == DrudgeRoof || Piece->Name == OpenRoof) && HasNeighbour(Cell, FindCell, [&](const FAcEnvCell& Lower)
	{
		// The alternate stone chamber carries both the glazed and open roof.
		// Its walls, floor and upper shaft have their own finish.
		return SamePieceFrame(Cell, Lower) && (DrawsRoomFinishes(Lower, 0x08000268, 0x08000264) ||
			(Piece->Name == DrudgeRoof && DrawsRoomFinishes(Lower, 0x08000166, 0x08000167)));
	}))
	{
		return {Piece};
	}
	if (Piece->Name == OpenCollar || Piece->Name == OpenRoof)
	{
		const auto HasLowerRoom = [&](const FAcEnvCell& Roof)
		{
			return HasNeighbour(Roof, FindCell, [&](const FAcEnvCell& Lower)
			{
				return SamePieceFrame(Roof, Lower) && IsLinedRoom(Lower, FindCell);
			});
		};
		const bool bFits = Piece->Name == OpenRoof ? HasLowerRoom(Cell) :
			HasNeighbour(Cell, FindCell, [&](const FAcEnvCell& Roof)
			{
				const FDrudgePiece* Part = FindPiece(Roof);
				return Part && Part->Name == OpenRoof && SamePieceFrame(Cell, Roof) && HasLowerRoom(Roof);
			});
		return {bFits ? Piece : nullptr};
	}
	if (IsRoomPart(Piece->Name))
	{
		return {HasNeighbour(Cell, FindCell, [&FindCell](const FAcEnvCell& Other) { return IsLinedRoom(Other, FindCell); })
			? Piece : nullptr};
	}
	return {Piece};
}

bool AcDrudgeCitadel::IsStyled(const FAcEnvCell& Cell)
{
	return AcDrudgeArmory::IsCandidate(Cell) || AcDrudgePassageFit::IsCandidate(Cell) || FindPiece(Cell) != nullptr;
}

FName AcDrudgeCitadel::LinedRoomShell(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	// The closed oculus lighting layout owns only rooms with the glass roof.
	const FDrudgePiece* Piece = FindPiece(Cell);
	return Piece && IsLinedRoom(Cell, FindCell, false) ? Piece->Name : NAME_None;
}

TArray<uint16> AcDrudgeCitadel::LinedRoomParts(const FAcEnvCell& Room, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	TArray<uint16> Parts;
	for (const FAcEnvCellPortal& Portal : Room.Portals)
	{
		const FAcEnvCell* Other = Portal.OtherCell != 0xFFFF ? FindCell(Portal.OtherCell) : nullptr;
		const FDrudgePiece* Piece = Other ? FindPiece(*Other) : nullptr;
		if (Piece && IsRoomPart(Piece->Name)) { Parts.AddUnique(Portal.OtherCell); }
	}
	return Parts;
}

TArray<AcDrudgeCitadel::FRoomDoorway> AcDrudgeCitadel::LinedRoomDoorways(const FAcEnvCell& Room,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	TArray<FRoomDoorway> Doorways;
	if (LinedRoomShell(Room, FindCell).IsNone())
	{
		return Doorways;
	}
	const FQuat RoomTurn = Room.AcRot.GetNormalized();
	for (const FAcEnvCellPortal& Portal : Room.Portals)
	{
		const FAcEnvCell* Mouth = Portal.OtherCell != 0xFFFF ? FindCell(Portal.OtherCell) : nullptr;
		const FDrudgePiece* Piece = Mouth ? FindPiece(*Mouth) : nullptr;
		if (!Portal.bHasBounds || !Piece || Piece->Name == DrudgeRoof || !IsRoomPart(Piece->Name))
		{
			continue;
		}
		// The side the doorway opens on: the axis its opening's centre stands out along, in the room's frame.
		const FVector Centre = (Portal.Min + Portal.Max) * 0.5;
		const FVector Outward = FMath::Abs(Centre.X) >= FMath::Abs(Centre.Y)
			? FVector(FMath::Sign(Centre.X), 0, 0) : FVector(0, FMath::Sign(Centre.Y), 0);
		if (Outward.IsNearlyZero())
		{
			continue;
		}
		// The mouth's far opening: its face on the outside, and the cell beyond.
		const FQuat MouthTurn = Mouth->AcRot.GetNormalized();
		for (const FAcEnvCellPortal& Far : Mouth->Portals)
		{
			if (!Far.bHasBounds || Far.OtherCell == 0xFFFF)
			{
				continue;
			}
			const FVector Block = Mouth->AcPos + MouthTurn.RotateVector((Far.Min + Far.Max) * 0.5);
			const FVector Local = RoomTurn.UnrotateVector(Block - Room.AcPos);
			const double Face = FVector::DotProduct(Local, Outward);
			if (Face > FVector::DotProduct(Centre, Outward) + 0.1)
			{
				Doorways.Add({Outward, Face, Portal.OtherCell, Far.OtherCell});
				break;
			}
		}
	}
	return Doorways;
}

bool AcDrudgeCitadel::IsRetiredCornerMarker(const FAcEnvCell& Cell, uint32 ModelId, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	return ModelId == CornerMarkerSetup && CornerPassageBranch(Cell, FindCell).IsSet();
}

TOptional<uint16> AcDrudgeCitadel::CornerPassageBranch(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FDrudgeFit Fit = FindLinedPiece(Cell, FindCell);
	const FAcEnvCell* Branch = Fit.Piece && Fit.Piece->Name == TurningPassage ? ElbowPartner(Cell, ShortPassage, FindCell) : nullptr;
	if (!Branch) { return {}; }
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (Portal.OtherCell != 0xFFFF && FindCell(Portal.OtherCell) == Branch) { return Portal.OtherCell; }
	}
	return {};
}

TArray<FSoftObjectPath> AcDrudgeCitadel::AssetPaths()
{
	TArray<FSoftObjectPath> Result{AcTownDecorationAssets::ObjectPath(DrudgeMesh(TEXT("door_frame")))};
	Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(TEXT("banded_pier"))));
	for (const FDrudgePiece& Piece : DrudgePieces)
	{
		const FString Backing = BackingMesh(Piece.Name);
		if (!Backing.IsEmpty()) { Result.AddUnique(AcTownDecorationAssets::ObjectPath(DrudgeMesh(Backing))); }
		for (const FString& Name : PieceMeshes(Piece))
		{
			Result.AddUnique(AcTownDecorationAssets::ObjectPath(DrudgeMesh(Name)));
			if (Name.StartsWith(TEXT("room_shell_wall_")))
			{
				Result.AddUnique(AcTownDecorationAssets::ObjectPath(DrudgeMesh(Name + TEXT("_lo"))));
				Result.AddUnique(AcTownDecorationAssets::ObjectPath(DrudgeMesh(Name + TEXT("_hi"))));
			}
		}
	}
	AcDrudgeGallery::AppendAssets(Result);
	TArray<FString> RampJoins;
	AcDrudgePassageFit::AppendRampJoinMeshes(RampJoins);
	for (const FString& Name : RampJoins)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(Name)));
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(TEXT("ramp_bed_0"))));
	Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(TEXT("ramp_bed_1"))));
	Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(TEXT("ramp_bed_mirrored_0"))));
	Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(TEXT("ramp_bed_mirrored_1"))));
	Result.Append(UAcDrudgeOculusComponent::AssetPaths());
	for (const FString& Floor : {FString(TEXT("passage_straight_floor")), FString(TEXT("ramp_straight_floor")), JoinedStraightFloor})
	{
		for (const TCHAR* End : {TEXT("_sill_n"), TEXT("_sill_s"), TEXT("_sill_ns")})
		{
			Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(Floor + End)));
		}
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(TEXT("passage_branch_floor_sill_n"))));
	for (const TCHAR* Name : {TEXT("passage_main_stone_double"), TEXT("passage_branch_stone_double"),
		TEXT("passage_branch_floor_double"), TEXT("passage_main_floor_threshold")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(Name)));
	}
	for (const FString& Name : {JoinedStraightFloor, JoinedStraightStone, JoinedTurnFloor, JoinedTurnStone})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(Name)));
	}
	for (const TCHAR* Side : MouthSides)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(FString::Printf(TEXT("room_%s_threshold"), Side))));
		Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(FString::Printf(TEXT("threshold_%s"), Side))));
	}
	for (const TCHAR* End : {TEXT("high"), TEXT("low")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(FString::Printf(TEXT("ramp_straight_jamb_%s"), End))));
		for (const TCHAR* Side : MouthSides)
		{
			Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(FString::Printf(TEXT("ramp_straight_%s_%s"), End, Side))));
		}
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(TEXT("ramp_lower_lintel"))));
	Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(TEXT("ramp_upper_lintel"))));
	Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(JambBack)));
	Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(JunctionJoint)));
	Result.Add(AcTownDecorationAssets::ObjectPath(DrudgeMesh(SecretDoorFacingName)));
	// The hall walls' donor panel shares the kit's folder, finish and loaded set.
	Result.Add(AcDrudgeHall::DonorPath());
	Result.Add(AcDrudgeHall::FloorDonorPath());
	Result.Add(AcDrudgeHall::CeilingDonorPath());
	Result.Add(AcDrudgeHall::DoorwayDonorPath());
	return Result;
}

/** Hides Source behind its saved lining. The lining is shallow dressing: the hidden source stays in
 *  Lumen as its proxy, and gameplay collision stays with the client. */
static bool Line(UMeshComponent& Source, TConstArrayView<FDrudgeLining> Meshes, TArray<UStaticMeshComponent*>& OutAdded)
{
	for (const FDrudgeLining& Lining : Meshes)
	{
		UStaticMeshComponent* Added = Lining.Mesh ? UAcHoltburgPresentationComponent::AddMesh(Source, Source, Lining.Mesh,
			EAcPresentationLighting::SourceProxy, NAME_None, Lining.Placement) : nullptr;
		if (!Added)
		{
			for (UStaticMeshComponent* Created : OutAdded)
			{
				Created->DestroyComponent();
			}
			OutAdded.Reset();
			return false;
		}
		// The dungeon's own ambient, as any lining of a dungeon shell takes; a door frame is no shell.
		Added->SetLightingChannels(true, true, Added->LightingChannels.bChannel2);
		if (Lining.bBacking) { AcUtil::OptOutOfCameraCollision(*Added); }
		Added->ComponentTags.Add(DrudgeLiningTag);
		OutAdded.Add(Added);
	}
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::SourceProxy);
	Source.ComponentTags.Add(DrudgeBoundTag);
	return true;
}

static int32 HallFacing(const FAcEnvCell& Cell, int32 Side, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, bool& bOutJamb)
{
	bOutJamb = false;
	for (const FAcEnvCellPortal& Opening : Cell.Portals)
	{
		if (const FAcEnvCell* Other = FindCell(Opening.OtherCell))
		{
			const int32 Facing = AcDrudgeHall::ThresholdFacing(Cell, Side, Opening, *Other);
			if (Facing != INDEX_NONE && AcDrudgeHall::MatchesSurroundings(*Other, FindCell))
			{
				FVector Foot = (Opening.Min + Opening.Max) * .5;
				Foot.Z = Opening.Min.Z;
				bOutJamb = AcDrudgeHall::HasFloorDoorwayAt(*Other, Cell.AcPos + Cell.AcRot.RotateVector(Foot));
				return Facing;
			}
		}
	}
	return INDEX_NONE;
}

/** Replace a lined mouth's ordinary paving only where its outer portal meets dressed hall flags. */
static int32 ChooseThreshold(FName Piece, const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	TArray<FString>& OutNames, bool& bOutJamb)
{
	if ((Piece != TurningPassage && !IsRoomPart(Piece)) || Piece == DrudgeRoof)
	{
		return INDEX_NONE;
	}
	for (int32 Side = 0; Side < UE_ARRAY_COUNT(MouthSides); ++Side)
	{
		if (Piece == TurningPassage ? Side != 1 : Piece != FName(FString::Printf(TEXT("room_%s"), MouthSides[Side])))
		{
			continue;
		}
		const int32 Facing = HallFacing(Cell, Side, FindCell, bOutJamb);
		if (Facing != INDEX_NONE)
		{
			if (Piece == TurningPassage)
			{
				OutNames[0] = TEXT("passage_main_floor_threshold");
			}
			else
			{
				OutNames = {Piece.ToString() + TEXT("_threshold")};
			}
			OutNames.Add(FString::Printf(TEXT("threshold_%s"), MouthSides[Facing]));
			return Side;
		}
		break;
	}
	return INDEX_NONE;
}

/** The two wall ends share each corner. Only fill a carved torch seat when the
 * native fixture placement in this shell leaves that corner empty. */
static void AddEmptySeats(const FAcEnvCell& Cell, TArray<FString>& Names)
{
	// Low and high ends in the carving frame of the west, east, north and south walls (AC metres).
	const FVector2D LowEnds[] = {{-4.5,-4.5}, {4.5,4.5}, {-4.5,4.5}, {4.5,-4.5}};
	for (int32 Side = 0; Side < UE_ARRAY_COUNT(LowEnds); ++Side)
	{
		for (const bool bHigh : {false, true})
		{
			FVector2D Seat = LowEnds[Side];
			if (bHigh) { Seat[Side < 2 ? 1 : 0] *= -1.; }
			const bool bOccupied = Cell.Statics.ContainsByPredicate([&](const FAcScenePlacement& Prop)
			{
				if (AcAuthoredProp::Role(Prop.ModelId) != AcAuthoredProp::ERole::FortTorch && !UAcWallTorchComponent::IsWallTorchSetup(Prop.ModelId)) { return false; }
				const FVector Local = Cell.AcRot.UnrotateVector(Prop.AcPos - Cell.AcPos);
				return Local.Z > .5 && Local.Z < 2.4 && FVector2D::DistSquared(Seat, FVector2D(Local)) < 1.;
			});
			if (!bOccupied) { Names.Add(Names[2 + Side] + (bHigh ? TEXT("_hi") : TEXT("_lo"))); }
		}
	}
}

using ERampJoin = AcDrudgePassageFit::ERampJoin;

static ERampJoin FindRampJoin(const FAcEnvCell& Ramp, bool bHigh, TFunctionRef<const FAcEnvCell*(uint16)> Find)
{
	for (const FAcEnvCellPortal& Opening : Ramp.Portals)
	{
		if (const FAcEnvCell* Bend = Find(Opening.OtherCell))
		{
			const ERampJoin Join = AcDrudgePassageFit::RampJoin(*Bend, Ramp, bHigh, Find);
			if (Join != ERampJoin::None) { return Join; }
		}
	}
	return ERampJoin::None;
}

static const TCHAR* RampEndName(ERampJoin Join, bool bSill)
{
	switch (Join)
	{
	case ERampJoin::First: return TEXT("first");
	case ERampJoin::Last: return TEXT("last");
	case ERampJoin::Frame: return TEXT("frame");
	default: return bSill ? TEXT("sill") : TEXT("plain");
	}
}

bool AcDrudgeCitadel::Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Shell.ComponentHasTag(DrudgeBoundTag))
	{
		return true;
	}
	if (AcDrudgeArmory::IsCandidate(Cell))
	{
		const TArray<FString> Names = AcDrudgeArmory::Meshes(Cell, FindCell);
		if (Names.IsEmpty()) { return false; }
		TArray<FDrudgeLining> Linings;
		for (const FString& Name : Names)
		{
			Linings.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(Name)), FTransform::Identity, true});
		}
		TArray<UStaticMeshComponent*> Added;
		if (!Line(Shell, Linings, Added)) { return false; }
		Shell.ComponentTags.AddUnique(AcUtil::CameraProxyTag);
		return true;
	}
	if (AcDrudgePassageFit::IsCandidate(Cell))
	{
		TArray<FString> Names = AcDrudgePassageFit::LiningMeshes(Cell, FindCell);
		if (Names.IsEmpty()) { return false; }
		// Passage fits use the native shell's smooth ceiling for the camera. The beamed lining only draws.
		for (const FAcEnvCellPortal& Opening : Cell.Portals)
		{
			const FAcEnvCell* Ramp = FindCell(Opening.OtherCell);
			const FDrudgePiece* Part = Ramp ? FindPiece(*Ramp) : nullptr;
			if (!Part || Part->Name != StraightRamp) { continue; }
			const bool bHigh = FMath::IsNearlyEqual(Ramp->AcPos.Z, Cell.AcPos.Z, .02);
			const ERampJoin Join = AcDrudgePassageFit::RampJoin(Cell, *Ramp, bHigh, FindCell);
			if (Join != ERampJoin::First && Join != ERampJoin::Last) { continue; }
			const FString Prefix = FString(TEXT("joint_")) + Names[0];
			Names[0] = Prefix + TEXT("_body");
			Names.Add(Join == ERampJoin::First ? TEXT("joint_bend_0_stones") : TEXT("joint_bend_2_stones"));
			Names.Add(Prefix + (bHigh ? TEXT("_high") : TEXT("_low")));
			break;
		}
		TArray<FDrudgeLining, TInlineAllocator<3>> Linings;
		const FTransform Placement = AcDrudgePassageFit::NeedsHalfTurn(Cell)
			? FTransform(FRotator(0, 180, 0)) : FTransform::Identity;
		for (const FString& Mesh : Names)
		{
			Linings.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(Mesh)), Placement, true});
		}
		const int32 PostQuarter = AcDrudgePassageFit::ForkPostQuarter(Cell, FindCell);
		if (PostQuarter != INDEX_NONE)
		{
			// Seat the uprights under the wall plates, over the two obliquely cut plinth ends.
			const FTransform Posts(FRotator(0, 90. * PostQuarter, 0), FVector::ZeroVector, FVector(.98, 1., 1.045));
			Linings.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(TEXT("passage_end_posts"))), Posts, true});
		}
		Shell.ComponentTags.AddUnique(AcUtil::CameraProxyTag);
		TArray<UStaticMeshComponent*> Added;
		return Line(Shell, Linings, Added);
	}
	const FDrudgeFit Fit = FindLinedPiece(Cell, FindCell);
	const FDrudgePiece* Piece = Fit.Piece;
	if (!Piece || (Piece->Name == DrudgeRoof && !UAcDrudgeOculusComponent::AreAssetsReady()))
	{
		return false;
	}
	TArray<FString> Names = PieceMeshes(*Piece);
	if (IsRoomShell(Piece->Name)) { AddEmptySeats(Cell, Names); }
	bool bRotateJoinedStraight = false;
	bool bExtendFlags = false;
	if (Piece->Name == StraightPassage && JoinedTurn(Cell, FindCell, bRotateJoinedStraight))
	{
		Names[0] = JoinedStraightFloor;
		Names[1] = JoinedStraightStone;
	}
	else if (Piece->Name == ShortPassage && (ElbowPartner(Cell, TeePassage, FindCell) || ElbowPartner(Cell, CrossPassage, FindCell)))
	{
		Names[1] = TEXT("passage_arm_stone");
	}
	else if (Piece->Name == TurningPassage && MeetsJoinedStraight(Cell, FindCell))
	{
		Names[0] = JoinedTurnFloor;
		Names[1] = JoinedTurnStone;
	}
	else if ((Piece->Name == TurningPassage || Piece->Name == ShortPassage) && FitsDoubleTurn(Cell, Piece->Name, FindCell, bExtendFlags))
	{
		Names[1] += TEXT("_double");
		if (bExtendFlags && Piece->Name == ShortPassage) { Names[0] += TEXT("_double"); }
	}
	bool bHasJamb = false;
	const int32 ThresholdSide = ChooseThreshold(Piece->Name, Cell, FindCell, Names, bHasJamb);
	if ((Piece->Name == RampLower || Piece->Name == RampUpper) && HasNeighbour(Cell, FindCell,
		[&FindCell](const FAcEnvCell& Other)
		{
			const FDrudgePiece* Mouth = FindPiece(Other);
			return Mouth && Mouth->Name != DrudgeRoof && IsRoomPart(Mouth->Name) && FindLinedPiece(Other, FindCell).Piece;
		}))
	{
		Names.Add(Piece->Name.ToString() + TEXT("_lintel"));
	}
	// AC's positive quarter turn is clockwise after reflecting Y into the shell's UE frame.
	FTransform Transform(FRotator(0., -90. * Piece->AcQuarterTurns, 0.));
	if (Piece->Name == DoorBay)
	{
		// The donor's end wall at AC +5/3 m stands at -1 m here. UE reflects AC Y.
		Transform.SetTranslation(FVector(0., 800. / 3., 0.));
	}
	if (Piece->Name == PassageEnd)
	{
		// The saved bay opens at UE Y = -500 cm. A reversed bay opens on the
		// positive-Y side of its centre. Turn its posts and paving as one unit.
		const double OpeningY = -Piece->Openings[0].GetCenter().Y;
		if (OpeningY > Piece->Bounds.GetCenter().Y)
		{
			Transform = FTransform(FRotator(0., 180., 0.), FVector(0., OpeningY * 100. - 500., 0.));
		}
	}
	if (Fit.bMirrored)
	{
		Transform.SetScale3D(FVector(-1, 1, 1));
	}
	TArray<FDrudgeLining> Meshes;
	const bool bJunction = Piece->Name == TeePassage || Piece->Name == CrossPassage;
	const bool bBranch = Piece->Name == ShortPassage || Piece->Name == ReverseBranch;
	const int32 FloorQuarter = bJunction ? 3 : (bRotateJoinedStraight || Piece->Name == ReverseBranch ? 2 : 0);
	TArray<FDrudgeLining, TInlineAllocator<4>> Returns;
	if (Piece->Name == RampUpper)
	{
		const FVector Top = Cell.AcPos + Cell.AcRot.RotateVector(FVector(0, 10, 0));
		for (const FAcEnvCellPortal& Opening : Cell.Portals)
		{
			const FAcEnvCell* Hall = FindCell(Opening.OtherCell);
			if (!Hall || !Hall->AcPos.Equals(Top, .02)) { continue; }
			const FDrudgePiece* Part = FindPiece(*Hall);
			bool bRotated = false;
			bool bJamb = false;
			if (!Part || Part->Name != StraightPassage || JoinedTurn(*Hall, FindCell, bRotated) ||
				HallFacing(*Hall, 0, FindCell, bJamb) != INDEX_NONE || HallFacing(*Hall, 2, FindCell, bJamb) != INDEX_NONE) { continue; }
			const double Along = FVector::DotProduct(Hall->AcRot.GetAxisY(), Cell.AcRot.GetAxisY());
			if (FMath::Abs(Along) > .9999)
			{
				const FString Bed = FString::Printf(TEXT("ramp_bed_%s%d"), Fit.bMirrored ? TEXT("mirrored_") : TEXT(""), Along > 0 ? 0 : 1);
				Returns.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(Bed)), FTransform::Identity, true});
			}
		}
	}
	const bool bFlight = Piece->Name == StraightRamp;
	bool bSplitFlight = false;
	if (bJunction || bBranch || Piece->Name == StraightPassage || bFlight)
	{
		int32 Ends = 0;
		for (int32 End = 0; End < (bBranch ? 1 : 2); ++End)
		{
			const int32 Side = (FloorQuarter + End * 2) % 4;
			const int32 Facing = HallFacing(Cell, Side, FindCell, bHasJamb);
			if (Facing != INDEX_NONE)
			{
				Ends |= 1 << End;
				const TCHAR* FlightEnd = End == 0 ? TEXT("high") : TEXT("low");
				const FString Outer = bFlight ? FString::Printf(TEXT("ramp_straight_%s_%s"), FlightEnd, MouthSides[Facing]) :
					FString::Printf(TEXT("threshold_%s"), MouthSides[Facing]);
				const FTransform Placement = bFlight ? FTransform::Identity : FTransform(FRotator(0, -90.0 * Side, 0));
				Returns.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(Outer)), Placement});
				if (bHasJamb)
				{
					const FString Jamb = bFlight ? FString::Printf(TEXT("ramp_straight_jamb_%s"), FlightEnd) : JambBack;
					Returns.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(Jamb)), Placement, true});
				}
			}
		}
		if (Ends)
		{
			Names[0] += Ends == 3 ? TEXT("_sill_ns") : Ends == 1 ? TEXT("_sill_n") : TEXT("_sill_s");
		}
		if (bFlight)
		{
			const ERampJoin Low = FindRampJoin(Cell, false, FindCell);
			const ERampJoin High = FindRampJoin(Cell, true, FindCell);
			bSplitFlight = Low != ERampJoin::None || High != ERampJoin::None;
			if (bSplitFlight)
			{
				Names = {TEXT("joint_ramp_body_floor"), TEXT("joint_ramp_body_west"), TEXT("joint_ramp_body_east"), TEXT("joint_ramp_body_trim")};
				for (const bool bHigh : {false, true})
				{
					const FString End = FString::Printf(TEXT("joint_ramp_%s_%s"), bHigh ? TEXT("high") : TEXT("low"),
						RampEndName(bHigh ? High : Low, (Ends & (bHigh ? 1 : 2)) != 0));
					Returns.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(End)), Transform});
					Returns.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(End + TEXT("_trim"))), Transform, true});
				}
			}
		}
		if (bBranch && MeetsJunctionEnd(Cell, Piece->Name == ReverseBranch, FindCell))
		{
			Returns.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(JunctionJoint)),
				FTransform(FRotator(0, -90.0 * FloorQuarter, 0)), true});
		}
	}
	const bool bUseNativeCameraWedge = Piece->Name == TightBend || Piece->Name == BendEntry
		|| Piece->Name == BendMiddle || Piece->Name == BendExit || Piece->Name == BendLink || Piece->Name == BendReturn
		|| Piece->Name == BendMouth;
	for (const FString& Name : Names)
	{
		FTransform Placement = Transform;
		if (Name.StartsWith(NorthSolidWall))
		{
			Placement.ConcatenateRotation(FRotator(0., 180., 0.).Quaternion());
		}
		Meshes.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(Name)), Placement, bUseNativeCameraWedge});
	}
	if (FloorQuarter != 0)
	{
		const FQuat Rotation = FRotator(0, -90.0 * FloorQuarter, 0).Quaternion();
		Meshes[0].Placement.SetRotation(Rotation);
		if (!bJunction) { Meshes[1].Placement.SetRotation(Rotation); }
		if (bJunction || bBranch) { Meshes[2].Placement.SetRotation(Rotation); }
	}
	if (ThresholdSide != INDEX_NONE)
	{
		// All hall-side halves are authored facing north. UE reflects AC Y.
		Meshes.Last().Placement.SetRotation(FRotator(0, -90.0 * ThresholdSide, 0).Quaternion());
		if (bHasJamb)
		{
			Returns.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(JambBack)), Meshes.Last().Placement, true});
		}
	}
	const FString Backing = BackingMesh(Piece->Name);
	if (!Backing.IsEmpty())
	{
		const FTransform& Placement = IsRoomPart(Piece->Name) || bJunction ? Transform : Meshes[1].Placement;
		Returns.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(Backing)), Placement, true});
	}
	TArray<UStaticMeshComponent*> Added;
	Meshes.Append(Returns);
	if (!Line(Shell, Meshes, Added))
	{
		return false;
	}
	if (Piece->Name == DrudgeRoof)
	{
		UAcDrudgeOculusComponent::Attach(Shell, *Added[0]);
	}
	if (bUseNativeCameraWedge)
	{
		// The native wedge follows both angled mouths. A roof box would cross them.
		Shell.ComponentTags.AddUnique(AcUtil::CameraProxyTag);
	}
	if (bBranch || bJunction || Piece->Name == StraightPassage || Piece->Name == TurningPassage || Piece->Name == PassageEnd || Piece->Name == DoorBay)
	{
		Added[2]->ComponentTags.Add(PassageRoofTag);
		// The beams hang 25 cm under the boards; the camera meets the roof's box instead (#4401).
		AcUtil::UseBoundsAsCameraCore(*Added[2]);
	}
	if (bFlight && Added[3]->GetStaticMesh())
	{
		// The trim's board courses step down the ramp; the camera meets one sloped slab (#4401).
		const UStaticMesh* FullTrim = Added[3]->GetStaticMesh();
		if (bSplitFlight) { FullTrim = AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(TEXT("ramp_straight_trim"))); }
		if (FullTrim) { AcUtil::UseCameraCore(*Added[3], AcDrudgeCitadel::RampCeilingCameraCore(*FullTrim)); }
	}
	if (ThresholdSide != INDEX_NONE && IsRoomPart(Piece->Name))
	{
		Added[0]->ComponentTags.Add(HallMouthTag);
	}
	return true;
}

void AcDrudgeCitadel::AttachPier(UMeshComponent& Prop, uint32 Model, const FAcEnvCell& Cell)
{
	if (Model != 0x02000292 || Cell.ShapeKey != 0x00650000 || !Cell.Surfaces.Contains(0x08000114) || !Cell.Surfaces.Contains(0x08000034))
	{
		return;
	}
	UStaticMesh* Asset = AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(TEXT("banded_pier")));
	if (UStaticMeshComponent* Pier = UAcHoltburgPresentationComponent::AddMesh(Prop, Prop, Asset, EAcPresentationLighting::SourceProxy))
	{
		AcDungeonAmbientChannels::SelectProp(*Pier);
		UAcHoltburgPresentationComponent::ReplaceSource(Prop, nullptr, EAcPresentationLighting::SourceProxy);
	}
}

bool AcDrudgeCitadel::AttachDoorFrame(UMeshComponent& Frame, uint32 SetupId, const FAcEnvCell& Host,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (SetupId != DoorFrameSetup ||
		(!FindLinedPiece(Host, FindCell).Piece && AcDrudgePassageFit::Choose(Host, FindCell).IsEmpty()))
	{
		return false;
	}
	if (Frame.ComponentHasTag(DrudgeBoundTag))
	{
		return true;
	}
	const FDrudgeLining FrameLining{AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(TEXT("door_frame")))};
	TArray<UStaticMeshComponent*> Added;
	return Line(Frame, MakeArrayView(&FrameLining, 1), Added);
}

const UStaticMeshComponent* AcDrudgeCitadel::FindLining(const AActor& Shell)
{
	if (Shell.IsHidden())
	{
		return nullptr;
	}
	TInlineComponentArray<UStaticMeshComponent*> Parts(&Shell);
	for (const UStaticMeshComponent* Part : Parts)
	{
		if (Part->GetStaticMesh() && Part->ComponentHasTag(DrudgeLiningTag) && Part->IsVisible() && !Part->bHiddenInGame)
		{
			return Part;
		}
	}
	return nullptr;
}

UStaticMesh* AcDrudgeCitadel::SecretDoorFacing()
{
	return AcTownDecorationAssets::Resolve<UStaticMesh>(DrudgeMesh(SecretDoorFacingName));
}

void AcDrudgeCitadel::CoverCeilingBeam(UMeshComponent& Beam, const UMeshComponent& Shell)
{
	// Compare in the roof's frame. A matching model beside a roof or on another
	// storey keeps its native presentation, as does a shell whose lining failed.
	for (const UStaticMeshComponent* Roof : TInlineComponentArray<UStaticMeshComponent*>(Shell.GetOwner()))
	{
		if (!Roof->ComponentHasTag(PassageRoofTag) || !Roof->GetStaticMesh()) { continue; }
		const FBox RoofBox = Roof->GetStaticMesh()->GetBoundingBox();
		const FBox BeamBox = Beam.CalcBounds(Beam.GetComponentTransform().GetRelativeTransform(Roof->GetComponentTransform())).GetBox();
		if (RoofBox.ExpandBy(2.).IsInsideXY(BeamBox.Min) && RoofBox.ExpandBy(2.).IsInsideXY(BeamBox.Max) &&
			FMath::Abs(RoofBox.GetCenter().Z - BeamBox.GetCenter().Z) < 10.)
		{
			UAcHoltburgPresentationComponent::ReplaceSource(Beam, nullptr, EAcPresentationLighting::SourceProxy);
			return;
		}
	}
}
