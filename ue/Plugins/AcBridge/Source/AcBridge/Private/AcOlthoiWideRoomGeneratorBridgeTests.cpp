#if WITH_DEV_AUTOMATION_TESTS

#include "AcOlthoiWideRoomGeneratorBridgeDress.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

// The expected values were computed with CPython 3.14 running IncunabulaBridge/platform_fan.py (surface, the
// first rim blade of platform_fans.json, level 3) and fit_bridge.py (path); the comparisons are exact.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorBridgeShapesTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.BridgeShapes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorBridgeShapesTest::RunTest(const FString&)
{
	using namespace AcOlthoiWideRoomGenerator;
	const TCHAR* const Blade = TEXT("{\"points\": [[-107, 22, -31], [-72, 23, -28], [-37, 21, -23], [-11, 15, -12], [8, 4, -1], [21, -19, 3], ")
		TEXT("[42, -46, 4], [71, -83, 5], [82, -132, 4.4], [105, -188, 4.4], [161, -237, 4.3], [221, -291, 3.9], [238, -340, 1.3]], ")
		TEXT("\"width\": 23, \"height\": 8.5, \"phase\": 1.1, \"stripe\": true}");
	TSharedPtr<FJsonObject> Guide;
	if (!TestTrue(TEXT("blade parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Blade), Guide) && Guide)) { return false; }
	FMesh Stripe;
	FMesh Chitin;
	FString Error;
	if (!TestTrue(TEXT("stripe surface"), PlatformFan(*Guide, TEXT("rim"), true, 3, Stripe, Error))
		|| !TestTrue(TEXT("chitin surface"), PlatformFan(*Guide, TEXT("rim"), false, 3, Chitin, Error)))
	{
		return false;
	}
	TestEqual(TEXT("stripe vertices"), Stripe.Vertices.Num(), 45);
	TestEqual(TEXT("stripe indices"), Stripe.Triangles.Num(), 168);
	TestTrue(TEXT("stripe vertex 7"), Stripe.Vertices[7] == FVector(21.864453591091703, -18.49243111441979, 10.994084258651007));
	TestTrue(TEXT("stripe tip"), Stripe.Vertices.Last() == FVector(231.66178652047478, -313.4153050886315, 4.475663584239507));
	TestTrue(TEXT("stripe tip UV"), Stripe.Uvs.Last() == FVector2D(3.0, 1.0));
	TestEqual(TEXT("chitin vertices"), Chitin.Vertices.Num(), 105);
	TestEqual(TEXT("chitin indices"), Chitin.Triangles.Num(), 504);
	TestTrue(TEXT("chitin vertex 7"), Chitin.Vertices[7] == FVector(-76.45587905169971, 23.005830903790084, -37.20917906989293));
	TestTrue(TEXT("chitin tip"), Chitin.Vertices.Last() == FVector(238.3343256342525, -339.88727360680485, 1.3000000012999995));

	// fit_bridge.path: ceil(sum of control distances / 11 cm) stations on the section curve.
	const FVector Controls[3] = {FVector(0.0, 0.0, 0.0), FVector(100.0, 0.0, 0.0), FVector(100.0, 100.0, 50.0)};
	TArray<FVector> Points;
	if (TestTrue(TEXT("path"), BridgePath(Controls, Points, Error)) && TestEqual(TEXT("path stations"), Points.Num(), 21))
	{
		TestTrue(TEXT("path station 7"), Points[7] == FVector(74.2, -7.350000000000001, -3.6750000000000007));
	}
	const FVector Same[2] = {FVector(1.0, 2.0, 3.0), FVector(1.0, 2.0, 3.0)};
	TestFalse(TEXT("a path of coincident controls is rejected"), BridgePath(Same, Points, Error));
	return true;
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif

#endif
