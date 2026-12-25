#include "AcMapWindow.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepadWindow.h"
#include "Misc/App.h"

#include "AcMapWindowTestHelpers.h"

// #9506: what the Map offers a gamepad, painted in a test viewport: the map under the ring, its places, the way back to the
// player, and the marker form instead of it all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapGamepadTest, "Mattekar.UI.Map.GamepadRing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapGamepadTest::RunTest(const FString&)
{
	using namespace AcMapWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted map is not moved"));
		return true;
	}
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UAcMapModel& Model = Open.Model();
	FAcUiModelTestAccess::SetMapPlayer(Model, true);
	Model.SetFollowPlayer(false);
	Model.SetZoomLevel(3);
	const FString Id = Open.AddMarker(TEXT("Shrine"));
	FAcMapMarkerRecord Shrine;
	Open.Map->GetPersonalMarker(Id, Shrine);
	const FVector2D Player = Model.GetPlayerPositionNormalized();
	Model.SetCenterNormalized(Shrine.Normalized);
	const auto Paint = [&Open]()
	{
		for (int32 Each = 0; Each < 3; ++Each)
		{
			PaintHudLayoutTestViewport(Open.Viewport, FIntPoint(1920, 1080));
		}
	};
	Paint();

	FAcGamepadWindow Offer;
	Open.Window->DescribeForGamepad(Offer);
	if (!TestTrue(TEXT("search, filters and the map, which it opens on"), Offer.Panes.Num() == 3 && Offer.StartPane == 2 &&
		Offer.bShouldersTakePanes && Offer.View && Offer.View->Root == Offer.Panes[2].Root))
	{
		return false;
	}
	Offer.View->Start();
	TestTrue(TEXT("a gamepad opens it on the player"), Model.GetCenterNormalized().Equals(Player, 1.0e-9));
	Offer.View->Move(FVector2D(100.0, 0.0));
	TestTrue(TEXT("the ring goes right over it, which stops following"),
		Model.GetCenterNormalized().X > Player.X && !Model.IsFollowingPlayer());
	const FVector2D Moved = Model.GetCenterNormalized();
	Offer.View->Start();
	TestTrue(TEXT("and it isn't started again"), Model.GetCenterNormalized().Equals(Moved, 1.0e-9));
	Offer.View->Move(FVector2D(0.0, -50.0));
	TestTrue(TEXT("up is north"), Model.GetCenterNormalized().Y > Moved.Y);

	Model.SetCenterNormalized(Shrine.Normalized);
	Paint();
	Offer.View->Move(FVector2D(-40.0, 0.0));
	Paint();
	const FVector2D Within(300.0, 300.0);
	const TOptional<FVector2D> Ahead = Offer.View->FindPlace(FVector2D(1.0, 0.0), 1.0, Within);
	if (TestTrue(TEXT("a marker to the right is found that way"), Ahead && Ahead->X > 20.0 && FMath::Abs(Ahead->Y) < 40.0))
	{
		TestFalse(TEXT("and no other"), Offer.View->FindPlace(FVector2D(-1.0, 0.0), 1.0, Within).IsSet());
		Offer.View->Move(*Ahead);
		Paint();
		const TOptional<FVector2D> There = Offer.View->FindPlace(FVector2D(1.0, 0.0), 0.0, FVector2D(2.0));
		TestFalse(TEXT("gone to, it is in the ring"), There.IsSet() && There->Size() > 1.5);
		const TOptional<FVector2D> Kept = Offer.View->FindKept(Id);
		TestTrue(TEXT("and found by its id"), Kept && Kept->Size() < 1.5 && !Offer.View->FindKept(TEXT("gone")).IsSet());
	}

	const int32 Zoom = Model.GetZoomLevel();
	TestEqual(TEXT("Y is the way back"), Offer.MainLabel.ToString(), FString(TEXT("My Position")));
	TestFalse(TEXT("which isn't in the ring"), Offer.View->bOnPlayer);
	Offer.Main();
	TestTrue(TEXT("to the player, at the same zoom"),
		Model.GetCenterNormalized().Equals(Player, 1.0e-9) && Model.GetZoomLevel() == Zoom);
	Paint();
	Open.Window->DescribeForGamepad(Offer = FAcGamepadWindow());
	TestTrue(TEXT("and leaves their arrow clear"), Offer.View && Offer.View->bOnPlayer);

	Open.RightClickMarker(Id);
	Open.ChooseMenuEntry(TEXT("EditMarker"));
	Paint();
	FAcGamepadWindow Form;
	Open.Window->DescribeForGamepad(Form);
	TestTrue(TEXT("a marker's form is stepped through instead"), Form.Over && !Form.View && Form.Panes.IsEmpty());
	TestEqual(TEXT("where Y saves"), Form.MainLabel.ToString(), FString(TEXT("Save")));
	Form.Main();
	Open.Window->DescribeForGamepad(Form = FAcGamepadWindow());
	TestTrue(TEXT("and gives the map back"), !Form.Over && Form.View.IsSet());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
