#include "Kit/AcUiDeferredRebuild.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiPointerTestWindow.h"
#include "Kit/AcUiButton.h"

#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

// #1928: a window that takes a pooled widget out of its panel and adds it back from inside that
// widget's own click keeps a Slate tree whose handles the removal released. The kit's deferred
// rebuild waits for the next tick instead, once Slate's routing has let the tree go.

namespace AcUiKitDeferredRebuildTests
{
	/** A pooled button in a panel, clicked through Slate's real routing in an offscreen window. */
	struct FPooledButton
	{
		UWidgetTree* Tree = nullptr;
		UVerticalBox* Root = nullptr;
		UAcUiButton* Button = nullptr;
		/** Holds the panel's Slate tree for the whole test, as a shown window's would be. */
		TUniquePtr<AcUiPointerTests::FUiPointerTestWindow> Window;

		FPooledButton()
		{
			Tree = NewObject<UWidgetTree>(GetTransientPackage());
			Root = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("KitTestRebuildRoot"));
			Tree->RootWidget = Root;
			Button = Tree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("KitTestPooledButton"));
			Button->SetLabel(FText::FromString(TEXT("Open to public")));
			Root->AddChildToVerticalBox(Button);
			Window = MakeUnique<AcUiPointerTests::FUiPointerTestWindow>(AcUiPointerTests::MakeUiPointerTestContent(
				SNew(SBox).WidthOverride(200.0f).HeightOverride(40.0f)[Root->TakeWidget()]), FIntPoint(400, 300));
		}

		/** The window's rebuild: the pooled button out, relabelled, and back in. */
		void Rebuild(const TCHAR* Label) const
		{
			Root->ClearChildren();
			Button->SetLabel(FText::FromString(Label));
			Root->AddChildToVerticalBox(Button);
		}

		/** Click the button once, as the player would, and return whether the click was handled. */
		bool Click() const
		{
			Window->Paint();
			const TSharedPtr<SWidget> ButtonSlate = Button->GetCachedWidget();
			if (!ButtonSlate.IsValid())
			{
				return false;
			}
			AcUiPointer::FPlan Plan;
			Plan.Target = ButtonSlate;
			Plan.Captor = ButtonSlate;
			Plan.Points.Add(AcUiPointerTests::UiPointerTestCentre(*ButtonSlate));
			const AcUiPointer::FDelivery Delivery =
				AcUiPointer::Inject(Plan, Window->PathAt(Plan.Points[0]), Window->Locate());
			return Delivery.bReleaseHandled;
		}

		/** Paint a frame, as the next one would after the rebuild. */
		void Paint() const
		{
			Window->Paint();
		}

		/** What the label's Slate text block paints. */
		FString PaintedLabel() const
		{
			UTextBlock* Label = Button->GetLabelText();
			const TSharedPtr<SWidget> Slate = Label != nullptr ? Label->GetCachedWidget() : nullptr;
			return Slate.IsValid() ? StaticCastSharedPtr<STextBlock>(Slate)->GetText().ToString() : FString();
		}

		~FPooledButton()
		{
			static_cast<UWidget*>(Root)->ReleaseSlateResources(true);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitDeferredRebuildOutsideInputTest,
	"Mattekar.UI.Kit.DeferredRebuild.OutsideInputRunsNow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitDeferredRebuildOutsideInputTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UObject* Owner = NewObject<UWidgetTree>(GetTransientPackage());
	FAcUiDeferredRebuild Rebuild;
	int32 Kept = 0;
	TestFalse(TEXT("outside Slate's input routing the caller rebuilds at once"),
		Rebuild.DeferWhileRoutingInput(*Owner, [&Kept]() { ++Kept; }));
	FTSTicker::GetCoreTicker().Tick(0.0f);
	TestEqual(TEXT("and nothing waits for the next tick"), Kept, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitDeferredRebuildOwnClickTest,
	"Mattekar.UI.Kit.DeferredRebuild.PooledButtonRelabelledAfterItsOwnClick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitDeferredRebuildOwnClickTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	using AcUiKitDeferredRebuildTests::FPooledButton;
	{
		// The premise: a rebuild inside the click reuses the held tree, so the relabel never paints.
		FPooledButton Pooled;
		Pooled.Button->OnPayloadClicked().AddLambda([&Pooled](UAcUiButton&, const FAcUiPayload&)
		{
			Pooled.Rebuild(TEXT("Close to public"));
		});
		TestTrue(TEXT("the click reaches the button"), Pooled.Click());
		TestEqual(TEXT("rebuilt inside its own click, the button keeps painting the old label (#1928)"),
			Pooled.PaintedLabel(), FString(TEXT("Open to public")));
	}

	FPooledButton Pooled;
	FAcUiDeferredRebuild Rebuild;
	int32 Rebuilds = 0;
	TFunction<void()> RebuildContent;
	RebuildContent = [&]()
	{
		if (Rebuild.DeferWhileRoutingInput(*Pooled.Tree, RebuildContent))
		{
			return;
		}
		++Rebuilds;
		Pooled.Rebuild(TEXT("Close to public"));
	};
	Pooled.Button->OnPayloadClicked().AddLambda([&RebuildContent](UAcUiButton&, const FAcUiPayload&)
	{
		// A window may ask twice in one event (a domain change, then its own re-apply).
		RebuildContent();
		RebuildContent();
	});
	TestTrue(TEXT("the click reaches the button"), Pooled.Click());
	TestEqual(TEXT("inside the click the rebuild waits"), Rebuilds, 0);
	FTSTicker::GetCoreTicker().Tick(0.0f);
	TestEqual(TEXT("on the next tick it runs, once for both asks"), Rebuilds, 1);
	Pooled.Paint();
	TestEqual(TEXT("and the button paints its new label"), Pooled.PaintedLabel(), FString(TEXT("Close to public")));
	FTSTicker::GetCoreTicker().Tick(0.0f);
	TestEqual(TEXT("nothing runs again"), Rebuilds, 1);

	// A window closed and collected before the tick rebuilds nothing.
	UWidgetTree* Gone = NewObject<UWidgetTree>(GetTransientPackage());
	FAcUiDeferredRebuild GoneRebuild;
	int32 GoneRebuilds = 0;
	Pooled.Button->OnPayloadClicked().Clear();
	Pooled.Button->OnPayloadClicked().AddLambda([&](UAcUiButton&, const FAcUiPayload&)
	{
		GoneRebuild.DeferWhileRoutingInput(*Gone, [&GoneRebuilds]() { ++GoneRebuilds; });
	});
	TestTrue(TEXT("the click reaches the button"), Pooled.Click());
	Gone->MarkAsGarbage();
	FTSTicker::GetCoreTicker().Tick(0.0f);
	TestEqual(TEXT("a kept rebuild whose owner went never runs"), GoneRebuilds, 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
