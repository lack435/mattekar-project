#include "AcDrudgeHall.h"
#include "AcWorldStreamerTypes.h"

// Two open squares run under the raised hall wall. At one end doors flank the paving,
// at the other two corner bays flank it. The four ground-level joins identify each end.
static bool IsRaisedHallBay(const FAcEnvCell& Floor, const FAcEnvCell& Wall, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	static const TArray<uint32> Paving{0x08000114, 0x08000034};
	static const TArray<uint32> SingleWall{0x08000116, 0x08000034};
	static const TArray<uint32> DoubleWall{0x08000116, 0x080000DD};
	static const TArray<uint32> CornerFinish{0x08000114, 0x08000115, 0x08000034};
	static const TArray<uint32> DoorFinish{0x08000115, 0x08000114, 0x08000034, 0x080000DD};
	static const TArray<uint32> EndFinish{0x08000114, 0x08000115, 0x08000034, 0x080000DD};
	if (Floor.Surfaces != Paving || Floor.Portals.Num() != 5) { return false; }
	const bool bCorners = Wall.ShapeKey == 0x00C50000 && Wall.Surfaces == DoubleWall;
	if (!bCorners && (Wall.ShapeKey != 0x00E40000 || Wall.Surfaces != SingleWall)) { return false; }
	int32 Floors = 0;
	int32 Sides = 0;
	int32 Ends = 0;
	for (const FAcEnvCellPortal& Portal : Floor.Portals)
	{
		const FAcEnvCell* Side = FindCell(Portal.OtherCell);
		if (!Side || !FMath::IsNearlyEqual(Side->AcPos.Z, Floor.AcPos.Z, .01)) { continue; }
		if (Side->ShapeKey == Floor.ShapeKey && Side->Surfaces == Paving) { ++Floors; }
		if (Side->ShapeKey == (bCorners ? 0x00940000 : 0x00CB0000) && Side->Surfaces == (bCorners ? CornerFinish : DoorFinish)) { ++Sides; }
		if (Side->ShapeKey == (bCorners ? 0x000C0000 : 0x00D80000) && Side->Surfaces == (bCorners ? EndFinish : CornerFinish)) { ++Ends; }
	}
	return Floors == 1 && Sides == 2 && Ends == 1;
}

// A shared floor takes the paving identified by the room's upper storey and adjoining bays.
bool AcDrudgeHall::IsOpenRoomFloor(const FAcEnvCell& Cell, const FAcEnvCell& Above, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Cell.ShapeKey != 0x00650000)
	{
		return false;
	}
	static const TArray<uint32> ArcadeStorey{0x08000116, 0x08000034};
	if (IsRaisedHallBay(Cell, Above, FindCell)) { return true; }
	const bool bArcade = Above.ShapeKey == 0x00E40000 && Above.Surfaces == ArcadeStorey;
	// Several portals from each lower bay lead into parts of the same retail bridge span.
	static const TArray<uint32> BridgeFinish{0x08000267, 0x08000266, 0x080000DD, 0x0800016C, 0x08000264};
	const bool bUnderBridge = (Above.ShapeKey >> 16) == 0x02A7 && Above.Surfaces == BridgeFinish;
	const bool bOpenStorey = Above.ShapeKey == 0x006B0000 && Above.Surfaces.Num() == 1 && Above.Surfaces[0] == 0x08000034;
	if (Cell.Portals.Num() != (bUnderBridge ? 9 : 5) || (!bUnderBridge && !bArcade && !bOpenStorey))
	{
		return false;
	}
	static const TArray<uint32> WingFinish{0x0800018B, 0x0800018C, 0x08000034};
	static const TArray<uint32> EntranceFinish{0x0800018B, 0x0800018C, 0x08000034, 0x080000DD};
	static const TArray<uint32> WalledBayFinish{0x08000114, 0x08000115, 0x08000034};
	static const TArray<uint32> DoorwayFinish{0x08000115, 0x08000114, 0x08000034, 0x080000DD};
	int32 Floors = 0;
	int32 WalledBays = 0;
	int32 Wings = 0;
	int32 Entrances = 0;
	int32 PavedArchMouths = 0;
	int32 HallDoorways = 0;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Side = FindCell(Portal.OtherCell);
		if (!Side || !FMath::IsNearlyEqual(Side->AcPos.Z, Cell.AcPos.Z, .01)) { continue; }
		if (Side->ShapeKey == Cell.ShapeKey && Side->Surfaces == Cell.Surfaces) { ++Floors; }
		if (Side->ShapeKey == 0x00D80000 && Side->Surfaces == WalledBayFinish) { ++WalledBays; }
		if (Side->ShapeKey == 0x00CB0000 && Side->Surfaces == DoorwayFinish) { ++HallDoorways; }
		if (bArcade && (Side->ShapeKey == 0x00E60005 || Side->ShapeKey == 0x00D50005) && FloorSlots(*Side))
		{
			++PavedArchMouths;
		}
		if (Side->ShapeKey == 0x00440000 && Side->Surfaces == WingFinish) { ++Wings; }
		if (Side->ShapeKey == 0x000C0000 && Side->Surfaces == EntranceFinish) { ++Entrances; }
	}
	if (bArcade) { return Floors == 1 && PavedArchMouths == 3; }
	if (bUnderBridge) { return Floors == 1 && WalledBays == 2 && HallDoorways == 1; }
	return Floors + WalledBays == 4 || (Wings == 3 && Entrances == 1);
}

/** The cell's neighbour through a portal that stands Step away (metres), or null. */
const FAcEnvCell* AcDrudgeHall::HallNeighbour(const FAcEnvCell& Cell, const FVector& Step, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Other = Portal.OtherCell != 0xFFFF ? FindCell(Portal.OtherCell) : nullptr;
		if (Other && Other->AcPos.Equals(Cell.AcPos + Step, .05))
		{
			return Other;
		}
	}
	return nullptr;
}

// The arcaded hall has two landing-wall storeys between its paired open floor bays and the roof.
// Both take the same clipped masonry as the neighbouring capped bays, including the upper doorway.
bool AcDrudgeHall::IsArcadeWall(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Wall = &Cell;
	if (Cell.ShapeKey != 0x00E40000 && Cell.ShapeKey != 0x00C50000)
	{
		if (Cell.ShapeKey != 0x00130000 && Cell.ShapeKey != 0x00500000) { return false; }
		Wall = HallNeighbour(Cell, FVector(0, 0, -6.0), FindCell);
	}
	if (!Wall || (Wall->ShapeKey != 0x00E40000 && Wall->ShapeKey != 0x00C50000)) { return false; }
	const FAcEnvCell* Floor = HallNeighbour(*Wall, FVector(0, 0, -6.0), FindCell);
	return Floor && AcDrudgeHall::FloorSlots(*Floor) && AcDrudgeHall::IsOpenRoomFloor(*Floor, *Wall, FindCell);
}

// A void below a shared ceiling may open onto several palettes. In the big room the
// four bays around that void carry the hall floor, with two walled bays at a corner.
bool AcDrudgeHall::IsOpenRoomCeiling(const FAcEnvCell& Cell, const FAcEnvCell& Below,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Cell.ShapeKey != 0x00660000) { return false; }
	static const TArray<uint32> FloorFinish{0x08000114, 0x08000034};
	static const TArray<uint32> WallFinish{0x08000114, 0x08000115, 0x08000034};
	int32 Floors = 0;
	int32 Walls = 0;
	for (const FAcEnvCellPortal& Portal : Below.Portals)
	{
		const FAcEnvCell* Side = FindCell(Portal.OtherCell);
		if (!Side || !FMath::IsNearlyEqual(Side->AcPos.Z, Below.AcPos.Z, .01)) { continue; }
		if (Side->ShapeKey == 0x00650000 && Side->Surfaces == FloorFinish) { ++Floors; }
		else if (Side->ShapeKey == 0x00D80000 && Side->Surfaces == WallFinish) { ++Walls; }
		else { return false; }
	}
	return Floors == 4 || (Floors == 2 && Walls == 2);
}

// These rooms share the hall's upper walls and ceiling. Their lower storey carries
// the distinctive floor and wall pair, or just the wall finish of an intermediate storey.
bool AcDrudgeHall::IsOverMarbleRoom(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Below = HallNeighbour(Cell, FVector(0, 0, -6), FindCell);
	return Below && ((Below->Surfaces.Contains(0x08000389) && Below->Surfaces.Contains(0x0800038B)) ||
		Below->Surfaces.Contains(0x0800038C));
}

bool AcDrudgeHall::IsTriangularRoof(const FAcEnvCell& Cell)
{
	return Cell.ShapeKey == 0x016D0000 && Cell.Surfaces.Num() == 1 && Cell.Surfaces[0] == 0x0800011F;
}

// The triangular roof either sits on the floor bay or has one matching diagonal wall between them.
bool AcDrudgeHall::MatchesTriangularBay(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	static const TArray<uint32> FloorFinish{0x08000114, 0x08000115, 0x080000DD};
	static const TArray<uint32> WallFinish{0x08000116, 0x080000DD};
	const FVector Down(0, 0, -6);
	const FAcEnvCell* Below = HallNeighbour(Cell, Down, FindCell);
	if (IsTriangularRoof(Cell))
	{
		if (Below && Below->ShapeKey == 0x01700000 && Below->Surfaces == WallFinish && Below->AcRot.Equals(Cell.AcRot, .001))
		{
			Below = HallNeighbour(*Below, Down, FindCell);
		}
	}
	else
	{
		const FAcEnvCell* Above = HallNeighbour(Cell, -Down, FindCell);
		if (Cell.ShapeKey != 0x01700000 || Cell.Surfaces != WallFinish || !Above || !IsTriangularRoof(*Above) ||
			!Above->AcRot.Equals(Cell.AcRot, .001)) { return false; }
	}
	return Below && Below->ShapeKey == 0x016E0000 && Below->Surfaces == FloorFinish && Below->AcRot.Equals(Cell.AcRot, .001);
}

bool AcDrudgeHall::IsRingHallBend(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	static const TArray<uint32> RoofFinish{0x0800018E, 0x0800011F, 0x080000DD};
	if (Cell.ShapeKey != 0x016F0000 || Cell.Surfaces != RoofFinish || Cell.Portals.Num() != 3)
	{
		return false;
	}
	static const TArray<uint32> FloorFinish{0x08000114, 0x08000115, 0x080000DD};
	bool bHasFloor = false;
	int32 Ends = 0;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (!Other) { return false; }
		if (Other->ShapeKey == 0x016E0000 && Other->Surfaces == FloorFinish &&
			Other->AcPos.Equals(Cell.AcPos - FVector(0, 0, 6), .05))
		{
			bHasFloor = true;
			continue;
		}
		// Each end of the three triangular bays must open into a straight stretch of the ring.
		if (Other->ShapeKey != Cell.ShapeKey || Other->Surfaces != RoofFinish ||
			!Other->Portals.ContainsByPredicate([&FindCell](const FAcEnvCellPortal& Exit)
			{
				const FAcEnvCell* Straight = FindCell(Exit.OtherCell);
				return Straight && Straight->ShapeKey == 0x00BE0000 && Straight->Surfaces == RoofFinish;
			}))
		{
			return false;
		}
		++Ends;
	}
	return bHasFloor && Ends == 2;
}

// The two open squares down the middle of the timber hall share a side. Each also
// opens onto a stair entrance and either two diagonal walls or a wall and an arch.
static const FAcEnvCell* TimberHallCentreCap(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	static const TArray<uint32> Paving{0x08000114, 0x08000034};
	static const TArray<uint32> Diagonal{0x08000114, 0x08000115, 0x080000DD};
	static const TArray<uint32> Entrance{0x08000115, 0x08000114, 0x08000034};
	static const TArray<uint32> Arch{0x08000185, 0x08000115, 0x08000114, 0x080000DD, 0x0800016A};
	if (Cell.ShapeKey != 0x00650000 || Cell.Surfaces != Paving || Cell.Portals.Num() != 5) { return nullptr; }
	const FAcEnvCell* Cap = AcDrudgeHall::HallNeighbour(Cell, FVector(0, 0, 6), FindCell);
	if (!Cap || Cap->ShapeKey != 0x00CA0000 || Cap->Surfaces.Num() != 1 || Cap->Surfaces[0] != 0x0800011F) { return nullptr; }
	int32 Floors = 0;
	int32 Entrances = 0;
	int32 Walls = 0;
	int32 Arches = 0;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Side = FindCell(Portal.OtherCell);
		if (!Side || !FMath::IsNearlyEqual(Side->AcPos.Z, Cell.AcPos.Z, .05)) { continue; }
		if (Side->ShapeKey == Cell.ShapeKey && Side->Surfaces == Paving) { ++Floors; }
		if (Side->ShapeKey == 0x01B90000 && Side->Surfaces == Entrance) { ++Entrances; }
		if (Side->ShapeKey == 0x016E0000 && Side->Surfaces == Diagonal) { ++Walls; }
		if (Side->ShapeKey == 0x009E0001 && Side->Surfaces == Arch) { ++Arches; }
	}
	return Floors == 1 && Entrances == 1 && Walls >= 1 && Walls + Arches == 2 ? Cap : nullptr;
}

bool AcDrudgeHall::AdjoinsRaisedHallBay(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Floor = FindCell(Portal.OtherCell);
		if (!Floor || Floor->ShapeKey != 0x00650000 || !FMath::IsNearlyEqual(Floor->AcPos.Z, Cell.AcPos.Z, .05)) { continue; }
		const FAcEnvCell* Wall = HallNeighbour(*Floor, FVector(0, 0, 6), FindCell);
		if (Wall && IsRaisedHallBay(*Floor, *Wall, FindCell)) { return true; }
	}
	return false;
}

const FAcEnvCell* AcDrudgeHall::ShortChandelierCap(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Cell.ShapeKey != 0x00940000 && Cell.ShapeKey != 0x00CB0000) { return TimberHallCentreCap(Cell, FindCell); }
	// Low side bays open onto the raised hall. Hang each ring from its own timber cap.
	const FAcEnvCell* Cap = HallNeighbour(Cell, FVector(0, 0, 6), FindCell);
	return Cap && Cap->ShapeKey == 0x00CA0000 && Cap->Surfaces.Num() == 1 && Cap->Surfaces[0] == 0x0800011F &&
		AdjoinsRaisedHallBay(Cell, FindCell) ? Cap : nullptr;
}

bool AcDrudgeHall::IsRaisedHallBridge(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	// The walking deck is a placed setup in the upper wall cell. The hall below identifies this layout.
	if (!Cell.Surfaces.Contains(0x0800018E) || !Cell.Statics.ContainsByPredicate([](const FAcScenePlacement& Placement)
	{
		return Placement.ModelId == 0x02000222;
	})) { return false; }
	const FAcEnvCell* Wall = HallNeighbour(Cell, FVector(0, 0, -6), FindCell);
	const FAcEnvCell* Floor = Wall ? HallNeighbour(*Wall, FVector(0, 0, -6), FindCell) : nullptr;
	return Floor && (IsRaisedHallBay(*Floor, *Wall, FindCell) || AdjoinsRaisedHallBay(*Floor, FindCell));
}

const FAcEnvCell* AcDrudgeHall::FloorNeighbour(const FAcEnvCell& Cell, const FVector& Step, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Other = HallNeighbour(Cell, Step, FindCell);
	return Other && IsLowerHallFloor(*Other) ? Other : nullptr;
}

// The low zigzag hall and the timber-roofed corner each have one whole diagonal wall to light.
bool AcDrudgeHall::IsDiagonalTorchBay(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	static const TArray<uint32> FloorFinish{0x08000114, 0x08000115, 0x080000DD};
	static const TArray<uint32> EntranceFinish{0x08000115, 0x08000114, 0x08000034};
	if (Cell.ShapeKey != 0x016E0000 || Cell.Surfaces != FloorFinish) { return false; }
	const FAcEnvCell* Roof = AcDrudgeHall::HallNeighbour(Cell, FVector(0, 0, 6), FindCell);
	if (!Roof || Roof->ShapeKey != 0x016D0000 || Roof->Surfaces.Num() != 1) { return false; }
	const bool bTimberCorner = Roof->Surfaces[0] == 0x0800011F;
	if (!bTimberCorner && Roof->Surfaces[0] != 0x08000468) { return false; }
	const uint32 EntranceShape = bTimberCorner ? 0x01B90000 : 0x01990000;
	int32 Triangles = 0;
	int32 Entrances = 0;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Other = FindCell(Portal.OtherCell);
		if (!Other || !FMath::IsNearlyEqual(Other->AcPos.Z, Cell.AcPos.Z, .05)) { continue; }
		if (Other->ShapeKey == Cell.ShapeKey && Other->Surfaces == FloorFinish) { ++Triangles; }
		if (Other->ShapeKey == EntranceShape && Other->Surfaces == EntranceFinish) { ++Entrances; }
		if (bTimberCorner && TimberHallCentreCap(*Other, FindCell)) { return true; }
	}
	return bTimberCorner ? Triangles == 1 && Entrances == 1 : Triangles + Entrances == 2;
}
