#if WITH_DEV_AUTOMATION_TESTS

#include "AcCanyonRandom.h"
#include "AcCanyonRelief.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCanyonReliefTest, "AcBridge.Biome.Canyon.Relief",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCanyonReliefTest::RunTest(const FString& Parameters)
{
	// The authored courses share a single CPython random stream across landblocks.
	FAcCanyonRandom Random(609);
	TestEqual(TEXT("Course thickness draw"), Random.Uniform(0., 1.), 0.6298987460426468, 1.e-14);
	TestEqual(TEXT("Course phase draw"), Random.Uniform(0., 1.), 0.3093322071573543, 1.e-14);

	constexpr uint32 Word = 0x1f7c;
	FAcCanyonGround Ground;
	Ground.BlockX = Word >> 8;
	Ground.BlockY = Word & 255;
	FAcCanyonTile Fields;
	constexpr int32 Side = FAcCanyonTile::Resolution + 4;
	Fields.Weight.Init(255, Side * Side);
	FProcMeshSection Cliffs;
	AcCanyonRelief::BuildCliffs(Word, Ground, Fields, Cliffs);
	TestTrue(TEXT("Flat ground has no cliff faces"), Cliffs.ProcIndexBuffer.IsEmpty());
	// One raised retail vertex creates a summit and four surrounding terrain creases.
	Ground.Heights[5][5] = 60.0f;
	AcCanyonRelief::BuildCliffs(Word, Ground, Fields, Cliffs);
	TestFalse(TEXT("Steep exposed faces receive strata"), Cliffs.ProcIndexBuffer.IsEmpty());
	Fields.Weight.Init(0, Side * Side);
	FProcMeshSection Excluded;
	AcCanyonRelief::BuildCliffs(Word, Ground, Fields, Excluded);
	TestTrue(TEXT("A biome exclusion suppresses cliff faces"), Excluded.ProcIndexBuffer.IsEmpty());

	FAcCanyonPlate Plate;
	Plate.PositionMeters = FVector2f(96.f, 96.f);
	Plate.RadiiMeters = FVector2f(1.6f, 1.2f);
	Plate.RiseMeters = 0.18f;
	Plate.YawDegrees = 25.f;
	Plate.Seed = 609;
	FProcMeshSection Plates;
	AcCanyonRelief::BuildPlates(Ground, {Plate}, Plates);
	TestFalse(TEXT("Fitted plate has visible faces"), Plates.ProcIndexBuffer.IsEmpty());
	double MaximumRiseCm = -DBL_MAX;
	for (int32 Face = 0; Face < Plates.ProcIndexBuffer.Num(); Face += 3)
	{
		const FVector Center = (Plates.ProcVertexBuffer[Plates.ProcIndexBuffer[Face]].Position
			+ Plates.ProcVertexBuffer[Plates.ProcIndexBuffer[Face + 1]].Position
			+ Plates.ProcVertexBuffer[Plates.ProcIndexBuffer[Face + 2]].Position) / 3.0;
		const double GroundCm = 100.0 * Ground.HeightMeters(Center.X / 100.0, Center.Y / 100.0);
		MaximumRiseCm = FMath::Max(MaximumRiseCm, Center.Z - GroundCm);
	}
	TestTrue(TEXT("Rock is exposed within the approved 13 cm envelope across a crest"),
		MaximumRiseCm > 1.0 && MaximumRiseCm <= 13.01);
	return true;
}

#endif
