#if WITH_DEV_AUTOMATION_TESTS

#include "AcOriginalViewVisibility.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewPortalWindowTest, "Mattekar.OriginalView.PortalWindows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewPortalWindowTest::RunTest(const FString&)
{
	using namespace AcOriginalView;
	TestTrue(TEXT("a positive-facing cell portal opens from its positive side"), IsPortalFacingCamera(3, 2.45, true));
	TestTrue(TEXT("a negative-facing landscape portal opens from its negative side"), IsPortalFacingCamera(5, -2.67, true));
	TestFalse(TEXT("a camera behind the positive side cannot see through"), IsPortalFacingCamera(3, -2.45, true));
	TestTrue(TEXT("a cell aperture accepts a viewer in its plane"), IsPortalFacingCamera(3, -0.0002f, true));
	TestFalse(TEXT("a building entrance rejects a viewer in its plane"), IsPortalFacingCamera(3, 0.0002f, false));
	const FMatrix44f Projection(
		FPlane4f(1, 0, 0, 0), FPlane4f(0, 1, 0, 0),
		FPlane4f(0, 0, 0, 1), FPlane4f(0, 0, 1, 0));
	const FVector Crossing[] = {{-0.5, -0.5, 0.5}, {0.5, -0.5, 2.0}, {0.5, 0.5, 2.0}, {-0.5, 0.5, 0.5}};
	const FPortalWindow CrossingWindow = ProjectPortalWindow(Crossing, Projection);
	TestEqual(TEXT("an opening spanning the near plane retains a finite aperture"), CrossingWindow.Num(), 4);
	// The root cell's doorway surrounds the viewer's sight cone between the eye and the
	// raster near plane. Its polygon is invisible, but the next room is still visible.
	const FVector CloseDoorway[] = {{-1, -1, -0.25}, {1, -1, 0.75}, {1, 1, 0.75}, {-1, 1, -0.25}};
	const FPortalWindow DoorwayWindow = ProjectPortalWindow(CloseDoorway, Projection);
	const FPortalWindow ViewInterior({{-0.99f, -0.99f}, {0.99f, -0.99f}, {0.99f, 0.99f}, {-0.99f, 0.99f}});
	TestTrue(TEXT("a doorway inside the raster near plane keeps the room visible"),
		IsPortalWindowContained(ViewInterior, DoorwayWindow));
	const FVector CloseRecess[] = {{0.05, -0.05, 0.25}, {0.15, -0.05, 0.25}, {0.15, 0.05, 0.25}, {0.05, 0.05, 0.25}};
	const FPortalWindow RecessWindow = ProjectPortalWindow(CloseRecess, Projection);
	TestFalse(TEXT("a narrow near opening does not admit the whole room"),
		RecessWindow.IsEmpty() || IsPortalWindowContained(MakeFullWindow(), RecessWindow));
	const FVector Behind[] = {{-1, -1, -1}, {1, -1, -1}, {1, 1, -1}, {-1, 1, -1}};
	TestTrue(TEXT("an opening behind the viewer exposes no cells"), ProjectPortalWindow(Behind, Projection).IsEmpty());
	const FPortalWindow Left({{-0.6f, -0.6f}, {-0.1f, -0.6f}, {-0.1f, 0.6f}, {-0.6f, 0.6f}});
	const FPortalWindow Right({{0.1f, -0.6f}, {0.6f, -0.6f}, {0.6f, 0.6f}, {0.1f, 0.6f}});
	TestTrue(TEXT("disjoint reciprocal openings expose no cells"), IntersectPortalWindows(Left, Right).IsEmpty());
	TestTrue(TEXT("a clipped opening is a subset of the viewport"), IsPortalWindowContained(CrossingWindow, MakeFullWindow()));
	TestFalse(TEXT("a disjoint path must be kept"), IsPortalWindowContained(Left, Right));
	AcOriginalView::FFrame Frame;
	const FPortalWindow Openings[] = {Left, Right};
	const FPortalWindowRange Union = AddPortalWindows(Frame, Openings);
	TestEqual(TEXT("one draw owns both distinct windows"), Union.Count, 2u);
	TestEqual(TEXT("both quadrilaterals contribute four planes"), Frame.PortalEdges.Num(), 8);
	Frame.ViewProjection = Projection;
	TestTrue(TEXT("a part centered inside the right aperture is admitted"),
		IntersectsPortalWindows(Frame, Union, FVector3f(0.6f, 0.0f, 2.0f), 0.05f));
	TestFalse(TEXT("a part between disjoint apertures is rejected"),
		IntersectsPortalWindows(Frame, Union, FVector3f(0.0f, 0.0f, 2.0f), 0.05f));
	TestTrue(TEXT("a part that crosses an aperture edge is admitted even with its center outside"),
		IntersectsPortalWindows(Frame, Union, FVector3f(0.15f, 0.0f, 2.0f), 0.1f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewReciprocalPortalTest, "Mattekar.OriginalView.ReciprocalPortal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewReciprocalPortalTest::RunTest(const FString&)
{
	using namespace AcOriginalView;
	const FPortalWindow Entrance({{-0.5f, -0.40f}, {0.64f, -0.33f}, {0.56f, 0.40f}, {-0.40f, 0.74f}});
	const FPortalWindow Reciprocal(
		{{-0.499999821f, -0.40f}, {0.64f, -0.33f}, {0.56f, 0.399999917f}, {-0.40f, 0.74f}});
	const FPortalWindow NextPortal({{-0.17f, -0.13f}, {0.20f, -0.09f}, {0.13f, 0.20f}, {-0.18f, 0.16f}});
	const FPortalWindow ThroughEntrance = IntersectPortalWindows(Entrance, Reciprocal);
	// Both openings contain the smaller portal, even when intersecting the two near-matching polygons
	// introduces a rounding artifact at one of their shared corners.
	TestEqual(TEXT("the smaller portal survives both openings without an extra clip edge"),
		IntersectPortalWindows(NextPortal, ThroughEntrance), NextPortal);
	return true;
}

#endif
