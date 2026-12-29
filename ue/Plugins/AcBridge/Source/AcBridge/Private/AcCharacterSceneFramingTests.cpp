#include "AcCharacterSceneFraming.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterSceneClearing.h"
#include "AcCharacterSceneLandmarks.h"
#include "AcCharacterSceneSpots.h"
#include "AcGroundWindow.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

/** How far down the view something Height centimetres over the feet is: 0 its top, 1 its foot. */
static double FindDown(const FAcCharacterSceneView& View, double Height)
{
	const double Under = FMath::Atan((View.Height - Height) / View.Distance) + FMath::DegreesToRadians(View.Pitch);
	return 0.5 + 0.5 * FMath::Tan(Under) / AcCharacterSceneFraming::FindHalfHeight(View);
}

static FAcCharacterSceneFrame FindFrameAt(
	uint32 Place, uint32 Heritage, float Closeness, const FVector2f& Covered, double Size = 1.0)
{
	return AcCharacterSceneFraming::FindFrame(
		AcCharacterSceneSpots::Find(Place), Heritage, Size, AcCharacterSceneFraming::FindShares(Closeness), Covered);
}

/** The creator's cover at the usual text size, and as much as the largest text makes it. */
static const FVector2f SceneCovers[] = {FVector2f(0.1f, 0.17f), FVector2f(0.023f, 0.213f), FVector2f(0.2f, 0.4f)};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneFramesTest,
	"Mattekar.UI.PreWorld.CharacterScene.FramesStandClearOfTheScreen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneFramesTest::RunTest(const FString&)
{
	using namespace AcCharacterSceneFraming;
	for (const uint32 Heritage : AcCharacterSceneSpots::ListNearest(1, false))
	{
		const double Person = Heritage == 13u ? 2.0 : Heritage == 12u ? 1.45 : 1.0;
		const double Tall = Heritage == 6u ? 165.0 : 198.0 * Person;
		for (const FVector2f& Covered : SceneCovers)
		{
			const FString Name = FString::Printf(TEXT("heritage %u under %.2f, over %.2f"), Heritage, Covered.X, Covered.Y);
			const FAcCharacterSceneView Whole = FindView(FindFrameAt(Heritage, Heritage, FullFigure, Covered));
			TestTrue(Name + TEXT(": the whole figure's head is under the screen's words"), FindDown(Whole, Tall) >= Covered.X - 0.001);
			TestEqual(Name + TEXT(": its feet stand on the words below"), FindDown(Whole, 0.0), 1.0 - Covered.Y, 0.005);
			const FAcCharacterSceneFrame Cut = FindFrameAt(Heritage, Heritage, Usual, Covered);
			TestTrue(Name + TEXT(": the usual frame's head is too"), FindDown(FindView(Cut), Tall) >= Covered.X - 0.001);
			TestTrue(Name + TEXT(": and shows it larger"), Cut.High - Cut.Low <
				0.9 * (FindFrameAt(Heritage, Heritage, FullFigure, Covered).High - FindFrameAt(Heritage, Heritage, FullFigure, Covered).Low));
			TestTrue(Name + TEXT(": no lens is wider than the spot allows"), FMath::Max(FindView(Cut).FieldOfView, Whole.FieldOfView) <=
				AcCharacterSceneSpots::Find(Heritage).WidestView + 0.5);
		}
		// At the usual text size the picture ends over the ankles, so none of the near ground is in it.
		TestTrue(FString::Printf(TEXT("heritage %u is cut around the knees"), Heritage),
			FindFrameAt(Heritage, Heritage, Usual, SceneCovers[0]).Low > 5.0 * Person);
	}
	for (const float Closeness : {FullFigure, Usual, Face})
	{
		const FAcCharacterSceneFrame Home = FindFrameAt(1, 1, Closeness, SceneCovers[0]);
		for (const uint32 Place : AcCharacterSceneSpots::ListNearest(1, false))
		{
			const FAcCharacterSceneFrame There = FindFrameAt(Place, 1, Closeness, SceneCovers[0]);
			TestTrue(FString::Printf(TEXT("a person is as large at place %u (%.0f to %.0f)"), Place, There.Low, There.High),
				FMath::Abs((There.High - There.Low) / (Home.High - Home.Low) - 1.0) < 0.05);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneZoomTest,
	"Mattekar.UI.PreWorld.CharacterScene.ZoomIsOneMove",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneZoomTest::RunTest(const FString&)
{
	using namespace AcCharacterSceneFraming;
	for (const uint32 Heritage : AcCharacterSceneSpots::ListNearest(1, false))
	{
		const FAcCharacterSceneFrame Close = FindFrameAt(Heritage, Heritage, Face, SceneCovers[0]);
		double Last = MAX_dbl;
		for (int32 Step = 0; Step <= 20; ++Step)
		{
			const FAcCharacterSceneFrame Frame = FindFrameAt(Heritage, Heritage, 0.05f * Step, SceneCovers[0]);
			TestTrue(FString::Printf(TEXT("heritage %u only grows (%d of 20)"), Heritage, Step), Frame.High - Frame.Low < Last);
			Last = Frame.High - Frame.Low;
			TestTrue(TEXT("its face in the picture all the way"), Frame.Low < Close.Height && Frame.High > Close.Height);
		}
		TestEqual(TEXT("up close the camera is level with the face"), FindView(Close).Pitch, 0.0, 0.01);
	}
	// A body drawn larger or smaller than its model, as a heritage and gender have it, looks the same at every nearness.
	for (const uint32 Heritage : AcCharacterSceneSpots::ListNearest(1, false))
	{
		for (const double Size : {0.6, 0.9, 1.15, 1.3})
		{
			for (int32 Step = 0; Step <= 5; ++Step)
			{
				const float Closeness = ZoomNotch * Step;
				const FAcCharacterSceneFrame Model = FindFrameAt(Heritage, Heritage, Closeness, SceneCovers[0]);
				const FAcCharacterSceneFrame Drawn = FindFrameAt(Heritage, Heritage, Closeness, SceneCovers[0], Size);
				const FString Name = FString::Printf(TEXT("heritage %u at %.2f times, %d notches in"), Heritage, Size, Step);
				TestEqual(Name + TEXT(": the picture's foot"), Drawn.Low, Model.Low * Size, 0.1);
				TestEqual(Name + TEXT(": its top"), Drawn.High, Model.High * Size, 0.1);
				TestEqual(Name + TEXT(": its lens"), FindView(Drawn).FieldOfView, FindView(Model).FieldOfView, 0.05);
			}
		}
	}
	// From the clothes to the face and back the camera goes straight there, not by way of the low one between them.
	const FAcCharacterSceneSpot& Spot = AcCharacterSceneSpots::Find(1);
	const FVector3f Halfway = 0.5f * (FindShares(FullFigure) + FindShares(Face));
	TestTrue(TEXT("halfway from the whole figure to the face the camera is between the two"),
		FindFrame(Spot, 1, 1.0, Halfway, SceneCovers[0]).Height > Spot.FullHeight);
	FAcCharacterSceneFrame Stepped = FindFrame(Spot, 1, 1.0, FindShares(Usual), SceneCovers[0]);
	const FAcCharacterSceneView Before = FindView(Stepped);
	Stepped.Step(0.8);
	TestEqual(TEXT("a step nearer keeps the lens"), Stepped.High - Stepped.Low, 0.8 * (FindReach(Spot, 1, 1.0, FindShares(Usual), SceneCovers[0]) * 2.0), 0.01);
	TestTrue(TEXT("and brings the camera in"), Stepped.Distance < Before.Distance);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreationZoomTest,
	"Mattekar.UI.PreWorld.CharacterScene.StepsOpenInTheirOwnFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCreationZoomTest::RunTest(const FString&)
{
	using namespace AcCharacterSceneFraming;
	enum EPage { Heritage, Profession, Skills, Appearance, Town, Summary };
	FAcCreationZoom Zoom;
	TestEqual(TEXT("the creator opens in the usual frame"), Zoom.GetCloseness(), Usual);
	const auto Show = [&Zoom](EPage Page, bool bClothing = false)
	{
		Zoom.ShowStep(Page, bClothing);
		return Zoom.GetCloseness();
	};
	TestTrue(TEXT("heritage, profession, skills and town have it too"), Show(Heritage) == Usual && Show(Profession) == Usual &&
		Show(Skills) == Usual && Show(Town) == Usual);
	TestEqual(TEXT("the face while its features are chosen"), Show(Appearance), Face);
	TestEqual(TEXT("the clothes are seen whole"), Show(Appearance, true), FullFigure);
	TestEqual(TEXT("and so is the finished character"), Show(Summary), FullFigure);

	Show(Town);
	Zoom.Move(0.0f);
	TestEqual(TEXT("a stick that only turns zooms nothing"), Show(Summary), FullFigure);
	Show(Appearance);
	Zoom.Move(-0.4f);
	const float Chosen = Zoom.GetCloseness();
	TestEqual(TEXT("the player's own zoom stays through the step"), Show(Appearance, true), Chosen);
	TestEqual(TEXT("until the next one"), Show(Town), Usual);
	Zoom.Move(-5.0f);
	TestEqual(TEXT("no farther than the whole figure"), Zoom.GetCloseness(), FullFigure);
	Zoom.Reset();
	TestEqual(TEXT("reset is the step's own frame"), Zoom.GetCloseness(), Usual);

	Zoom.MakeRoomForBow(true);
	TestEqual(TEXT("a drawn bow is seen whole"), Show(Profession), WithBow);
	Zoom.Move(0.1f);
	TestEqual(TEXT("the player's zoom goes on from there"), Zoom.GetCloseness(), WithBow + 0.1f);
	Zoom.Reset();
	Zoom.MakeRoomForBow(false);
	TestEqual(TEXT("another weapon has the usual frame"), Zoom.GetCloseness(), Usual);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneLandmarksTest,
	"Mattekar.UI.PreWorld.CharacterScene.StandsWhereTheWorldHasItsPlace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneLandmarksTest::RunTest(const FString&)
{
	TSet<uint16> Lost;
	const auto Choose = [&Lost](uint32 Heritage) -> const FAcCharacterSceneSpot&
	{
		return FAcCharacterSceneLandmarks::Choose(Heritage, [&Lost](uint16 Landblock) { return !Lost.Contains(Landblock); });
	};
	for (const uint32 Heritage : AcCharacterSceneSpots::ListNearest(1, false))
	{
		TestTrue(TEXT("a world with every landmark has every place"), &Choose(Heritage) == &AcCharacterSceneSpots::Find(Heritage));
	}
	// What a server's world lost of the retail one's: the city, the siphon and the castle.
	TSet<uint16> Places;
	for (const uint32 Heritage : {4u, 6u, 11u})
	{
		Lost.Add(AcCharacterSceneSpots::Find(Heritage).Landmark);
		const FAcCharacterSceneSpot& Plainer = Choose(Heritage);
		TestTrue(TEXT("a lost landmark leaves a plainer place, still that people's"),
			&Plainer != &AcCharacterSceneSpots::Find(Heritage) && Plainer.Heritage == Heritage);
		Places.Add(Plainer.Landblock);
	}
	TestEqual(TEXT("each a place of its own"), Places.Num(), 3);
	TestTrue(TEXT("the others keep theirs"), &Choose(8u) == &AcCharacterSceneSpots::Find(8u));
	Lost.Append(Places);
	TestEqual(TEXT("with that gone too, the first town"), Choose(6u).Heritage, 1u);
	Lost.Add(AcCharacterSceneSpots::Find(1u).Landmark);
	TestTrue(TEXT("with everything gone, its own"), &Choose(6u) == &AcCharacterSceneSpots::Find(6u));
	TestTrue(TEXT("what grows from the land is never lost"), &Choose(12u) == &AcCharacterSceneSpots::Find(12u));
	FAcCharacterSceneLandmarks Unread;
	TestTrue(TEXT("a DAT that can not be read has every landmark"),
		&Unread.Find(6u, TEXT("Z:/no-such-folder")) == &AcCharacterSceneSpots::Find(6u));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSceneClearingTest,
	"Mattekar.UI.PreWorld.CharacterScene.NoPlantsBeforeTheFigure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSceneClearingTest::RunTest(const FString&)
{
	ON_SCOPE_EXIT
	{
		AcGroundWindow::ClearScene();
	};
	constexpr double BlockCm = 19200.0;
	const uint32 Landblock = 0x1010;
	AcGroundWindow::ClearScene();
	TestTrue(TEXT("the world has no clearing"), AcCharacterSceneClearing::FindIn(Landblock).IsEmpty());
	// Two metres from the west edge of the block, looking east: the camera stands in the next block.
	const FVector2D Figure(200.0, -9600.0);
	const AcGroundWindow::FScenePlace Place{Landblock, FVector(0x10 * BlockCm + Figure.X, -0x10 * BlockCm + Figure.Y, 0.0), 0.0, 900.0};
	AcGroundWindow::SetScene(1, {Place});
	const TArray<FAcCharacterSceneClearing> Own = AcCharacterSceneClearing::FindIn(Landblock);
	const auto IsKept = [](const TArray<FAcCharacterSceneClearing>& Clearings, const FVector2D& Point)
	{
		return AcCharacterSceneClearing::IsKept(Clearings, Point, 0);
	};
	TestEqual(TEXT("a scene has one"), Own.Num(), 1);
	TestFalse(TEXT("nothing stands in the figure"), AcCharacterSceneClearing::IsKept(Own, Figure, 255));
	TestFalse(TEXT("nor before it"), AcCharacterSceneClearing::IsKept(Own, Figure + FVector2D(-190.0, 100.0), 255));
	TestTrue(TEXT("behind it the place is as it was"), IsKept(Own, Figure + FVector2D(600.0, 0.0)));
	TestTrue(TEXT("and to its sides"), IsKept(Own, Figure + FVector2D(0.0, 400.0)));
	const FVector2D Edge = Figure + FVector2D(0.0, 230.0);
	TestTrue(TEXT("at the edge some stay and some go"), AcCharacterSceneClearing::IsKept(Own, Edge, 0) &&
		!AcCharacterSceneClearing::IsKept(Own, Edge, 255));
	const TArray<FAcCharacterSceneClearing> West = AcCharacterSceneClearing::FindIn(Landblock - 0x100);
	TestFalse(TEXT("the ground before the camera in the next block is clear too"),
		West.IsEmpty() || AcCharacterSceneClearing::IsKept(West, FVector2D(BlockCm - 400.0, Figure.Y), 255));
	TestTrue(TEXT("a block farther off has none"), AcCharacterSceneClearing::FindIn(Landblock + 0x200).IsEmpty());

	// #10013: a newer object standing over the edge from the next block, 6 m by 2 m, turned a quarter.
	const FAcCharacterSceneClearing Footprint{FVector2D(-50.0, -5000.0), FVector2D(0.0, 1.0), 0.0, FVector2D(300.0, 100.0)};
	TestTrue(TEXT("its footprint reaches in"), Footprint.TouchesLandblock());
	TestFalse(TEXT("nothing grows in it"), AcCharacterSceneClearing::IsKept({Footprint}, FVector2D(40.0, -4750.0), 255));
	TestTrue(TEXT("all of it does beside it"), AcCharacterSceneClearing::IsKept({Footprint}, FVector2D(60.0, -5000.0), 255));
	FAcCharacterSceneClearing Inland = Footprint;
	Inland.Figure.X = -101.0;
	TestFalse(TEXT("one short of the edge does not"), Inland.TouchesLandblock());
	return true;
}

#endif
