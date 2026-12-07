#if WITH_DEV_AUTOMATION_TESTS

#include "AcOlthoiWideRoomGeneratorDressing.h"
#include "AcOlthoiWideRoomGeneratorLod.h"
#include "AcOlthoiWideRoomGeneratorMath.h"
#include "AcOlthoiWideRoomGeneratorRoutes.h"
#include "Misc/AutomationTest.h"

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

// The expected values were computed with CPython 3.14 running tools/world_art/olthoi_gallery_routes.py
// (GroundPlan over spine.Surfaces(minimum_z={})) on the same two floors; the comparisons are exact.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorGalleryRoutesTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.GalleryRoutes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorGalleryRoutesTest::RunTest(const FString&)
{
	using namespace AcOlthoiWideRoomGenerator;
	FSurfaces Surfaces = FSurfaces::WithoutMinimum();
	const auto Quad = [&Surfaces](uint32 Owner, double X0, double Y0, double X1, double Y1, double Z)
	{
		const FVector Vertices[4] = {FVector(X0, Y0, Z), FVector(X1, Y0, Z), FVector(X1, Y1, Z), FVector(X0, Y1, Z)};
		const int32 Triangles[6] = {0, 2, 1, 0, 3, 2};
		Surfaces.Append(Owner, EKind::Floor, Vertices, Triangles);
	};
	// Two floors joined by a 20 cm step through one opening.
	Quad(1, 0., 0., 1200., 1200., 0.);
	Quad(2, 1200., 0., 2000., 1200., 20.);
	FCellLinks Links;
	Links.Add(1, {1, 2});
	Links.Add(2, {1, 2});
	FCellOpenings Openings;
	Openings.Add({1, 2}, {FPlanBox{{1150., 0.}, {1250., 1200.}}});
	Openings.Add({2, 1}, {FPlanBox{{1150., 0.}, {1250., 1200.}}});
	FGroundPlan Plan(Surfaces, EKind::Floor, Links, Openings);
	const FPoint2 Anchors[3] = {{130., 170.}, {1850., 1010.}, {150., 1100.}};
	const TArray<TArray<FHit>> Routes = Plan.Routes(Anchors, 14.);
	const auto Sums = [](const TArray<FHit>& Route, double& OutX, double& OutY)
	{
		TArray<double> Xs, Ys;
		for (const FHit& Hit : Route)
		{
			Xs.Add(Hit.Point.X);
			Ys.Add(Hit.Point.Y);
		}
		OutX = AcOlthoiGeneratorMath::Sum(Xs);
		OutY = AcOlthoiGeneratorMath::Sum(Ys);
	};
	if (TestEqual(TEXT("a trunk and one branch"), Routes.Num(), 2) && TestEqual(TEXT("trunk stations"), Routes[0].Num(), 120) &&
		TestEqual(TEXT("branch stations"), Routes[1].Num(), 48))
	{
		// The farthest pair of tips is the trunk, from the step's far side back across the opening.
		TestTrue(TEXT("the trunk starts at its tip"), Routes[0][0].Point == FVector(1850., 1010., 20.) && Routes[0][0].Owner == 2);
		TestTrue(TEXT("and ends at the first tip"), Routes[0].Last().Point == FVector(130., 170., 0.) && Routes[0].Last().Owner == 1);
		double X = 0.0, Y = 0.0;
		Sums(Routes[0], X, Y);
		TestEqual(TEXT("trunk stations x"), X, 139085.234375);
		TestEqual(TEXT("trunk stations y"), Y, 52312.734375);
		// The branch joins the trunk where it crossed the nearest 2 m node.
		TestTrue(TEXT("the branch joins the trunk"), Routes[1].Last().Point == FVector(185.78125, 147.03125, 0.));
		Sums(Routes[1], X, Y);
		TestEqual(TEXT("branch stations x"), X, 5197.7685546875);
		TestEqual(TEXT("branch stations y"), Y, 27976.0107421875);
	}
	const FPoint2 Controls[3] = {{100., 100.}, {900., 700.}, {1700., 300.}};
	const TArray<FHit> Ribbon = Plan.Smooth(Controls, 5.);
	if (TestEqual(TEXT("smooth spaces its stations"), Ribbon.Num(), 104))
	{
		TestTrue(TEXT("the Chaikin corner"), Ribbon[52].Point == FVector(883.3333333333334, 572.9166666666666, 0.));
	}

	// The routes read the gallery skins as the cache stores them: float32 positions, widened.
	FMesh Level;
	Level.Vertices = {FVector(.1, -2.3, 1e-3), FVector(100., 0., 0.), FVector(0., 100., 0.)};
	Level.Triangles = {0, 2, 1};
	Level.Uvs = {FVector2D(0, 0), FVector2D(1, 0), FVector2D(0, 1)};
	Level.Colors = {FVector4(1, 1, 1, 1), FVector4(1, 1, 1, 1), FVector4(1, 1, 1, 1)};
	TArray<uint8> Raw;
	FMesh Skin;
	if (TestTrue(TEXT("levels encode"), EncodeLevels({Level, Level, Level, Level}, Raw)) && TestTrue(TEXT("the first level decodes"), FirstLevel(Raw, Skin)))
	{
		TestTrue(TEXT("float32 positions"), Skin.Vertices[0] == FVector(0.10000000149011612, -2.2999999523162842, 0.0010000000474974513));
		TestTrue(TEXT("indices kept"), Skin.Triangles == TArray<int32>({0, 2, 1}));
	}
	return true;
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif

#endif
