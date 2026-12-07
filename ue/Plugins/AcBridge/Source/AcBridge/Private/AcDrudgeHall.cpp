#include "AcDrudgeHall.h"
#include "AcDrudgeGallery.h"

#include "AcChandelierChain.h"
#include "AcDungeonPatchMesh.h"
#include "AcDungeonRegionMesh.h"
#include "AcEnvCellPatch.h"
#include "AcTownDecorationAssets.h"
#include "AcWallTorchComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Algo/AnyOf.h"
#include "Collision.h"
#include "Containers/Map.h"
#include "Math/Box.h"
#include "Math/Box2D.h"
#include "Math/IntPoint.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "ProceduralMeshComponent.h"
#include "Templates/Tuple.h"

static constexpr uint32 LowerHallWall = 0x08000115;
static constexpr uint32 LowerHallFloor = 0x08000114;
static constexpr uint32 UpperHallWall = 0x0800018E;
static constexpr uint32 LandingWall = 0x08000116;
static constexpr uint32 UpperHallCeiling = 0x0800011F;

/** The donor panel's width along the wall; it repeats only along, never up. */
static constexpr double PanelWidth = 1000.0;
/** The upper hall wall starts where the lower hall's six metres of panel end. */
static constexpr double UpperRise = 600.0;
/** The native wall stays drawn behind the panel, whose deepest joints lie at the plane. */
static constexpr double StandOff = 0.5;
/** A hall cell has a few walls of about ten metres; past these the cell stays native. */
static constexpr int32 MaximumTiles = 64;
/** The side of a donor square; a ten-metre panel is sixteen of them. */
static constexpr double BinSize = 250.0;
static constexpr int32 MaximumVertices = 1800000;
/** The opening the doorway donor is built round (art-lab hall_doorway.py), metres, and how near a
 *  doorway must come to it. */
static constexpr double DoorwayWidth = 3.3333;
static constexpr double DoorwayHeight = 3.0;
static constexpr double DoorwayTolerance = 0.03;
/** How far under a doorway's foot its quoins are bedded. The donor's sill lies wholly below that: a
 *  doorway standing on a floor is cut off there, and only one raised in its wall keeps the sill. */
static constexpr double DoorwayBedding = 0.022;
/** The upper hall's ceiling over its own floor, and how far the ceiling's planks hang under it: a
 *  chandelier's plate sits on the planks. Metres. */
static constexpr double ChandelierCeiling = 4.0;
static constexpr double LandingStorey = 6.0;
static constexpr double ChandelierPlanks = 0.068;
/** The floor and ceiling donors repeat both ways; cells stand on this grid. */
static constexpr double FloorPeriod = 1000.0;

/** A landing cap is a separate ten-metre square at the origin of its cell. */
static bool IsLandingCap(const FAcEnvCell& Cell)
{
	if (Cell.Surfaces.Num() != 1 || Cell.Surfaces[0] != UpperHallCeiling || Cell.Patches.Num() != 1)
	{
		return false;
	}
	const FAcEnvCellPatch& Cap = Cell.Patches[0];
	if (Cap.Slot != 0 || !Cap.Normal.Equals(-FVector::UpVector, .001) || FMath::Abs(Cap.Distance) > .01 || Cap.Outline.Num() != 4)
	{
		return false;
	}
	uint32 Corners = 0;
	for (const FVector2D& Point : Cap.Outline)
	{
		if (!FMath::IsNearlyEqual(FMath::Abs(Point.X), 5.0, .01) || !FMath::IsNearlyEqual(FMath::Abs(Point.Y), 5.0, .01))
		{
			return false;
		}
		Corners |= 1u << ((Point.X > 0.0 ? 1 : 0) + (Point.Y > 0.0 ? 2 : 0));
	}
	return Corners == 15u;
}

static bool IsHallWall(const FAcEnvCell& Cell, const FAcEnvCellPatch& Patch)
{
	if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || FMath::Abs(Patch.Normal.Z) >= .01)
	{
		return false;
	}
	const uint32 Surface = Cell.Surfaces[Patch.Slot];
	return (Surface == LowerHallWall && Cell.Surfaces.Contains(LowerHallFloor)) ||
		(Surface == UpperHallWall && Cell.Surfaces.Contains(UpperHallCeiling)) || Surface == LandingWall ||
		AcDrudgeGallery::IsDiagonalWall(Cell, Patch.Slot);
}

/** The cell's quarter turn about the vertical (0 to 3), or INDEX_NONE when it stands otherwise. */
static int32 QuarterTurn(const FAcEnvCell& Cell)
{
	const FQuat Turn = Cell.AcRot.GetNormalized();
	if (FMath::Abs(Turn.X) > .001 || FMath::Abs(Turn.Y) > .001)
	{
		return INDEX_NONE;
	}
	const double Quarters = FMath::RadiansToDegrees(2.0 * FMath::Atan2(Turn.Z, Turn.W)) / 90.0;
	const int32 Nearest = FMath::RoundToInt(Quarters);
	return FMath::Abs(Quarters - Nearest) < .002 ? ((Nearest % 4) + 4) % 4 : INDEX_NONE;
}

/** A full open bay can be one quad or several coplanar triangles. Its other storey
 * is checked through the vertical portal before either finish is applied. */
static bool IsOpenHallLevel(const FAcEnvCell& Cell, bool bCeiling)
{
	const uint32 Finish = bCeiling ? UpperHallCeiling : LowerHallFloor;
	if (!Cell.Surfaces.Contains(Finish) || Cell.Surfaces.Contains(bCeiling ? UpperHallWall : LowerHallWall) ||
		QuarterTurn(Cell) == INDEX_NONE)
	{
		return false;
	}
	const FVector Normal = bCeiling ? -FVector::UpVector : FVector::UpVector;
	double TwiceArea = 0.0;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || Cell.Surfaces[Patch.Slot] != Finish || !Patch.Normal.Equals(Normal, .001) ||
			!FMath::IsNearlyEqual(double(Patch.Distance), bCeiling ? -ChandelierCeiling : 0.0, .01) || Patch.Outline.Num() < 3)
		{
			return false;
		}
		double SignedArea = 0.0;
		for (int32 Index = 0; Index < Patch.Outline.Num(); ++Index)
		{
			const FVector2D& Point = Patch.Outline[Index];
			if (FMath::Abs(Point.X) > 5.01 || FMath::Abs(Point.Y) > 5.01)
			{
				return false;
			}
			SignedArea += FVector2D::CrossProduct(Point, Patch.Outline[(Index + 1) % Patch.Outline.Num()]);
		}
		TwiceArea += FMath::Abs(SignedArea);
	}
	return FMath::IsNearlyEqual(TwiceArea, 200.0, .1);
}

static bool IsHallFloor(const FAcEnvCell& Cell, const FAcEnvCellPatch& Patch)
{
	if (Patch.Slot == 0 && AcDrudgeGallery::IsDiagonalDeck(Cell))
	{
		return Patch.Normal.Z > .999 && QuarterTurn(Cell) != INDEX_NONE;
	}
	return Cell.Surfaces.IsValidIndex(Patch.Slot) && Patch.Normal.Z > .999 && Cell.Surfaces[Patch.Slot] == LowerHallFloor &&
		(Cell.Surfaces.Contains(LowerHallWall) || IsOpenHallLevel(Cell, false)) && QuarterTurn(Cell) != INDEX_NONE;
}

static bool IsHallCeiling(const FAcEnvCell& Cell, const FAcEnvCellPatch& Patch)
{
	return Cell.Surfaces.IsValidIndex(Patch.Slot) && Patch.Normal.Z < -.999 && Cell.Surfaces[Patch.Slot] == UpperHallCeiling &&
		(Cell.Surfaces.Contains(UpperHallWall) || IsLandingCap(Cell) || IsOpenHallLevel(Cell, true) ||
			(AcDrudgeHall::IsTriangularRoof(Cell) && FMath::Abs(Patch.Distance) < .001)) && QuarterTurn(Cell) != INDEX_NONE;
}

uint32 AcDrudgeHall::StyledSlots(const FAcEnvCell& Cell)
{
	const uint32 HalfArches = AcDrudgeGallery::HalfArchSlots(Cell);
	uint32 Supported = 0;
	uint32 Unsupported = 0;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Slot >= 32)
		{
			continue;
		}
		const uint32 Bit = 1u << Patch.Slot;
		((HalfArches & Bit) || IsHallWall(Cell, Patch) || IsHallFloor(Cell, Patch) || IsHallCeiling(Cell, Patch) ? Supported : Unsupported) |= Bit;
	}
	// The flat underside of this cap hides the folded faces above it. They share its slot.
	return IsTriangularRoof(Cell) ? Supported : Supported & ~Unsupported;
}

AcDrudgeHall::FCitadelPanels AcDrudgeHall::CitadelPanels(const FAcEnvCell& Cell)
{
	// These vestibule caps draw the shared oak finish alone, so it says nothing about whose vault they close. Every
	// cell of a vault carries the vault's whole surface table, and every vault lists the shared oak, timber and vault
	// walls (0x08000133, 0x08000183, 0x08000184); its floor is what differs. Only a vault paved with the citadel's
	// flagstones takes the citadel's ceiling.
	const bool bVestibuleCap = (Cell.ShapeKey >= 0x0592000A && Cell.ShapeKey <= 0x0592000B) ||
		(Cell.ShapeKey >= 0x0593000F && Cell.ShapeKey <= 0x05930012);
	if (bVestibuleCap && !Cell.Surfaces.Contains(0x08000167))
	{
		return {};
	}
	// Only drawn finishes identify the set. A portal slot can carry a different finish.
	static const TSet<uint32> Finishes{0x0800010B, 0x08000133, 0x08000166, 0x08000167,
		0x08000168, 0x08000169, 0x0800016B, 0x0800016C};
	FCitadelPanels Panels;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Slot >= 32 || !Cell.Surfaces.IsValidIndex(Patch.Slot) || !Finishes.Contains(Cell.Surfaces[Patch.Slot]))
		{
			return {};
		}
		const uint32 Bit = 1u << Patch.Slot;
		Panels.Slots |= Bit;
		const uint32 Finish = Cell.Surfaces[Patch.Slot];
		if (Finish == 0x08000167) { Panels.Flagstones |= Bit; }
		if (Finish == 0x0800016C || Finish == 0x0800010B || Finish == 0x08000169 || Finish == 0x08000133)
		{
			Panels.Timber |= Bit;
		}
	}
	return Panels;
}

/** The styled slots that wear one finish. */
static uint32 StyledSlotsOf(const FAcEnvCell& Cell, uint32 Surface)
{
	const uint32 Styled = AcDrudgeHall::StyledSlots(Cell);
	uint32 Found = 0;
	for (int32 Slot = 0; Slot < FMath::Min(Cell.Surfaces.Num(), 32); ++Slot)
	{
		if ((Styled & (1u << Slot)) && Cell.Surfaces[Slot] == Surface)
		{
			Found |= 1u << Slot;
		}
	}
	return Found;
}

uint32 AcDrudgeHall::FloorSlots(const FAcEnvCell& Cell)
{
	return StyledSlotsOf(Cell, AcDrudgeGallery::IsDiagonalDeck(Cell) ? Cell.Surfaces[0] : LowerHallFloor);
}

uint32 AcDrudgeHall::CeilingSlots(const FAcEnvCell& Cell)
{
	return StyledSlotsOf(Cell, UpperHallCeiling);
}

/** Where the cell's origin lies in a level panel's repeat, on the patch's plane (centimetres). A
 *  ceiling's plane is the floor's seen from below: its second axis runs the other way. */
static FVector2D LevelOrigin(const FAcEnvCell& Cell, int32 Quarter, bool bCeiling)
{
	static constexpr double Cosine[] = {1.0, 0.0, -1.0, 0.0};
	static constexpr double Sine[] = {0.0, 1.0, 0.0, -1.0};
	const FVector2D World(Cell.AcPos.X * 100.0, Cell.AcPos.Y * 100.0);
	// The world's axes seen from the cell: the placement turned back.
	const FVector2D Local(World.X * Cosine[Quarter] + World.Y * Sine[Quarter], -World.X * Sine[Quarter] + World.Y * Cosine[Quarter]);
	return FVector2D(FMath::Fmod(FMath::Fmod(-Local.X, FloorPeriod) + FloorPeriod, FloorPeriod),
		FMath::Fmod(FMath::Fmod(bCeiling ? Local.Y : -Local.Y, FloorPeriod) + FloorPeriod, FloorPeriod));
}

int32 AcDrudgeHall::FloorPlacement(const FAcEnvCell& Cell)
{
	const int32 Quarter = QuarterTurn(Cell);
	if (Quarter == INDEX_NONE)
	{
		return 0;
	}
	const FVector2D Origin = LevelOrigin(Cell, Quarter, false);
	// Whole centimetres: cells stand on the grid or a fixed step off it.
	return 1 + Quarter + 4 * (FMath::RoundToInt(Origin.X) % 1000 + 1000 * (FMath::RoundToInt(Origin.Y) % 1000));
}

bool AcDrudgeHall::IsLowerHallFloor(const FAcEnvCell& Cell)
{
	return Cell.Surfaces.Contains(LowerHallFloor);
}

uint32 AcDrudgeHall::UpperSlots(const FAcEnvCell& Cell)
{
	return StyledSlotsOf(Cell, Cell.Surfaces.Contains(LandingWall) ? LandingWall : UpperHallWall);
}

bool AcDrudgeHall::UsesTallUpperPanel(const FAcEnvCell& Cell)
{
	return Cell.Surfaces.Contains(LandingWall);
}

/** Whether the cell is a whole ten-metre cell under the hall's standard ceiling, and has no wall looking
 *  along either of two world directions (a wall's normal looks into its room). */
static bool IsChandelierCell(const FAcEnvCell& Cell, const FAcEnvCell& CeilingCell, double CeilingHeight,
	const FVector& FirstFacing, const FVector& SecondFacing)
{
	if (QuarterTurn(Cell) == INDEX_NONE)
	{
		return false;
	}
	const FQuat Turn = Cell.AcRot.GetNormalized();
	FBox2D Ceiling(ForceInit);
	double Height = 0.0;
	for (const FAcEnvCellPatch& Patch : CeilingCell.Patches)
	{
		if (IsHallCeiling(CeilingCell, Patch))
		{
			Height = Patch.Normal.Z * Patch.Distance;
			for (const FVector2D& Point : Patch.Outline)
			{
				Ceiling += Point;
			}
		}
	}
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (FMath::Abs(Patch.Normal.Z) < .01)
		{
			const FVector Facing = Turn.RotateVector(Patch.Normal);
			if (FVector::DotProduct(Facing, FirstFacing) > .9 || FVector::DotProduct(Facing, SecondFacing) > .9)
			{
				return false;
			}
		}
	}
	return Ceiling.bIsValid && FMath::Abs(Height + CeilingCell.AcPos.Z - Cell.AcPos.Z - CeilingHeight) <= .05 && Ceiling.Min.Equals(FVector2D(-5.0, -5.0), .05) &&
		Ceiling.Max.Equals(FVector2D(5.0, 5.0), .05);
}

/** A cell's place on the world's ten-metre grid. */
static FIntPoint GridPlace(const FAcEnvCell& Cell)
{
	return FIntPoint(FMath::RoundToInt(Cell.AcPos.X / 10.0), FMath::RoundToInt(Cell.AcPos.Y / 10.0));
}

/** The two-storey landing either has a raised hall floor or an upper wall over a lower hall. */
static bool IsLandingStorey(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (QuarterTurn(Cell) == INDEX_NONE)
	{
		return false;
	}
	const FAcEnvCell* Floor = &Cell;
	if (Cell.Surfaces.Contains(LandingWall))
	{
		Floor = AcDrudgeHall::HallNeighbour(Cell, FVector(0, 0, -LandingStorey), FindCell);
	}
	return Floor && Floor->Surfaces.Contains(LowerHallFloor) && Floor->Surfaces.Contains(LowerHallWall);
}

static const FAcEnvCell* LandingCapAbove(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Cap = AcDrudgeHall::HallNeighbour(Cell, FVector(0, 0, LandingStorey), FindCell);
	return Cap && IsLandingCap(*Cap) && QuarterTurn(*Cap) != INDEX_NONE && IsLandingStorey(Cell, FindCell) ? Cap : nullptr;
}

/** The middle storey of a three-storey hall: landing walls over a lower hall storey and under an upper one. One the gallery
 *  dresses (its whole-walled middle storeys and pit lips, AcDrudgeGallery::IsStyled) is the gallery's; any other, its walls
 *  cut by doorways and windows, takes the clipped panel. */
static bool IsMiddleStorey(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (AcDrudgeGallery::IsStyled(Cell) || !IsLandingStorey(Cell, FindCell))
	{
		return false;
	}
	const FAcEnvCell* Above = AcDrudgeHall::HallNeighbour(Cell, FVector(0, 0, LandingStorey), FindCell);
	return Above && Above->Surfaces.Contains(UpperHallWall) && Above->Surfaces.Contains(UpperHallCeiling) && QuarterTurn(*Above) != INDEX_NONE;
}

bool AcDrudgeHall::MatchesSurroundings(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Cell.Surfaces.Contains(UpperHallWall) && Cell.Surfaces.Contains(UpperHallCeiling) && IsOverMarbleRoom(Cell, FindCell))
	{
		return false;
	}
	if (IsTriangularRoof(Cell))
	{
		return MatchesTriangularBay(Cell, FindCell);
	}
	const bool bOpenCeiling = IsOpenHallLevel(Cell, true);
	if (bOpenCeiling || IsOpenHallLevel(Cell, false))
	{
		const FAcEnvCell* Other = AcDrudgeHall::HallNeighbour(Cell, FVector(0, 0, bOpenCeiling ? -LandingStorey : LandingStorey), FindCell);
		if (bOpenCeiling && Other && Other->ShapeKey == 0x006B0000 && Other->Surfaces.Num() == 1 && Other->Surfaces[0] == 0x08000034)
		{
			if (IsOpenRoomCeiling(Cell, *Other, FindCell)) { return true; }
			// A third storey puts open air directly below the roof. Its perimeter identifies the gallery.
			for (const FAcEnvCellPortal& Portal : Other->Portals)
			{
				const FAcEnvCell* Next = FindCell(Portal.OtherCell);
				if (Next && FMath::IsNearlyEqual(Next->AcPos.Z, Other->AcPos.Z, .01) && AcDrudgeGallery::IsMiddleWall(*Next))
				{
					return true;
				}
			}
		}
		if (!Other) { return false; }
		return IsOpenHallLevel(*Other, !bOpenCeiling) || (!bOpenCeiling &&
			(IsOpenRoomFloor(Cell, *Other, FindCell) || (QuarterTurn(*Other) != INDEX_NONE && IsLandingCap(*Other))));
	}
	if (IsLandingCap(Cell))
	{
		const FAcEnvCell* Below = AcDrudgeHall::HallNeighbour(Cell, FVector(0, 0, -LandingStorey), FindCell);
		return Below && QuarterTurn(Cell) != INDEX_NONE && (IsOpenHallLevel(*Below, false) || LandingCapAbove(*Below, FindCell) == &Cell);
	}
	return !Cell.Surfaces.Contains(LandingWall) || LandingCapAbove(Cell, FindCell) || IsMiddleStorey(Cell, FindCell) ||
		IsArcadeWall(Cell, FindCell) || (Cell.ShapeKey == 0x01700000 && MatchesTriangularBay(Cell, FindCell));
}

/** Walkable patches and walls that enter the height occupied by a player and the hanging fixture.
 * Keep the actual convex outlines so a landing edge or the high end of a ramp can block one side only. */
static void GatherChandelierObstacles(const FAcEnvCell& Cell, double Bottom, double Top, TArray<TArray<FVector>>& OutObstacles)
{
	const FQuat Rotation = Cell.AcRot.GetNormalized();
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Rotation.RotateVector(Patch.Normal).Z < -.001 || Patch.Outline.Num() < 3)
		{
			continue;
		}
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const FVector Across = FVector::CrossProduct(Patch.Normal, Along);
		TArray<FVector> Vertices;
		FBox Bounds(ForceInit);
		for (const FVector2D& Point : Patch.Outline)
		{
			const FVector Local = Patch.Normal * Patch.Distance + Along * Point.X + Across * Point.Y;
			const FVector World = Cell.AcPos + Rotation.RotateVector(Local);
			Vertices.Add(World);
			Bounds += World;
		}
		if (Bounds.Max.Z >= Bottom && Bounds.Min.Z <= Top)
		{
			OutObstacles.Add(MoveTemp(Vertices));
		}
	}
}

static bool ClearChandelierMount(TConstArrayView<const FAcEnvCell*> Bays, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	const AcDrudgeHall::FHangingRule& Rule, double CeilingHeight, FVector& InOutMount)
{
	// The wood hangs about 25 cm below the fixture origin. By default allow 2.5 m standing clearance there
	// and 2 m to either side of the axis for the metre-wide radius, sway and a player at the lip.
	const double Bottom = InOutMount.Z - Rule.Standing;
	const double Top = CeilingHeight - ChandelierPlanks;
	const FVector Extent(Rule.ClearRadius, Rule.ClearRadius, (Top - Bottom) * .5);
	TArray<TArray<FVector>> Obstacles;
	for (const FAcEnvCell* Bay : Bays)
	{
		GatherChandelierObstacles(*Bay, Bottom, Top, Obstacles);
		if (const FAcEnvCell* Below = AcDrudgeHall::HallNeighbour(*Bay, FVector(0, 0, -LandingStorey), FindCell))
		{
			GatherChandelierObstacles(*Below, Bottom, Top, Obstacles);
		}
	}
	// Keep an open junction centred. Try the ceiling seams first, then the interior of each
	// quadrant. Limiting travel (3 m by default) keeps neighbouring ten-metre junctions distinct.
	const FVector2D Offsets[] = {{0, 0}, {-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-1, -1}, {-1, 1}, {1, -1}, {1, 1}};
	for (const FVector2D& Direction : Offsets)
	{
		const FVector2D Offset = Direction * Rule.Travel;
		const FVector Centre(InOutMount.X + Offset.X, InOutMount.Y + Offset.Y, Bottom + Extent.Z);
		if (!Obstacles.ContainsByPredicate([&](const TArray<FVector>& Polygon)
		{
			return FSeparatingAxisPointCheck(Polygon, Centre, Extent, false).bHit;
		}))
		{
			InOutMount.X = Centre.X;
			InOutMount.Y = Centre.Y;
			return true;
		}
	}
	return false;
}

/** The open squares down a diagonal hall sit between two rows of half-cell walls.
 * Their opposite room-facing normals identify the centreline in either diagonal. */
static bool IsDiagonalCentre(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	TArray<FVector, TInlineAllocator<4>> Facings;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		const FAcEnvCell* Side = Portal.OtherCell != 0xFFFF ? FindCell(Portal.OtherCell) : nullptr;
		if (!Side || !Side->Surfaces.Contains(UpperHallWall) || !FMath::IsNearlyEqual(Side->AcPos.Z, Cell.AcPos.Z, .05) ||
			!FMath::IsNearlyEqual(FVector::Dist2D(Side->AcPos, Cell.AcPos), 10.0, .05))
		{
			continue;
		}
		for (const FAcEnvCellPatch& Patch : Side->Patches)
		{
			if (!IsHallWall(*Side, Patch))
			{
				continue;
			}
			const FVector Facing = Side->AcRot.GetNormalized().RotateVector(Patch.Normal);
			if (FMath::Abs(FMath::Abs(Facing.X) - FMath::Abs(Facing.Y)) < .01)
			{
				if (Facings.ContainsByPredicate([&](const FVector& Other) { return FVector::DotProduct(Facing, Other) < -.99; }))
				{
					return true;
				}
				Facings.Add(Facing);
			}
		}
	}
	return false;
}

static bool PlaceLongChandelier(TConstArrayView<const FAcEnvCell*> Bays, const FVector& CeilingPoint,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const AcDrudgeHall::FHangingRule& Rule, FVector& OutLocation)
{
	FVector Mount = CeilingPoint;
	Mount.Z -= ChandelierPlanks + AcChandelierChain::CeilingDropCm(Rule.Chain) / 100.0;
	if (!ClearChandelierMount(Bays, FindCell, Rule, CeilingPoint.Z, Mount))
	{
		return false;
	}
	const FAcEnvCell& Owner = *Bays[0];
	const FVector Hang = Owner.AcRot.GetNormalized().UnrotateVector(Mount - Owner.AcPos);
	OutLocation = FVector(Hang.X, -Hang.Y, Hang.Z) * 100.0;
	return true;
}

bool AcDrudgeHall::ChandelierMount(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const FHangingRule& Rule,
	FVector& OutLocation, const FAcEnvCell* CentredCap)
{
	if (CentredCap)
	{
		const FAcEnvCell* Bays[] = {&Cell, CentredCap};
		return Rule.bOpenBays && PlaceLongChandelier(Bays, CentredCap->AcPos, FindCell, Rule, OutLocation);
	}
	if (Rule.bOpenBays && IsRingHallBend(Cell, FindCell))
	{
		// Incentre of this ten-metre right triangle, clear of its diagonal wall and the two portal edges.
		const double Inset = 5.0 * (FMath::Sqrt(2.0) - 1.0);
		const FVector Ceiling = Cell.AcPos + Cell.AcRot.RotateVector(FVector(Inset, -Inset, ChandelierCeiling));
		const FAcEnvCell* Bay[] = {&Cell};
		return PlaceLongChandelier(Bay, Ceiling, FindCell, Rule, OutLocation);
	}
	if (IsOpenHallLevel(Cell, true))
	{
		const FAcEnvCell* Bay[] = {&Cell};
		return Rule.bOpenBays && MatchesSurroundings(Cell, FindCell) && IsDiagonalCentre(Cell, FindCell) &&
			PlaceLongChandelier(Bay, Cell.AcPos + FVector(0, 0, ChandelierCeiling), FindCell, Rule, OutLocation);
	}
	if (!Rule.bMeetings)
	{
		return false;
	}
	const FVector East(1.0, 0.0, 0.0);
	const FVector North(0.0, 1.0, 0.0);
	// Four cells round the meeting, none walled off from it: this one has no wall to its west or south,
	// the one to its west none to its east or south, and so round.
	const bool bSplit = !Cell.Surfaces.Contains(UpperHallWall);
	const double Height = bSplit ? LandingStorey : ChandelierCeiling;
	auto Fits = [&](const FAcEnvCell& Bay, const FVector& First, const FVector& Second)
	{
		const FAcEnvCell* Cap = bSplit ? LandingCapAbove(Bay, FindCell) : &Bay;
		return Cap && (bSplit || (Bay.Surfaces.Contains(UpperHallWall) && !IsOverMarbleRoom(Bay, FindCell))) &&
			IsChandelierCell(Bay, *Cap, Height, First, Second);
	};
	if (!Fits(Cell, East, North))
	{
		return false;
	}
	// Over a three-storey hall's middle storey the meeting is twelve metres off the floor: the bays below hang their own
	// fixtures there (TallBayMount), and one hung here would float near the ceiling over them.
	if (!bSplit)
	{
		const FAcEnvCell* Below = AcDrudgeHall::HallNeighbour(Cell, FVector(0, 0, -LandingStorey), FindCell);
		if (Below && Below->Surfaces.Contains(LandingWall) && !Below->Surfaces.Contains(LowerHallFloor))
		{
			return false;
		}
	}
	const FAcEnvCell* West = AcDrudgeHall::HallNeighbour(Cell, -10.0 * East, FindCell);
	const FAcEnvCell* South = AcDrudgeHall::HallNeighbour(Cell, -10.0 * North, FindCell);
	const FAcEnvCell* Corner = West ? AcDrudgeHall::HallNeighbour(*West, -10.0 * North, FindCell) : nullptr;
	if (!West || !South || !Corner || !Fits(*West, -East, North) || !Fits(*South, East, -North) ||
		!Fits(*Corner, -East, -North))
	{
		return false;
	}
	const FAcEnvCell* Bays[] = {&Cell, West, South, Corner};
	return PlaceLongChandelier(Bays, Cell.AcPos + FVector(-5.0, -5.0, Height), FindCell, Rule, OutLocation);
}

/** A whole ten-metre hall floor, square to the grid, under no ceiling of its own: the foot of an open bay. */
static bool IsOpenBayFloor(const FAcEnvCell& Cell)
{
	if (QuarterTurn(Cell) == INDEX_NONE)
	{
		return false;
	}
	double TwiceArea = 0.0;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (IsHallCeiling(Cell, Patch))
		{
			return false;
		}
		if (!IsHallFloor(Cell, Patch) || !FMath::IsNearlyZero(double(Patch.Distance), .01))
		{
			continue;
		}
		double SignedArea = 0.0;
		for (int32 Index = 0; Index < Patch.Outline.Num(); ++Index)
		{
			const FVector2D& Point = Patch.Outline[Index];
			if (FMath::Abs(Point.X) > 5.01 || FMath::Abs(Point.Y) > 5.01)
			{
				return false;
			}
			SignedArea += FVector2D::CrossProduct(Point, Patch.Outline[(Index + 1) % Patch.Outline.Num()]);
		}
		TwiceArea += FMath::Abs(SignedArea);
	}
	return FMath::IsNearlyEqual(TwiceArea, 200.0, .1);
}

bool AcDrudgeHall::TallBayMount(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const FHangingRule& Hanging,
	const FTallBayRule& Rule, FVector& OutLocation, EAcChandelierChain& OutChain)
{
	const FAcEnvCell* TallDeck = AcDrudgeGallery::TallArchDeck(Cell, FindCell);
	if (!TallDeck && !IsOpenBayFloor(Cell))
	{
		return false;
	}
	const FIntPoint Place = GridPlace(Cell);
	// The raised hall ends in a single open bay beyond the low side chandeliers.
	if (Rule.Spacing > 1 && !((Place.X + Place.Y) & 1) && !(Cell.ShapeKey == 0x00D80000 && AdjoinsRaisedHallBay(Cell, FindCell)))
	{
		return false;
	}
	// Up the open storeys to the first hall ceiling; a storey with a floor of its own closes the bay.
	TArray<const FAcEnvCell*, TInlineAllocator<4>> Bays{&Cell};
	for (int32 Storey = 0; Storey < 4; ++Storey)
	{
		const FAcEnvCell* Above = AcDrudgeHall::HallNeighbour(*Bays.Last(), FVector(0, 0, LandingStorey), FindCell);
		if (!Above || Above->Patches.ContainsByPredicate([](const FAcEnvCellPatch& Patch) { return Patch.Normal.Z > .999; }))
		{
			return false;
		}
		Bays.Add(Above);
		const FAcEnvCellPatch* Ceiling = Above->Patches.FindByPredicate([Above](const FAcEnvCellPatch& Patch) { return IsHallCeiling(*Above, Patch); });
		if (!Ceiling)
		{
			continue;
		}
		const double CeilingZ = Above->AcPos.Z + Ceiling->Normal.Z * Ceiling->Distance;
		if (CeilingZ - Cell.AcPos.Z < Rule.MinHeight)
		{
			return false;
		}
		FHangingRule Long = Hanging;
		Long.Chain = Rule.Chain;
		if (TallDeck)
		{
			if (!MatchesSurroundings(*Above, FindCell)) { return false; }
			Bays.Add(TallDeck);
		}
		// The square caps beside the diagonal corners sit four metres below the tall hall roof.
		// A storey chain keeps the ring above the walking floor at this lower ceiling.
		if (Long.Chain == EAcChandelierChain::ExtraLong && IsLandingCap(*Above) &&
			FMath::IsNearlyEqual(CeilingZ - Cell.AcPos.Z, 2.0 * LandingStorey, .05) && MatchesSurroundings(*Above, FindCell))
		{
			Long.Chain = EAcChandelierChain::Story;
		}
		if (!PlaceLongChandelier(Bays, FVector(Cell.AcPos.X, Cell.AcPos.Y, CeilingZ), FindCell, Long, OutLocation))
		{
			return false;
		}
		// Retail already hangs something in the bay over it (Underground City's tall coal braziers, 0x02000355): the chain
		// would run through it, and the bay has its light.
		const FVector Hang = Cell.AcPos + Cell.AcRot.GetNormalized().RotateVector(FVector(OutLocation.X, -OutLocation.Y, OutLocation.Z) / 100.0);
		for (const FAcEnvCell* Bay : Bays)
		{
			if (Bay->Statics.ContainsByPredicate([&](const FAcScenePlacement& Static)
			{
				return FVector::Dist2D(Static.AcPos, Hang) < Hanging.ClearRadius && Static.AcPos.Z > Hang.Z - Hanging.Standing;
			}))
			{
				return false;
			}
		}
		OutChain = Long.Chain;
		return true;
	}
	return false;
}

FSoftObjectPath AcDrudgeHall::DonorPath()
{
	return AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_hall_wall"));
}

FSoftObjectPath AcDrudgeHall::FloorDonorPath()
{
	return AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_hall_floor"));
}

FSoftObjectPath AcDrudgeHall::CeilingDonorPath()
{
	return AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_hall_ceiling"));
}

FSoftObjectPath AcDrudgeHall::DoorwayDonorPath()
{
	return AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_hall_doorway"));
}

namespace
{
/** A doorway in a wall: a patch of that wall's plane, the opening's middle along it and its sill (metres),
 *  and whether it is raised in the wall (the upper hall's, over the lower wall) or stands on a floor. */
struct FHallDoorway
{
	int32 Patch = INDEX_NONE;
	double Middle = 0.0;
	double Sill = 0.0;
	bool bRaised = false;
};
}

/** Where a convex outline crosses the line Coordinate[Axis] = At: the span of its other coordinate. */
static bool CrossOutline(const TArray<FVector2D>& Outline, int32 Axis, double At, FVector2D& OutSpan)
{
	OutSpan = FVector2D(TNumericLimits<double>::Max(), TNumericLimits<double>::Lowest());
	int32 Crossings = 0;
	for (int32 Index = 0; Index < Outline.Num(); ++Index)
	{
		const FVector2D& A = Outline[Index];
		const FVector2D& B = Outline[(Index + 1) % Outline.Num()];
		if ((A[Axis] - At) * (B[Axis] - At) < 0.0)
		{
			const double Other = FMath::Lerp(A[1 - Axis], B[1 - Axis], (At - A[Axis]) / (B[Axis] - A[Axis]));
			OutSpan.X = FMath::Min(OutSpan.X, Other);
			OutSpan.Y = FMath::Max(OutSpan.Y, Other);
			++Crossings;
		}
	}
	return Crossings >= 2;
}

int32 AcDrudgeHall::ThresholdFacing(const FAcEnvCell& Mouth, int32 MouthSide, const FAcEnvCellPortal& Opening, const FAcEnvCell& Hall)
{
	const int32 Quarter = QuarterTurn(Mouth);
	const uint32 Floors = FloorSlots(Hall);
	if (!Opening.bHasBounds || Quarter == INDEX_NONE || Floors == 0 ||
		!FMath::IsNearlyEqual(Mouth.AcPos.X, FMath::GridSnap(Mouth.AcPos.X, 10.0), .002) ||
		!FMath::IsNearlyEqual(Mouth.AcPos.Y, FMath::GridSnap(Mouth.AcPos.Y, 10.0), .002))
	{
		return INDEX_NONE;
	}
	const FVector Outward = FQuat(FVector::UpVector, FMath::DegreesToRadians(90.0 * MouthSide)).RotateVector(FVector::YAxisVector);
	FVector Foot = (Opening.Min + Opening.Max) * .5;
	Foot.Z = Opening.Min.Z;
	if (!FMath::IsNearlyEqual(FVector::DotProduct(Foot, Outward), 5.0, .002))
	{
		return INDEX_NONE;
	}
	// Step just into the hall, at both jambs and the centre. An opening above this floor
	// (or beside a cutout) must not acquire a sill bedded on paving that is elsewhere.
	const FVector Along(Outward.Y, -Outward.X, 0);
	for (const double Offset : {-1.64, 0., 1.64})
	{
		const FVector World = Mouth.AcPos + Mouth.AcRot.RotateVector(Foot + Outward * .01 + Along * Offset);
		const FVector Local = Hall.AcRot.UnrotateVector(World - Hall.AcPos);
		if (!Hall.Patches.ContainsByPredicate([&](const FAcEnvCellPatch& Patch)
		{
			if (Patch.Slot >= 32 || !(Floors & (1u << Patch.Slot)) ||
				FMath::Abs(FVector::DotProduct(Patch.Normal, Local) - Patch.Distance) > .003)
			{
				return false;
			}
			const FVector U = AcEnvCellPatch::Along(Patch.Normal);
			const FVector V = FVector::CrossProduct(Patch.Normal, U);
			FVector2D Span = FVector2D::ZeroVector;
			const double Y = FVector::DotProduct(Local, V);
			return CrossOutline(Patch.Outline, 0, FVector::DotProduct(Local, U) + .000001, Span) &&
				Y >= Span.X - .00001 && Y <= Span.Y + .00001;
		}))
		{
			return INDEX_NONE;
		}
	}
	return (Quarter + MouthSide) % 4;
}

/** The doorways of the surround's size in the cell's masked hall walls. A wall with a doorway is
 *  several patches of one plane: where two of them stand apart on the wall's foot and a third closes
 *  the gap overhead, level, there is a doorway. The upper hall's are the same opening on the upper
 *  wall's foot, six metres up: from the hall's floor they are its windows, onto the storey beside it. */
static TArray<FHallDoorway> FindDoorways(const FAcEnvCell& Cell, uint32 Mask)
{
	TArray<FHallDoorway> Result;
	TArray<bool> bGrouped;
	bGrouped.SetNumZeroed(Cell.Patches.Num());
	for (int32 First = 0; First < Cell.Patches.Num(); ++First)
	{
		const FAcEnvCellPatch& Plane = Cell.Patches[First];
		if (bGrouped[First] || Plane.Slot >= 32 || !(Mask & (1u << Plane.Slot)) || !IsHallWall(Cell, Plane))
		{
			continue;
		}
		TArray<int32, TInlineAllocator<8>> Group;
		double Foot = TNumericLimits<double>::Max();
		for (int32 Index = First; Index < Cell.Patches.Num(); ++Index)
		{
			const FAcEnvCellPatch& Patch = Cell.Patches[Index];
			if (!bGrouped[Index] && Patch.Slot == Plane.Slot && FVector::DotProduct(Patch.Normal, Plane.Normal) > .9999 &&
				FMath::Abs(Patch.Distance - Plane.Distance) < .001)
			{
				bGrouped[Index] = true;
				Group.Add(Index);
				for (const FVector2D& Point : Patch.Outline)
				{
					Foot = FMath::Min(Foot, Point.Y);
				}
			}
		}
		// The stretches of wall standing on its foot, in order along it.
		TArray<FVector2D, TInlineAllocator<8>> Standing;
		for (const int32 Index : Group)
		{
			FVector2D Span;
			if (CrossOutline(Cell.Patches[Index].Outline, 1, Foot + .05, Span))
			{
				Standing.Add(Span);
			}
		}
		Standing.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
		for (int32 Index = 0; Index + 1 < Standing.Num(); ++Index)
		{
			const double Left = Standing[Index].Y;
			const double Right = Standing[Index + 1].X;
			if (FMath::Abs(Right - Left - DoorwayWidth) > DoorwayTolerance)
			{
				continue;
			}
			// The wall over the opening begins at one height from side to side.
			bool bLevel = true;
			for (const double Along : {Left + .05, (Left + Right) / 2.0, Right - .05})
			{
				double Head = TNumericLimits<double>::Max();
				for (const int32 Other : Group)
				{
					FVector2D Span;
					if (CrossOutline(Cell.Patches[Other].Outline, 0, Along, Span))
					{
						Head = FMath::Min(Head, Span.X);
					}
				}
				bLevel = bLevel && FMath::Abs(Head - Foot - DoorwayHeight) <= DoorwayTolerance;
			}
			if (bLevel)
			{
				Result.Add({Group[0], (Left + Right) / 2.0, Foot, Cell.Surfaces[Plane.Slot] == UpperHallWall});
			}
		}
	}
	return Result;
}

bool AcDrudgeHall::HasFloorDoorwayAt(const FAcEnvCell& Cell, const FVector& Foot)
{
	const FVector Local = Cell.AcRot.UnrotateVector(Foot - Cell.AcPos);
	for (const FHallDoorway& Doorway : FindDoorways(Cell, StyledSlots(Cell)))
	{
		const FAcEnvCellPatch& Plane = Cell.Patches[Doorway.Patch];
		const FVector Along = AcEnvCellPatch::Along(Plane.Normal);
		const FVector Sill = Plane.Distance * Plane.Normal + Doorway.Middle * Along +
			Doorway.Sill * FVector::CrossProduct(Plane.Normal, Along);
		if (!Doorway.bRaised && Local.Equals(Sill, DoorwayTolerance)) { return true; }
	}
	return false;
}

/** Highest walkable patch below an AC placement. The vertical projection must land inside
 * the patch, so a gallery elsewhere in the cell cannot lend its height to the torch. */
static TOptional<double> FloorUnderTorch(const FAcEnvCell& Cell, const FVector& World)
{
	const FVector Point = Cell.AcRot.UnrotateVector(World - Cell.AcPos);
	TOptional<double> Floor;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Normal.Z < .7)
		{
			continue;
		}
		const double Z = (Patch.Distance - Patch.Normal.X * Point.X - Patch.Normal.Y * Point.Y) / Patch.Normal.Z;
		if (Z > Point.Z || (Floor.IsSet() && Z <= Floor.GetValue()))
		{
			continue;
		}
		const FVector Projected(Point.X, Point.Y, Z);
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const double Across = FVector::DotProduct(Projected, FVector::CrossProduct(Patch.Normal, Along));
		FVector2D Span{FVector2D::ZeroVector};
		if (CrossOutline(Patch.Outline, 0, FVector::DotProduct(Projected, Along) + .000001, Span) &&
			Across >= Span.X - .001 && Across <= Span.Y + .001)
		{
			Floor = Z;
		}
	}
	return Floor.IsSet() ? TOptional<double>(Cell.AcPos.Z + Floor.GetValue()) : TOptional<double>();
}

/** Follow at most two full-width bay joins on this walking level. A narrow door,
 * a horizontal opening into the next storey, or a change of floor stops the search. */
static void GatherTorchBays(const FAcEnvCell& Cell, double Floor, TFunctionRef<const FAcEnvCell*(uint16)> FindCell,
	TArray<const FAcEnvCell*, TInlineAllocator<16>>& OutBays)
{
	OutBays.Add(&Cell);
	int32 First = 0;
	for (int32 Step = 0; Step < 2; ++Step)
	{
		const int32 End = OutBays.Num();
		for (int32 Index = First; Index < End; ++Index)
		{
			const FAcEnvCell& Bay = *OutBays[Index];
			for (const FAcEnvCellPortal& Portal : Bay.Portals)
			{
				const FVector Extent = Portal.Max - Portal.Min;
				if (!Portal.bHasBounds || Portal.OtherCell == 0xFFFF || Extent.Size2D() < 9.9 || Extent.Z < 2.0 ||
					!FMath::IsNearlyEqual(Bay.AcPos.Z + Portal.Min.Z, Floor, .25))
				{
					continue;
				}
				const FAcEnvCell* Other = FindCell(Portal.OtherCell);
				if (Other && Other->Surfaces.Contains(LowerHallFloor) && QuarterTurn(*Other) != INDEX_NONE)
				{
					OutBays.AddUnique(Other);
				}
			}
		}
		First = End;
	}
}

/** Return the cell-local mounting elevation, or no mount when retail already covers it. */
static TOptional<double> LocalTorchRow(const FAcEnvCell& Cell, const FVector& LocalMount, const FVector& LocalNormal,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const AcDrudgeHall::FTorchRule& Rule)
{
	const FVector World = Cell.AcPos + Cell.AcRot.RotateVector(LocalMount);
	const FVector Facing = Cell.AcRot.RotateVector(LocalNormal);
	const TOptional<double> Floor = FloorUnderTorch(Cell, World);
	if (!Floor.IsSet())
	{
		return LocalMount.Z;
	}
	TArray<const FAcEnvCell*, TInlineAllocator<16>> Bays;
	GatherTorchBays(Cell, Floor.GetValue(), FindCell, Bays);
	struct FReference
	{
		double Distance;
		double Height;
		bool bSameWall;
	};
	TArray<FReference, TInlineAllocator<8>> References;
	for (const FAcEnvCell* Bay : Bays)
	{
		for (const FAcScenePlacement& Torch : Bay->Statics)
		{
			const double Distance = FVector::Dist2D(Torch.AcPos, World);
			if (Distance > Rule.RowSearch || !UAcWallTorchComponent::IsWallTorchSetup(Torch.ModelId))
			{
				continue;
			}
			const TOptional<double> Below = FloorUnderTorch(*Bay, Torch.AcPos);
			if (!Below.IsSet() || !FMath::IsNearlyEqual(Below.GetValue(), Floor.GetValue(), .25))
			{
				continue;
			}
			if (Distance < Rule.RowCovers)
			{
				return {};
			}
			const bool bSameWall = FMath::Abs(FVector::DotProduct(Torch.AcPos - World, Facing)) < .45 &&
				FVector::DotProduct(Torch.AcRot.RotateVector(-FVector::YAxisVector), Facing) > .95;
			References.Add({Distance, Torch.AcPos.Z - Below.GetValue(), bSameWall});
		}
	}
	double Height = Rule.Height;
	if (!References.IsEmpty())
	{
		References.Sort([](const FReference& A, const FReference& B)
		{
			if (A.bSameWall != B.bSameWall) { return A.bSameWall; }
			if (A.Distance != B.Distance) { return A.Distance < B.Distance; }
			return A.Height < B.Height;
		});
		const FReference& Nearest = References[0];
		// Two equally local rows at different heights provide no clear reference.
		if (!References.ContainsByPredicate([&](const FReference& Other)
		{
			return Other.bSameWall == Nearest.bSameWall && Other.Distance <= Nearest.Distance + 1.0 &&
				FMath::Abs(Other.Height - Nearest.Height) > .25;
		}))
		{
			Height = Nearest.Height;
		}
	}
	return Floor.GetValue() - Cell.AcPos.Z + Height;
}

/** Where a torch goes on one of the cell's walls: the middle of the first that stands whole there. OutMore, when given,
 *  takes the middles of the cell's other whole walls too. */
static bool WholeWallMount(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const AcDrudgeHall::FTorchRule& Rule,
	bool bMatchRetailRow, FTransform& OutMount, TArray<FTransform>* OutMore = nullptr, bool bSingleWall = false, uint32 WallSurface = LowerHallWall)
{
	bool bFound = false;
	const FIntPoint Place = GridPlace(Cell);
	if (QuarterTurn(Cell) == INDEX_NONE)
	{
		return false;
	}
	const FQuat Turn = Cell.AcRot.GetNormalized();
	// The way each side's wall looks (into the room): west, east, south, north; and the order they are tried in.
	const FVector Looks[] = {FVector(1, 0, 0), FVector(-1, 0, 0), FVector(0, 1, 0), FVector(0, -1, 0)};
	const int32 EvenOrder[] = {0, 1, 2, 3};
	const int32 OddOrder[] = {3, 2, 1, 0};
	const int32* Order = (Place.X & 1) ? OddOrder : EvenOrder;
	for (const int32 Side : MakeArrayView(Order, bSingleWall ? 1 : 4))
	{
		// The side's wall: every patch of the chosen wall finish on one plane looking that way.
		const FAcEnvCellPatch* Plane = nullptr;
		FVector2D Along(TNumericLimits<double>::Max(), TNumericLimits<double>::Lowest());
		double Foot = TNumericLimits<double>::Max();
		for (const FAcEnvCellPatch& Patch : Cell.Patches)
		{
			if (!IsHallWall(Cell, Patch) || Cell.Surfaces[Patch.Slot] != WallSurface ||
				(!bSingleWall && FVector::DotProduct(Turn.RotateVector(Patch.Normal), Looks[Side]) < .999) ||
				(Plane && FMath::Abs(Patch.Distance - Plane->Distance) > .001))
			{
				continue;
			}
			Plane = Plane ? Plane : &Patch;
			for (const FVector2D& Point : Patch.Outline)
			{
				Along.X = FMath::Min(Along.X, Point.X);
				Along.Y = FMath::Max(Along.Y, Point.X);
				Foot = FMath::Min(Foot, Point.Y);
			}
		}
		if (!Plane)
		{
			continue;
		}
		// Whole at the torch's height for its clearance to either side of the wall's middle.
		const double Middle = (Along.X + Along.Y) / 2.0;
		const FVector Run = AcEnvCellPatch::Along(Plane->Normal);
		FVector Point = Plane->Normal * (Plane->Distance + Rule.StandOff) + Run * Middle + FVector(0, 0, Foot + Rule.Height);
		if (bMatchRetailRow)
		{
			const TOptional<double> Z = LocalTorchRow(Cell, Point, Plane->Normal, FindCell, Rule);
			if (!Z.IsSet()) { continue; }
			Point.Z = Z.GetValue();
		}
		TArray<FVector2D, TInlineAllocator<8>> Spans;
		for (const FAcEnvCellPatch& Patch : Cell.Patches)
		{
			FVector2D Span;
			if (Patch.Slot == Plane->Slot && FVector::DotProduct(Patch.Normal, Plane->Normal) > .9999 &&
				FMath::Abs(Patch.Distance - Plane->Distance) <= .001 && CrossOutline(Patch.Outline, 1, Point.Z, Span))
			{
				Spans.Add(Span);
			}
		}
		Spans.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
		double Reached = Middle - Rule.Clearance;
		for (const FVector2D& Span : Spans)
		{
			if (Span.X <= Reached + .01)
			{
				Reached = FMath::Max(Reached, Span.Y);
			}
		}
		if (Reached < Middle + Rule.Clearance)
		{
			continue;
		}
		// The cell's (x, y, z) is the mesh's (x, -y, z); the torch looks along its own +Y.
		const double Facing = FMath::RadiansToDegrees(FMath::Atan2(-Plane->Normal.Y, Plane->Normal.X));
		const FTransform Mount(FRotator(0.0, Facing - 90.0, 0.0), FVector(Point.X, -Point.Y, Point.Z) * 100.0);
		if (bFound)
		{
			OutMore->Add(Mount);
			continue;
		}
		OutMount = Mount;
		bFound = true;
		if (!OutMore)
		{
			return true;
		}
	}
	return bFound;
}

bool AcDrudgeHall::TorchMount(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const FTorchRule& Rule,
	FTransform& OutMount, TArray<FTransform>* OutMore)
{
	if (IsRaisedHallBridge(Cell, FindCell)) { return WholeWallMount(Cell, FindCell, Rule, true, OutMount, nullptr, false, UpperHallWall); }
	if (IsDiagonalTorchBay(Cell, FindCell))
	{
		return WholeWallMount(Cell, FindCell, Rule, true, OutMount, nullptr, /*bSingleWall*/ true);
	}
	if (!Cell.Surfaces.Contains(LowerHallFloor) || !WholeWallMount(Cell, FindCell, Rule, true, OutMount))
	{
		return false;
	}
	const FIntPoint Place = GridPlace(Cell);
	if (Rule.Spacing <= 1 || ((Place.X + Place.Y) & 1))
	{
		return true;
	}
	const FVector Steps[] = {FVector(-10, 0, 0), FVector(10, 0, 0), FVector(0, -10, 0), FVector(0, 10, 0)};
	// The spacing leaves an even cell's stretch to its neighbours: one with no neighbour on its level that could light a wall
	// (a landing over open bays, the Underground City's 0x01E902A5) lights its own.
	if (!Algo::AnyOf(Steps, [&](const FVector& Step)
	{
		const FAcEnvCell* Neighbour = FloorNeighbour(Cell, Step, FindCell);
		FTransform Unused{FTransform::Identity};
		return Neighbour && WholeWallMount(*Neighbour, FindCell, Rule, false, Unused);
	}))
	{
		// Alone on its level, it lights each of its whole walls: one torch leaves the far side of the room black.
		if (OutMore)
		{
			FTransform First{FTransform::Identity};
			WholeWallMount(Cell, FindCell, Rule, true, First, OutMore);
		}
		return true;
	}
	// Nor does a neighbour on its level light a torch near this one's wall (a retail torch covers the neighbour's, or the
	// neighbour's stands on a far wall): the gap is the even cell's to light (the Underground City's 0x01E901CC). Along one
	// wall the spacing puts the neighbour's torch ten metres off.
	auto InBlock = [](const FAcEnvCell& Owner, const FTransform& Mount)
	{
		const FVector Local = Mount.GetLocation() / 100.0;
		return Owner.AcPos + Owner.AcRot.GetNormalized().RotateVector(FVector(Local.X, -Local.Y, Local.Z));
	};
	const FVector Own = InBlock(Cell, OutMount);
	if (!Algo::AnyOf(Steps, [&](const FVector& Step)
	{
		const FAcEnvCell* Neighbour = FloorNeighbour(Cell, Step, FindCell);
		FTransform Theirs{FTransform::Identity};
		return Neighbour && WholeWallMount(*Neighbour, FindCell, Rule, true, Theirs) && FVector::Dist(InBlock(*Neighbour, Theirs), Own) < 10.5;
	}))
	{
		return true;
	}
	if (!Rule.bHandOff)
	{
		return false;
	}
	// An even cell lights only a torch handed on: by a neighbour at the hall's edge (it has a wall) that has
	// no whole wall, whose first neighbour with one, west, east, south, north, is this cell.
	for (const FVector& Step : Steps)
	{
		const FAcEnvCell* Giver = FloorNeighbour(Cell, Step, FindCell);
		FTransform Unused{FTransform::Identity};
		if (!Giver || !Giver->Surfaces.Contains(LowerHallWall) || WholeWallMount(*Giver, FindCell, Rule, false, Unused))
		{
			continue;
		}
		for (const FVector& From : Steps)
		{
			const FAcEnvCell* Heir = FloorNeighbour(*Giver, From, FindCell);
			if (Heir && WholeWallMount(*Heir, FindCell, Rule, false, Unused))
			{
				if (Heir->AcPos.Equals(Cell.AcPos, .05))
				{
					return true;
				}
				break;
			}
		}
	}
	return false;
}

void AcDrudgeHall::DoorwayTorchMounts(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, const FTorchRule& Rule,
	TArray<FTransform>& OutMounts, bool bBridgeDeck)
{
	if (Rule.DoorwayFlank <= 0.0 || (!bBridgeDeck && !Cell.Surfaces.Contains(LowerHallFloor)) || QuarterTurn(Cell) == INDEX_NONE)
	{
		return;
	}
	// The hall torches standing by: this cell's and its neighbours' on its level, the rule's and retail's (a rule torch
	// stands down for a retail one), in the landblock's frame. A doorway one of them already lights takes none.
	auto InBlock = [](const FAcEnvCell& Owner, const FVector& Mount)
	{
		return Owner.AcPos + Owner.AcRot.GetNormalized().RotateVector(FVector(Mount.X, -Mount.Y, Mount.Z) / 100.0);
	};
	TArray<FVector, TInlineAllocator<12>> Torches;
	auto Gather = [&](const FAcEnvCell& Other)
	{
		FTransform Mount{FTransform::Identity};
		TArray<FTransform> More;
		if (TorchMount(Other, FindCell, Rule, Mount, &More))
		{
			Torches.Add(InBlock(Other, Mount.GetLocation()));
			for (const FTransform& Extra : More) { Torches.Add(InBlock(Other, Extra.GetLocation())); }
		}
		for (const FAcScenePlacement& Static : Other.Statics)
		{
			if (UAcWallTorchComponent::IsWallTorchSetup(Static.ModelId)) { Torches.Add(Static.AcPos); }
		}
	};
	Gather(Cell);
	for (const FVector& Step : {FVector(-10, 0, 0), FVector(10, 0, 0), FVector(0, -10, 0), FVector(0, 10, 0)})
	{
		if (const FAcEnvCell* Neighbour = FloorNeighbour(Cell, Step, FindCell)) { Gather(*Neighbour); }
	}
	for (const FHallDoorway& Doorway : FindDoorways(Cell, StyledSlots(Cell)))
	{
		const FAcEnvCellPatch& Plane = Cell.Patches[Doorway.Patch];
		if (Doorway.bRaised != bBridgeDeck || Cell.Surfaces[Plane.Slot] != (bBridgeDeck ? UpperHallWall : LowerHallWall))
		{
			continue;
		}
		const FVector Run = AcEnvCellPatch::Along(Plane.Normal);
		const FVector Up = FVector::CrossProduct(Plane.Normal, Run);
		const FVector Head = Cell.AcPos + Cell.AcRot.GetNormalized().RotateVector(Plane.Normal * Plane.Distance + Run * Doorway.Middle +
			Up * (Doorway.Sill + Rule.Height));
		if (Torches.ContainsByPredicate([&Head](const FVector& Torch) { return FVector::Dist(Torch, Head) < 6.0; }))
		{
			continue;
		}
		// One torch, on whichever side of the doorway that stands lies farther from the nearest torch already lighting the hall.
		TOptional<FTransform> Best;
		double BestGap = -1.0;
		for (const double Side : {-1.0, 1.0})
		{
			const double Along = Doorway.Middle + Side * Rule.DoorwayFlank;
			FVector Point = Plane.Normal * (Plane.Distance + Rule.StandOff) + Run * Along + Up * (Doorway.Sill + Rule.Height);
			const TOptional<double> Z = LocalTorchRow(Cell, Point, Plane.Normal, FindCell, Rule);
			if (!Z.IsSet())
			{
				continue;
			}
			Point.Z = Z.GetValue();
			// The wall stands at the torch's height for a hand's breadth to either side of it.
			const FVector2D AtFace(FVector::DotProduct(Point, Run), FVector::DotProduct(Point, Up));
			bool bStanding = false;
			for (const FAcEnvCellPatch& Patch : Cell.Patches)
			{
				FVector2D Span;
				bStanding |= Patch.Slot == Plane.Slot && FVector::DotProduct(Patch.Normal, Plane.Normal) > .9999 &&
					FMath::Abs(Patch.Distance - Plane.Distance) <= .001 && CrossOutline(Patch.Outline, 1, AtFace.Y, Span) &&
					Span.X <= AtFace.X - .3 && Span.Y >= AtFace.X + .3;
			}
			if (!bStanding)
			{
				continue;
			}
			const FVector Block = Cell.AcPos + Cell.AcRot.GetNormalized().RotateVector(Point);
			double Gap = TNumericLimits<double>::Max();
			for (const FVector& Torch : Torches) { Gap = FMath::Min(Gap, FVector::Dist(Torch, Block)); }
			if (Gap > BestGap)
			{
				const double Facing = FMath::RadiansToDegrees(FMath::Atan2(-Plane.Normal.Y, Plane.Normal.X));
				Best = FTransform(FRotator(0.0, Facing - 90.0, 0.0), FVector(Point.X, -Point.Y, Point.Z) * 100.0);
				BestGap = Gap;
			}
		}
		if (Best)
		{
			OutMounts.Add(*Best);
			Torches.Add(Cell.AcPos + Cell.AcRot.GetNormalized().RotateVector(
				FVector(Best->GetLocation().X, -Best->GetLocation().Y, Best->GetLocation().Z) / 100.0));
		}
	}
}

int32 AcDrudgeHall::DoorwayCount(const FAcEnvCell& Cell, uint32 Mask)
{
	return FindDoorways(Cell, Mask).Num();
}

bool AcDrudgeHall::ReadDonor(const UStaticMesh& Mesh, FDonorLods& OutLods)
{
	OutLods.Reset();
	TArray<TArray<FProcMeshSection>> Whole;
	if (!AcDungeonRegionMesh::Read(Mesh, Whole))
	{
		return false;
	}
	for (const TArray<FProcMeshSection>& Sections : Whole)
	{
		// One section per square, by each triangle's centre; a vertex is kept once per square.
		TMap<FIntPoint, int32> BinOf;
		TArray<FDonorBin>& Bins = OutLods.AddDefaulted_GetRef();
		for (const FProcMeshSection& Section : Sections)
		{
			TMap<TPair<int32, uint32>, uint32> Placed;
			for (int32 Index = 0; Index + 2 < Section.ProcIndexBuffer.Num(); Index += 3)
			{
				FVector Centre{FVector::ZeroVector};
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					Centre += Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index + Corner]].Position / 3.0;
				}
				const FIntPoint Square(FMath::FloorToInt(Centre.X / BinSize), FMath::FloorToInt(Centre.Y / BinSize));
				int32* Found = BinOf.Find(Square);
				const int32 Bin = Found ? *Found : BinOf.Add(Square, Bins.AddDefaulted());
				if (Bins[Bin].IsEmpty())
				{
					Bins[Bin].AddDefaulted();
				}
				FProcMeshSection& Out = Bins[Bin][0];
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const uint32 Source = Section.ProcIndexBuffer[Index + Corner];
					const TPair<int32, uint32> Key(Bin, Source);
					const uint32* Kept = Placed.Find(Key);
					if (!Kept)
					{
						const FProcMeshVertex& Vertex = Section.ProcVertexBuffer[Source];
						Kept = &Placed.Add(Key, Out.ProcVertexBuffer.Add(Vertex));
						Out.SectionLocalBox += Vertex.Position;
					}
					Out.ProcIndexBuffer.Add(*Kept);
				}
			}
		}
	}
	return true;
}

/** Lay a floor or ceiling donor over one level patch along the world's axes. The donor already
 *  stands off its plane, which stays drawn behind it. */
static bool AppendPanel(const FAcEnvCellPatch& Patch, const TArray<AcDrudgeHall::FDonorBin>& Donor,
	const FTransform& Turn, const FVector2D& Origin, int32& Tiles, FProcMeshSection& OutSection)
{
	FBox2D Reach(ForceInit);
	for (const FVector2D& Point : Patch.Outline)
	{
		Reach += Point * 100.0;
	}
	// Where a turned donor box lies on the patch plane before any repeat: module (x, y) is plane (x, -y).
	auto OnPlane = [&Turn](const FBox& Box)
	{
		const FBox Turned = Box.TransformBy(Turn);
		return FBox2D(FVector2D(Turned.Min.X, -Turned.Max.Y), FVector2D(Turned.Max.X, -Turned.Min.Y));
	};
	const FBox2D Panel = OnPlane(FBox(FVector(0.0, -FloorPeriod, 0.0), FVector(FloorPeriod, 0.0, 0.0)));
	const FIntPoint First(FMath::FloorToInt((Reach.Min.X - Panel.Max.X - Origin.X) / FloorPeriod) + 1,
		FMath::FloorToInt((Reach.Min.Y - Panel.Max.Y - Origin.Y) / FloorPeriod) + 1);
	const FIntPoint Last(FMath::CeilToInt((Reach.Max.X - Panel.Min.X - Origin.X) / FloorPeriod),
		FMath::CeilToInt((Reach.Max.Y - Panel.Min.Y - Origin.Y) / FloorPeriod));
	Tiles += FMath::Max(Last.X - First.X, 0) * FMath::Max(Last.Y - First.Y, 0);
	if (Tiles > MaximumTiles)
	{
		return false;
	}
	for (int32 Row = First.Y; Row < Last.Y; ++Row)
	{
		for (int32 Column = First.X; Column < Last.X; ++Column)
		{
			const FVector2D Offset = Origin + FVector2D(Column, Row) * FloorPeriod;
			for (const AcDrudgeHall::FDonorBin& Bin : Donor)
			{
				const FBox2D Square = OnPlane(Bin[0].SectionLocalBox).ShiftBy(Offset);
				if (Square.Max.X < Reach.Min.X || Square.Min.X > Reach.Max.X || Square.Max.Y < Reach.Min.Y || Square.Min.Y > Reach.Max.Y)
				{
					continue;
				}
				AcDungeonPatchMesh::Clip(Bin, Patch, Offset, OutSection, false, Turn);
				if (OutSection.ProcVertexBuffer.Num() > MaximumVertices)
				{
					return false;
				}
			}
		}
	}
	return true;
}

static bool AppendLevel(const FAcEnvCell& Cell, const FAcEnvCellPatch& Patch, const TArray<AcDrudgeHall::FDonorBin>& Donor,
	bool bCeiling, int32& Tiles, FProcMeshSection& OutSection)
{
	const int32 Quarter = QuarterTurn(Cell);
	if (Quarter == INDEX_NONE) { return false; }
	const FTransform Turn(FRotator(0.0, (bCeiling ? -90.0 : 90.0) * Quarter, 0.0));
	return AppendPanel(Patch, Donor, Turn, LevelOrigin(Cell, Quarter, bCeiling), Tiles, OutSection);
}

bool AcDrudgeHall::Build(const FAcEnvCell& Cell, uint32 Mask, uint32 Upper, const FDonorLods& Donor, const FDonorLods& FloorDonor,
	const FDonorLods& CeilingDonor, const FDonorLods& DoorwayDonor, int32 Lod, FProcMeshSection& OutSection)
{
	OutSection.Reset();
	if (!Donor.IsValidIndex(Lod) || Donor[Lod].IsEmpty())
	{
		return false;
	}
	const uint32 Floors = FloorSlots(Cell);
	const uint32 Ceilings = CeilingSlots(Cell);
	const FCitadelPanels Panels = CitadelPanels(Cell);
	if (Panels.Slots)
	{
		// One slot can wrap from the sill over a pier and under its arch. Fit each face in its own plane.
		if (!FloorDonor.IsValidIndex(Lod) || !CeilingDonor.IsValidIndex(Lod)) { return false; }
		for (const FAcEnvCellPatch& Patch : Cell.Patches)
		{
			const double Up = Patch.Normal.Z;
			const uint32 Bit = 1u << Patch.Slot;
			const bool bFlags = (Panels.Flagstones & Bit) != 0;
			const bool bTimber = (Panels.Timber & Bit) != 0;
			const TArray<FDonorBin>& Panel = bFlags ? FloorDonor[Lod] : bTimber ? CeilingDonor[Lod] : Donor[Lod];
			if (Panel.IsEmpty()) { return false; }
			int32 Tiles = 0;
			if (FMath::Abs(Up) > .999 && QuarterTurn(Cell) != INDEX_NONE)
			{
				if (!AppendLevel(Cell, Patch, Panel, Up < 0, Tiles, OutSection)) { return false; }
			}
			else
			{
				// Keep the oak grain on a sloped vault or upright trim without projecting a full roof joist into it.
				const FTransform Offset(FQuat::Identity, FVector(0.0, 0.0, bFlags || bTimber ? 0.0 : StandOff),
					FVector(1.0, 1.0, bTimber ? .12 : 1.0));
				if (!AppendPanel(Patch, Panel, Offset, FVector2D::ZeroVector, Tiles, OutSection)) { return false; }
			}
		}
		return !OutSection.ProcIndexBuffer.IsEmpty();
	}
	const FTransform Out(FVector(0.0, 0.0, StandOff));
	const uint32 HalfArches = AcDrudgeGallery::HalfArchSlots(Cell);
	int32 Tiles = 0;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Slot >= 32 || !(Mask & (1u << Patch.Slot)))
		{
			continue;
		}
		if (HalfArches & (1u << Patch.Slot))
		{
			if (!AppendPanel(Patch, Donor[Lod], Out, AcDrudgeGallery::HalfArchOrigin(Cell, Patch, PanelWidth), Tiles, OutSection)) { return false; }
			continue;
		}
		if ((Floors | Ceilings) & (1u << Patch.Slot))
		{
			const bool bCeiling = (Ceilings & (1u << Patch.Slot)) != 0;
			if (bCeiling && !IsHallCeiling(Cell, Patch)) { continue; }
			const FDonorLods& Level = bCeiling ? CeilingDonor : FloorDonor;
			if (!Level.IsValidIndex(Lod) || Level[Lod].IsEmpty() || !AppendLevel(Cell, Patch, Level[Lod], bCeiling, Tiles, OutSection))
			{
				return false;
			}
			continue;
		}
		// Plane "up" is shape-local z only up to the plane's offset: anchor the donor at z = 0.
		const FVector Up = FVector::CrossProduct(Patch.Normal, AcEnvCellPatch::Along(Patch.Normal));
		const double Base = -Patch.Normal.Z * Patch.Distance * 100.0 / Up.Z;
		// The landing needs the top six metres of the ten-metre panel, the ordinary upper hall four.
		const double Rise = (Upper & (1u << Patch.Slot)) ? (Cell.Surfaces[Patch.Slot] == LandingWall ? 400.0 : UpperRise) : 0.0;
		double MinimumAlong = TNumericLimits<double>::Max();
		double MaximumAlong = TNumericLimits<double>::Lowest();
		double MinimumUp = TNumericLimits<double>::Max();
		double MaximumUp = TNumericLimits<double>::Lowest();
		for (const FVector2D& Point : Patch.Outline)
		{
			MinimumAlong = FMath::Min(MinimumAlong, Point.X * 100.0);
			MaximumAlong = FMath::Max(MaximumAlong, Point.X * 100.0);
			MinimumUp = FMath::Min(MinimumUp, Point.Y * 100.0);
			MaximumUp = FMath::Max(MaximumUp, Point.Y * 100.0);
		}
		const int32 First = FMath::FloorToInt(MinimumAlong / PanelWidth);
		const int32 Last = FMath::CeilToInt(MaximumAlong / PanelWidth);
		Tiles += Last - First;
		if (Tiles > MaximumTiles)
		{
			return false;
		}
		for (int32 Tile = First; Tile < Last; ++Tile)
		{
			const FVector2D Offset(Tile * PanelWidth, Base - Rise);
			for (const FDonorBin& Bin : Donor[Lod])
			{
				// A donor vertex (x, y) lies at (x, -y) + Offset on the plane: leave out the squares clear of this patch.
				const FBox& Box = Bin[0].SectionLocalBox;
				if (Box.Max.X + Offset.X < MinimumAlong || Box.Min.X + Offset.X > MaximumAlong ||
					Offset.Y - Box.Min.Y < MinimumUp || Offset.Y - Box.Max.Y > MaximumUp)
				{
					continue;
				}
				AcDungeonPatchMesh::Clip(Bin, Patch, Offset, OutSection, false, Out);
				if (OutSection.ProcVertexBuffer.Num() > MaximumVertices)
				{
					return false;
				}
			}
		}
	}
	if (DoorwayDonor.IsValidIndex(Lod))
	{
		for (const FHallDoorway& Doorway : FindDoorways(Cell, Mask))
		{
			// Stood whole on the wall's plane: "clipped" to a rectangle that clears all of it, or, at a doorway
			// on a floor, all of it but the sill.
			FAcEnvCellPatch Whole = Cell.Patches[Doorway.Patch];
			const FVector2D Reach(DoorwayWidth / 2.0 + 2.0, DoorwayHeight + 2.0);
			const double Under = Doorway.Sill - (Doorway.bRaised ? 1.0 : DoorwayBedding);
			Whole.Outline = {FVector2D(Doorway.Middle - Reach.X, Under), FVector2D(Doorway.Middle + Reach.X, Under),
				FVector2D(Doorway.Middle + Reach.X, Doorway.Sill + Reach.Y), FVector2D(Doorway.Middle - Reach.X, Doorway.Sill + Reach.Y)};
			for (const FDonorBin& Bin : DoorwayDonor[Lod])
			{
				AcDungeonPatchMesh::Clip(Bin, Whole, FVector2D(Doorway.Middle, Doorway.Sill) * 100.0, OutSection, false, Out);
			}
			if (OutSection.ProcVertexBuffer.Num() > MaximumVertices)
			{
				return false;
			}
		}
	}
	return !OutSection.ProcIndexBuffer.IsEmpty();
}
