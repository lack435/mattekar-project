#include "AcHudLayoutTestViewport.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcMagicWidget.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Styling/CoreStyle.h"
#include "UObject/GarbageCollection.h"
#include "Widgets/Layout/SBorder.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHudLayoutTestViewportResourcesTest,
	"Mattekar.UI.HudLayout.TestViewportResources",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHudLayoutTestViewportResourcesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TWeakObjectPtr<UWorld> BareWorld = CreateHudLayoutTestWorld();
	TestNull(TEXT("the bare UI world needs no render scene"), BareWorld->Scene);
	DestroyHudLayoutTestWorld(BareWorld.Get());

	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<UGameViewportClient> Client;
	TWeakObjectPtr<UAcMagicWidget> Panel;
	TSharedPtr<SOverlay> Layer;
	{
		FHudLayoutTestViewport Viewport;
		World = Viewport.World;
		Client = GEngine->GetWorldContextFromWorldChecked(World.Get()).GameViewport;
		Layer = Viewport.Layer;
		TestNull(TEXT("the viewport UI world needs no render scene"), World->Scene);
		Panel = CreateWidget<UAcMagicWidget>(World.Get(), UAcMagicWidget::StaticClass());
		if (TestNotNull(TEXT("a UMG panel is created without a scene"), Panel.Get()))
		{
			Panel->AddToViewport();
			TestTrue(TEXT("the viewport hosts the panel"), Layer->GetChildren()->Num() > 0);
		}
		Layer->AddSlot()
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
			.BorderBackgroundColor(FLinearColor::Red)
		];
		if (FApp::CanEverRender())
		{
			TArray<FColor> Pixels;
			TestTrue(TEXT("offscreen Slate painting still works"),
				PaintHudLayoutTestViewport(Viewport, FIntPoint(32, 32), &Pixels));
			if (TestEqual(TEXT("the whole render target is read back"), Pixels.Num(), 32 * 32))
			{
				const FColor Centre = Pixels[16 * 32 + 16];
				TestTrue(TEXT("the overlay paints the red border"), Centre.R > 200 && Centre.G < 10 && Centre.B < 10);
			}
		}
	}
	TestEqual(TEXT("teardown clears even a retained overlay"), Layer->GetChildren()->Num(), 0);
	TestNull(TEXT("teardown removes the world context"), GEngine->GetWorldContextFromWorld(World.Get()));
	Layer.Reset();
	// Collect here, after all fixture users have left scope. Fixture teardown must not
	// collect unrelated raw UObjects still in use by a caller or another nested fixture.
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	FlushRenderingCommands();
	TestFalse(TEXT("the bare world is collectible"), BareWorld.IsValid());
	TestFalse(TEXT("the viewport world is collectible"), World.IsValid());
	TestFalse(TEXT("the viewport client is collectible"), Client.IsValid());
	TestFalse(TEXT("the hosted panel is collectible"), Panel.IsValid());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
