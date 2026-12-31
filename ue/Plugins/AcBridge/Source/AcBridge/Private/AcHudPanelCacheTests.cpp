#include "AcHudPanel.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_SLATE_DEBUGGING

#include "AcHudLayoutTestViewport.h"
#include "AcUiModel.h"
#include "AcVitalsHud.h"
#include "SAcHudPanelCache.h"

#include "Debugging/SlateDebugging.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/IConsoleManager.h"
#include "Input/HittestGrid.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SVirtualWindow.h"

// #10450: a HUD element that is always on screen paints from Slate's cache. A frame in which nothing changed paints
// none of its texts again, a change shows on the next frame, and what it paints is what an uncached paint shows.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHudPanelIdlePaintsFromCacheTest,
	"Mattekar.UI.HudPanel.IdlePaintsFromCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHudPanelIdlePaintsFromCacheTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted cache checks are skipped"));
		return true;
	}
	IConsoleVariable* CacheSwitch = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.UiPanelCache"));
	if (!TestNotNull(TEXT("the cache's switch"), CacheSwitch))
	{
		return false;
	}
	const int32 PreviousSwitch = CacheSwitch->GetInt();
	ON_SCOPE_EXIT { CacheSwitch->SetWithCurrentPriority(PreviousSwitch); };
	CacheSwitch->SetWithCurrentPriority(1);

	FHudLayoutTestViewport Viewport;
	UAcVitalsWidget* Vitals = CreateWidget<UAcVitalsWidget>(Viewport.World, UAcVitalsWidget::StaticClass());
	if (!TestNotNull(TEXT("the vitals are created"), Vitals))
	{
		return false;
	}
	Vitals->AddToViewport();
	ON_SCOPE_EXIT { Vitals->RemoveFromParent(); };
	Vitals->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	FAcUiVitals Values;
	Values.bValid = true;
	Values.HealthCurrent = 100;
	Values.HealthMax = 200;
	Values.StaminaCurrent = 150;
	Values.StaminaMax = 200;
	Values.ManaCurrent = 50;
	Values.ManaMax = 200;
	Vitals->ApplyVitals(Values);

	// One window across frames, as the game viewport is.
	const FIntPoint Size(1280, 720);
	const TSharedRef<SVirtualWindow> Host = SNew(SVirtualWindow).Size(FVector2D(Size));
	Host->SetContent(Viewport.Layer);
	const TUniquePtr<FHittestGrid> HitTestGrid = MakeUnique<FHittestGrid>();
	FWidgetRenderer* Renderer = new FWidgetRenderer(true);
	UTextureRenderTarget2D* Target = FWidgetRenderer::CreateTargetFor(FVector2D(Size), TF_Bilinear, true);
	ON_SCOPE_EXIT
	{
		FlushRenderingCommands();
		Target->ReleaseResource();
		BeginCleanup(Renderer);
		Host->SetContent(SNullWidget::NullWidget);
	};
	int32 Texts = 0;
	const FName TextType(TEXT("STextBlock"));
	const FDelegateHandle Watch = FSlateDebugging::BeginWidgetPaint.AddLambda(
		[&Texts, TextType](const SWidget* Widget, const FPaintArgs&, const FGeometry&, const FSlateRect&,
			const FSlateWindowElementList&, int32)
		{
			Texts += Widget->GetType() == TextType ? 1 : 0;
		});
	ON_SCOPE_EXIT { FSlateDebugging::BeginWidgetPaint.Remove(Watch); };
	const auto PaintFrames = [&](int32 Frames)
	{
		TArray<FColor> Pixels;
		Texts = 0;
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			Renderer->DrawWindow(Target, *HitTestGrid, Host, 1.0f, FVector2D(Size), 0.016f);
		}
		FlushRenderingCommands();
		Target->GameThread_GetRenderTargetResource()->ReadPixels(Pixels);
		return Pixels;
	};

	PaintFrames(4); // the first frames lay it out and fill the cache
	const TArray<FColor> Before = PaintFrames(2);
	TestEqual(TEXT("idle frames paint no text again"), Texts, 0);

	Values.HealthCurrent = 37;
	Vitals->ApplyVitals(Values);
	const TArray<FColor> Changed = PaintFrames(1);
	TestTrue(TEXT("a change paints its text on the next frame"), Texts > 0);
	TestTrue(TEXT("and shows"), Changed != Before);

	CacheSwitch->SetWithCurrentPriority(0);
	PaintFrames(1);
	const TArray<FColor> Uncached = PaintFrames(1);
	TestTrue(TEXT("with the cache off every frame paints the texts"), Texts > 0);
	TestTrue(TEXT("the cached paint is the uncached one"), Changed == Uncached);
	return true;
}

// The window's prepass passes over a caching panel's content. One that stops caching later in that frame paints in full
// on it, so it lays out what changed since the cached paint first.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHudPanelStopsCachingLaidOutTest,
	"Mattekar.UI.HudPanel.StopsCachingLaidOut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHudPanelStopsCachingLaidOutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<SBox> Content = SNew(SBox).WidthOverride(100.0f).HeightOverride(20.0f);
	const TSharedRef<SAcHudPanelCache> Cache = SNew(SAcHudPanelCache)
		[
			Content
		];
	Cache->SlatePrepass(1.0f);
	Cache->SetCaching(true);
	Cache->TakeChanges();
	TestEqual(TEXT("the content is laid out"), static_cast<float>(Content->GetDesiredSize().X), 100.0f);

	Content->SetWidthOverride(300.0f);
	Cache->SlatePrepass(1.0f);
	Cache->SetCaching(false);
	TestEqual(TEXT("a change is laid out on the frame that stops caching"),
		static_cast<float>(Content->GetDesiredSize().X), 300.0f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_SLATE_DEBUGGING
