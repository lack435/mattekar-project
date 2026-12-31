#include "AcMapWindowTestHelpers.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatDomain.h"
#include "AcMapCoordinates.h"

// #10473: coordinates clicked in chat open the Map there with a mark, unless a plugin host takes the click. The mark
// lasts until a click on empty map or the Map's close.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapPlaceMarkFromChatTest, "Mattekar.UI.Map.PlaceMark.FromChat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapPlaceMarkFromChatTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMapWindowTests;
	FOpenMap Open;
	if (!Open.Open(*this))
	{
		return false;
	}
	UAcChatDomain* Chat = NewObject<UAcChatDomain>(GetTransientPackage());
	FAcChatLink Link;
	Link.Kind = EAcChatLinkKind::Coordinate;
	Link.NorthSouth = -61.4;
	Link.EastWest = 82.5;
	Open.Model().SetZoomLevel(6);
	Open.Model().SetFollowPlayer(true);
	const FVector2D Before = Open.Model().GetCenterNormalized();

	int32 PluginClicks = 0;
	Chat->SetCoordinateClickForTests([&PluginClicks](double NorthSouth, double EastWest)
	{
		PluginClicks += NorthSouth == -61.4 && EastWest == 82.5 ? 1 : 0;
		return true;
	}, Open.Map);
	TestTrue(TEXT("a plugin host takes the click"), Chat->ClickLink(Link) && PluginClicks == 1);
	TestTrue(TEXT("and the Map stays as it was"), !Open.Map->GetPlaceMark() && Open.Model().IsFollowingPlayer() &&
		Open.Model().GetCenterNormalized() == Before);

	Chat->SetCoordinateClickForTests([](double, double) { return false; }, Open.Map);
	TestTrue(TEXT("with none to take it, the Map does"), Chat->ClickLink(Link));
	FVector2D Expected = FVector2D::ZeroVector;
	AcMapCoordinates::ToNormalized(82.5, -61.4, Expected);
	TestTrue(TEXT("with a mark on the place"), Open.Map->GetPlaceMark() &&
		Open.Map->GetPlaceMark()->Normalized.Equals(Expected));
	TestTrue(TEXT("the Map centered there"), Open.Model().GetCenterNormalized().Equals(Expected, 1e-6));
	TestFalse(TEXT("no longer following the player"), Open.Model().IsFollowingPlayer());
	TestEqual(TEXT("closer in"), Open.Model().GetZoomLevel(), 2);

	// Zoomed in closer already, the Map stays that close.
	Open.Model().SetZoomLevel(0);
	Chat->ClickLink(Link);
	TestEqual(TEXT("a closer zoom stays"), Open.Model().GetZoomLevel(), 0);

	if (UAcMapSurface* Surface = Open.Find<UAcMapSurface>(TEXT("MapSurface")))
	{
		const FSurfacePointer Pointer(*Surface);
		for (int32 Frame = 0; Frame < 120; ++Frame)
		{
			Pointer.Tick(0.05f);
		}
		Pointer.Click(EKeys::LeftMouseButton, FVector2D(40.0, 40.0));
		TestFalse(TEXT("a click on empty map lets go of the mark"), Open.Map->GetPlaceMark().IsSet());
	}

	Link.EastWest = 150.0;
	TestFalse(TEXT("coordinates off the map are not shown"), Chat->ClickLink(Link));
	TestFalse(TEXT("and leave no mark"), Open.Map->GetPlaceMark().IsSet());

	Link.EastWest = 82.5;
	Chat->ClickLink(Link);
	Open.Map->CloseMap();
	TestFalse(TEXT("closing the Map lets go of it too"), Open.Map->GetPlaceMark().IsSet());
	Open.Map->SetPresentationAllowed(false);
	TestTrue(TEXT("where the Map may not show (Original View), a click opens nothing"), !Chat->ClickLink(Link) &&
		!Open.Map->IsMapOpen() && !Open.Map->GetPlaceMark());
	return true;
}

#endif
