#include "AcDungeonSpaces.h"

// The shared room envelope: walls at +/-5 m (cell-local AC metres).
static constexpr double AcRoomHalfWidthMeters = 5.0;
static constexpr double AcPortalPlaneTolerance = 0.05;
// A side portal this wide spans the whole wall: the neighbour is part of the same open floor.
static constexpr double AcOpenSideWidthMeters = 9.9;

AcDungeonSpaces::FCellEdges AcDungeonSpaces::Classify(const FAcEnvCell& Cell)
{
	FCellEdges Edges;
	Edges.bUnclassified = Cell.Portals.IsEmpty();
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (!Portal.bHasBounds)
		{
			Edges.bUnclassified = true;
			continue;
		}
		const FVector Extent = Portal.Max - Portal.Min;
		if (Extent.Z < AcPortalPlaneTolerance)
		{
			if (Portal.Min.Z > AcPortalPlaneTolerance)
			{
				Edges.CeilingCell = Portal.OtherCell;
			}
			else
			{
				Edges.bFloorLink = true;
				Edges.FloorCell = Portal.OtherCell;
			}
			continue;
		}
		ESide Side = ESide::Count;
		double Width = 0.0;
		double Center = 0.0;
		if (Extent.X < AcPortalPlaneTolerance &&
			FMath::Abs(FMath::Abs(Portal.Min.X) - AcRoomHalfWidthMeters) < AcPortalPlaneTolerance)
		{
			Side = Portal.Min.X > 0.0 ? ESide::PlusX : ESide::MinusX;
			Width = Extent.Y;
			Center = (Portal.Min.Y + Portal.Max.Y) * 0.5;
		}
		else if (Extent.Y < AcPortalPlaneTolerance &&
			FMath::Abs(FMath::Abs(Portal.Min.Y) - AcRoomHalfWidthMeters) < AcPortalPlaneTolerance)
		{
			Side = Portal.Min.Y > 0.0 ? ESide::PlusY : ESide::MinusY;
			Width = Extent.X;
			Center = (Portal.Min.X + Portal.Max.X) * 0.5;
		}
		if (Side == ESide::Count || Edges.Side(Side).Kind != EEdge::Solid)
		{
			// Off the envelope, or a second opening on one wall: this is not a plain room cell.
			Edges.bUnclassified = true;
			continue;
		}
		FSideEdge& Edge = Edges.Sides[static_cast<int32>(Side)];
		Edge.Kind = Width >= AcOpenSideWidthMeters ? EEdge::Open : EEdge::Opening;
		Edge.WidthMeters = static_cast<float>(Width);
		Edge.HeightMeters = static_cast<float>(Extent.Z);
		Edge.BottomMeters = static_cast<float>(Portal.Min.Z);
		Edge.CenterMeters = static_cast<float>(Center);
		Edge.OtherCell = Portal.OtherCell;
	}
	return Edges;
}

// Sides in counter-clockwise order (AC is right-handed, Z up): +X, +Y, -X, -Y.
static const AcDungeonSpaces::ESide AcSidesCounterClockwise[] = {
	AcDungeonSpaces::ESide::PlusX, AcDungeonSpaces::ESide::PlusY,
	AcDungeonSpaces::ESide::MinusX, AcDungeonSpaces::ESide::MinusY};

static int32 AcQuarterTurns(const FAcEnvCell& Cell)
{
	const double Degrees = FMath::RadiansToDegrees(2.0 * FMath::Atan2(Cell.AcRot.Z, Cell.AcRot.W));
	return ((FMath::RoundToInt(Degrees / 90.0) % 4) + 4) % 4;
}

static AcDungeonSpaces::ESide AcTurnSide(AcDungeonSpaces::ESide Side, int32 Turns)
{
	int32 Index = 0;
	while (AcSidesCounterClockwise[Index] != Side)
	{
		++Index;
	}
	return AcSidesCounterClockwise[(((Index + Turns) % 4) + 4) % 4];
}

AcDungeonSpaces::ESide AcDungeonSpaces::ToLandblock(const FAcEnvCell& Cell, ESide Local)
{
	return AcTurnSide(Local, AcQuarterTurns(Cell));
}

AcDungeonSpaces::ESide AcDungeonSpaces::ToLocal(const FAcEnvCell& Cell, ESide Landblock)
{
	return AcTurnSide(Landblock, -AcQuarterTurns(Cell));
}

AcDungeonSpaces::EWallEnd AcDungeonSpaces::WallEnd(const FAcEnvCell& Cell, const FCellEdges& Edges, ESide Wall,
	ESide Toward, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, TFunctionRef<bool(const FAcEnvCell&)> InSpace)
{
	const FSideEdge& Beyond = Edges.Side(Toward);
	if (Beyond.Kind != EEdge::Open)
	{
		return EWallEnd::Corner;
	}
	const FAcEnvCell* Neighbour = FindCell(Beyond.OtherCell);
	if (!Neighbour || !InSpace(*Neighbour))
	{
		return EWallEnd::Outside;
	}
	// The neighbour's wall facing the same way carries this wall on, unless it is open too. A
	// neighbour whose openings are unknown cannot be trusted to carry it.
	const FCellEdges NeighbourEdges = Classify(*Neighbour);
	const ESide Continued = ToLocal(*Neighbour, ToLandblock(Cell, Wall));
	return NeighbourEdges.bUnclassified || NeighbourEdges.Side(Continued).Kind == EEdge::Open
		? EWallEnd::Outside : EWallEnd::Continue;
}
