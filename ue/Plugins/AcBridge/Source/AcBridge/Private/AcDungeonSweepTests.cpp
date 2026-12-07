#include "AcDungeonSweepBuilder.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonSweepTest,
	"Mattekar.WorldStream.DungeonSweep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A box of the canonical strip frame: x = -500 + depth, y along, z up.
static void AddSweepBox(AcDungeonSweep::FStripSourceSection& Section, float Depth, float Low, float High, float Bottom, float Top)
{
	const uint32 Base = static_cast<uint32>(Section.Positions.Num());
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		Section.Positions.Add(FVector3f((Corner & 1) ? -500.0f + Depth : -500.0f, (Corner & 2) ? High : Low,
			(Corner & 4) ? Top : Bottom));
		Section.Uvs.Add(FVector2f::ZeroVector);
		Section.Colors.Add(FColor::White);
	}
	static const uint32 Faces[] = {0, 1, 3, 0, 3, 2, 4, 6, 7, 4, 7, 5, 0, 4, 5, 0, 5, 1, 2, 3, 7, 2, 7, 6, 0, 2, 6, 0, 6, 4, 1, 5, 7, 1, 7, 3};
	for (const uint32 Index : Faces)
	{
		Section.Indices.Add(Base + Index);
	}
}

// A 200 cm strip: the bedding, a bottom course of two blocks and a top course of two blocks whose
// ends are staggered 30 cm past the strip's.
static TArray<AcDungeonSweep::FStripSourceSection> SweepStrip()
{
	TArray<AcDungeonSweep::FStripSourceSection> Sections;
	AcDungeonSweep::FStripSourceSection& Stone = Sections.AddDefaulted_GetRef();
	Stone.MaterialIndex = 0;
	AddSweepBox(Stone, 10.0f, 0.5f, 99.5f, 0.0f, 40.0f);
	AddSweepBox(Stone, 10.0f, 100.5f, 199.5f, 0.0f, 40.0f);
	AddSweepBox(Stone, 12.0f, 30.5f, 129.5f, 41.0f, 80.0f);
	AddSweepBox(Stone, 12.0f, 130.5f, 229.5f, 41.0f, 80.0f);
	AcDungeonSweep::FStripSourceSection& Bedding = Sections.AddDefaulted_GetRef();
	Bedding.MaterialIndex = 1;
	Bedding.bBedding = true;
	AddSweepBox(Bedding, 4.0f, 0.0f, 200.0f, 0.0f, 80.0f);
	return Sections;
}

bool FAcDungeonSweepTest::RunTest(const FString&)
{
	AcDungeonSweep::FStrip Strip;
	TestTrue(TEXT("a strip with a bedding analyses"), AcDungeonSweep::AnalyzeStrip(SweepStrip(), Strip));
	TestTrue(TEXT("its length is the bedding's"), FMath::IsNearlyEqual(Strip.Length, 200.0f));
	TestTrue(TEXT("its depth and top"), FMath::IsNearlyEqual(Strip.MaximumDepth, 12.0f) && FMath::IsNearlyEqual(Strip.Top, 80.0f));
	if (TestEqual(TEXT("both sections"), Strip.Sections.Num(), 2))
	{
		// Points 0..7 are the first bottom block, 16..23 the first top block, 24..31 its closer.
		const TArray<FVector3f>& Blocks = Strip.Sections[0].Blocks;
		TestTrue(TEXT("the first bottom block opens its course"), FMath::RoundToInt(Blocks[0].Z) == AcDungeonSweep::FirstBlock);
		TestTrue(TEXT("the staggered top course opens at its own first block"),
			FMath::RoundToInt(Blocks[16].Z) == AcDungeonSweep::FirstBlock && FMath::IsNearlyEqual(Blocks[16].X, 30.5f));
		TestTrue(TEXT("and closes past the strip's end"),
			FMath::RoundToInt(Blocks[24].Z) == AcDungeonSweep::LastBlock && FMath::IsNearlyEqual(Blocks[24].Y, 229.5f));
		TestTrue(TEXT("points are measured off the wall face"), FMath::IsNearlyEqual(Strip.Sections[0].Points[1].X, 10.0f));
	}
	TArray<AcDungeonSweep::FStripSourceSection> NoBedding = SweepStrip();
	NoBedding.Pop();
	AcDungeonSweep::FStrip Rejected;
	TestFalse(TEXT("a strip without a bedding is refused"), AcDungeonSweep::AnalyzeStrip(NoBedding, Rejected));

	// A run along UE +y with the room at +x; its far end meets a wall facing back down the run.
	FAcSweepEnd Square;
	FAcSweepEnd Inside;
	Inside.bCorner = true;
	Inside.OtherInward = FVector2f(0.0f, 1.0f); // AC: UE (0, -1)
	const FVector2f Inward(1.0f, 0.0f);
	const FVector2f Out(0.0f, 1.0f);
	TestEqual(TEXT("a square end reaches nowhere"), AcDungeonSweep::Reach(Square, Inward, Out, 10.0f, 50.0f, 0.0f), 0.0f);
	TestTrue(TEXT("an inside corner pulls a point back by its depth"),
		FMath::IsNearlyEqual(AcDungeonSweep::Reach(Inside, Inward, Out, 10.0f, 50.0f, 0.0f), -10.0f));
	Inside.OtherLean = 0.2f;
	TestTrue(TEXT("against a leaning wall the mitre follows its face up"),
		FMath::IsNearlyEqual(AcDungeonSweep::Reach(Inside, Inward, Out, 10.0f, 100.0f, 0.0f), -30.0f));
	FAcSweepEnd Outside = Inside;
	Outside.OtherInward = FVector2f(0.0f, -1.0f);
	Outside.OtherLean = 0.0f;
	TestTrue(TEXT("an outside corner wraps past the end"),
		FMath::IsNearlyEqual(AcDungeonSweep::Reach(Outside, Inward, Out, 10.0f, 50.0f, 0.0f), 10.0f));

	// One 3 m run (AC metres, y mirrored into UE) with a square start and an inside corner at its end.
	FAcSweepVariant Variant;
	Variant.SlotCount = 1;
	FAcSweepRun& Run = Variant.Runs.AddDefaulted_GetRef();
	Run.A = FVector2f(0.0f, 0.0f);
	Run.B = FVector2f(0.0f, -3.0f);
	Run.Inward = FVector2f(1.0f, 0.0f);
	Run.Ends[1].bCorner = true;
	Run.Ends[1].OtherInward = FVector2f(0.0f, 1.0f);
	TArray<FProcMeshSection> Sections;
	const AcDungeonSweep::FStrip Strips[] = {Strip};
	AcDungeonSweep::SweepVariant(Variant, TArray<bool>({true}), Strips, 2, 7u, Sections);
	if (TestEqual(TEXT("one section per material"), Sections.Num(), 2))
	{
		float Lowest = TNumericLimits<float>::Max();
		float FarthestFront = TNumericLimits<float>::Lowest();
		float FarthestBack = TNumericLimits<float>::Lowest();
		for (const FProcMeshVertex& Vertex : Sections[0].ProcVertexBuffer)
		{
			Lowest = FMath::Min(Lowest, static_cast<float>(Vertex.Position.Y));
			if (Vertex.Position.X > 9.9)
			{
				FarthestFront = FMath::Max(FarthestFront, static_cast<float>(Vertex.Position.Y));
			}
			FarthestBack = FMath::Max(FarthestBack, static_cast<float>(Vertex.Position.Y));
		}
		TestTrue(TEXT("the square start takes the stagger out"), FMath::IsNearlyEqual(Lowest, 0.0f, 0.01f));
		TestTrue(TEXT("the back of the stone reaches the corner"), FMath::IsNearlyEqual(FarthestBack, 300.0f, 0.01f));
		TestTrue(TEXT("the face of the bottom course is mitred short of it"), FarthestFront < 291.0f);
		TestFalse(TEXT("normals are computed"), Sections[0].ProcVertexBuffer[0].Normal.IsNearlyZero());
	}
	TArray<FProcMeshSection> Unstyled;
	AcDungeonSweep::SweepVariant(Variant, TArray<bool>({false}), Strips, 2, 7u, Unstyled);
	TestTrue(TEXT("an unstyled slot is not dressed"), Unstyled[0].ProcVertexBuffer.IsEmpty() && Unstyled[1].ProcVertexBuffer.IsEmpty());
	return true;
}
#endif
