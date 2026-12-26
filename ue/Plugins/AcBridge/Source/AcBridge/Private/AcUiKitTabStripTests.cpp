#include "Kit/AcUiTabStrip.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcAudioDomain.h"
#include "AcUiClassicArt.h"
#include "AcMagicWidget.h"
#include "AcPreWorldScreen.h"
#include "AcSocialWidget.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiContrastTestHelpers.h"
#include "AcUiPresentation.h"
#include "AcUiSlateTestHost.h"
#include "AcUiTheme.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiWindowFrame.h"
#include "Kit/SAcUiTabButton.h"
#include "Kit/SAcUiTabRow.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Input/HittestGrid.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "UObject/Package.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SVirtualWindow.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

// ADR 0046 P3 kit: the segmented tab strip, and IAcUiKitChrome (a composite's own controls reached
// by the audio walk, conformance and tooling by name). Strips are built on their own or inside a
// real window; the clicks broadcast the tab buttons' own OnClicked, as the frame tests do.

namespace AcUiKitTabStripTests
{
	UAcUiTabStrip* MakeSegmented(const TCHAR* Name)
	{
		UAcUiTabStrip* Strip = NewObject<UAcUiTabStrip>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAcUiTabStrip::StaticClass(), FName(Name)));
		Strip->SetStyle(EAcUiTabStripStyle::Segmented);
		Strip->SetLabels({FText::FromString(TEXT("All")), FText::FromString(TEXT("Beneficial")),
			FText::FromString(TEXT("Harmful"))});
		return Strip;
	}

	const UAcUiKitButton* Segment(const UAcUiTabStrip& Strip, int32 Index)
	{
		return Cast<UAcUiKitButton>(Strip.GetTabButton(Index));
	}
}

// A segmented strip in both variants: joined segments on a track, the selected one on the selection
// plate with its 2 px edge. Every label reads at 4.5:1 on what it sits on (idle, under the pointer,
// selected), and the selected edge at 3:1 against its plate and the track. A click moves the
// selection and reports it; SetSelectedIndex moves it quietly.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTabStripSegmentedTest,
	"Mattekar.UI.Kit.TabStrip.Segmented",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTabStripSegmentedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiContrastTest::Contrast;
	using AcUiContrastTest::FSrgb;
	using AcUiContrastTest::Over;
	IConsoleVariable* PanelOpacity = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Ui.PanelOpacity"));
	const float PlayerPanelOpacity = PanelOpacity != nullptr ? PanelOpacity->GetFloat() : -1.0f;
	ON_SCOPE_EXIT
	{
		if (PanelOpacity != nullptr)
		{
			PanelOpacity->Set(PlayerPanelOpacity, ECVF_SetByConsole);
		}
	};
	if (PanelOpacity != nullptr)
	{
		PanelOpacity->Set(-1.0f, ECVF_SetByConsole);
	}
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	auto Tint = [](const FSlateBrush& Brush) { return Brush.TintColor.GetSpecifiedColor(); };
	auto Edge = [](const FSlateBrush& Brush) { return Brush.OutlineSettings.Color.GetSpecifiedColor(); };

	UAcUiTabStrip* Strip = AcUiKitTabStripTests::MakeSegmented(TEXT("KitTestSegments"));
	Strip->TakeWidget();
	ON_SCOPE_EXIT { Strip->ReleaseSlateResources(true); };
	TestTrue(TEXT("the strip is segmented"), Strip->GetStyle() == EAcUiTabStripStyle::Segmented);
	for (const bool bHighContrast : {false, true})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const TCHAR* Variant = AcUiContrastTest::VariantName(bHighContrast);
		auto Get = [&Theme, bHighContrast](const TCHAR* Token) { return Theme->Get(Token, bHighContrast); };
		const AcUiKitStyle::FSegmentPaint Paint = AcUiKitStyle::ResolveSegments(bHighContrast);
		TestTrue(FString::Printf(TEXT("%s: the track is button.tabFill with the button.edge hairline"), Variant),
			Paint.Track == Get(TEXT("button.tabFill")) && Paint.TrackEdge == Get(TEXT("button.edge")));
		TestTrue(FString::Printf(TEXT("%s: the selected segment is the selection plate with the selection edge"), Variant),
			Paint.SelectedFill == Get(TEXT("color.selection")) && Paint.SelectedEdge == Get(TEXT("color.selectionEdge")));

		// Legibility on the worst ground: the track on the panel over white.
		const FSrgb Panel = Over(FSrgb(), Get(TEXT("color.panel")));
		const FSrgb Track = Over(Panel, Paint.Track);
		const FSrgb Hovered = Over(Track, Paint.HoverFill);
		const FSrgb Selected = Over(Track, Paint.SelectedFill);
		struct FLabel
		{
			const TCHAR* What;
			FLinearColor Color;
			FSrgb Ground;
		};
		const FLabel Labels[] = {
			{TEXT("an idle label on the track"), Paint.Label, Track},
			{TEXT("an idle label under the pointer"), Paint.Label, Hovered},
			{TEXT("the selected label on its plate"), Paint.SelectedLabel, Selected},
		};
		for (const FLabel& Label : Labels)
		{
			const double Ratio = Contrast(Over(Label.Ground, Label.Color), Label.Ground);
			TestTrue(FString::Printf(TEXT("%s: %s is %.2f:1 (needs 4.5)"), Variant, Label.What, Ratio), Ratio >= 4.5);
		}
		const double EdgeOnPlate = Contrast(Over(Track, Paint.SelectedEdge), Selected);
		const double EdgeOnTrack = Contrast(Over(Track, Paint.SelectedEdge), Track);
		TestTrue(FString::Printf(TEXT("%s: the selected edge is %.2f:1 against its plate and %.2f:1 against the "
			"track (needs 3)"), Variant, EdgeOnPlate, EdgeOnTrack), EdgeOnPlate >= 3.0 && EdgeOnTrack >= 3.0);
		const double TrackEdge = Contrast(Over(Panel, Paint.TrackEdge), Panel);
		TestTrue(FString::Printf(TEXT("%s: the track's hairline is %.2f:1 against the panel (needs 3)"), Variant,
			TrackEdge), TrackEdge >= 3.0);

		// The built segments paint exactly this.
		for (int32 Index = 0; Index < Strip->GetTabCount(); ++Index)
		{
			const UAcUiKitButton* Tab = AcUiKitTabStripTests::Segment(*Strip, Index);
			if (!TestNotNull(TEXT("each segment is built"), Tab))
			{
				return false;
			}
			const bool bSelected = Index == Strip->GetSelectedIndex();
			const FButtonStyle& Style = Tab->GetStyle();
			const FString What = FString::Printf(TEXT("%s: segment %d (%s)"), Variant, Index,
				bSelected ? TEXT("selected") : TEXT("idle"));
			if (bSelected)
			{
				TestTrue(What + TEXT(" is the selection plate with a 2 px selection edge"),
					Tint(Style.Normal) == Paint.SelectedFill && Edge(Style.Normal) == Paint.SelectedEdge &&
					Style.Normal.OutlineSettings.Width >= 2.0f);
			}
			else
			{
				TestTrue(What + TEXT(" has no plate at rest"), Style.Normal.DrawAs == ESlateBrushDrawType::NoDrawType);
				TestEqual(What + TEXT(": the raised plate under the pointer"), Tint(Style.Hovered), Paint.HoverFill);
			}
			TestEqual(What + TEXT(": its label"), Tab->GetLabelText()->GetColorAndOpacity().GetSpecifiedColor(),
				bSelected ? Paint.SelectedLabel : Paint.Label);
			TestFalse(What + TEXT(": no page-tab rule under the label"),
				Tab->GetSelectedRule()->GetParent() != nullptr && Tab->GetSelectedRule()->GetParent()->IsVisible());
		}
	}

	// Selection: a click moves the plate; SetSelectedIndex (the owner changed it) moves it too.
	AcUiPresentation::SetHighContrastOverride(PriorOverride);
	const auto SelectedPlates = [Strip, &Tint]()
	{
		const FLinearColor Selection = AcUiKitStyle::ResolveSegments(AcUiPresentation::IsHighContrast()).SelectedFill;
		TArray<int32> Plated;
		for (int32 Index = 0; Index < Strip->GetTabCount(); ++Index)
		{
			const UAcUiKitButton* Tab = AcUiKitTabStripTests::Segment(*Strip, Index);
			if (Tab != nullptr && Tab->GetStyle().Normal.DrawAs != ESlateBrushDrawType::NoDrawType &&
				Tint(Tab->GetStyle().Normal) == Selection)
			{
				Plated.Add(Index);
			}
		}
		return Plated;
	};
	TestTrue(TEXT("the first segment starts selected"), SelectedPlates() == TArray<int32>({0}));
	Strip->GetTabButton(2)->OnClicked.Broadcast();
	TestEqual(TEXT("a click on the third segment selects it"), Strip->GetSelectedIndex(), 2);
	TestTrue(TEXT("and only it is on the selection plate"), SelectedPlates() == TArray<int32>({2}));
	Strip->SetSelectedIndex(1);
	TestTrue(TEXT("SetSelectedIndex moves the plate"), Strip->GetSelectedIndex() == 1 &&
		SelectedPlates() == TArray<int32>({1}));

	// Back to page tabs: the rule under the selected label returns, in horn.
	Strip->SetStyle(EAcUiTabStripStyle::Tabs);
	const UAcUiKitButton* PageTab = AcUiKitTabStripTests::Segment(*Strip, 1);
	TestTrue(TEXT("as page tabs, the selected tab has its rule again"), PageTab != nullptr &&
		PageTab->GetSelectedRule()->GetParent() != nullptr && PageTab->GetSelectedRule()->GetParent()->IsVisible() &&
		PageTab->GetSelectedRule()->GetBrushColor() == AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent));
	TestTrue(TEXT("and no selection plate"), SelectedPlates().IsEmpty());
	return true;
}

// A standalone strip inside a window is a composite (IAcUiKitChrome): interface audio binds its
// segments, the kit walk reaches them, and tooling resolves MagicEffectFilter/Tab2 to the strip's
// third segment while a plain Tab0 stays the frame's own tab.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitChromeStandaloneStripTest,
	"Mattekar.UI.Kit.Chrome.StandaloneStripReachable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitChromeStandaloneStripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	const UAcUiTabStrip* Filter = Cast<UAcUiTabStrip>(Magic->WidgetTree->FindWidget(TEXT("MagicEffectFilter")));
	const UAcUiWindowFrame* Frame = Magic->GetWindowFrame();
	if (!TestTrue(TEXT("Magic has its framed tabs and its effect filter strip"), Filter && Frame &&
		Filter->GetTabCount() == 3 && Frame->GetTabStrip()->GetTabCount() == 2))
	{
		return false;
	}
	const UWidgetTree& Tree = *Magic->WidgetTree;
	using AcUiKitChrome::Resolve;
	TArray<UWidget*> Through;
	TestTrue(TEXT("MagicEffectFilter/Tab2 is the filter's third segment"),
		Resolve(Tree, Frame, TEXT("MagicEffectFilter/Tab2"), &Through) == Filter->GetTabButton(2));
	TestTrue(TEXT("reached through the strip"), Through.Num() == 1 && Through[0] == Filter);
	TestTrue(TEXT("a plain Tab0 is the frame's own tab, not the filter's"),
		Resolve(Tree, Frame, TEXT("Tab0")) == Frame->GetTabStrip()->GetTabButton(0) &&
		Resolve(Tree, Frame, TEXT("Tab0")) != Filter->GetTabButton(0));
	TestTrue(TEXT("a plain WindowClose is the frame's close control"),
		Resolve(Tree, Frame, TEXT("WindowClose")) == Frame->GetCloseButton());
	TestTrue(TEXT("a tree widget resolves by its own name"), Resolve(Tree, Frame, TEXT("MagicNext")) ==
		Tree.FindWidget(TEXT("MagicNext")));
	// Content that happens to share a frame control's name does not shadow it.
	UWidget* Namesake = Magic->WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("WindowClose"));
	TestTrue(TEXT("a plain WindowClose is still the frame's own when content has a namesake"),
		Namesake != nullptr && Resolve(Tree, Frame, TEXT("WindowClose")) == Frame->GetCloseButton());
	for (const TCHAR* Missing : {TEXT("MagicEffectFilter/Tab3"), TEXT("MagicNext/Tab0"), TEXT("Nothing/Tab0"),
		TEXT("MagicEffectFilter/"), TEXT("/Tab0"), TEXT("Tab5")})
	{
		TestNull(FString::Printf(TEXT("%s resolves to nothing"), Missing), Resolve(Tree, Frame, Missing));
	}

	// The kit walk the audio binding runs reaches every segment once.
	TArray<UWidget*> Walked;
	AcUiKitChrome::ForEachWidgetAndKitControl(Tree, [&Walked](UWidget& Widget) { Walked.Add(&Widget); });
	for (int32 Index = 0; Index < Filter->GetTabCount(); ++Index)
	{
		const UWidget* Tab = Filter->GetTabButton(Index);
		TestEqual(FString::Printf(TEXT("the walk visits segment %d once"), Index),
			Walked.FilterByPredicate([Tab](const UWidget* Each) { return Each == Tab; }).Num(), 1);
	}
	UAcAudioDomain* Audio = NewObject<UAcAudioDomain>(GetTransientPackage());
	Audio->BindInterfaceControls(Magic);
	const FName PressHandler(TEXT("HandleInterfaceButtonPressed"));
	for (int32 Index = 0; Index < Filter->GetTabCount(); ++Index)
	{
		TestTrue(FString::Printf(TEXT("interface audio binds the filter's segment %d"), Index),
			Filter->GetTabButton(Index)->OnPressed.Contains(Audio, PressHandler));
	}
	TestTrue(TEXT("and the frame's tabs, as before"),
		Frame->GetTabStrip()->GetTabButton(1)->OnPressed.Contains(Audio, PressHandler));
	return true;
}

// The pre-world screen shares the kit walk (its construction-time audio binding runs
// AcUiKitChrome::ForEachWidgetAndKitControl). The screen's own layout cannot be built headless (it
// needs the pre-world domain, art and game instance), so this gives a pre-world screen object a
// tree of the kit composites it would hold and checks the shared walk over it: a frame's chrome and
// a strip's segments are seen and bound, a strip's later segment included.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitChromePreWorldWalkerTest,
	"Mattekar.UI.Kit.Chrome.PreWorldWalkerSeesKitChrome",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitChromePreWorldWalkerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Not initialized (no CreateWidget), so its own layout is never built; only the tree below.
	UAcPreWorldScreen* Screen = NewObject<UAcPreWorldScreen>(GetTransientPackage());
	Screen->WidgetTree = NewObject<UWidgetTree>(Screen);
	UWidgetTree& Tree = *Screen->WidgetTree;
	UVerticalBox* Root = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ScreenRoot"));
	Tree.RootWidget = Root;
	UAcUiWindowFrame* Frame = Tree.ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(), TEXT("ScreenFrame"));
	Frame->SetTitle(FText::FromString(TEXT("Characters")));
	Frame->GetTabStrip()->SetLabels({FText::FromString(TEXT("Roster")), FText::FromString(TEXT("Create"))});
	Root->AddChild(Frame);
	UAcUiTabStrip* Pages = Tree.ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), TEXT("ScreenPages"));
	Pages->SetStyle(EAcUiTabStripStyle::Segmented);
	Pages->SetLabels({FText::FromString(TEXT("Heritage")), FText::FromString(TEXT("Profession"))});
	Root->AddChild(Pages);
	Root->TakeWidget();
	ON_SCOPE_EXIT { static_cast<UWidget*>(Root)->ReleaseSlateResources(true); };

	const auto Walk = [&Tree]()
	{
		TSet<UWidget*> Seen;
		AcUiKitChrome::ForEachWidgetAndKitControl(Tree, [&Seen](UWidget& Widget) { Seen.Add(&Widget); });
		return Seen;
	};
	const TSet<UWidget*> Before = Walk();
	TestTrue(TEXT("the walk sees the frame's close control and tabs"), Before.Contains(Frame->GetCloseButton()) &&
		Before.Contains(Frame->GetTabStrip()->GetTabButton(0)) && Before.Contains(Frame->GetTabStrip()->GetTabButton(1)));
	TestTrue(TEXT("and the standalone strip's segments"), Before.Contains(Pages->GetTabButton(0)) &&
		Before.Contains(Pages->GetTabButton(1)));

	Pages->SetLabels({FText::FromString(TEXT("Heritage")), FText::FromString(TEXT("Profession")),
		FText::FromString(TEXT("Skills"))});
	const TSet<UWidget*> After = Walk();
	TestTrue(TEXT("the walk sees a segment the strip gains"),
		!Before.Contains(Pages->GetTabButton(2)) && After.Contains(Pages->GetTabButton(2)));

	UAcAudioDomain* Audio = NewObject<UAcAudioDomain>(GetTransientPackage());
	Audio->BindInterfaceControls(Screen);
	const FName PressHandler(TEXT("HandleInterfaceButtonPressed"));
	TestTrue(TEXT("the audio binding reaches the new segment"), Pages->GetTabButton(2)->OnPressed.Contains(Audio, PressHandler));
	TestTrue(TEXT("and the frame's close control"), Frame->GetCloseButton()->OnPressed.Contains(Audio, PressHandler));
	return true;
}

// A strip short of room (ADR 0046 P3-10): page tabs keep their full padding while they fit on one
// line, compress it and their gaps when they do not, then wrap whole tabs onto more lines, in order;
// a tab is never elided, reordered or narrowed below its label. Social, at its registry width and
// Text Scale 1.5, shows all four tabs whole inside its frame, and its title bar still drags.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTabStripOverflowWrapsTest,
	"Mattekar.UI.Kit.TabStrip.OverflowWraps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTabStripOverflowWrapsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Four 100-wide tabs; 12 spare each on a roomy line, gaps of 4 (roomy) or 2 (compressed).
	const TArray<FVector2D> Desired = {FVector2D(100.0, 20.0), FVector2D(100.0, 20.0), FVector2D(100.0, 20.0),
		FVector2D(100.0, 20.0)};
	const auto PlanAt = [&Desired](float Width) { return SAcUiTabRow::Plan(Desired, Width, 4.0f, 2.0f, 12.0f); };
	const auto Lefts = [](const FAcUiTabRowLayout& Layout)
	{
		TArray<FString> Out;
		for (const FVector2D& Position : Layout.Positions)
		{
			Out.Add(FString::Printf(TEXT("%.0f,%.0f"), Position.X, Position.Y));
		}
		return FString::Join(Out, TEXT(" "));
	};
	const FAcUiTabRowLayout Roomy = PlanAt(1000.0f);
	TestTrue(TEXT("room to spare: one roomy line"), Roomy.Fit == EAcUiTabRowFit::Roomy && Roomy.Lines == 1);
	TestEqual(TEXT("each roomy tab gets its spare width back"), Roomy.Sizes[0].X, 112.0);
	TestEqual(TEXT("roomy tabs sit after full gaps"), Lefts(Roomy), FString(TEXT("0,0 116,0 232,0 348,0")));
	TestEqual(TEXT("a roomy line's width"), Roomy.Size.X, 460.0);
	TestTrue(TEXT("an unknown width is one roomy line"), PlanAt(0.0f).Fit == EAcUiTabRowFit::Roomy);
	const FAcUiTabRowLayout Compact = PlanAt(420.0f);
	TestTrue(TEXT("too narrow for roomy, wide enough compressed: one compact line"),
		Compact.Fit == EAcUiTabRowFit::Compact && Compact.Lines == 1);
	TestEqual(TEXT("compact tabs keep their desired width after narrow gaps"), Lefts(Compact),
		FString(TEXT("0,0 102,0 204,0 306,0")));
	const FAcUiTabRowLayout Wrapped = PlanAt(250.0f);
	TestTrue(TEXT("too narrow for one line: wrapped onto two"), Wrapped.Fit == EAcUiTabRowFit::Wrapped &&
		Wrapped.Lines == 2);
	TestEqual(TEXT("whole tabs wrap, in order"), Lefts(Wrapped), FString(TEXT("0,0 102,0 0,22 102,22")));
	TestTrue(TEXT("the wrapped row is as tall as its lines"), Wrapped.Size.Equals(FVector2D(202.0, 42.0)));
	const FAcUiTabRowLayout Narrow = PlanAt(50.0f);
	TestTrue(TEXT("narrower than a tab: one tab to a line, never narrowed"), Narrow.Lines == 4 &&
		Narrow.Sizes[3].Equals(FVector2D(100.0, 20.0)) && Lefts(Narrow) == TEXT("0,0 0,22 0,44 0,66"));
	TestTrue(TEXT("no tabs, no room"), SAcUiTabRow::Plan({}, 300.0f, 4.0f, 2.0f, 12.0f).Size.IsZero());

	// Each 100-wide tab already includes 5 per side. The whole row must fit at 16, then 10, then 5.
	const auto SkinPlanAt = [&Desired](float Width)
	{
		return SAcUiTabRow::Plan(Desired, Width, 0.0f, 0.0f, 22.0f, false, 2.0f, 10.0f);
	};
	TestEqual(TEXT("exact fit at 16"), SkinPlanAt(488.0f).Size.X, 488.0);
	TestEqual(TEXT("all tabs step down to 10 together"), Lefts(SkinPlanAt(487.0f)),
		FString(TEXT("0,0 110,0 220,0 330,0")));
	TestEqual(TEXT("exact fit at 10"), SkinPlanAt(440.0f).Size.X, 440.0);
	TestEqual(TEXT("compact before wrapping"), SkinPlanAt(439.0f).Size.X, 400.0);
	TestEqual(TEXT("wrapped tabs keep 5 and the line gap"), Lefts(SkinPlanAt(399.0f)),
		FString(TEXT("0,0 100,0 200,0 0,22")));

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted Social strip checks are skipped"));
		return true;
	}
	IConsoleVariable* Unlocked = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.HudLayoutUnlocked"));
	const int32 PriorUnlocked = Unlocked != nullptr ? Unlocked->GetInt() : 0;
	const EConsoleVariableFlags SetBy = Unlocked != nullptr
		? static_cast<EConsoleVariableFlags>(Unlocked->GetFlags() & ECVF_SetByMask) : ECVF_SetByCode;
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(PriorScale);
		if (Unlocked != nullptr)
		{
			Unlocked->Set(PriorUnlocked, SetBy);
		}
	};
	if (Unlocked != nullptr)
	{
		Unlocked->Set(0, SetBy);
	}
	FHudLayoutTestViewport Viewport;
	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	if (!TestNotNull(TEXT("the social window is created"), Social))
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	NewObject<UAcUiWindowManager>()->Present(Social);
	Social->SetSocialOpen(true);
	UAcUiWindowFrame* Frame = Social->GetWindowFrame();
	UAcUiTabStrip* Strip = Frame != nullptr ? Frame->GetTabStrip() : nullptr;
	if (!TestNotNull(TEXT("Social's frame has its strip"), Strip))
	{
		return false;
	}
	for (const float Scale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(Scale);
		for (int32 Pass = 0; Pass < 4; ++Pass)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
		const FGeometry& FrameGeometry = Frame->GetCachedGeometry();
		const float FrameLeft = static_cast<float>(FrameGeometry.GetAbsolutePosition().X);
		const float FrameRight = FrameLeft + static_cast<float>(FrameGeometry.GetAbsoluteSize().X);
		TArray<FSlateRect> Tabs;
		float FirstTop = 0.0f;
		bool bOneLine = true;
		for (int32 Index = 0; Index < Strip->GetTabCount(); ++Index)
		{
			const UAcUiKitButton* Tab = Cast<UAcUiKitButton>(Strip->GetTabButton(Index));
			if (!TestTrue(FString::Printf(TEXT("tab %d is built"), Index), Tab != nullptr && Tab->GetLabelText() != nullptr))
			{
				continue;
			}
			const FGeometry& Geometry = Tab->GetCachedGeometry();
			const FSlateRect Rect(Geometry.GetAbsolutePosition(), Geometry.GetAbsolutePosition() + Geometry.GetAbsoluteSize());
			const FString What = FString::Printf(TEXT("Text Scale %.1f: '%s'"), Scale,
				*Tab->GetLabelText()->GetText().ToString());
			TestTrue(FString::Printf(TEXT("%s is inside the frame (%.1f..%.1f in %.1f..%.1f)"), *What, Rect.Left, Rect.Right,
				FrameLeft, FrameRight), Rect.Left >= FrameLeft - 0.5f && Rect.Right <= FrameRight + 0.5f);
			const FGeometry& Label = Tab->GetLabelText()->GetCachedGeometry();
			const float Shown = static_cast<float>(Label.GetLocalSize().X);
			const float Needed = static_cast<float>(Tab->GetLabelText()->GetDesiredSize().X);
			TestTrue(FString::Printf(TEXT("%s is whole (%.1f of %.1f)"), *What, Shown, Needed), Shown >= Needed - 0.5f);
			for (const FSlateRect& Other : Tabs)
			{
				TestFalse(FString::Printf(TEXT("%s overlaps no other tab"), *What),
					FSlateRect::DoRectanglesIntersect(Rect.InsetBy(FMargin(0.5f)), Other.InsetBy(FMargin(0.5f))));
			}
			if (Index == 0)
			{
				FirstTop = Rect.Top;
			}
			bOneLine = bOneLine && FMath::IsNearlyEqual(Rect.Top, FirstTop, 0.5f);
			Tabs.Add(Rect);
		}
		if (Scale == 1.0f)
		{
			TestTrue(TEXT("at Text Scale 1 the tabs share one line"), bOneLine);
		}
		FVector2D Title;
		TestTrue(FString::Printf(TEXT("Text Scale %.1f: the title bar still drags"), Scale),
			Frame->FindTitleDragPoint(Title) && Social->IsLayoutDragHandleHit(Title));
	}
	return true;
}

// A segmented strip is one control: it stays one line whatever width it was given last frame. In
// a host that sizes to it, labels that grow after a layout (a Text Scale change) once planned
// against the old, narrower width, wrapped, reported the wrapped width, and so stayed wrapped: the
// Inventory's icon sizes showed "Large" on a line of its own.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTabStripSegmentedNeverWrapsTest,
	"Mattekar.UI.Kit.TabStrip.SegmentedNeverWraps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTabStripSegmentedNeverWrapsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Three joined segments (no gaps, no spare width), planned well short of their 300.
	const TArray<FVector2D> Desired = {FVector2D(90.0, 24.0), FVector2D(110.0, 24.0), FVector2D(100.0, 24.0)};
	const FAcUiTabRowLayout Short = SAcUiTabRow::Plan(Desired, 200.0f, 0.0f, 0.0f, 0.0f, true);
	TestTrue(TEXT("a single line short of room stays one line"), Short.Lines == 1 && Short.Fit != EAcUiTabRowFit::Wrapped);
	TestTrue(TEXT("every segment keeps its width, in order"), Short.Positions.Num() == 3 &&
		Short.Positions[2].Equals(FVector2D(200.0, 0.0)) && Short.Sizes[1].Equals(FVector2D(110.0, 24.0)));
	TestTrue(TEXT("and it asks for all of it"), Short.Size.Equals(FVector2D(300.0, 24.0)));
	TestTrue(TEXT("the same row as page tabs wraps"), SAcUiTabRow::Plan(Desired, 200.0f, 0.0f, 0.0f, 0.0f).Lines == 2);
	// F3b: given more room than it needs (a menu widened by a longer line), a single line fills it, its
	// segments sharing it equally, so no segment's track runs on past its label.
	const FAcUiTabRowLayout Wide = SAcUiTabRow::Plan(Desired, 450.0f, 0.0f, 0.0f, 0.0f, true);
	TestTrue(TEXT("a roomy single line fills its width in equal segments"), Wide.Size.Equals(FVector2D(450.0, 24.0)) &&
		Wide.Sizes[0].Equals(FVector2D(150.0, 24.0)) && Wide.Sizes[2].Equals(FVector2D(150.0, 24.0)) &&
		Wide.Positions[1].Equals(FVector2D(150.0, 0.0)) && Wide.Positions[2].Equals(FVector2D(300.0, 0.0)));
	const TArray<FVector2D> Uneven = {FVector2D(90.0, 24.0), FVector2D(200.0, 24.0), FVector2D(100.0, 24.0)};
	const FAcUiTabRowLayout Shared = SAcUiTabRow::Plan(Uneven, 450.0f, 0.0f, 0.0f, 0.0f, true);
	TestTrue(TEXT("a segment wider than an equal share keeps its width; each gets an equal part of the rest"),
		Shared.Sizes[0].Equals(FVector2D(110.0, 24.0)) && Shared.Sizes[1].Equals(FVector2D(220.0, 24.0)) &&
		Shared.Sizes[2].Equals(FVector2D(120.0, 24.0)));
	TestTrue(TEXT("page tabs with room to spare stay at their own width"),
		SAcUiTabRow::Plan(Desired, 450.0f, 0.0f, 0.0f, 0.0f).Size.Equals(FVector2D(300.0, 24.0)));
	TestTrue(TEXT("an unknown width is its own width"),
		SAcUiTabRow::Plan(Desired, 0.0f, 0.0f, 0.0f, 0.0f, true).Size.Equals(FVector2D(300.0, 24.0)));
	// #8689: ACUI's skinned segments carry the skin's button side room as spare width, which a host too
	// narrow for it drops, so the strip falls back to the compact padding instead of running past its host.
	const FAcUiTabRowLayout Spare = SAcUiTabRow::Plan(Desired, 0.0f, 2.0f, 2.0f, 24.0f, true);
	TestTrue(TEXT("a skinned strip asks for its segments' side room"), Spare.Size.Equals(FVector2D(376.0, 24.0)) &&
		Spare.Sizes[0].Equals(FVector2D(114.0, 24.0)));
	const FAcUiTabRowLayout Narrow = SAcUiTabRow::Plan(Desired, 340.0f, 2.0f, 2.0f, 24.0f, true);
	TestTrue(TEXT("in a host short of that room it drops it"), Narrow.Fit == EAcUiTabRowFit::Compact &&
		Narrow.Sizes[0].Equals(FVector2D(90.0, 24.0)) && Narrow.Size.Equals(FVector2D(304.0, 24.0)));
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted strip checks are skipped"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	AcUiPresentation::SetTextScaleOverride(1.0f);
	UAcUiTabStrip* Strip = AcUiKitTabStripTests::MakeSegmented(TEXT("KitTestSegmentsOneLine"));
	Strip->SetLabels({FText::FromString(TEXT("Small")), FText::FromString(TEXT("Medium")),
		FText::FromString(TEXT("Large"))});
	FHudLayoutTestViewport Viewport;
	const TSharedRef<SWidget> Slate = Strip->TakeWidget();
	// The host gives the strip exactly its desired width, as the settings menu's popup does.
	Viewport.Layer->AddSlot().HAlign(HAlign_Left).VAlign(VAlign_Top)[Slate];
	ON_SCOPE_EXIT
	{
		Viewport.Layer->RemoveSlot(Slate);
		Strip->ReleaseSlateResources(true);
	};
	for (const float Scale : {1.0f, 1.5f, 1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(Scale);
		for (int32 Pass = 0; Pass < 3; ++Pass)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1280, 720));
		}
		float FirstTop = 0.0f;
		bool bOneLine = true;
		double TabsWidth = 0.0;
		for (int32 Index = 0; Index < Strip->GetTabCount(); ++Index)
		{
			const UButton* Tab = Strip->GetTabButton(Index);
			if (!TestNotNull(TEXT("each segment is built"), Tab))
			{
				return false;
			}
			const float Top = static_cast<float>(Tab->GetCachedGeometry().GetAbsolutePosition().Y);
			FirstTop = Index == 0 ? Top : FirstTop;
			bOneLine = bOneLine && FMath::IsNearlyEqual(Top, FirstTop, 0.5f);
			TabsWidth += Tab->GetDesiredSize().X;
		}
		TestTrue(FString::Printf(TEXT("Text Scale %.1f: the segments share one line"), Scale), bOneLine);
		TestTrue(FString::Printf(TEXT("Text Scale %.1f: the strip asks for all of them (%.1f of %.1f)"), Scale,
			Slate->GetDesiredSize().X, TabsWidth), Slate->GetDesiredSize().X >= TabsWidth - 0.5);
	}
	return true;
}

// Counts and alerts on the tabs (ADR 0046 P3-11): a count beside a tab's label in the functional face,
// grouped, and a mark in the notification red while the tab wants attention; both are kept by index
// through a relabel, can be set before the strip is built, repaint with the contrast, and are safe
// from the strip's own selection broadcast (Social refreshes its counts from a tab's click).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTabStripCountsTest,
	"Mattekar.UI.Kit.TabStrip.CountsAndAlert",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTabStripCountsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorContrast); };
	AcUiPresentation::SetHighContrastOverride(false);
	UAcUiTabStrip* Strip = NewObject<UAcUiTabStrip>(GetTransientPackage());
	Strip->SetLabels({FText::FromString(TEXT("One")), FText::FromString(TEXT("Two")), FText::FromString(TEXT("Three"))});
	Strip->SetTabCount(0, 5);
	TSharedRef<SWidget> Built = Strip->TakeWidget();
	ON_SCOPE_EXIT { Strip->ReleaseSlateResources(true); };
	const auto Tab = [Strip](int32 Index) { return Cast<UAcUiKitButton>(Strip->GetTabButton(Index)); };
	const auto CountShown = [&Tab](int32 Index)
	{
		const UAcUiKitButton* Button = Tab(Index);
		return Button != nullptr && Button->GetCountText()->IsVisible() ? Button->GetCountText()->GetText().ToString()
			: FString();
	};
	const auto AlertShown = [&Tab](int32 Index)
	{
		const UAcUiKitButton* Button = Tab(Index);
		return Button != nullptr && Button->GetAlertMark()->GetParent() != nullptr &&
			Button->GetAlertMark()->GetParent()->IsVisible();
	};
	TestEqual(TEXT("a count set before the build is shown"), CountShown(0), FString(TEXT("5")));
	TestEqual(TEXT("a tab with no count shows none"), CountShown(1), FString());
	Strip->SetTabCount(1, 1234);
	TestEqual(TEXT("a count is grouped"), CountShown(1), FText::AsNumber(1234).ToString());
	TestEqual(TEXT("and read back"), Strip->GetTabItemCount(1), 1234);
	Strip->SetTabCount(1, -1);
	TestTrue(TEXT("-1 clears it"), CountShown(1).IsEmpty() && Strip->GetTabItemCount(1) == -1);
	Strip->SetTabCount(7, 3);
	Strip->SetTabAlert(7, true);
	TestTrue(TEXT("a tab that does not exist is ignored"), Strip->GetTabItemCount(7) == -1 && !Strip->IsTabAlerted(7));

	Strip->SetTabAlert(2, true);
	TestTrue(TEXT("an alert marks its tab"), AlertShown(2) && Strip->IsTabAlerted(2));
	TestFalse(TEXT("and no other"), AlertShown(0) || AlertShown(1));
	const auto MarkColour = [&Tab]()
	{
		return Tab(2)->GetAlertMark()->Background.TintColor.GetSpecifiedColor();
	};
	TestEqual(TEXT("in the notification red"), MarkColour(), AcUiKitStyle::ToneColor(EAcUiTone::Negative, false));
	AcUiPresentation::SetHighContrastOverride(true);
	TestEqual(TEXT("repainted for high contrast"), MarkColour(), AcUiKitStyle::ToneColor(EAcUiTone::Negative, true));
	AcUiPresentation::SetHighContrastOverride(false);

	Strip->SetLabels({FText::FromString(TEXT("One")), FText::FromString(TEXT("Two")), FText::FromString(TEXT("Three")),
		FText::FromString(TEXT("Four"))});
	TestTrue(TEXT("a relabel keeps each tab's count and alert"), CountShown(0) == TEXT("5") && AlertShown(2));
	TestTrue(TEXT("and a new tab has none"), CountShown(3).IsEmpty() && !AlertShown(3));
	Strip->SetTabAlert(2, false);
	TestFalse(TEXT("cleared"), AlertShown(2));

	// From the strip's own broadcast: Social refreshes its counts when a tab is clicked.
	FHudLayoutTestViewport Viewport;
	UAcSocialDomain* Domain = FAcUiModelTestAccess::MakeSocialDomain();
	FAcFriendValue Friend;
	Friend.ObjectId = 0x50000501;
	Friend.Name = TEXT("Friend One");
	FAcUiModelTestAccess::SetSocialFriends(*Domain->GetModel(), 0x50000001u, {Friend});
	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	if (!TestNotNull(TEXT("the social window is created"), Social))
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	NewObject<UAcUiWindowManager>()->Present(Social);
	Social->SetSocialDomain(Domain);
	Social->SetSocialOpen(true);
	UAcUiTabStrip* SocialTabs = Social->GetWindowFrame()->GetTabStrip();
	if (UButton* FriendsTab = SocialTabs->GetTabButton(2))
	{
		FriendsTab->OnClicked.Broadcast();
	}
	TestEqual(TEXT("a click that changes the counts from inside the broadcast lands"), SocialTabs->GetTabItemCount(2), 1);
	TestEqual(TEXT("on the tab clicked"), SocialTabs->GetSelectedIndex(), 2);
	return true;
}

// ADR 0046 P3 (Chat tabs): a right press on a tab is offered to the strip's owner (the tab's menu):
// handled only while it listens, and it neither selects nor presses the tab. While the tabs are
// draggable, a left press moved the drag distance starts a drag (where it was pressed), each move after
// is reported, and it ends released (where, and the gap on the strip or none off it) or, when the capture
// is taken away, cancelled; the dragged tab is dimmed until then. A strip whose tabs are not draggable
// never reports one, and a drag never selects. (P3-27c)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTabStripRightPressAndDragOutTest,
	"Mattekar.UI.Kit.TabStrip.RightPressAndDragOut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTabStripRightPressAndDragOutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the laid-out strip checks are skipped"));
		return true;
	}
	UAcUiTabStrip* Strip = NewObject<UAcUiTabStrip>(GetTransientPackage());
	Strip->SetLabels({FText::FromString(TEXT("Chat")), FText::FromString(TEXT("Combat")), FText::FromString(TEXT("Tells"))});
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(600.0, 120.0));
	Window->SetContent(SNew(SBox).HAlign(HAlign_Left).VAlign(VAlign_Top)[Strip->TakeWidget()]);
	ON_SCOPE_EXIT { Strip->ReleaseSlateResources(true); };
	const TSharedRef<FHittestGrid> Grid = MakeShared<FHittestGrid>();
	const auto Paint = [&Window, &Grid]()
	{
		FWidgetRenderer* Renderer = new FWidgetRenderer(true);
		UTextureRenderTarget2D* Target = FWidgetRenderer::CreateTargetFor(FVector2D(600.0, 120.0), TF_Bilinear, true);
		Renderer->DrawWindow(Target, *Grid, Window, 1.0f, FVector2D(600.0, 120.0), 0.0f);
		FlushRenderingCommands();
		BeginCleanup(Renderer);
	};
	Paint();
	Paint();
	const auto Slate = [Strip](int32 Index)
	{
		const UAcUiKitButton* Tab = Cast<UAcUiKitButton>(Strip->GetTabButton(Index));
		return Tab != nullptr ? Tab->GetTabSlateButton() : TSharedPtr<SAcUiTabButton>();
	};
	const auto Centre = [Strip](int32 Index)
	{
		const FGeometry& Geometry = Strip->GetTabButton(Index)->GetCachedGeometry();
		return FVector2D(Geometry.LocalToAbsolute(Geometry.GetLocalSize() * 0.5f));
	};
	const auto Event = [](const FKey& Button, const FVector2D& At, bool bHeld)
	{
		TSet<FKey> Pressed;
		if (bHeld)
		{
			Pressed.Add(Button);
		}
		return FPointerEvent(0, At, At, Pressed, Button, 0.0f, FModifierKeysState());
	};
	TSharedPtr<SAcUiTabButton> Combat = Slate(1);
	if (!TestTrue(TEXT("the tabs are built and laid out"), Combat.IsValid() && Slate(2).IsValid() &&
		Strip->IsPointOnStrip(Centre(1))))
	{
		return false;
	}
	const FGeometry& CombatGeometry = Strip->GetTabButton(1)->GetCachedGeometry();

	TestFalse(TEXT("a right press nobody listens for is not handled"),
		Combat->OnMouseButtonDown(CombatGeometry, Event(EKeys::RightMouseButton, Centre(1), true)).IsEventHandled());
	int32 MenuTab = INDEX_NONE;
	FVector2D MenuPoint = FVector2D::ZeroVector;
	Strip->OnTabContextRequested().AddLambda([&MenuTab, &MenuPoint](int32 Index, const FVector2D& At)
	{
		MenuTab = Index;
		MenuPoint = At;
	});
	TestTrue(TEXT("while the owner listens it is handled"),
		Combat->OnMouseButtonDown(CombatGeometry, Event(EKeys::RightMouseButton, Centre(1), true)).IsEventHandled());
	TestTrue(TEXT("for that tab, where it was pressed"), MenuTab == 1 && MenuPoint.Equals(Centre(1), 0.01));
	TestTrue(TEXT("neither selecting nor pressing it"), Strip->GetSelectedIndex() == 0 && !Combat->IsPressed());

	int32 Started = INDEX_NONE;
	FVector2D GrabPoint = FVector2D::ZeroVector;
	int32 Moves = 0;
	int32 Released = INDEX_NONE;
	FVector2D DropPoint = FVector2D::ZeroVector;
	int32 DropGap = -2;
	int32 Cancelled = 0;
	int32 DimmedMidDrag = INDEX_NONE;
	float OpacityMidDrag = 1.0f;
	Strip->OnTabDragStarted().AddLambda([&Started, &GrabPoint](int32 Index, const FVector2D& At)
	{
		Started = Index;
		GrabPoint = At;
	});
	Strip->OnTabDragMoved().AddLambda([&Moves, &DimmedMidDrag, &OpacityMidDrag, Strip](int32 Index, const FVector2D&)
	{
		++Moves;
		DimmedMidDrag = Strip->GetDraggedTabIndex();
		OpacityMidDrag = Strip->GetTabButton(Index)->GetRenderOpacity();
	});
	Strip->OnTabDragReleased().AddLambda([&Released, &DropPoint, &DropGap](int32 Index, const FVector2D& At, int32 Gap)
	{
		Released = Index;
		DropPoint = At;
		DropGap = Gap;
	});
	Strip->OnTabDragCancelled().AddLambda([&Cancelled](int32) { ++Cancelled; });
	const auto Reset = [&]()
	{
		Started = INDEX_NONE;
		Moves = 0;
		Released = INDEX_NONE;
		DropGap = -2;
		Cancelled = 0;
	};
	const auto Drag = [&](const FVector2D& To)
	{
		Combat->OnMouseButtonDown(CombatGeometry, Event(EKeys::LeftMouseButton, Centre(1), true));
		Combat->OnMouseMove(CombatGeometry, Event(EKeys::LeftMouseButton, FMath::Lerp(Centre(1), To, 0.5), true));
		Combat->OnMouseMove(CombatGeometry, Event(EKeys::LeftMouseButton, To, true));
		Combat->OnMouseButtonUp(CombatGeometry, Event(EKeys::LeftMouseButton, To, false));
		// Slate takes the capture back after the release: that is not a cancel.
		Combat->OnMouseCaptureLost(FCaptureLostEvent(0, 0));
	};
	const FVector2D Below = Centre(1) + FVector2D(0.0, 80.0);
	Drag(Below);
	TestTrue(TEXT("tabs that are not draggable never drag"), Started == INDEX_NONE && Released == INDEX_NONE);

	Strip->SetTabsDraggable(true);
	Drag(Below);
	TestTrue(TEXT("a drag starts where the tab was pressed"), Started == 1 && GrabPoint.Equals(Centre(1), 0.01));
	TestEqual(TEXT("and reports every move from then on"), Moves, 2);
	TestTrue(TEXT("the dragged tab is dimmed while it is dragged"), DimmedMidDrag == 1 && OpacityMidDrag < 1.0f);
	TestTrue(TEXT("released off the strip, with where, and no gap"), Released == 1 && DropPoint.Equals(Below, 0.01) &&
		DropGap == INDEX_NONE);
	TestEqual(TEXT("a released drag is not also cancelled"), Cancelled, 0);
	TestTrue(TEXT("the dim goes with the drag"), Strip->GetDraggedTabIndex() == INDEX_NONE &&
		Strip->GetTabButton(1)->GetRenderOpacity() == 1.0f);
	TestTrue(TEXT("the drag selected nothing and left the tab unpressed"), Strip->GetSelectedIndex() == 0 && !Combat->IsPressed());

	// On its own strip the release reports the gap: the left part of the third tab is the gap before it.
	Reset();
	const FGeometry& TellsGeometry = Strip->GetTabButton(2)->GetCachedGeometry();
	const FVector2D TellsLeft(TellsGeometry.LocalToAbsolute(FVector2D(2.0, TellsGeometry.GetLocalSize().Y * 0.5)));
	Drag(TellsLeft);
	TestTrue(FString::Printf(TEXT("released on the strip, it reports the gap (%d)"), DropGap), Released == 1 && DropGap == 2);
	TestEqual(TEXT("and nothing is selected"), Strip->GetSelectedIndex(), 0);

	// A drag whose capture is taken away is cancelled: the dim and the insert bar go.
	Reset();
	Combat->OnMouseButtonDown(CombatGeometry, Event(EKeys::LeftMouseButton, Centre(1), true));
	Combat->OnMouseMove(CombatGeometry, Event(EKeys::LeftMouseButton, Below, true));
	TestEqual(TEXT("the insert bar shows the gap under the pointer"), Strip->UpdateInsertMarker(Centre(0) - FVector2D(4.0, 0.0)), 0);
	TestEqual(TEXT("and reads it back"), Strip->GetInsertMarkerIndex(), 0);
	Combat->OnMouseCaptureLost(FCaptureLostEvent(0, 0));
	TestTrue(TEXT("capture lost cancels the drag"), Cancelled == 1 && Released == INDEX_NONE);
	TestTrue(TEXT("and clears the dim and the bar"), Strip->GetDraggedTabIndex() == INDEX_NONE &&
		Strip->GetTabButton(1)->GetRenderOpacity() == 1.0f && Strip->GetInsertMarkerIndex() == INDEX_NONE);
	TestEqual(TEXT("off the strip no bar shows"), Strip->UpdateInsertMarker(Below), INDEX_NONE);

	Reset();
	Combat->OnMouseButtonDown(CombatGeometry, Event(EKeys::LeftMouseButton, Centre(1), true));
	Combat->OnMouseMove(CombatGeometry, Event(EKeys::LeftMouseButton, Centre(1) + FVector2D(0.0, SAcUiTabButton::DragDistance - 4.0f), true));
	TestFalse(TEXT("a press moved short of the drag distance is still a press"), Combat->IsDragging());
	TestTrue(TEXT("and reports no drag"), Started == INDEX_NONE && Moves == 0);
	Combat->OnMouseButtonUp(CombatGeometry, Event(EKeys::LeftMouseButton, Centre(1), false));
	TestEqual(TEXT("and never drags out"), Released, INDEX_NONE);

	// A collapsed tab is no gap of its own: past the first tab's middle is before the third.
	Strip->GetTabButton(1)->SetVisibility(ESlateVisibility::Collapsed);
	Paint();
	Paint();
	const FGeometry& ChatGeometry = Strip->GetTabButton(0)->GetCachedGeometry();
	const FVector2D ChatRight(ChatGeometry.LocalToAbsolute(FVector2D(ChatGeometry.GetLocalSize().X - 2.0,
		ChatGeometry.GetLocalSize().Y * 0.5)));
	TestEqual(TEXT("a collapsed tab is skipped"), Strip->FindInsertIndex(ChatRight), 2);
	return true;
}

// ADR 0046 P3-27c: where a tab dropped at a point lands in a row's layout, and where the insert bar
// shows it: line by line, before the first tab whose middle is right of the point, else after the
// line's last; the end of one line and the start of the next are the same gap, drawn apart.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTabStripInsertPointTest,
	"Mattekar.UI.Kit.TabStrip.InsertPoint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTabStripInsertPointTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TArray<FVector2D> Desired = {FVector2D(40.0, 20.0), FVector2D(60.0, 20.0), FVector2D(50.0, 20.0)};
	const float Gap = 4.0f;
	// One roomy line: 0-40, 44-104, 108-158.
	const FAcUiTabRowLayout Line = SAcUiTabRow::Plan(Desired, 0.0f, Gap, 2.0f, 0.0f);
	const auto At = [](const FAcUiTabRowLayout& Layout, double X, double Y, float InGap)
	{
		return SAcUiTabRow::InsertPointAt(Layout, FVector2D(X, Y), InGap);
	};
	FAcUiTabRowInsertPoint Point = At(Line, 5.0, 10.0, Gap);
	TestTrue(TEXT("before the first tab, the bar at the row's start"), Point.Index == 0 && Point.MarkerTopLeft.X == 0.0);
	Point = At(Line, 30.0, 10.0, Gap);
	TestTrue(FString::Printf(TEXT("past the first tab's middle: between it and the second, in the gap's middle (%s)"),
		*Point.MarkerTopLeft.ToString()), Point.Index == 1 && FMath::IsNearlyEqual(Point.MarkerTopLeft.X, 41.0));
	Point = At(Line, 200.0, 10.0, Gap);
	TestTrue(TEXT("after the last"), Point.Index == 3 && FMath::IsNearlyEqual(Point.MarkerTopLeft.X, 159.0));
	TestTrue(TEXT("the bar is the line's height"), Point.MarkerHeight == 20.0f && Point.MarkerTopLeft.Y == 0.0);
	TestEqual(TEXT("above the row: its first line"), At(Line, 30.0, -50.0, Gap).Index, 1);

	// Wrapped at 110 (compact gaps of 2): 0-40 and 42-102 on the first line, 0-50 on the second (top 22).
	const FAcUiTabRowLayout Wrapped = SAcUiTabRow::Plan(Desired, 110.0f, Gap, 2.0f, 0.0f);
	if (!TestEqual(TEXT("the layout wraps onto two lines"), Wrapped.Lines, 2))
	{
		return false;
	}
	Point = At(Wrapped, 10.0, 30.0, 2.0f);
	TestTrue(FString::Printf(TEXT("on the second line, before its tab (%s)"), *Point.MarkerTopLeft.ToString()),
		Point.Index == 2 && Point.MarkerTopLeft.Equals(FVector2D(0.0, 22.0), 0.01) && Point.MarkerHeight == 20.0f);
	Point = At(Wrapped, 100.0, 10.0, 2.0f);
	TestTrue(FString::Printf(TEXT("the first line's end is the same gap, drawn after its last tab (%s)"),
		*Point.MarkerTopLeft.ToString()), Point.Index == 2 && Point.MarkerTopLeft.Equals(FVector2D(102.0, 0.0), 0.01));
	TestEqual(TEXT("below the row: its last line"), At(Wrapped, 10.0, 500.0, 2.0f).Index, 2);
	TestEqual(TEXT("past the second line's tab"), At(Wrapped, 40.0, 30.0, 2.0f).Index, 3);
	TestEqual(TEXT("no tabs, no gap"), At(FAcUiTabRowLayout(), 10.0, 10.0, 2.0f).Index, INDEX_NONE);
	return true;
}

// A strip built shell-focusable (the pre-world's page tabs; ADR 0046 section 6): a window's strip keeps
// its tabs off the keyboard, while each tab of a shell strip takes it. The focused tab draws the shell
// focus edge (2 px color.text) on its plates, sits on a bottom inset that keeps the edge off its rule,
// and sets its label at the shell's size; Enter and Space select it as a click does (the pre-world's
// KeyboardTraversal shows the selection reaching its owner); a
// contrast repaint keeps the edge, losing the keyboard clears it, a tab added later takes the keyboard
// too, and the choice is build time only.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTabStripShellFocusableTest,
	"Mattekar.UI.Kit.TabStrip.ShellFocusable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTabStripShellFocusableTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the key checks are skipped"));
		return true;
	}
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorContrast); };
	AcUiPresentation::SetHighContrastOverride(false);
	const auto MakeStrip = [](const TCHAR* Name, bool bShell)
	{
		UAcUiTabStrip* Strip = NewObject<UAcUiTabStrip>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAcUiTabStrip::StaticClass(), FName(Name)));
		Strip->SetShellFocusable(bShell);
		Strip->SetLabels({FText::FromString(TEXT("Heritage")), FText::FromString(TEXT("Profession")),
			FText::FromString(TEXT("Skills"))});
		return Strip;
	};
	const auto TakesKeyboard = [](const UAcUiTabStrip& Strip, int32 Index)
	{
		const UButton* Tab = Strip.GetTabButton(Index);
		return Tab != nullptr && Tab->GetIsFocusable() && Tab->GetCachedWidget().IsValid() &&
			Tab->GetCachedWidget()->SupportsKeyboardFocus();
	};

	UAcUiTabStrip* WindowStrip = MakeStrip(TEXT("KitTestWindowTabs"), false);
	WindowStrip->TakeWidget();
	ON_SCOPE_EXIT { WindowStrip->ReleaseSlateResources(true); };
	TestFalse(TEXT("a window's strip is not shell-focusable"), WindowStrip->IsShellFocusable());
	TestFalse(TEXT("so its tabs never take the keyboard"), TakesKeyboard(*WindowStrip, 0) || TakesKeyboard(*WindowStrip, 1));

	UAcUiTabStrip* Strip = MakeStrip(TEXT("KitTestShellTabs"), true);
	const TSharedRef<SWidget> StripSlate = Strip->TakeWidget();
	ON_SCOPE_EXIT { Strip->ReleaseSlateResources(true); };
	TestTrue(TEXT("a shell strip's tabs take the keyboard"), TakesKeyboard(*Strip, 0) && TakesKeyboard(*Strip, 1) &&
		TakesKeyboard(*Strip, 2));

	const auto TabOf = [Strip](int32 Index) { return Cast<UAcUiKitButton>(Strip->GetTabButton(Index)); };
	const auto EdgeIs = [&TabOf](int32 Index, bool bHighContrast)
	{
		const UAcUiKitButton* Tab = TabOf(Index);
		if (Tab == nullptr)
		{
			return false;
		}
		const FButtonStyle& Style = Tab->GetStyle();
		const FLinearColor Edge = AcUiKitStyle::ShellFocusEdge(bHighContrast);
		for (const FSlateBrush* Brush : {&Style.Normal, &Style.Hovered, &Style.Pressed})
		{
			if (Brush->OutlineSettings.Width != AcUiKitMetrics::ShellFocusEdgeWidth ||
				!Brush->OutlineSettings.Color.GetSpecifiedColor().Equals(Edge))
			{
				return false;
			}
		}
		return true;
	};
	const UAcUiKitButton* Second = TabOf(1);
	const UAcUiKitButton* WindowTab = Cast<UAcUiKitButton>(WindowStrip->GetTabButton(1));
	if (!TestNotNull(TEXT("the shell strip has its tabs"), Second) || !TestNotNull(TEXT("and the window strip too"), WindowTab))
	{
		return false;
	}
	TestFalse(TEXT("no focus edge before a tab has the keyboard"), EdgeIs(1, false) || Second->IsShowingShellFocus());
	TestEqual(TEXT("a shell tab sits on the bottom inset that keeps the edge off its rule"),
		Second->GetStyle().NormalPadding.Bottom,
		WindowTab->GetStyle().NormalPadding.Bottom + AcUiKitMetrics::ShellTabPaddingBottom);
	TestTrue(TEXT("and sets its label at the shell's size, larger than a window's"), Second->GetLabelText() != nullptr &&
		WindowTab->GetLabelText() != nullptr &&
		Second->GetLabelText()->GetFont().Size > WindowTab->GetLabelText()->GetFont().Size);

	FAcUiSlateTestHost Host(StripSlate);
	FSlateApplication& App = FSlateApplication::Get();
	App.SetKeyboardFocus(Strip->GetTabButton(1)->GetCachedWidget(), EFocusCause::Navigation);
	TestTrue(TEXT("focused, the tab draws the focus edge on each plate"), Second->IsShowingShellFocus() && EdgeIs(1, false));
	TestFalse(TEXT("and no other tab does"), EdgeIs(0, false) || TabOf(0)->IsShowingShellFocus());
	FAcUiSlateTestHost::PressKey(EKeys::Enter);
	TestEqual(TEXT("Enter selects it, as a click does"), Strip->GetSelectedIndex(), 1);
	App.SetKeyboardFocus(Strip->GetTabButton(2)->GetCachedWidget(), EFocusCause::Navigation);
	TestFalse(TEXT("the edge follows the keyboard"), Second->IsShowingShellFocus());
	FAcUiSlateTestHost::PressKey(EKeys::SpaceBar);
	TestEqual(TEXT("Space selects too"), Strip->GetSelectedIndex(), 2);

	AcUiPresentation::SetHighContrastOverride(true);
	TestTrue(TEXT("a contrast repaint keeps the edge, in the new contrast"), EdgeIs(2, true));
	App.ClearKeyboardFocus(EFocusCause::SetDirectly);
	TestFalse(TEXT("losing the keyboard clears it"), TabOf(2)->IsShowingShellFocus() || EdgeIs(2, true));

	Strip->SetLabels({FText::FromString(TEXT("Heritage")), FText::FromString(TEXT("Profession")),
		FText::FromString(TEXT("Skills")), FText::FromString(TEXT("Town"))});
	Host.Prepass();
	TestTrue(TEXT("a tab added later takes the keyboard too"), TakesKeyboard(*Strip, 3));

	AddExpectedMessage(TEXT("SetShellFocusable is build time only"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	Strip->SetShellFocusable(false);
	TestTrue(TEXT("once built, the choice is refused"), Strip->IsShellFocusable());
	return true;
}

// #7687 Classic: a segment is retail's bar button. A drop verdict's ring (the spell bar's tabs during a spell drag)
// is drawn over that art rather than replacing it with a box, and goes with the verdict.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTabStripClassicRingOverArtTest,
	"Mattekar.UI.Kit.TabStrip.ClassicRingOverArt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTabStripClassicRingOverArtTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TOptional<EAcUiStyle> PriorStyle = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetUiStyleOverride(PriorStyle); };
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Classic);
	if (AcUiClassicArt::FindBarButton(AcUiClassicArt::EControlState::Normal, false) == nullptr)
	{
		AddWarning(TEXT("No Classic bar art here: the ring-over-art checks are skipped"));
		return true;
	}
	UAcUiTabStrip* Strip = AcUiKitTabStripTests::MakeSegmented(TEXT("KitTestClassicRing"));
	Strip->TakeWidget();
	ON_SCOPE_EXIT { Strip->ReleaseSlateResources(true); };
	const UAcUiKitButton* Segment = AcUiKitTabStripTests::Segment(*Strip, 1);
	const TSharedPtr<SAcUiTabButton> Slate = Segment != nullptr ? Segment->GetTabSlateButton() : nullptr;
	if (!TestTrue(TEXT("the segment is built"), Slate.IsValid()))
	{
		return false;
	}
	const auto IsArt = [Segment]()
	{
		const ESlateBrushDrawType::Type DrawAs = Segment->GetStyle().Normal.DrawAs;
		return DrawAs == ESlateBrushDrawType::Box || DrawAs == ESlateBrushDrawType::Image;
	};
	TestTrue(TEXT("at rest the segment is the bar's art, with no outline"), IsArt() && !Slate->HasOutline());
	for (const EAcUiItemSlotDrop Verdict : {EAcUiItemSlotDrop::Accept, EAcUiItemSlotDrop::Reject})
	{
		Strip->SetTabDropVerdict(1, Verdict);
		TestTrue(TEXT("a verdict keeps the art and rings it on top"), IsArt() && Slate->HasOutline());
	}
	Strip->SetTabDropVerdict(1, EAcUiItemSlotDrop::None);
	TestTrue(TEXT("the ring goes with the verdict"), IsArt() && !Slate->HasOutline());
	return true;
}

// ADR 0062 section 11 (Settings' Season "Wear" row): a tab turned off draws the kit's disabled look, refuses a
// click, SelectTab and Enter, says why in its tooltip, and keeps its state through a relabel; turned on again it is a
// choice like the rest. SetSelectedIndex never shows it selected; ClearSelection shows none instead.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTabStripDisabledTabTest,
	"Mattekar.UI.Kit.TabStrip.DisabledTab",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTabStripDisabledTabTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FText Reason = FText::FromString(TEXT("Not built yet."));
	UAcUiTabStrip* Strip = AcUiKitTabStripTests::MakeSegmented(TEXT("KitTestDisabledTab"));
	Strip->SetTabEnabled(2, false, Reason);
	const TSharedRef<SWidget> StripSlate = Strip->TakeWidget();
	ON_SCOPE_EXIT { Strip->ReleaseSlateResources(true); };
	const UAcUiKitButton* Off = AcUiKitTabStripTests::Segment(*Strip, 2);
	if (!TestNotNull(TEXT("the strip builds its segments"), Off))
	{
		return false;
	}
	TestTrue(TEXT("a tab turned off before the build is off once built"), !Strip->IsTabEnabled(2) &&
		!Off->GetIsEnabled() && Off->GetCachedWidget().IsValid() && !Off->GetCachedWidget()->IsEnabled());
	TestTrue(TEXT("the others stay on"), Strip->IsTabEnabled(0) && Strip->IsTabEnabled(1));
	TestFalse(TEXT("an index off the strip is not on"), Strip->IsTabEnabled(3) || Strip->IsTabEnabled(-1));
	TestEqual(TEXT("its tooltip says why"), UAcTooltipWidget::GetText(Off).ToString(), Reason.ToString());
	TestTrue(TEXT("an on tab has no such tooltip"), UAcTooltipWidget::GetText(AcUiKitTabStripTests::Segment(*Strip, 1))
		.IsEmpty());

	// The kit's disabled look: the disabled plate, the muted label.
	const AcUiKitStyle::FSegmentPaint Paint = AcUiKitStyle::ResolveSegments(AcUiPresentation::IsHighContrast());
	const FSlateBrush Plate = AcUiKitStyle::MakeSegmentDisabledPlate(Paint);
	TestTrue(TEXT("it draws the disabled plate"), Off->GetStyle().Disabled.DrawAs == Plate.DrawAs &&
		Off->GetStyle().Disabled.TintColor.GetSpecifiedColor() == Plate.TintColor.GetSpecifiedColor());
	TestEqual(TEXT("with a muted label"), Off->GetLabelText()->GetColorAndOpacity().GetSpecifiedColor(),
		Paint.DisabledLabel);

	// Refused by a click, SelectTab and the keyboard.
	Strip->SelectTab(2);
	TestEqual(TEXT("SelectTab refuses it"), Strip->GetSelectedIndex(), 0);
	Strip->GetTabButton(2)->OnClicked.Broadcast();
	TestEqual(TEXT("so does a click"), Strip->GetSelectedIndex(), 0);
	if (FSlateApplication::IsInitialized())
	{
		UAcUiTabStrip* Shell = AcUiKitTabStripTests::MakeSegmented(TEXT("KitTestDisabledShellTab"));
		Shell->SetShellFocusable(true, AcTextStyle::EAcTextSurface::Settings);
		Shell->SetTabEnabled(1, false, Reason);
		const TSharedRef<SWidget> ShellSlate = Shell->TakeWidget();
		ON_SCOPE_EXIT { Shell->ReleaseSlateResources(true); };
		FAcUiSlateTestHost Host(ShellSlate);
		FSlateApplication::Get().SetKeyboardFocus(Shell->GetTabButton(1)->GetCachedWidget(), EFocusCause::Navigation);
		FAcUiSlateTestHost::PressKey(EKeys::Enter);
		TestEqual(TEXT("Enter on it selects nothing"), Shell->GetSelectedIndex(), 0);
		FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
		TestEqual(TEXT("a Settings strip sets its text at the Settings surface's size"),
			Cast<UAcUiKitButton>(Shell->GetTabButton(0))->GetLabelText()->GetFont().Size,
			AcTextStyle::Font(AcTextStyle::EAcTextRole::Button, AcTextStyle::EAcTextSurface::Settings).Size);
	}

	// The owner cannot show it selected either; it shows none instead, and a relabel keeps it off.
	Strip->SetSelectedIndex(0);
	Strip->SetSelectedIndex(2);
	TestEqual(TEXT("SetSelectedIndex never shows an off tab selected"), Strip->GetSelectedIndex(), 0);
	Strip->ClearSelection();
	TestEqual(TEXT("ClearSelection shows none"), Strip->GetSelectedIndex(), static_cast<int32>(INDEX_NONE));
	Strip->SetSelectedIndex(0);
	TestEqual(TEXT("and the next SetSelectedIndex selects again"), Strip->GetSelectedIndex(), 0);
	Strip->SetLabels({FText::FromString(TEXT("All")), FText::FromString(TEXT("Beneficial")),
		FText::FromString(TEXT("Harmful")), FText::FromString(TEXT("Mine"))});
	TestTrue(TEXT("a relabel keeps it off"), !Strip->IsTabEnabled(2) && !Strip->GetTabButton(2)->GetIsEnabled());
	TestTrue(TEXT("and a tab added later is on"), Strip->IsTabEnabled(3) && Strip->GetTabButton(3) != nullptr &&
		Strip->GetTabButton(3)->GetIsEnabled());

	// On again: a choice like the rest, its reason gone.
	Strip->SetTabEnabled(2, true);
	TestTrue(TEXT("turned on, it takes clicks"), Strip->IsTabEnabled(2) && Off->GetIsEnabled());
	TestTrue(TEXT("and its tooltip goes"), UAcTooltipWidget::GetText(Off).IsEmpty());
	Strip->GetTabButton(2)->OnClicked.Broadcast();
	TestEqual(TEXT("a click selects it"), Strip->GetSelectedIndex(), 2);
	TestEqual(TEXT("with the selected label"), Off->GetLabelText()->GetColorAndOpacity().GetSpecifiedColor(),
		Paint.SelectedLabel);

	// An enabled tab may carry its own tooltip; disabling overrides it with the reason, and re-enabling restores it.
	const FText EnabledTip = FText::FromString(TEXT("The standard world look, the same as Off."));
	Strip->SetTabTooltip(2, EnabledTip);
	TestEqual(TEXT("an enabled tab shows its tooltip"), UAcTooltipWidget::GetText(Off).ToString(),
		EnabledTip.ToString());
	Strip->SetTabEnabled(2, false, Reason);
	TestEqual(TEXT("disabling overrides the tooltip with the reason"), UAcTooltipWidget::GetText(Off).ToString(),
		Reason.ToString());
	Strip->SetTabEnabled(2, true);
	TestEqual(TEXT("re-enabling restores the tab's tooltip"), UAcTooltipWidget::GetText(Off).ToString(),
		EnabledTip.ToString());
	return true;
}

// A tab taken off the strip leaves no button and no gap; the others keep their index, and it comes back in its place.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTabStripShownTabsTest,
	"Mattekar.UI.Kit.TabStrip.ShownTabs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTabStripShownTabsTest::RunTest(const FString&)
{
	UAcUiTabStrip* Strip = AcUiKitTabStripTests::MakeSegmented(TEXT("ShownTabs"));
	const TSharedRef<SWidget> Widget = Strip->TakeWidget();
	const auto MeasureWidth = [&Widget]()
	{
		Widget->SlatePrepass(1.0f);
		return Widget->GetDesiredSize().X;
	};
	const double Full = MeasureWidth();
	Strip->SetTabShown(1, false);
	TestTrue(TEXT("the strip gives up the tab's room"), MeasureWidth() < Full - 10.0);
	Strip->SelectTab(1);
	TestEqual(TEXT("a tab off the strip is no choice"), Strip->GetSelectedIndex(), 0);
	Strip->SelectTab(2);
	TestEqual(TEXT("the next keeps its index"), Strip->GetSelectedIndex(), 2);
	Strip->SetTabShown(1, true);
	TestTrue(TEXT("it comes back"), Strip->IsTabEnabled(1) && FMath::IsNearlyEqual(MeasureWidth(), Full, 0.5));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
