#if WITH_DEV_AUTOMATION_TESTS

#include "AcOlthoiWideRoomGeneratorFit.h"
#include "AcOlthoiWideRoomGeneratorSaddle.h"
#include "AcOlthoiWideRoomGeneratorSpine.h"
#include "Misc/AutomationTest.h"

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

// Expected values come from CPython 3.14 running OlthoiWideRoomSpines/section.py, ramp_saddle.py
// and tools/world_art/olthoi_spine_fit.py / olthoi_wall_spine_fit.py on the same inputs; exact.
static void ExpectExact(FAutomationTestBase& Test, const TCHAR* What, double Actual, double Expected)
{
	if (Actual != Expected) { Test.AddError(FString::Printf(TEXT("%s: %.17g, expected %.17g"), What, Actual, Expected)); }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorSectionTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.Section",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorSectionTest::RunTest(const FString&)
{
	using namespace AcOlthoiWideRoomGenerator;
	double Across = 0.0;
	double Outward = 0.0;
	FVector4 Colour{ForceInit};
	Section::Sample(19, 37.5, 1.3, .4, .7, Across, Outward, Colour);
	ExpectExact(*this, TEXT("section across"), Across, 14.397401144511267);
	ExpectExact(*this, TEXT("section outward"), Outward, -3.928010772851475);
	ExpectExact(*this, TEXT("section crest colour"), Colour.X, 0.26749882862458735);
	const FVector2D Controls[4] = {FVector2D(0, 0), FVector2D(100, 20), FVector2D(250, -30), FVector2D(300, 0)};
	const FVector2D Point = Section::Curve(Controls, .37);
	ExpectExact(*this, TEXT("curve x"), Point.X, 114.86017499999998);
	ExpectExact(*this, TEXT("curve y"), Point.Y, 17.118825000000005);
	const FVector Sweep[3] = {FVector(0, 0, 0), FVector(10, 50, 5), FVector(80, 40, -3)};
	const FVector Bezier = Section::RampCurve(Sweep, .3);
	ExpectExact(*this, TEXT("ramp curve x"), Bezier.X, 11.399999999999999);
	ExpectExact(*this, TEXT("ramp curve z"), Bezier.Z, 1.8299999999999998);
	const FVector2D Guide[4] = {FVector2D(0, 0), FVector2D(.32, .008), FVector2D(.67, -.006), FVector2D(1, 0)};
	ExpectExact(*this, TEXT("guide offset"), GuideOffset(Guide, .5), 0.0007000816326530618);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorSaddleTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.Saddle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorSaddleTest::RunTest(const FString&)
{
	using namespace AcOlthoiWideRoomGenerator;
	const FMesh Saddle = SaddleMesh(3);
	TestEqual(TEXT("saddle level 3 vertices"), Saddle.Vertices.Num(), 1638);
	TestEqual(TEXT("saddle level 3 indices"), Saddle.Triangles.Num(), 9828);
	if (Saddle.Vertices.Num() > 37)
	{
		ExpectExact(*this, TEXT("saddle vertex 37 across"), Saddle.Vertices[37].Y, 0.26997636253584356);
		ExpectExact(*this, TEXT("saddle vertex 37 height"), Saddle.Vertices[37].Z, 6.5116725801940065);
		ExpectExact(*this, TEXT("saddle uv 37"), Saddle.Uvs[37].Y, 0.3313212519627645);
		ExpectExact(*this, TEXT("last plate colour"), Saddle.Colors.Last().X, .78);
	}
	const FMesh Mucus = MucusMesh(3);
	TestEqual(TEXT("mucus level 3 vertices"), Mucus.Vertices.Num(), 522);
	TestEqual(TEXT("mucus level 3 indices"), Mucus.Triangles.Num(), 3060);
	if (Mucus.Vertices.Num() == 522)
	{
		ExpectExact(*this, TEXT("mucus lens vertex"), Mucus.Vertices[100].Z, -2.094285987054855);
		ExpectExact(*this, TEXT("mucus thread cap x"), Mucus.Vertices.Last().X, 0.6695561747058373);
		ExpectExact(*this, TEXT("mucus thread cap z"), Mucus.Vertices.Last().Z, -31.58407807688188);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorSurfacesTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.Surfaces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorSurfacesTest::RunTest(const FString&)
{
	using namespace AcOlthoiWideRoomGenerator;
	FSurfaces Surfaces;
	const FVector Low[3] = {FVector(0, 0, 10), FVector(100, 0, 10), FVector(0, 100, 30)};
	const FVector High[3] = {FVector(0, 0, 20), FVector(100, 0, 20), FVector(0, 100, 20)};
	const int32 Face[3] = {0, 2, 1};
	Surfaces.Append(1, EKind::Floor, Low, Face);
	Surfaces.Append(2, EKind::Floor, High, Face);
	const TOptional<FHit> Hit = Surfaces.Sample(EKind::Floor, 10.000001, 10.0);
	if (TestTrue(TEXT("a floor ray hits"), Hit.IsSet()))
	{
		TestEqual(TEXT("the floor takes the highest surface"), Hit->Owner, 2u);
		ExpectExact(*this, TEXT("at its height"), Hit->Point.Z, 20.0);
		ExpectExact(*this, TEXT("with an upward normal"), Hit->Normal.Z, 1.0);
	}
	// Python caches by round(x, 5): a nearby query returns the first query's point.
	const TOptional<FHit> Cached = Surfaces.Sample(EKind::Floor, 10.000004, 10.0);
	if (TestTrue(TEXT("the cached ray hits"), Cached.IsSet())) { ExpectExact(*this, TEXT("cached x"), Cached->Point.X, 10.000001); }
	TestFalse(TEXT("a crown ray over a floor-only index misses"), Surfaces.Sample(EKind::Crown, 10, 10).IsSet());
	return true;
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif

#endif
