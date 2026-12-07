#if WITH_DEV_AUTOMATION_TESTS

#include "AcDungeonFeatures.h"
#include "AcDungeonGeneration.h"
#include "AcDungeonRecipeFamily.h"
#include "AcEnvCellPatch.h"
#include "AcWorldStreamerTypes.h"
#include "Algo/Reverse.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"

static constexpr uint32 Plaster = 0x08000374;
static constexpr uint32 DungeonSlateSurface = 0x08000373;

static FAcEnvCellPatch RecipePatch(uint16 Slot, TArray<FVector> Points, const FVector& Inward)
{
	FVector Normal = FVector::CrossProduct(Points[1] - Points[0], Points[2] - Points[0]).GetSafeNormal();
	if (FVector::DotProduct(Normal, Inward) < 0.0)
	{
		Algo::Reverse(Points);
		Normal = -Normal;
	}
	FAcEnvCellPatch Patch;
	Patch.Slot = Slot;
	Patch.Normal = Normal;
	Patch.Distance = FVector::DotProduct(Normal, Points[0]);
	const FVector Along = AcEnvCellPatch::Along(Normal);
	const FVector Up = FVector::CrossProduct(Normal, Along);
	for (const FVector& Point : Points) { Patch.Outline.Emplace(FVector::DotProduct(Point, Along), FVector::DotProduct(Point, Up)); }
	return Patch;
}

// One cell of a tile placed at the origin: slot 0 slate floor over X0..X1 (Y -5..5) at Height, slot 1 a plaster wall
// along its south edge.
static FAcEnvCell TileCell(uint32 Shape, double X0, double X1, double Height)
{
	FAcEnvCell Cell;
	Cell.ShapeKey = Shape;
	Cell.Surfaces = {DungeonSlateSurface, Plaster};
	Cell.Patches.Add(RecipePatch(0, {FVector(X0, -5, Height), FVector(X1, -5, Height), FVector(X1, 5, Height), FVector(X0, 5, Height)},
		FVector::UpVector));
	Cell.Patches.Add(RecipePatch(1, {FVector(X0, -5, Height), FVector(X1, -5, Height), FVector(X1, -5, Height + 3), FVector(X0, -5, Height + 3)},
		FVector(0, 1, 0)));
	return Cell;
}

// A 10 x 10 m donor floor (UE cm, one material, at height 0) of four quads, and a 100 cm strip of one face.
static FAcDungeonRecipeInputs Inputs()
{
	FAcDungeonRecipeInputs Recipe;
	Recipe.WallSurfaces.Add(Plaster);
	Recipe.FloorSurfaces.Add(DungeonSlateSurface);
	FProcMeshSection Floor;
	for (const double X : {-500.0, 0.0})
	{
		for (const double Y : {-500.0, 0.0})
		{
			const uint32 Base = static_cast<uint32>(Floor.ProcVertexBuffer.Num());
			for (const FVector& Corner : {FVector(X, Y, 0), FVector(X + 500, Y, 0), FVector(X + 500, Y + 500, 0), FVector(X, Y + 500, 0)})
			{
				FProcMeshVertex& Vertex = Floor.ProcVertexBuffer.AddDefaulted_GetRef();
				Vertex.Position = Corner;
				Vertex.Normal = FVector::UpVector;
			}
			Floor.ProcIndexBuffer.Append({Base, Base + 2, Base + 1, Base, Base + 3, Base + 2});
		}
	}
	Recipe.FloorLevels = {{Floor}};
	Recipe.FloorMaterials = {TEXT("/Game/Test/M_Slate")};
	Recipe.FloorTileMin = FVector2D(-500, -500);
	Recipe.FloorTileSize = FVector2D(1000, 1000);
	FAcDungeonRecipeInputs::FTriangleIndex Index;
	Index.Origin = Recipe.FloorTileMin;
	Index.Columns = 1;
	Index.Rows = 1;
	Index.Buckets = {{0, 1, 2, 3, 4, 5, 6, 7}};
	Recipe.FloorIndex = {{Index}};
	Recipe.FloorBacking = TEXT("/Game/Test/M_Backing");
	AcDungeonSweep::FStrip Strip;
	Strip.Length = 100.0f;
	Strip.Top = 30.0f;
	AcDungeonSweep::FStripSection& Face = Strip.Sections.AddDefaulted_GetRef();
	Face.Points = {FVector3f(0, 0, 0), FVector3f(0, 100, 0), FVector3f(0, 100, 30), FVector3f(0, 0, 30)};
	Face.Uvs.Init(FVector2f::ZeroVector, 4);
	Face.Colors.Init(FColor::White, 4);
	Face.Blocks.Init(FVector3f(0, 100, AcDungeonSweep::FirstBlock | AcDungeonSweep::LastBlock), 4);
	Face.Indices = {0, 2, 1, 0, 3, 2};
	Recipe.Strips = {Strip};
	Recipe.StripMaterials = {TEXT("/Game/Test/M_Stone")};
	return Recipe;
}

static double PlanArea(const FProcMeshSection& Section)
{
	double Area = 0.0;
	for (int32 Index = 0; Index + 2 < Section.ProcIndexBuffer.Num(); Index += 3)
	{
		const FVector& A = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index]].Position;
		const FVector& B = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index + 1]].Position;
		const FVector& C = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index + 2]].Position;
		Area += FMath::Abs(FVector2D::CrossProduct(FVector2D(B - A), FVector2D(C - A))) * .5;
	}
	return Area / 10000.0;
}

// The levels of the record's piece with this name prefix, or null.
static const TArray<FProcMeshSection>* PieceLevels(const AcDungeonGeneration::FGeneratedBlock& Block, int32 Record, const FString& Prefix)
{
	for (const TSharedPtr<FJsonValue>& Piece : Block.Records[Record]->GetArrayField(TEXT("pieces")))
	{
		if (Piece->AsObject()->GetStringField(TEXT("name")).StartsWith(Prefix))
		{
			const TSharedPtr<const TArray<FProcMeshSection>, ESPMode::ThreadSafe>* Levels = Block.Sections.Find(Piece->AsObject().Get());
			return Levels ? Levels->Get() : nullptr;
		}
	}
	return nullptr;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonRecipeOperatorsTest, "AcBridge.Dungeons.Generation.Recipe.Operators",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonRecipeOperatorsTest::RunTest(const FString&)
{
	const FAcDungeonRecipeInputs Recipe = Inputs();
	AcDungeonGeneration::FBlockSnapshot Block;
	Block.Word = 0x0100;
	Block.FeatureCache = MakeShared<AcDungeonGeneration::FFeatureCache, ESPMode::ThreadSafe>();
	// One tile placement of two cells (one frame): the west cell over the donor, the east one beyond it. A third
	// cell of the same tile draws the west floor again; a fourth, raised cell is another placement.
	Block.Cells.Emplace(0x01000101, TileCell(0x00E60001, -5, 5, 0));
	Block.Cells.Emplace(0x01000102, TileCell(0x00E60002, 5, 15, 0));
	FAcEnvCell Again = TileCell(0x00E60003, -5, 5, 0);
	Again.Patches.SetNum(1);
	Block.Cells.Emplace(0x01000103, Again);
	// Its own shape: a shape's patches are the same in every cell (the features are cached by shape).
	FAcEnvCell Raised = TileCell(0x00E60009, -5, 5, 2);
	Raised.AcPos = FVector(40, 0, 0);
	Block.Cells.Emplace(0x01000104, Raised);
	Block.Index();
	TestTrue(TEXT("the block wears the recipe's surfaces"), AcDungeonRecipeGenerator::HasSeed(Block, Recipe));
	const AcDungeonGeneration::FGeneratedBlock Result = AcDungeonRecipeGenerator::GenerateBlock(Block, Recipe);
	TMap<uint32, int32> Records;
	for (const AcDungeonGeneration::FGeneratedBlock::FCell& Cell : Result.Cells) { Records.Add(Cell.FullCellId, Cell.Record); }
	if (!TestEqual(TEXT("every cell of a dressed placement is bound"), Records.Num(), 4)) { return false; }

	// Region fill: the donor tiles past its own 10 m, the duplicate piece is laid once, and a raised floor is raised.
	const TArray<FProcMeshSection>* West = PieceLevels(Result, Records[0x01000101], TEXT("floor"));
	const TArray<FProcMeshSection>* East = PieceLevels(Result, Records[0x01000102], TEXT("floor"));
	if (TestNotNull(TEXT("the west floor"), West) && TestNotNull(TEXT("the east floor, beyond the donor"), East))
	{
		TestEqual(TEXT("the west floor is whole"), PlanArea((*West)[0]), 100.0, .01);
		TestEqual(TEXT("the east floor is whole"), PlanArea((*East)[0]), 100.0, .01);
	}
	TestNull(TEXT("a floor two cells draw is laid by the first"), PieceLevels(Result, Records[0x01000103], TEXT("floor")));
	const TArray<TSharedPtr<FJsonValue>>* AgainBacking = nullptr;
	TestTrue(TEXT("but the second cell's native floor still goes under it"),
		Result.Records[Records[0x01000103]]->TryGetArrayField(TEXT("backing_slots"), AgainBacking) && AgainBacking->Num() == 1);
	const TArray<FProcMeshSection>* Upper = PieceLevels(Result, Records[0x01000104], TEXT("floor"));
	TestTrue(TEXT("a raised floor sits at its height"), Upper && !(*Upper)[0].ProcVertexBuffer.ContainsByPredicate(
		[](const FProcMeshVertex& Vertex) { return !FMath::IsNearlyEqual(Vertex.Position.Z, 200.0, .01); }));
	const TArray<TSharedPtr<FJsonValue>>* Backing = nullptr;
	TestTrue(TEXT("the floor slot is backed"), Result.Records[Records[0x01000101]]->TryGetArrayField(TEXT("backing_slots"), Backing) &&
		Backing->Num() == 1 && (*Backing)[0]->AsNumber() == 0);

	// Edge sweep: the south wall runs 20 m across both cells; each cell takes the courses standing on its floor.
	const TArray<FProcMeshSection>* WestCourses = PieceLevels(Result, Records[0x01000101], TEXT("courses"));
	const TArray<FProcMeshSection>* EastCourses = PieceLevels(Result, Records[0x01000102], TEXT("courses"));
	if (TestNotNull(TEXT("west courses"), WestCourses) && TestNotNull(TEXT("east courses"), EastCourses))
	{
		const auto Within = [](const FProcMeshSection& Section, double Low, double High)
		{
			return !Section.ProcVertexBuffer.ContainsByPredicate([Low, High](const FProcMeshVertex& Vertex)
			{
				return Vertex.Position.X < Low || Vertex.Position.X > High;
			});
		};
		TestEqual(TEXT("one course level"), WestCourses->Num(), 1);
		TestTrue(TEXT("the west share stays over the west floor"), Within((*WestCourses)[0], -501.0, 601.0));
		TestTrue(TEXT("the east share stays over the east floor"), Within((*EastCourses)[0], 399.0, 1501.0));
		TestEqual(TEXT("between them, the whole 20 m wall"), (*WestCourses)[0].ProcIndexBuffer.Num() + (*EastCourses)[0].ProcIndexBuffer.Num(),
			20 * 6);
	}
	TestNull(TEXT("the raised cell's wall is above the origin floor"), PieceLevels(Result, Records[0x01000104], TEXT("courses")));
	return true;
}

#endif
