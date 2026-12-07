#include "AcOlthoiWideRoomGeneratorBridgeHall.h"

#include "AcOlthoiWideRoomGeneratorBridgeDress.h"
#include "AcOlthoiWideRoomGeneratorMath.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Dot;
using AcOlthoiGeneratorMath::Max;
using AcOlthoiGeneratorMath::RoundHalfEven;

namespace
{
	/** One authored span of olthoi_bridge_hall.DECK, in metres from the closed pier. */
	struct FDeckSpan
	{
		int32 X = 0;
		int32 Y = 0;
		/** B a timber crossing, S an open-sided basin, A open air, L a solid landing. */
		TCHAR Role = 0;
	};
}

static const FDeckSpan BridgeDeck[] = {
	{0, 0, 'L'}, {0, 10, 'B'}, {0, 20, 'L'}, {0, 30, 'S'},
	{10, 0, 'B'}, {10, 20, 'L'}, {10, 30, 'S'},
	{20, 0, 'L'}, {20, 20, 'B'}, {20, 30, 'A'}, {20, 40, 'S'},
	{30, 0, 'B'}, {30, 20, 'L'}, {30, 30, 'B'}, {30, 40, 'L'},
	{40, 0, 'L'}, {40, 10, 'L'},
};

static TCHAR DeckRole(double X, double Y)
{
	for (const FDeckSpan& Span : BridgeDeck)
	{
		if (Span.X == X && Span.Y == Y) { return Span.Role; }
	}
	return 0;
}

static bool HasTimberBridge(const FAcEnvCell& Cell)
{
	return Cell.Statics.ContainsByPredicate([](const FAcScenePlacement& Static) { return Static.ModelId == TimberBridgeModel; });
}

// connected()'s wide(cell, polygon): the opening's bounds are read and span at least 9.5 m.
static bool IsWideOpening(const FAcEnvCellPortal& Portal)
{
	return Portal.bHasBounds && Max(Portal.Max.X - Portal.Min.X, Portal.Max.Y - Portal.Min.Y) >= 9.5;
}

/** The set of finishes a cell's patches draw, as a bit per finish; false for a slot outside the surfaces. */
enum EFinishBit : uint8 { GroundBit = 1, WallBit = 2, RoofBit = 4, SideBit = 8, OtherBit = 16 };

static bool DrawnFinishes(const FAcEnvCell& Cell, uint8& OutBits)
{
	OutBits = 0;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (!Cell.Surfaces.IsValidIndex(Patch.Slot)) { return false; }
		const uint32 Finish = Cell.Surfaces[Patch.Slot];
		OutBits |= Finish == GroundFinish ? GroundBit : Finish == WallFinish ? WallBit : Finish == RoofFinish ? RoofBit
			: Finish == BridgeSideFinish ? SideBit : OtherBit;
	}
	return true;
}

// olthoi_bridge_hall.connected: the seed's cells joined by reciprocal wide openings in the block.
static TArray<uint32> ConnectedHall(const FBlockSnapshot& Block, uint32 Seed)
{
	TArray<uint32> Room{Seed};
	TSet<uint32> Seen{Seed};
	for (int32 Next = 0; Next < Room.Num(); ++Next)
	{
		const uint32 CellId = Room[Next];
		for (const FAcEnvCellPortal& Portal : Block.Find(CellId)->Portals)
		{
			const uint32 Other = PortalCell(Block.Word, Portal);
			const FAcEnvCell* Neighbor = Block.Find(Other);
			if (Seen.Contains(Other) || !Neighbor || !IsWideOpening(Portal)) { continue; }
			const bool bReciprocal = Neighbor->Portals.ContainsByPredicate([&Block, CellId](const FAcEnvCellPortal& Back)
			{
				return PortalCell(Block.Word, Back) == CellId && IsWideOpening(Back);
			});
			if (!bReciprocal) { continue; }
			uint8 Bits = 0;
			if (!DrawnFinishes(*Neighbor, Bits) || (Bits & OtherBit)) { continue; }
			Seen.Add(Other);
			Room.Add(Other);
		}
	}
	return Room;
}

// olthoi_bridge_hall.match: every cell sits on the authored deck grid with the finishes its span expects.
static bool MatchDeck(const FBlockSnapshot& Block, TConstArrayView<uint32> Room, uint32 Seed, const int32 (&Axes)[2][2],
	TMap<FIntVector, uint32>& OutGrid)
{
	const FVector& Origin = Block.Find(Seed)->AcPos;
	TMap<FIntVector, uint32>& Grid = OutGrid;
	Grid.Reset();
	int32 Required = 0;
	for (const FDeckSpan& Span : BridgeDeck) { Required += Span.Role == 'L' ? 2 : 3; }
	for (const uint32 CellId : Room)
	{
		const FAcEnvCell& Cell = *Block.Find(CellId);
		const double Dx = Cell.AcPos.X - Origin.X;
		const double Dy = Cell.AcPos.Y - Origin.Y;
		const double Dz = Cell.AcPos.Z - Origin.Z;
		const double Relative[3] = {Dx * Axes[0][0] - Dy * Axes[0][1], Dx * Axes[1][0] - Dy * Axes[1][1], Dz};
		const double Key[3] = {RoundHalfEven(Relative[0]), RoundHalfEven(Relative[1]), RoundHalfEven(Relative[2])};
		const TCHAR Role = DeckRole(Key[0], Key[1]);
		const FIntVector GridKey(static_cast<int32>(Key[0]), static_cast<int32>(Key[1]), static_cast<int32>(Key[2]));
		const double Apart = AcOlthoiGeneratorMath::Distance3(FVector(Relative[0], Relative[1], Relative[2]), FVector(Key[0], Key[1], Key[2]));
		if (!Role || Grid.Contains(GridKey) || Apart > 0.025) { return false; }
		uint8 Expected = 0;
		if (GridKey.Z == 6) { Expected = RoofBit; }
		else if (GridKey.Z == -6 && Role != 'L') { Expected = Role == 'A' ? GroundBit : GroundBit | WallBit; }
		else if (GridKey.Z == 0) { Expected = Role == 'A' ? 0 : Role == 'S' || Role == 'B' ? SideBit : GroundBit | WallBit; }
		else { return false; }
		uint8 Bits = 0;
		if (!DrawnFinishes(Cell, Bits) || Bits != Expected) { return false; }
		if (HasTimberBridge(Cell) != (GridKey.Z == 0 && Role == 'B')) { return false; }
		Grid.Add(GridKey, CellId);
	}
	return Grid.Num() == Required;
}

uint32 FBridgeHall::At(int32 X, int32 Y, int32 H) const
{
	const uint32* Cell = Grid.Find(FIntVector(X, Y, H));
	return Cell ? *Cell : 0;
}

TArray<FBridgeHall> FindBridgeHalls(const FBlockSnapshot& Block)
{
	TArray<FBridgeHall> Result;
	TSet<uint32> Timber;
	for (const TPair<uint32, FAcEnvCell>& Cell : Block.Cells)
	{
		if (HasTimberBridge(Cell.Value)) { Timber.Add(Cell.Key); }
	}
	if (Timber.Num() < 5) { return Result; }
	TSet<uint32> Seeds;
	for (const uint32 CellId : Timber)
	{
		for (const FAcEnvCellPortal& Portal : Block.Find(CellId)->Portals)
		{
			if (Block.Find(PortalCell(Block.Word, Portal))) { Seeds.Add(PortalCell(Block.Word, Portal)); }
		}
	}
	TArray<uint32> Ordered = Seeds.Array();
	Ordered.Sort();
	TSet<uint32> Seen;
	for (const uint32 Seed : Ordered)
	{
		int32 Bridges = 0;
		for (const FAcEnvCellPortal& Portal : Block.Find(Seed)->Portals) { Bridges += Timber.Contains(PortalCell(Block.Word, Portal)); }
		if (Seen.Contains(Seed) || Bridges != 2) { continue; }
		const TArray<uint32> Room = ConnectedHall(Block, Seed);
		for (const FIntPoint Direction : {FIntPoint(1, 0), FIntPoint(0, 1), FIntPoint(-1, 0), FIntPoint(0, -1)})
		{
			const int32 Axes[2][2] = {{Direction.X, Direction.Y}, {-Direction.Y, Direction.X}};
			TMap<FIntVector, uint32> Grid;
			if (MatchDeck(Block, Room, Seed, Axes, Grid))
			{
				Seen.Append(Room);
				FBridgeHall& Hall = Result.AddDefaulted_GetRef();
				Hall.Room = Room;
				Hall.Grid = MoveTemp(Grid);
				FMemory::Memcpy(Hall.Axes, Axes, sizeof(Axes));
				break;
			}
		}
	}
	return Result;
}
namespace
{
	/** One olthoi_bridge_hall.FORKS entry: the fork's landing, its two arms and their far returns. */
	struct FForkSpec
	{
		int32 Origin[2];
		int32 Arms[2][2];
		bool bReturns[2];
		int32 Returns[2][2];
		/** Both arms need a full upright face: a closed pier, not the open junction. */
		bool bPier;
	};
}

static const FForkSpec Forks[] = {
	{{0, 0}, {{10, 0}, {0, 10}}, {true, true}, {{20, 0}, {0, 20}}, true},
	{{30, 20}, {{30, 30}, {20, 20}}, {true, true}, {{30, 40}, {10, 20}}, false},
	{{40, 0}, {{30, 0}, {40, 10}}, {false, true}, {{0, 0}, {40, 10}}, true},
};

// dict[Key] = Value: an existing key keeps its place.
static void SetPair(FCellPairs& Pairs, uint32 Key, uint32 Value)
{
	for (TPair<uint32, uint32>& Pair : Pairs) { if (Pair.Key == Key) { Pair.Value = Value; return; } }
	Pairs.Emplace(Key, Value);
}

static bool Adjacent(const FRow& Row, uint32 Other)
{
	return Row.Portals.ContainsByPredicate([Other](const FPortalRow& Portal) { return Portal.Other == Other; });
}

bool FitBridgeHall(TConstArrayView<FRow> Rows, const FBridgeHall& Hall, const FFitInputs& Inputs, FOwners& OutOwners, FString& OutError)
{
	OutOwners = FOwners();
	TArray<FBridgeRow> Bridge;
	for (const FRow& Row : Rows)
	{
		TSet<uint32> Finishes;
		for (const FFace& Face : Row.Faces) { Finishes.Add(Face.Finish); }
		const EBridgeKind Kind = Finishes.Num() == 1 && Finishes.Contains(RoofFinish) ? EBridgeKind::Roof
			: Finishes.Contains(BridgeSideFinish) ? EBridgeKind::Span : EBridgeKind::Landing;
		Bridge.Add({&Row, Kind});
	}
	const auto Grid = [&Hall, &OutError](int32 X, int32 Y, int32 H, uint32& OutCell)
	{
		OutCell = Hall.At(X, Y, H);
		if (!OutCell) { OutError = TEXT("bridge hall grid incomplete"); }
		return OutCell != 0;
	};
	const auto RowOf = [&Bridge, &OutError](uint32 Cell) -> const FRow*
	{
		const FBridgeRow* Found = FindBridgeRow(Bridge, Cell);
		if (!Found) { OutError = TEXT("bridge hall row missing"); }
		return Found ? Found->Row : nullptr;
	};
	FOwners Owners;
	TArray<FBridgeCarrier> Carriers;
	for (const FForkSpec& Spec : Forks)
	{
		uint32 Seed = 0;
		uint32 Spans[2] = {};
		if (!Grid(Spec.Origin[0], Spec.Origin[1], 0, Seed) || !Grid(Spec.Arms[0][0], Spec.Arms[0][1], 0, Spans[0])
			|| !Grid(Spec.Arms[1][0], Spec.Arms[1][1], 0, Spans[1]))
		{
			return false;
		}
		FCellPairs Lids;
		FCellPairs Pits;
		FCellPairs Ends;
		TArray<FIntPoint> LidBays{FIntPoint(Spec.Origin[0], Spec.Origin[1]), FIntPoint(Spec.Arms[0][0], Spec.Arms[0][1]),
			FIntPoint(Spec.Arms[1][0], Spec.Arms[1][1])};
		for (int32 Arm = 0; Arm < 2; ++Arm)
		{
			if (Spec.bReturns[Arm]) { LidBays.Emplace(Spec.Returns[Arm][0], Spec.Returns[Arm][1]); }
		}
		for (const FIntPoint& Bay : LidBays)
		{
			uint32 Deck = 0;
			uint32 Lid = 0;
			if (!Grid(Bay.X, Bay.Y, 0, Deck) || !Grid(Bay.X, Bay.Y, 6, Lid)) { return false; }
			SetPair(Lids, Deck, Lid);
		}
		for (int32 Arm = 0; Arm < 2; ++Arm)
		{
			uint32 Pit = 0;
			if (DeckRole(Spec.Arms[Arm][0], Spec.Arms[Arm][1]) == 'B')
			{
				if (!Grid(Spec.Arms[Arm][0], Spec.Arms[Arm][1], -6, Pit)) { return false; }
				SetPair(Pits, Spans[Arm], Pit);
			}
			uint32 End = 0;
			if (Spec.bReturns[Arm])
			{
				if (!Grid(Spec.Returns[Arm][0], Spec.Returns[Arm][1], 0, End)) { return false; }
				SetPair(Ends, Spans[Arm], End);
			}
		}
		TArray<uint32> Needed;
		for (const TPair<uint32, uint32>& Lid : Lids) { Needed.AddUnique(Lid.Key); Needed.AddUnique(Lid.Value); }
		for (const TPair<uint32, uint32>& Pit : Pits) { Needed.AddUnique(Pit.Value); }
		Needed.Sort();
		// The two closed piers need a full upright face on both arms. On
		// the open junction the corresponding sides must stay open.
		const FRow* SeedRow = RowOf(Seed);
		if (!SeedRow) { return false; }
		FVector Directions[2] = {FVector(ForceInit), FVector(ForceInit)};
		for (int32 Arm = 0; Arm < 2; ++Arm)
		{
			const FRow* Span = RowOf(Spans[Arm]);
			if (!Span) { return false; }
			if (!Unit(SubtractPoints(BridgePos(*Span), BridgePos(*SeedRow)), Directions[Arm])) { OutError = TEXT("Degenerate spine frame"); return false; }
		}
		for (int32 Arm = 0; Arm < 2; ++Arm)
		{
			const FRow& Row = *RowOf(Spans[Arm]);
			TArray<FPatch> Patches;
			if (!DescribeBridgeRow(Row, true, Patches, OutError)) { return false; }
			const bool bSupports = Patches.ContainsByPredicate([&](const FPatch& Patch)
			{
				return Patch.Role == ERole::Wall && Area(Patch.Outline) > 590000
					&& Dot(FVector(Patch.WorldNormal.X, -Patch.WorldNormal.Y, Patch.WorldNormal.Z), Directions[1 - Arm]) < -0.99;
			});
			if (Spec.bPier && !bSupports) { OutError = TEXT("Missing inside face of the bridge pier"); return false; }
			if (!Spec.bPier && Row.Faces.Num() != 1) { OutError = TEXT("Expected an open-sided crossing"); return false; }
		}
		FCellPairs Supports{{Seed, Spans[0]}, {Seed, Spans[1]}};
		Supports.Append(Lids);
		Supports.Append(Pits);
		Supports.Append(Ends);
		for (const TPair<uint32, uint32>& Pair : Supports)
		{
			if (Pair.Key == Pair.Value) { continue; }
			const FRow* Left = RowOf(Pair.Key);
			const FRow* Right = RowOf(Pair.Value);
			if (!Left || !Right) { return false; }
			if (!Adjacent(*Left, Pair.Value) || !Adjacent(*Right, Pair.Key)) { OutError = TEXT("Disconnected gill support"); return false; }
		}
		TArray<FBridgeRow> ForkRows;
		for (const uint32 Cell : Needed)
		{
			const FBridgeRow* Row = FindBridgeRow(Bridge, Cell);
			if (!Row) { OutError = TEXT("bridge hall row missing"); return false; }
			ForkRows.Add(*Row);
		}
		FOwners Fitted;
		if (!FitBridgeFork(ForkRows, Seed, Spans, Lids, Pits, Ends, Spec.bPier, Carriers, Inputs, Fitted, OutError)) { return false; }
		for (const TUniquePtr<FOwner>& Owner : Fitted.Items)
		{
			if (Owners.Find(Owner->Cell)) { OutError = TEXT("Bridge assemblies overlap"); return false; }
		}
		Owners.Items.Append(MoveTemp(Fitted.Items));
	}
	TSet<uint32> Fresh;
	for (const FBridgeRow& Row : Bridge) { if (!Owners.Find(Row.Row->Cell)) { Fresh.Add(Row.Row->Cell); } }
	TArray<uint32> Ordered = Fresh.Array();
	Ordered.Sort();
	for (const uint32 Cell : Ordered)
	{
		FOwner& Owner = Owners.Assign(Cell);
		ResetOwner(Owner, *RowOf(Cell));
		Owner.bSanctuaryCanopy = true;
	}
	uint32 Origin = 0;
	if (!Grid(0, 0, 0, Origin)) { return false; }
	if (!SkinBridge(Owners, Bridge, BridgePos(*RowOf(Origin)), Inputs, &Fresh, OutError)) { return false; }
	if (!DressBridgeHall(Owners, Bridge, Carriers, Hall, OutError) || !DressBridgeFloor(Owners, Hall, Inputs, OutError)) { return false; }
	OutOwners = MoveTemp(Owners);
	return true;
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
