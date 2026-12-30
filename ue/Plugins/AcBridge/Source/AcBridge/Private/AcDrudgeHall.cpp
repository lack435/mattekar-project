#include "AcDrudgeHall.h"
#include "AcDrudgeGallery.h"
#include "AcDrudgeHallInternal.h"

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
	if (Cell.Surfaces.Num() != 1 || Cell.Surfaces[0] != AcDrudgeHallPrivate::UpperHallCeiling || Cell.Patches.Num() != 1)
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

bool AcDrudgeHallPrivate::IsHallWall(const FAcEnvCell& Cell, const FAcEnvCellPatch& Patch)
{
	if (!Cell.Surfaces.IsValidIndex(Patch.Slot) || FMath::Abs(Patch.Normal.Z) >= .01)
	{
		return false;
	}
	const uint32 Surface = Cell.Surfaces[Patch.Slot];
	return (Surface == AcDrudgeHallPrivate::LowerHallWall && Cell.Surfaces.Contains(AcDrudgeHallPrivate::LowerHallFloor)) ||
		(Surface == AcDrudgeHallPrivate::UpperHallWall && Cell.Surfaces.Contains(AcDrudgeHallPrivate::UpperHallCeiling)) || Surface == AcDrudgeHallPrivate::LandingWall ||
		AcDrudgeGallery::IsDiagonalWall(Cell, Patch.Slot);
}

int32 AcDrudgeHallPrivate::QuarterTurn(const FAcEnvCell& Cell)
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
	const uint32 Finish = bCeiling ? AcDrudgeHallPrivate::UpperHallCeiling : AcDrudgeHallPrivate::LowerHallFloor;
	if (!Cell.Surfaces.Contains(Finish) || Cell.Surfaces.Contains(bCeiling ? AcDrudgeHallPrivate::UpperHallWall : AcDrudgeHallPrivate::LowerHallWall) ||
		AcDrudgeHallPrivate::QuarterTurn(Cell) == INDEX_NONE)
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
		return Patch.Normal.Z > .999 && AcDrudgeHallPrivate::QuarterTurn(Cell) != INDEX_NONE;
	}
	return Cell.Surfaces.IsValidIndex(Patch.Slot) && Patch.Normal.Z > .999 && Cell.Surfaces[Patch.Slot] == AcDrudgeHallPrivate::LowerHallFloor &&
		(Cell.Surfaces.Contains(AcDrudgeHallPrivate::LowerHallWall) || IsOpenHallLevel(Cell, false)) && AcDrudgeHallPrivate::QuarterTurn(Cell) != INDEX_NONE;
}

static bool IsHallCeiling(const FAcEnvCell& Cell, const FAcEnvCellPatch& Patch)
{
	return Cell.Surfaces.IsValidIndex(Patch.Slot) && Patch.Normal.Z < -.999 && Cell.Surfaces[Patch.Slot] == AcDrudgeHallPrivate::UpperHallCeiling &&
		(Cell.Surfaces.Contains(AcDrudgeHallPrivate::UpperHallWall) || IsLandingCap(Cell) || IsOpenHallLevel(Cell, true) ||
			(AcDrudgeHall::IsTriangularRoof(Cell) && FMath::Abs(Patch.Distance) < .001)) && AcDrudgeHallPrivate::QuarterTurn(Cell) != INDEX_NONE;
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
		((HalfArches & Bit) || AcDrudgeHallPrivate::IsHallWall(Cell, Patch) || IsHallFloor(Cell, Patch) || IsHallCeiling(Cell, Patch) ? Supported : Unsupported) |= Bit;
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
	return StyledSlotsOf(Cell, AcDrudgeGallery::IsDiagonalDeck(Cell) ? Cell.Surfaces[0] : AcDrudgeHallPrivate::LowerHallFloor);
}

uint32 AcDrudgeHall::CeilingSlots(const FAcEnvCell& Cell)
{
	return StyledSlotsOf(Cell, AcDrudgeHallPrivate::UpperHallCeiling);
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
	const int32 Quarter = AcDrudgeHallPrivate::QuarterTurn(Cell);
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
	return Cell.Surfaces.Contains(AcDrudgeHallPrivate::LowerHallFloor);
}

uint32 AcDrudgeHall::UpperSlots(const FAcEnvCell& Cell)
{
	return StyledSlotsOf(Cell, Cell.Surfaces.Contains(AcDrudgeHallPrivate::LandingWall) ? AcDrudgeHallPrivate::LandingWall : AcDrudgeHallPrivate::UpperHallWall);
}

bool AcDrudgeHall::UsesTallUpperPanel(const FAcEnvCell& Cell)
{
	return Cell.Surfaces.Contains(AcDrudgeHallPrivate::LandingWall);
}

/** Whether the cell is a whole ten-metre cell under the hall's standard ceiling, and has no wall looking
 *  along either of two world directions (a wall's normal looks into its room). */
static bool IsChandelierCell(const FAcEnvCell& Cell, const FAcEnvCell& CeilingCell, double CeilingHeight,
	const FVector& FirstFacing, const FVector& SecondFacing)
{
	if (AcDrudgeHallPrivate::QuarterTurn(Cell) == INDEX_NONE)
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
FIntPoint AcDrudgeHallPrivate::GridPlace(const FAcEnvCell& Cell)
{
	return FIntPoint(FMath::RoundToInt(Cell.AcPos.X / 10.0), FMath::RoundToInt(Cell.AcPos.Y / 10.0));
}

/** The two-storey landing either has a raised hall floor or an upper wall over a lower hall. */
static bool IsLandingStorey(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (AcDrudgeHallPrivate::QuarterTurn(Cell) == INDEX_NONE)
	{
		return false;
	}
	const FAcEnvCell* Floor = &Cell;
	if (Cell.Surfaces.Contains(AcDrudgeHallPrivate::LandingWall))
	{
		Floor = AcDrudgeHall::HallNeighbour(Cell, FVector(0, 0, -LandingStorey), FindCell);
	}
	return Floor && Floor->Surfaces.Contains(AcDrudgeHallPrivate::LowerHallFloor) && Floor->Surfaces.Contains(AcDrudgeHallPrivate::LowerHallWall);
}

static const FAcEnvCell* LandingCapAbove(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	const FAcEnvCell* Cap = AcDrudgeHall::HallNeighbour(Cell, FVector(0, 0, LandingStorey), FindCell);
	return Cap && IsLandingCap(*Cap) && AcDrudgeHallPrivate::QuarterTurn(*Cap) != INDEX_NONE && IsLandingStorey(Cell, FindCell) ? Cap : nullptr;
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
	return Above && Above->Surfaces.Contains(AcDrudgeHallPrivate::UpperHallWall) && Above->Surfaces.Contains(AcDrudgeHallPrivate::UpperHallCeiling) && AcDrudgeHallPrivate::QuarterTurn(*Above) != INDEX_NONE;
}

bool AcDrudgeHall::MatchesSurroundings(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	if (Cell.Surfaces.Contains(AcDrudgeHallPrivate::UpperHallWall) && Cell.Surfaces.Contains(AcDrudgeHallPrivate::UpperHallCeiling) && IsOverMarbleRoom(Cell, FindCell))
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
			(IsOpenRoomFloor(Cell, *Other, FindCell) || (AcDrudgeHallPrivate::QuarterTurn(*Other) != INDEX_NONE && IsLandingCap(*Other))));
	}
	if (IsLandingCap(Cell))
	{
		const FAcEnvCell* Below = AcDrudgeHall::HallNeighbour(Cell, FVector(0, 0, -LandingStorey), FindCell);
		return Below && AcDrudgeHallPrivate::QuarterTurn(Cell) != INDEX_NONE && (IsOpenHallLevel(*Below, false) || LandingCapAbove(*Below, FindCell) == &Cell);
	}
	return !Cell.Surfaces.Contains(AcDrudgeHallPrivate::LandingWall) || LandingCapAbove(Cell, FindCell) || IsMiddleStorey(Cell, FindCell) ||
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
		if (!Side || !Side->Surfaces.Contains(AcDrudgeHallPrivate::UpperHallWall) || !FMath::IsNearlyEqual(Side->AcPos.Z, Cell.AcPos.Z, .05) ||
			!FMath::IsNearlyEqual(FVector::Dist2D(Side->AcPos, Cell.AcPos), 10.0, .05))
		{
			continue;
		}
		for (const FAcEnvCellPatch& Patch : Side->Patches)
		{
			if (!AcDrudgeHallPrivate::IsHallWall(*Side, Patch))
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
	const bool bSplit = !Cell.Surfaces.Contains(AcDrudgeHallPrivate::UpperHallWall);
	const double Height = bSplit ? LandingStorey : ChandelierCeiling;
	auto Fits = [&](const FAcEnvCell& Bay, const FVector& First, const FVector& Second)
	{
		const FAcEnvCell* Cap = bSplit ? LandingCapAbove(Bay, FindCell) : &Bay;
		return Cap && (bSplit || (Bay.Surfaces.Contains(AcDrudgeHallPrivate::UpperHallWall) && !IsOverMarbleRoom(Bay, FindCell))) &&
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
		if (Below && Below->Surfaces.Contains(AcDrudgeHallPrivate::LandingWall) && !Below->Surfaces.Contains(AcDrudgeHallPrivate::LowerHallFloor))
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
	if (AcDrudgeHallPrivate::QuarterTurn(Cell) == INDEX_NONE)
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
	const FIntPoint Place = AcDrudgeHallPrivate::GridPlace(Cell);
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
	const int32 Quarter = AcDrudgeHallPrivate::QuarterTurn(Cell);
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
			if (FMath::Abs(Up) > .999 && AcDrudgeHallPrivate::QuarterTurn(Cell) != INDEX_NONE)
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
		const double Rise = (Upper & (1u << Patch.Slot)) ? (Cell.Surfaces[Patch.Slot] == AcDrudgeHallPrivate::LandingWall ? 400.0 : UpperRise) : 0.0;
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
		for (const AcDrudgeHallPrivate::FHallDoorway& Doorway : AcDrudgeHallPrivate::FindDoorways(Cell, Mask))
		{
			// Stood whole on the wall's plane: "clipped" to a rectangle that clears all of it, or, at a doorway
			// on a floor, all of it but the sill. When a retail wall hanging crosses the head, keep the same
			// strapped oak beam at the same height, slid back flush with the hall stone so the hanging hangs
			// free in front while the beam still covers the adjacent passage's ceiling planks and corners (#10303).
			FAcEnvCellPatch Whole = Cell.Patches[Doorway.Patch];
			const FVector2D Reach(AcDrudgeHallPrivate::DoorwayWidth / 2.0 + 2.0, AcDrudgeHallPrivate::DoorwayHeight + 2.0);
			const double Under = Doorway.Sill - (Doorway.bRaised ? 1.0 : AcDrudgeHallPrivate::DoorwayBedding);
			const double Over = Doorway.Sill + Reach.Y;
			const FVector2D Shift = FVector2D(Doorway.Middle, Doorway.Sill) * 100.0;
			if (AcDrudgeHallPrivate::IsDoorwayLintelBlocked(Cell, Doorway))
			{
				const double Split = Doorway.Sill + AcDrudgeHallPrivate::DoorwayLintelUnderside;
				Whole.Outline = {FVector2D(Doorway.Middle - Reach.X, Under), FVector2D(Doorway.Middle + Reach.X, Under),
					FVector2D(Doorway.Middle + Reach.X, Split), FVector2D(Doorway.Middle - Reach.X, Split)};
				for (const FDonorBin& Bin : DoorwayDonor[Lod])
				{
					AcDungeonPatchMesh::Clip(Bin, Whole, Shift, OutSection, false, Out);
				}
				const FTransform Recessed(FVector(0.0, 0.0, StandOff - AcDrudgeHallPrivate::DoorwayLintelSetBackCm));
				Whole.Outline = {FVector2D(Doorway.Middle - Reach.X, Split), FVector2D(Doorway.Middle + Reach.X, Split),
					FVector2D(Doorway.Middle + Reach.X, Over), FVector2D(Doorway.Middle - Reach.X, Over)};
				for (const FDonorBin& Bin : DoorwayDonor[Lod])
				{
					AcDungeonPatchMesh::Clip(Bin, Whole, Shift, OutSection, false, Recessed);
				}
			}
			else
			{
				Whole.Outline = {FVector2D(Doorway.Middle - Reach.X, Under), FVector2D(Doorway.Middle + Reach.X, Under),
					FVector2D(Doorway.Middle + Reach.X, Over), FVector2D(Doorway.Middle - Reach.X, Over)};
				for (const FDonorBin& Bin : DoorwayDonor[Lod])
				{
					AcDungeonPatchMesh::Clip(Bin, Whole, Shift, OutSection, false, Out);
				}
			}
			if (OutSection.ProcVertexBuffer.Num() > MaximumVertices)
			{
				return false;
			}
		}
	}
	return !OutSection.ProcIndexBuffer.IsEmpty();
}
