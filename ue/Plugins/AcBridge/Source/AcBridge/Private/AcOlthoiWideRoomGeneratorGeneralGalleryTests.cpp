#if WITH_DEV_AUTOMATION_TESTS

#include "AcOlthoiWideRoomGeneratorBridgeHall.h"
#include "AcOlthoiWideRoomGeneratorGeneralGallery.h"
#include "Misc/AutomationTest.h"

namespace AcOlthoiGeneralGalleryTests
{
	using namespace AcOlthoiWideRoomGenerator;

	static constexpr uint32 Word = 0x0100;

	static uint32 CellId(uint16 Index)
	{
		return (Word << 16) | Index;
	}

	/** A cell at a landblock position drawing one patch per finish (the patch geometry is not read here). */
	static FAcEnvCell MakeCell(const FVector& Position, TConstArrayView<uint32> Finishes, bool bTimberBridge = false)
	{
		FAcEnvCell Cell;
		Cell.AcPos = Position;
		for (const uint32 Finish : Finishes)
		{
			FAcEnvCellPatch& Patch = Cell.Patches.AddDefaulted_GetRef();
			Patch.Slot = static_cast<uint16>(Cell.Surfaces.Add(Finish));
		}
		if (bTimberBridge)
		{
			FAcScenePlacement& Static = Cell.Statics.AddDefaulted_GetRef();
			Static.ModelId = TimberBridgeModel;
		}
		return Cell;
	}

	/** One portal of a cell to another of the block, through an opening Width metres across. */
	static void AddPortal(FAcEnvCell& Cell, uint16 Other, double Width)
	{
		FAcEnvCellPortal& Portal = Cell.Portals.AddDefaulted_GetRef();
		Portal.OtherCell = Other;
		Portal.PolygonId = static_cast<uint16>(Cell.Portals.Num());
		Portal.bHasBounds = true;
		Portal.Min = FVector(0.0, 0.0, 0.0);
		Portal.Max = FVector(Width, 0.5, 6.0);
	}

	static void Link(TMap<uint16, FAcEnvCell>& Cells, uint16 A, uint16 B, double Width = 10.0)
	{
		AddPortal(Cells[A], B, Width);
		AddPortal(Cells[B], A, Width);
	}

	static FBlockSnapshot Snapshot(const TMap<uint16, FAcEnvCell>& Cells)
	{
		FBlockSnapshot Block;
		Block.Word = Word;
		for (const TPair<uint16, FAcEnvCell>& Cell : Cells) { Block.Cells.Emplace(CellId(Cell.Key), Cell.Value); }
		Block.Index();
		return Block;
	}
}

// Expected chambers come from tools/world_art/olthoi_general_gallery.chambers on the same cells.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorGeneralGalleryChambersTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.GeneralGalleryChambers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorGeneralGalleryChambersTest::RunTest(const FString&)
{
	using namespace AcOlthoiGeneralGalleryTests;
	const uint32 Floor[] = {GroundFinish, WallFinish};
	const uint32 Roof[] = {RoofFinish};
	const uint32 Rock[] = {GroundFinish, 0x08000112};
	TMap<uint16, FAcEnvCell> Cells;
	// A chamber: three floor bays off one line and a vault over the hub bay, seeded from its lowest cell id.
	Cells.Add(0x109, MakeCell(FVector(0, 0, 0), Floor));
	Cells.Add(0x101, MakeCell(FVector(10, 0, 0), Floor));
	Cells.Add(0x102, MakeCell(FVector(0, 10, 0), Floor));
	Cells.Add(0x103, MakeCell(FVector(0, 0, 6), Roof));
	Link(Cells, 0x109, 0x101);
	Link(Cells, 0x109, 0x102);
	Link(Cells, 0x109, 0x103);
	// Joined one way only, through a narrow opening, or with a non-hive finish: none of these join the chamber.
	Cells.Add(0x104, MakeCell(FVector(10, 10, 0), Floor));
	AddPortal(Cells[0x104], 0x101, 10.0);
	Cells.Add(0x105, MakeCell(FVector(-10, 0, 0), Floor));
	Link(Cells, 0x105, 0x109, 9.0);
	Cells.Add(0x106, MakeCell(FVector(0, -10, 0), Rock));
	Link(Cells, 0x106, 0x109);
	// A passage: its floor bays fall on one line, so it is no chamber despite every finish.
	Cells.Add(0x110, MakeCell(FVector(100, 0, 0), Floor));
	Cells.Add(0x111, MakeCell(FVector(110, 0.004, 0), Floor));
	Cells.Add(0x112, MakeCell(FVector(120, 0, 0), Floor));
	Cells.Add(0x113, MakeCell(FVector(100, 0, 6), Roof));
	Link(Cells, 0x110, 0x111);
	Link(Cells, 0x111, 0x112);
	Link(Cells, 0x110, 0x113);

	const TArray<TArray<uint32>> Chambers = GeneralGalleryChambers(Snapshot(Cells));
	const TArray<uint32> Expected{CellId(0x101), CellId(0x102), CellId(0x103), CellId(0x109)};
	if (TestEqual(TEXT("one chamber"), Chambers.Num(), 1))
	{
		TestTrue(TEXT("the chamber's cells, sorted"), Chambers[0] == Expected);
	}
	return true;
}

// The authored deck of olthoi_bridge_hall.DECK, rebuilt as a block: a hall is recognised whole, and a
// bay a few centimetres off its grid point is not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorBridgeHallTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.BridgeHallRecognition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorBridgeHallTest::RunTest(const FString&)
{
	using namespace AcOlthoiGeneralGalleryTests;
	struct FSpan
	{
		int32 X = 0;
		int32 Y = 0;
		TCHAR Role = 0;
	};
	const FSpan Spans[] = {{0, 0, 'L'}, {0, 10, 'B'}, {0, 20, 'L'}, {0, 30, 'S'}, {10, 0, 'B'}, {10, 20, 'L'}, {10, 30, 'S'},
		{20, 0, 'L'}, {20, 20, 'B'}, {20, 30, 'A'}, {20, 40, 'S'}, {30, 0, 'B'}, {30, 20, 'L'}, {30, 30, 'B'}, {30, 40, 'L'},
		{40, 0, 'L'}, {40, 10, 'L'}};
	const auto Build = [&Spans](double Offset)
	{
		// The deck's x runs along landblock x and its y along landblock -y (match's first axis (1, 0)).
		TMap<uint16, FAcEnvCell> Cells;
		TMap<FIntVector, uint16> Grid;
		const FVector Origin(50, 120, 10);
		uint16 Next = 0x100;
		for (const FSpan& Span : Spans)
		{
			for (const int32 Height : {-6, 0, 6})
			{
				TArray<uint32> Finishes;
				if (Height == 6) { Finishes = {RoofFinish}; }
				else if (Height == -6)
				{
					if (Span.Role == 'L') { continue; }
					Finishes = Span.Role == 'A' ? TArray<uint32>{GroundFinish} : TArray<uint32>{GroundFinish, WallFinish};
				}
				else if (Span.Role == 'S' || Span.Role == 'B') { Finishes = {BridgeSideFinish}; }
				else if (Span.Role == 'L') { Finishes = {GroundFinish, WallFinish}; }
				const FVector Position = Origin + FVector(Span.X, -Span.Y, Height);
				Cells.Add(Next, MakeCell(Position, Finishes, Height == 0 && Span.Role == 'B'));
				Grid.Add(FIntVector(Span.X, Span.Y, Height), Next++);
			}
		}
		for (const TPair<FIntVector, uint16>& Cell : Grid)
		{
			for (const FIntVector Step : {FIntVector(10, 0, 0), FIntVector(0, 10, 0), FIntVector(0, 0, 6)})
			{
				if (const uint16* Other = Grid.Find(Cell.Key + Step)) { Link(Cells, Cell.Value, *Other); }
			}
		}
		Cells[Grid[FIntVector(40, 10, 6)]].AcPos.X += Offset;
		return Snapshot(Cells);
	};
	const TArray<FBridgeHall> Halls = FindBridgeHalls(Build(0.0));
	if (TestEqual(TEXT("one hall"), Halls.Num(), 1))
	{
		TestEqual(TEXT("every bay of the deck"), Halls[0].Room.Num(), 43);
		TestEqual(TEXT("seeded at the closed pier"), Halls[0].Room[0], CellId(0x100));
		TestEqual(TEXT("the grid names every bay"), Halls[0].Grid.Num(), 43);
		TestEqual(TEXT("the far landing's lid"), Halls[0].At(40, 10, 6), CellId(0x100 + 42));
	}
	TestEqual(TEXT("a bay off its grid point"), FindBridgeHalls(Build(0.03)).Num(), 0);
	return true;
}

#endif
