#include "Kit/AcUiListRow.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_SLATE_DEBUGGING

#include "Kit/AcUiTabStrip.h"

#include "Components/Button.h"
#include "Debugging/SlateDebugging.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Input/HittestGrid.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "UObject/Package.h"
#include "Widgets/SInvalidationPanel.h"
#include "Widgets/SVirtualWindow.h"

// #2508: a kit control's Slate widget is built the way SNew builds one, so Slate marks it constructed and its own
// Invalidate() reaches an invalidation box over it. Built with MakeShared and Construct, a row or a tab under a cache
// (the Inventory's body since #2427) kept painting its last state: its selection and hover never showed.

namespace AcUiKitInvalidationTests
{
	/**
	 * Paints Content under an invalidation panel in one virtual window across frames, as a cached window paints, and
	 * records which watched widgets a run of frames painted.
	 */
	class FCachedPaintHost
	{
	public:
		explicit FCachedPaintHost(const TSharedRef<SWidget>& Content)
			: Host(SNew(SVirtualWindow).Size(FVector2D(Size)))
			, HitTestGrid(MakeUnique<FHittestGrid>())
			, Renderer(new FWidgetRenderer(true))
			, Target(FWidgetRenderer::CreateTargetFor(FVector2D(Size), TF_Bilinear, true))
		{
			Host->SetContent(SNew(SInvalidationPanel)[Content]);
			Watch = FSlateDebugging::BeginWidgetPaint.AddLambda(
				[this](const SWidget* Widget, const FPaintArgs&, const FGeometry&, const FSlateRect&,
					const FSlateWindowElementList&, int32)
				{
					if (const FString* Name = Watched.Find(Widget))
					{
						Painted.AddUnique(*Name);
					}
				});
		}

		~FCachedPaintHost()
		{
			FSlateDebugging::BeginWidgetPaint.Remove(Watch);
			FlushRenderingCommands();
			Target->ReleaseResource();
			BeginCleanup(Renderer);
			Host->SetContent(SNullWidget::NullWidget);
		}

		FCachedPaintHost(const FCachedPaintHost&) = delete;
		FCachedPaintHost& operator=(const FCachedPaintHost&) = delete;

		void WatchWidget(const UWidget& Widget)
		{
			Watched.Add(Widget.GetCachedWidget().Get(), Widget.GetName());
		}

		/** Paint Frames frames and return the watched widgets they painted. */
		TArray<FString> PaintFrames(int32 Frames)
		{
			Painted.Reset();
			for (int32 Frame = 0; Frame < Frames; ++Frame)
			{
				Renderer->DrawWindow(Target, *HitTestGrid, Host, 1.0f, FVector2D(Size), 0.016f);
			}
			FlushRenderingCommands();
			return Painted;
		}

	private:
		static constexpr int32 Width = 640;
		static constexpr int32 Height = 360;
		const FIntPoint Size{Width, Height};
		TSharedRef<SVirtualWindow> Host;
		TUniquePtr<FHittestGrid> HitTestGrid;
		FWidgetRenderer* Renderer = nullptr;
		UTextureRenderTarget2D* Target = nullptr;
		TMap<const SWidget*, FString> Watched;
		TArray<FString> Painted;
		FDelegateHandle Watch;
	};

	/** The first frames lay the content out and fill the cache; after them an idle run paints no watched widget. */
	bool SettleIdle(FAutomationTestBase& Test, FCachedPaintHost& Host)
	{
		Host.PaintFrames(3);
		const TArray<FString> Painted = Host.PaintFrames(3);
		return Test.TestEqual(FString::Printf(TEXT("idle frames paint from the cache (%s)"),
			*FString::Join(Painted, TEXT(", "))), Painted.Num(), 0);
	}

	/** Pointer enter or leave on Widget's Slate button, as the pointer delivers it. */
	void Hover(const UWidget& Widget, bool bEnter)
	{
		const TSharedPtr<SWidget> Slate = Widget.GetCachedWidget();
		if (!Slate.IsValid())
		{
			return;
		}
		const FPointerEvent Event;
		if (bEnter)
		{
			Slate->OnMouseEnter(FGeometry(), Event);
		}
		else
		{
			Slate->OnMouseLeave(Event);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitListRowRepaintsUnderCacheTest,
	"Mattekar.UI.Kit.ListRow.RepaintsUnderCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitListRowRepaintsUnderCacheTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitInvalidationTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted cache checks are skipped"));
		return true;
	}
	UAcUiListRow* Row = NewObject<UAcUiListRow>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UAcUiListRow::StaticClass(), FName(TEXT("KitCachedRow"))));
	TArray<FAcUiListColumn> Columns;
	Columns.SetNum(2);
	Columns[0].FillWeight = 1.0f;
	Columns[1].FixedWidth = 60.0f;
	Row->SetColumns(Columns);
	Row->SetCells({FText::FromString(TEXT("Strength Self I")), FText::FromString(TEXT("Life"))});
	const TSharedRef<SWidget> Slate = Row->TakeWidget();
	ON_SCOPE_EXIT { Row->ReleaseSlateResources(true); };
	TestEqual(TEXT("the row's Slate button is built as SNew builds it"), Slate->GetType().ToString(),
		FString(TEXT("SAcUiListRowButton")));

	FCachedPaintHost Host(Slate);
	Host.WatchWidget(*Row);
	if (!SettleIdle(*this, Host))
	{
		return false;
	}
	Row->SetSelected(true);
	TestTrue(TEXT("a row selected repaints under the cache"), Host.PaintFrames(2).Contains(Row->GetName()));
	TestEqual(TEXT("and is idle after"), Host.PaintFrames(2).Num(), 0);
	Row->SetSelected(false);
	TestTrue(TEXT("a row deselected repaints"), Host.PaintFrames(2).Contains(Row->GetName()));
	Hover(*Row, true);
	TestTrue(TEXT("a row under the pointer repaints"), Host.PaintFrames(2).Contains(Row->GetName()));
	Hover(*Row, false);
	TestTrue(TEXT("and repaints when the pointer leaves"), Host.PaintFrames(2).Contains(Row->GetName()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTabStripRepaintsUnderCacheTest,
	"Mattekar.UI.Kit.TabStrip.RepaintsUnderCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTabStripRepaintsUnderCacheTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitInvalidationTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted cache checks are skipped"));
		return true;
	}
	UAcUiTabStrip* Strip = NewObject<UAcUiTabStrip>(GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UAcUiTabStrip::StaticClass(), FName(TEXT("KitCachedTabs"))));
	// Segmented: the selected segment's plate is the tab button's own style, so a selection repaints the button.
	Strip->SetStyle(EAcUiTabStripStyle::Segmented);
	Strip->SetLabels({FText::FromString(TEXT("All")), FText::FromString(TEXT("Beneficial")),
		FText::FromString(TEXT("Harmful"))});
	const TSharedRef<SWidget> Slate = Strip->TakeWidget();
	ON_SCOPE_EXIT { Strip->ReleaseSlateResources(true); };
	UButton* First = Strip->GetTabButton(0);
	UButton* Second = Strip->GetTabButton(1);
	UButton* Third = Strip->GetTabButton(2);
	if (!TestTrue(TEXT("the strip built its three tabs"), First && Second && Third && First->GetCachedWidget().IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("a tab's Slate button is built as SNew builds it"), First->GetCachedWidget()->GetType().ToString(),
		FString(TEXT("SAcUiTabButton")));

	FCachedPaintHost Host(Slate);
	Host.WatchWidget(*First);
	Host.WatchWidget(*Second);
	Host.WatchWidget(*Third);
	if (!SettleIdle(*this, Host))
	{
		return false;
	}
	Strip->SetSelectedIndex(1);
	const TArray<FString> Selected = Host.PaintFrames(2);
	TestTrue(TEXT("the tab selected repaints under the cache"), Selected.Contains(Second->GetName()));
	TestTrue(TEXT("and so does the tab it left"), Selected.Contains(First->GetName()));
	TestEqual(TEXT("then the strip is idle"), Host.PaintFrames(2).Num(), 0);
	Hover(*Third, true);
	TestTrue(TEXT("a tab under the pointer repaints"), Host.PaintFrames(2).Contains(Third->GetName()));
	Hover(*Third, false);
	TestTrue(TEXT("and repaints when the pointer leaves"), Host.PaintFrames(2).Contains(Third->GetName()));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_SLATE_DEBUGGING
