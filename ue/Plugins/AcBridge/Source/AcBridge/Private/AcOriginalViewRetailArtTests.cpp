#include "AcOriginalViewRetailArt.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatRetailLayout.h"
#include "AcCombatPanelRetailLayout.h"
#include "AcCore/AcUiDialog.h"
#include "AcHudLayoutTestViewport.h"
#include "AcIndicatorsRetailLayout.h"
#include "AcInventoryRetailLayout.h"
#include "AcEnvPanelRetailLayout.h"
#include "AcExaminationRetailLayout.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowControls.h"
#include "AcRetailUiLayout.h"
#include "AcSpellbookRetailLayout.h"
#include "AcToolbarRetailLayout.h"
#include "AcUiInventoryModel.h"
#include "AcUiWindowManager.h"
#include "AcVitalsHud.h"
#include "Components/Border.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Kit/AcUiItemSlot.h"
#include "Misc/AutomationTest.h"

// A 20 x 3 window whose health meter (the floating Vitals layout's element id) is a 10 x 1 red
// fill over nothing, so a meter value shows as that many red pixels.
static AcCore::FUiLayoutElement MakeRetailVitalsFixture()
{
	const auto Element = [](uint32 Key, uint32 Type, int32 X, int32 Y, int32 Width, int32 Height)
	{
		AcCore::FUiLayoutElement Result;
		Result.Key = Key;
		Result.Id = Key;
		Result.Type = Type;
		Result.X = X;
		Result.Y = Y;
		Result.Width = Width;
		Result.Height = Height;
		Result.Edges = {1, 1, 1, 1};
		return Result;
	};
	AcCore::FUiLayoutElement Root = Element(0x100005F9u, 3, 0, 0, 20, 3);
	AcCore::FUiLayoutElement Meter = Element(0x100000E6u, 7, 5, 1, 10, 1);
	AcCore::FUiLayoutElement Fill = Element(2, 3, 0, 0, 10, 1);
	Fill.BaseState.Images.push_back({0x06000001u, 1});
	Meter.Children.push_back(Fill);
	Root.Children.push_back(Meter);
	return Root;
}

static TSharedRef<AcCore::FUiSurface> MakeRedSurface()
{
	TSharedRef<AcCore::FUiSurface> Surface = MakeShared<AcCore::FUiSurface>();
	Surface->Width = 1;
	Surface->Height = 1;
	Surface->Format = 21;
	Surface->Pixels.assign(1, 0xFFFF0000u);
	return Surface;
}

static AcCore::FUiPanelResources MakeResources(const AcCore::FUiSurface& Red)
{
	AcCore::FUiPanelResources Resources;
	Resources.FindImage = [&Red](uint32_t Id) { return Id == 0x06000001u ? &Red : nullptr; };
	return Resources;
}

static TSharedRef<FAcRetailWindow> MakeRetailWindow(const TSharedRef<AcCore::FUiSurface>& Red)
{
	FAcRetailWindowSource Source;
	Source.Root = MakeRetailVitalsFixture();
	Source.LayoutWidth = 20;
	Source.LayoutHeight = 3;
	return MakeShared<FAcRetailWindow>(MoveTemp(Source), MakeResources(*Red), Red);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailWindowBrushTest,
	"Mattekar.UI.OriginalView.RetailArt.WindowMatchesCorePanel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailWindowBrushTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<AcCore::FUiSurface> Red = MakeRedSurface();
	const TSharedRef<FAcRetailWindow> Window = MakeRetailWindow(Red);
	Window->SetMeterValue(0x100000E6u, 0.55f);
	const FSlateBrush& Brush = Window->GetBrush();
	UTexture2D* Texture = Window->GetTexture();
	if (!TestNotNull(TEXT("The window drew into a texture"), Texture))
	{
		return false;
	}
	TestTrue(TEXT("The brush shows the window texture"), Brush.GetResourceObject() == Texture);
	TestEqual(TEXT("The brush is the window's pixel size"), FVector2D(Brush.ImageSize), FVector2D(20.0, 3.0));
	TestTrue(TEXT("The texture is unfiltered display colour"), Texture->Filter == TF_Nearest && Texture->SRGB);

	// The same panel drawn directly by the core gives the same pixels.
	AcCore::FUiPanel Expected;
	Expected.Build(MakeRetailVitalsFixture(), 20, 3, 20, 3);
	Expected.SetMeterValue(0x100000E6u, 0.55f);
	AcCore::FUiCanvas Canvas;
	Canvas.Width = 20;
	Canvas.Height = 3;
	Canvas.Pixels.assign(60, 0);
	Expected.Draw(Canvas, 0, 0, MakeResources(*Red));
	TestTrue(TEXT("The brush's pixels are the core panel's"), Window->GetCanvas().Pixels == Canvas.Pixels);
	TestEqual(TEXT("A 0.55 meter shows five of ten fill pixels"), Canvas.Pixels[1 * 20 + 9], 0xFFFF0000u);
	TestEqual(TEXT("The sixth fill pixel stays empty"), Canvas.Pixels[1 * 20 + 10], 0u);

	// Only an edit redraws.
	const TArray<uint32> Before(Window->GetCanvas().Pixels.data(), static_cast<int32>(Window->GetCanvas().Pixels.size()));
	Window->SetMeterValue(0x100000E6u, 1.0f);
	Window->GetBrush();
	TestEqual(TEXT("A full meter fills the last pixel"), Window->GetCanvas().Pixels[1 * 20 + 14], 0xFFFF0000u);
	TestNotEqual(TEXT("The edit changed the drawing"), Before[1 * 20 + 14], Window->GetCanvas().Pixels[1 * 20 + 14]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailWindowRootTest,
	"Mattekar.UI.OriginalView.RetailArt.WindowRootIsSelectedByKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailWindowRootTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AcCore::FUiLayoutDat Layout;
	Layout.Elements.emplace_back().Key = 0x10000001u;
	Layout.Elements.emplace_back().Key = 0x100005F9u;
	const AcCore::FUiLayoutElement* Root = FindRetailWindowRoot(Layout, 0x100005F9u);
	TestTrue(TEXT("The root with the key is chosen, not the first"), Root == &Layout.Elements[1]);
	TestNull(TEXT("A layout without the root has no window"), FindRetailWindowRoot(Layout, 0x100005FAu));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailPanelTakesPointerTest,
	"Mattekar.UI.OriginalView.RetailArt.PanelTakesPointerWhereRetailDoes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailPanelTakesPointerTest::RunTest(const FString&)
{
	// #6646: a 20 x 10 window of a button, a plain image and an image that gains tooltip text, over a plain root.
	const auto Element = [](uint32 Key, uint32 Type, int32 X, int32 Y)
	{
		AcCore::FUiLayoutElement Result;
		Result.Key = Key;
		Result.Id = Key;
		Result.Type = Type;
		Result.X = X;
		Result.Y = Y;
		Result.Width = Key == 0x10u ? 20 : 5;
		Result.Height = Key == 0x10u ? 10 : 5;
		Result.Edges = {1, 1, 1, 1};
		return Result;
	};
	AcCore::FUiLayoutElement Root = Element(0x10u, 3, 0, 0);
	Root.Children.push_back(Element(0x11u, 1, 0, 0));
	Root.Children.push_back(Element(0x12u, 3, 10, 0));
	Root.Children.push_back(Element(0x13u, 3, 10, 5));
	AcCore::FUiPanel Panel;
	Panel.Build(Root, 20, 10, 20, 10);
	TestTrue(TEXT("a button takes the pointer"), Panel.TakesPointerAt(2, 2));
	TestFalse(TEXT("a plain image does not"), Panel.TakesPointerAt(12, 2));
	TestFalse(TEXT("nor does the window's own background"), Panel.TakesPointerAt(18, 8));
	TestFalse(TEXT("an image without tooltip text does not"), Panel.TakesPointerAt(12, 7));
	Panel.SetTooltip(0x13u, u"Quest");
	TestTrue(TEXT("an image with tooltip text does"), Panel.TakesPointerAt(12, 7));
	TestFalse(TEXT("outside the window nothing does"), Panel.TakesPointerAt(30, 2));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailWindowMediaFlashTest,
	"Mattekar.UI.OriginalView.RetailArt.WindowMediaPausesResume",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailWindowMediaFlashTest::RunTest(const FString&)
{
	// #7101: the toolbar's ObjectSelected state shows its overlay, pauses 0.25 s and changes to state 1, which the
	// element does not name, so the embedded state (an image of file 0, nothing) returns. The window's tick runs that
	// pause.
	AcCore::FUiLayoutElement Root;
	Root.BaseState.Images.push_back({0u, 1});
	Root.Key = Root.Id = 0x10u;
	Root.Type = 3;
	Root.X = Root.Y = 0;
	Root.Width = 5;
	Root.Height = 3;
	Root.Edges = {1, 1, 1, 1};
	AcCore::FUiLayoutState& Selected = Root.States.emplace_back();
	Selected.Id = 0x1000000Bu;
	Selected.Images.push_back({0x06000001u, 1});
	Selected.Media.push_back({AcCore::EUiMediaKind::Image, 0x06000001u, 1});
	AcCore::FUiLayoutMedia& Pause = Selected.Media.emplace_back();
	Pause.Kind = AcCore::EUiMediaKind::Pause;
	Pause.MinimumSeconds = Pause.MaximumSeconds = 0.25f;
	AcCore::FUiLayoutMedia& Change = Selected.Media.emplace_back();
	Change.Kind = AcCore::EUiMediaKind::State;
	Change.StateId = 1;
	Change.Probability = 1.0f;
	FAcRetailWindowSource Source;
	Source.Root = Root;
	Source.LayoutWidth = 5;
	Source.LayoutHeight = 3;
	const TSharedRef<AcCore::FUiSurface> Red = MakeRedSurface();
	// The surfaces tick on FPlatformTime::Seconds(); a tick then reads the window's first pixel.
	const auto Tick = [](FAcRetailWindow& Window, double Now)
	{
		Window.UpdatePointer(Now);
		Window.GetBrush();
		return Window.GetCanvas().Pixels[0];
	};
	FAcRetailWindowSource Animated = Source;
	const TSharedRef<FAcRetailWindow> Window = MakeShared<FAcRetailWindow>(MoveTemp(Source), MakeResources(*Red), Red);
	// The state is set before the window's first tick, whose clock jump must not end the pause.
	Window->SetState(0x10u, 0x1000000Bu);
	Window->GetBrush();
	TestEqual(TEXT("the selection shows its overlay"), Window->GetCanvas().Pixels[0], 0xFFFF0000u);
	const double Now = FPlatformTime::Seconds();
	TestEqual(TEXT("the first tick keeps it through the pause"), Tick(*Window, Now), 0xFFFF0000u);
	TestEqual(TEXT("after 0.25 s the overlay is gone"), Tick(*Window, Now + 0.3), 0u);

	// Media the base state starts while the window builds runs its pause on the same clock: the selection's
	// sequence, moved to the base state.
	Animated.Root.BaseState.Media = MoveTemp(Animated.Root.States[0].Media);
	Animated.Root.States[0].Images[0].File = 0u;
	Animated.Root.BaseState.Media.back().StateId = Selected.Id;
	const TSharedRef<FAcRetailWindow> Built = MakeShared<FAcRetailWindow>(MoveTemp(Animated), MakeResources(*Red), Red);
	const double BuiltAt = FPlatformTime::Seconds();
	TestEqual(TEXT("the first tick keeps a build-time image through its pause"), Tick(*Built, BuiltAt), 0xFFFF0000u);
	TestEqual(TEXT("after 0.25 s the build-time sequence moves on"), Tick(*Built, BuiltAt + 0.3), 0u);
	return true;
}

namespace
{
	/** Draws the fixture window and keeps the stock item art and fonts. */
	class FFixtureRetailAppearance final : public IAcOriginalViewUiAppearance
	{
	public:
		FAcUiItemArt ResolveItemArt(const FAcUiInventoryItem& Item, EAcOriginalViewItemArtUse Use) const override
		{
			return GetDefault()->ResolveItemArt(Item, Use);
		}

		FSlateFontInfo ResolveFont(FName Element, const FSlateFontInfo& StockFont) const override
		{
			return GetDefault()->ResolveFont(Element, StockFont);
		}

		TSharedPtr<IAcOriginalViewRetailWindow> CreateRetailWindow(uint32 LayoutId, uint32 RootKey) const override
		{
			LastWindow = LayoutId == 0x2100006Cu && RootKey == 0x100005F9u
				? TSharedPtr<FAcRetailWindow>(MakeRetailWindow(MakeRedSurface())) : nullptr;
			return LastWindow;
		}

		mutable TSharedPtr<FAcRetailWindow> LastWindow;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewVitalsRetailTest,
	"Mattekar.UI.Vitals.OriginalView.RetailWindowShowsAuthoritativeVitals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewVitalsRetailTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcVitalsWidget* Vitals = CreateWidget<UAcVitalsWidget>(Viewport.World, UAcVitalsWidget::StaticClass());
	if (!TestNotNull(TEXT("Vitals was created"), Vitals))
	{
		return false;
	}
	ON_SCOPE_EXIT { Vitals->RemoveFromParent(); };
	Manager->Present(Vitals);

	AcCore::FUiLayoutDat Layout;
	AcCore::FUiLayoutElement& Root = Layout.Elements.emplace_back();
	Root.Key = 0x100005F9u;
	for (const uint32 Key : {0x100000E6u, 0x100000ECu, 0x100000EEu})
	{
		AcCore::FUiLayoutElement& Meter = Root.Children.emplace_back();
		Meter.Key = Key;
		Meter.Type = 7;
	}
	const TSharedRef<FFixtureRetailAppearance> Appearance = MakeShared<FFixtureRetailAppearance>();
	Vitals->UpdateOriginalViewLayout(&Layout, Appearance);
	FAcUiVitals Snapshot;
	Snapshot.bValid = true;
	Snapshot.HealthCurrent = 2;
	Snapshot.HealthMax = 5;
	Snapshot.StaminaMax = 1;
	Snapshot.ManaMax = 1;
	Vitals->ApplyVitals(Snapshot);

	const TSharedPtr<FAcRetailWindow> Window = Appearance->LastWindow;
	if (!TestTrue(TEXT("The appearance drew the Vitals window"), Window.IsValid() && Vitals->RetailImage != nullptr))
	{
		return false;
	}
	TestTrue(TEXT("The retail window replaces the native panel"), Vitals->VitalsFrame->GetContent() == Vitals->RetailImage.Get());
	TestTrue(TEXT("The image shows the window texture"),
		Vitals->RetailImage->GetBrush().GetResourceObject() == Window->GetTexture());
	// 2 / 5 of the ten fill pixels.
	TestEqual(TEXT("Health shows the authoritative fraction"), Window->GetCanvas().Pixels[1 * 20 + 6], 0xFFFF0000u);
	TestEqual(TEXT("Health stops at retail's truncation"), Window->GetCanvas().Pixels[1 * 20 + 9], 0u);

	Vitals->UpdateOriginalViewLayout(nullptr, nullptr);
	TestTrue(TEXT("The native panel returns"), Vitals->VitalsFrame->GetContent() == Vitals->VitalsPanel.Get());

	// #5403: player option 19 shows the side-by-side window instead (re/wire/ui-vitals.md), from the player's DATs.
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the side-by-side vitals window is not checked"));
		return true;
	}
	// The gameplay layout places it as window 0x11, 460 x 26, centred along the top as the stacked one is.
	const TArray<FAcOriginalViewWindowPlacement> Windows = Retail->FindGameplayWindows(FIntPoint(1024, 768));
	const FAcOriginalViewWindowPlacement* Placed = Windows.FindByPredicate(
		[](const FAcOriginalViewWindowPlacement& Placement) { return Placement.ElementId == AcRetailUiWindow::SideBySideVitals; });
	if (TestNotNull(TEXT("The gameplay layout places the side-by-side vitals"), Placed))
	{
		TestEqual(TEXT("Its box at 1024 x 768"), Placed->Box, FIntRect(282, 0, 742, 26));
		TestEqual(TEXT("Its window id"), Placed->WindowId, 0x11u);
	}

	Vitals->UpdateOriginalViewLayout(&Layout, Retail, false);
	TestEqual(TEXT("Option off: the stacked window"), Vitals->GetRetailElementId(), AcRetailUiWindow::StackedVitals);
	TestEqual(TEXT("which is 160 x 58"), FVector2D(Vitals->RetailWindow ? Vitals->RetailWindow->GetBrush().ImageSize
		: FVector2D::ZeroVector), FVector2D(160.0, 58.0));
	FAcUiVitals Half;
	Half.bValid = true;
	Half.HealthCurrent = 1;
	Half.HealthMax = 2;
	Half.StaminaCurrent = 2;
	Half.StaminaMax = 2;
	Half.ManaMax = 2;
	Vitals->ApplyVitals(Half);

	const TSharedPtr<FAcRetailWindow> Stacked = StaticCastSharedPtr<FAcRetailWindow>(Vitals->RetailWindow);
	if (!TestNotNull(TEXT("The stacked window uses the installed layout"), Stacked.Get()) ||
		!TestTrue(TEXT("The retail image binds mouse presses"), Vitals->RetailImage->OnMouseButtonDownEvent.IsBound()))
	{
		return false;
	}
	const auto Press = [this, Vitals](const FKey& Button)
	{
		const FPointerEvent Event(0, FVector2D::ZeroVector, FVector2D::ZeroVector, TSet<FKey>(),
			Button, 0.0f, FModifierKeysState());
		const FEventReply Reply = Vitals->RetailImage->OnMouseButtonDownEvent.Execute(FGeometry{}, Event);
		TestTrue(TEXT("The window takes the press"), Reply.NativeReply.IsEventHandled());
	};
	const uint32 Meters[] = {0x100000E6u, 0x100000ECu, 0x100000EEu};
	const auto CheckGlyphs = [this, &Press, &Meters](FAcRetailWindow& Window)
	{
		const std::vector<uint32> Numbers = Window.GetCanvas().Pixels;
		Press(EKeys::RightMouseButton);
		TestTrue(TEXT("Right-click leaves the numbers in place"), Window.GetCanvas().Pixels == Numbers);
		Press(EKeys::LeftMouseButton);
		TestTrue(TEXT("The first left-click keeps the numbers in place"), Window.GetCanvas().Pixels == Numbers);
		Press(EKeys::LeftMouseButton);
		const AcCore::FUiCanvas& Canvas = Window.GetCanvas();
		for (const uint32 Meter : Meters)
		{
			FIntRect Rect(0, 0, 0, 0);
			if (!TestTrue(TEXT("The meter is present in the retail window"), Window.FindElementRect(Meter, Rect)))
			{
				continue;
			}
			bool bChanged = false;
			for (int32 Y = Rect.Min.Y; Y < Rect.Max.Y; ++Y)
			{
				for (int32 X = Rect.Min.X; X < Rect.Max.X; ++X)
				{
					const size_t PixelIndex = static_cast<size_t>(Y) * Canvas.Width + X;
					bChanged |= Canvas.Pixels[PixelIndex] != Numbers[PixelIndex];
				}
			}
			TestTrue(TEXT("Left-click changes the drawing of each meter"), bChanged);
		}
		Press(EKeys::LeftMouseButton);
		TestTrue(TEXT("The third left-click restores the numbers"), Window.GetCanvas().Pixels == Numbers);
		Press(EKeys::LeftMouseButton);
		return Canvas.Pixels;
	};
	const std::vector<uint32> StackedGlyphs = CheckGlyphs(*Stacked);

	// The option turns on in the world: the side-by-side window replaces the stacked one, filled at once.
	Vitals->UpdateOriginalViewLayout(&Layout, Retail, true);
	const TSharedPtr<FAcRetailWindow> Side = StaticCastSharedPtr<FAcRetailWindow>(Vitals->RetailWindow);
	if (!TestTrue(TEXT("Option on: another window"), Side.IsValid() && Side != Stacked))
	{
		return false;
	}
	TestEqual(TEXT("hosted as the side-by-side vitals"), Vitals->GetRetailElementId(), AcRetailUiWindow::SideBySideVitals);
	TestEqual(TEXT("which is 460 x 26"), FVector2D(Side->GetBrush().ImageSize), FVector2D(460.0, 26.0));
	TestTrue(TEXT("The image shows it"), Vitals->VitalsFrame->GetContent() == Vitals->RetailImage.Get() &&
		Vitals->RetailImage->GetBrush().GetResourceObject() == Side->GetTexture());
	const FAcRetailWindowLimits Limits = Side->GetWindowLimits();
	TestTrue(TEXT("It resizes in width only, 360 to 3000"), Limits.MinWidth.Get(0) == 360 &&
		Limits.MaxWidth.Get(0) == 3000 && Limits.MinHeight.Get(0) == 26 && Limits.MaxHeight.Get(0) == 26);
	// The three meters in a row, 150 x 16 each, their labels over them: the stacked window's ids.
	const uint32 Labels[] = {0x100000EBu, 0x100000EDu, 0x100000EFu};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Meters); ++Index)
	{
		const FIntRect Expected(5 + 150 * Index, 5, 155 + 150 * Index, 21);
		FIntRect Meter;
		FIntRect Label;
		TestTrue(FString::Printf(TEXT("Meter 0x%08X stands at (%d, 5), 150 x 16"), Meters[Index], Expected.Min.X),
			Side->FindElementRect(Meters[Index], Meter) && Meter == Expected);
		TestTrue(FString::Printf(TEXT("Label 0x%08X over it"), Labels[Index]),
			Side->FindElementRect(Labels[Index], Label) && Label == Expected);
	}
	// Half the health fills the meter's left half: its right end shows the track until the health is full.
	const auto Pixel = [&Side](int32 X, int32 Y)
	{
		const AcCore::FUiCanvas& Canvas = Side->GetCanvas();
		return Canvas.Pixels[static_cast<size_t>(Y) * Canvas.Width + X];
	};
	const uint32 HalfLeft = Pixel(5 + 20, 13);
	const uint32 HalfRight = Pixel(5 + 135, 13);
	FAcUiVitals Full = Half;
	Full.HealthCurrent = 2;
	Vitals->ApplyVitals(Full);
	TestEqual(TEXT("The filled half stays as it was"), Pixel(5 + 20, 13), HalfLeft);
	TestNotEqual(TEXT("The empty half fills"), Pixel(5 + 135, 13), HalfRight);
	const std::vector<uint32> SideNumbers = Side->GetCanvas().Pixels;
	Side->SetState(0x100006D4u, 0x10000006u);
	Side->GetBrush();
	TestTrue(TEXT("The side-by-side layout starts with numbers after stacked was changed"),
		Side->GetCanvas().Pixels == SideNumbers);
	const std::vector<uint32> SideGlyphs = CheckGlyphs(*Side);

	// Off again: back to the stacked window.
	Vitals->UpdateOriginalViewLayout(&Layout, Retail, false);
	TestEqual(TEXT("Option off again: the stacked window"), Vitals->GetRetailElementId(), AcRetailUiWindow::StackedVitals);
	TestEqual(TEXT("160 x 58 again"), FVector2D(Vitals->RetailWindow ? Vitals->RetailWindow->GetBrush().ImageSize
		: FVector2D::ZeroVector), FVector2D(160.0, 58.0));
	Vitals->ApplyVitals(Half);
	const FAcRetailWindow* ReopenedStacked = static_cast<const FAcRetailWindow*>(Vitals->RetailWindow.Get());
	if (TestNotNull(TEXT("The stacked layout reopens"), ReopenedStacked))
	{
		TestTrue(TEXT("The stacked window remembers its glyphs"), ReopenedStacked->GetCanvas().Pixels == StackedGlyphs);
	}
	Vitals->UpdateOriginalViewLayout(&Layout, Retail, true);
	Vitals->ApplyVitals(Full);
	const FAcRetailWindow* ReopenedSide = static_cast<const FAcRetailWindow*>(Vitals->RetailWindow.Get());
	if (TestNotNull(TEXT("The side-by-side layout reopens"), ReopenedSide))
	{
		TestTrue(TEXT("The side-by-side window remembers its glyphs"), ReopenedSide->GetCanvas().Pixels == SideGlyphs);
	}
	Vitals->UpdateOriginalViewLayout(nullptr, nullptr);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewGameplayWindowsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.GameplayWindows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewGameplayWindowsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the gameplay layout's placements are not checked"));
		return true;
	}
	// Where the 2015 client puts its windows at 1024 x 768 with nothing saved (re/wire/ui-layout-state.md).
	const TArray<FAcOriginalViewWindowPlacement> Windows = Retail->FindGameplayWindows(FIntPoint(1024, 768));
	TestEqual(TEXT("All of the gameplay layout's windows"), Windows.Num(), 16);
	const auto Expect = [&](uint32 ElementId, const FIntRect& Box, uint32 WindowId)
	{
		const FAcOriginalViewWindowPlacement* Found = Windows.FindByPredicate(
			[ElementId](const FAcOriginalViewWindowPlacement& Window) { return Window.ElementId == ElementId; });
		if (TestNotNull(FString::Printf(TEXT("Window 0x%08X is placed"), ElementId), Found))
		{
			TestEqual(FString::Printf(TEXT("Window 0x%08X box"), ElementId), Found->Box, Box);
			TestEqual(FString::Printf(TEXT("Window 0x%08X id"), ElementId), Found->WindowId, WindowId);
		}
	};
	Expect(AcRetailUiWindow::Toolbar, FIntRect(714, 668, 1024, 768), 0x0A);
	Expect(AcRetailUiWindow::Radar, FIntRect(904, 0, 1024, 140), 0x0E);
	Expect(AcRetailUiWindow::MainChat, FIntRect(0, 668, 410, 768), 0x08);
	Expect(AcRetailUiWindow::StackedVitals, FIntRect(432, 0, 592, 58), 0x0B);
	Expect(AcRetailUiWindow::Panels, FIntRect(714, 296, 1024, 668), 0x09);
	const FAcOriginalViewWindowPlacement* ChatPlacement = Windows.FindByPredicate(
		[](const FAcOriginalViewWindowPlacement& Window) { return Window.ElementId == AcRetailUiWindow::MainChat; });
	const TSharedPtr<IAcOriginalViewRetailWindow> Chat =
		Retail->CreateRetailWindow(AcChatRetail::LayoutId, AcChatRetail::RootKey);
	if (TestTrue(TEXT("Both the gameplay and hosted chat windows exist"), ChatPlacement && Chat))
	{
		const FAcRetailWindowLimits Hosted = Chat->GetWindowLimits();
		const FAcRetailWindowLimits& Placed = ChatPlacement->Limits;
		TestTrue(TEXT("Chat placement uses the same size limits as its hosted root"),
			Placed.MinWidth == Hosted.MinWidth && Placed.MaxWidth == Hosted.MaxWidth &&
			Placed.MinHeight == Hosted.MinHeight && Placed.MaxHeight == Hosted.MaxHeight);
		TestTrue(TEXT("The chat's limits are present in the gameplay layout"),
			Placed.MinWidth == 300 && Placed.MaxWidth == 2000 && Placed.MinHeight == 100 && Placed.MaxHeight == 2000);
	}
	// #6692: they come in the drawing order, bottom first: the 3D view (Z 9999), the main chat (Z 600), then the rest
	// by read order, the combat panel under the toolbar and the toolbar under the panels window.
	const auto Rank = [&Windows](uint32 ElementId)
	{
		return Windows.IndexOfByPredicate(
			[ElementId](const FAcOriginalViewWindowPlacement& Window) { return Window.ElementId == ElementId; });
	};
	TestEqual(TEXT("The 3D view is drawn first"), Rank(AcRetailUiWindow::SmartBox), 0);
	TestEqual(TEXT("The main chat next"), Rank(AcRetailUiWindow::MainChat), 1);
	TestTrue(TEXT("The combat panel under the toolbar under the panels window"),
		Rank(AcRetailUiWindow::CombatPanel) < Rank(AcRetailUiWindow::Toolbar) &&
		Rank(AcRetailUiWindow::Toolbar) < Rank(AcRetailUiWindow::Panels));
	// A wider screen moves the right-anchored windows with it.
	const TArray<FAcOriginalViewWindowPlacement> Wide = Retail->FindGameplayWindows(FIntPoint(1920, 1080));
	const FAcOriginalViewWindowPlacement* Radar = Wide.FindByPredicate(
		[](const FAcOriginalViewWindowPlacement& Window) { return Window.ElementId == AcRetailUiWindow::Radar; });
	TestTrue(TEXT("The radar keeps to the right edge"), Radar && Radar->Box == FIntRect(1800, 0, 1920, 140));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewSmartBoxFrameTest,
	"Mattekar.UI.OriginalView.RetailUiHost.SmartBoxFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewSmartBoxFrameTest::RunTest(const FString&)
{
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the SmartBox frame is not checked"));
		return true;
	}
	const FIntPoint Screen(1024, 768);
	const FIntPoint SavedSize(1200, 900);
	AcCore::FPlayerDescriptionGameplayOptions Options;
	AcCore::SetUiWindowSize(Options, 0x10u, SavedSize.X, SavedSize.Y);
	FAcRetailUiLayout::FSource Source;
	Source.bHasDescription = true;
	Source.Saved = &Options;
	FAcRetailUiLayout Layout;
	Layout.Update(Source, Screen, Retail->FindGameplayWindows(Screen), FString());
	const FIntRect Box = Layout.GetSmartBoxFrameBox();
	TestEqual(TEXT("A saved frame larger than the screen is fitted to it (#7145)"), Box, FIntRect(FIntPoint::ZeroValue, Screen));
	const FIntRect Crop(FIntPoint::ZeroValue, Screen);
	const TSharedPtr<IAcOriginalViewRetailWindow> Frame = Retail->CreateSmartBoxFrame(Box.Size(), Crop);
	if (!TestTrue(TEXT("The SmartBox frame builds"), Frame.IsValid()))
	{
		return false;
	}
	const FSlateBrush& Brush = Frame->GetBrush();
	const FVector2D RasterSize = Brush.ImageSize;
	TestEqual(TEXT("The raster is restricted to the viewport"), RasterSize, FVector2D(Screen));
	const AcCore::FUiCanvas& Canvas = static_cast<const FAcRetailWindow&>(*Frame).GetCanvas();
	if (!TestEqual(TEXT("The raster has the requested pixel area"), Canvas.Pixels.size(),
		static_cast<size_t>(Screen.X) * Screen.Y))
	{
		return false;
	}
	const auto IsPainted = [&Canvas](int32 X, int32 Y)
	{
		return (Canvas.Pixels[static_cast<size_t>(Y) * Canvas.Width + X] & 0xFF000000u) != 0;
	};
	TestTrue(TEXT("The top stripe and left stripe draw"), IsPainted(100, 1) && IsPainted(1, 100));
	TestTrue(TEXT("The right and bottom stripes draw"), IsPainted(Screen.X - 2, 100) && IsPainted(100, Screen.Y - 2));
	TestFalse(TEXT("The interior stays clear"), IsPainted(100, 100));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailDialogTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Dialogs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailDialogTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the dialog templates are not checked"));
		return true;
	}
	// The question template (re/wire/ui-dialogs.md): a 400 x 95 box at the centre of its 800 x 600 root.
	const TSharedPtr<IAcOriginalViewRetailWindow> Question =
		Retail->CreateRetailWindow(AcCore::UiDialogLayoutId, AcCore::UiConfirmationDialogRoot);
	if (!TestTrue(TEXT("The confirmation dialog builds"), Question.IsValid()))
	{
		return false;
	}
	TestTrue(TEXT("A short question sets"), Question->SetDialogText(TEXT("Do you accept?")));
	FIntRect Box;
	TestTrue(TEXT("The box is found"), Question->FindElementRect(AcCore::UiDialogBox, Box));
	TestEqual(TEXT("A short question keeps the box at the centre"), Box, FIntRect(200, 253, 600, 348));
	FIntRect Yes;
	FIntRect No;
	TestTrue(TEXT("Yes and No are found"), Question->FindElementRect(AcCore::UiDialogYes, Yes) &&
		Question->FindElementRect(AcCore::UiDialogNo, No));
	TestTrue(TEXT("Yes stands left of No in the box"), Box.Contains(Yes.Min) && Yes.Max.X <= No.Min.X);

	// A long question wraps: the box grows taller, stays 400 wide and keeps its centre; the buttons keep to its bottom.
	FString Long;
	for (int32 Sentence = 0; Sentence < 6; ++Sentence)
	{
		Long += TEXT("This question is long enough to wrap onto several lines of the dialog. ");
	}
	TestTrue(TEXT("A long question sets"), Question->SetDialogText(Long));
	FIntRect Grown;
	Question->FindElementRect(AcCore::UiDialogBox, Grown);
	TestTrue(TEXT("The box grows for a long question"), Grown.Height() > Box.Height());
	TestEqual(TEXT("The box keeps its width and horizontal centre"), FIntPoint(Grown.Min.X, Grown.Max.X),
		FIntPoint(200, 600));
	TestTrue(TEXT("The box keeps its vertical centre"), FMath::Abs((Grown.Min.Y + Grown.Max.Y) / 2 - 300) <= 1);
	Question->FindElementRect(AcCore::UiDialogYes, Yes);
	TestEqual(TEXT("Yes keeps to the box's bottom"), Grown.Max.Y - Yes.Max.Y, Box.Max.Y - No.Max.Y);

	// The message template: one OK button.
	const TSharedPtr<IAcOriginalViewRetailWindow> Message =
		Retail->CreateRetailWindow(AcCore::UiDialogLayoutId, AcCore::UiMessageDialogRoot);
	FIntRect Ok;
	TestTrue(TEXT("The message dialog builds with its OK button"), Message.IsValid() &&
		Message->SetDialogText(TEXT("Welcome.")) && Message->FindElementRect(AcCore::UiDialogOk, Ok));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailWindowControlsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.WindowControls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailWindowControlsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the windows' bars are not checked"));
		return true;
	}
	// The main chat (re/wire/ui-layout-state.md, "Window controls"): its top side drags it, every other edge and corner
	// resizes it, and the UI lock swaps the bars for the locked frame.
	const TSharedPtr<IAcOriginalViewRetailWindow> Chat = Retail->CreateRetailWindow(0x2100006Fu, 0x10000600u);
	if (!TestTrue(TEXT("The main chat builds"), Chat.IsValid()))
	{
		return false;
	}
	TMap<uint32, uint32> Edges;
	for (const FAcRetailWindowBar& Bar : Chat->GetWindowBars())
	{
		Edges.Add(Bar.ElementId, Bar.Edge);
	}
	const TMap<uint32, uint32> Expected = {{0x1000069Cu, 0u}, {0x1000069Bu, 1u}, {0x1000069Du, 3u}, {0x100006A2u, 4u},
		{0x100006A1u, 5u}, {0x100006A0u, 6u}, {0x1000069Fu, 7u}, {0x1000069Eu, 8u}};
	TestTrue(TEXT("The chat's bars and the edges each moves"), Edges.OrderIndependentCompareEqual(Expected));
	FIntRect Rect;
	TestTrue(TEXT("Unlocked, the drag bar shows"), Chat->FindElementRect(0x1000069Cu, Rect));
	TestEqual(TEXT("The drag bar runs along the top"), Rect, FIntRect(5, 0, 405, 5));
	TestFalse(TEXT("Unlocked, the locked frame hides"), Chat->FindElementRect(0x10000694u, Rect));
	Chat->SetWindowLocked(true);
	TestFalse(TEXT("Locked, the drag bar hides"), Chat->FindElementRect(0x1000069Cu, Rect));
	TestTrue(TEXT("Locked, the frame shows in its place"), Chat->FindElementRect(0x10000694u, Rect) &&
		Rect == FIntRect(5, 0, 405, 5));
	Chat->SetWindowLocked(false);
	TestTrue(TEXT("Unlocked again, the drag bar shows"), Chat->FindElementRect(0x1000069Cu, Rect));

	// The panels window's frame (its own layout, without the pages its owners draw): its sides drag it, its bottom and
	// top corners resize it, and its page stands in the container inside the frame.
	const TSharedPtr<IAcOriginalViewRetailWindow> Panels =
		Retail->CreateRetailWindowFrame(AcRetailUiWindow::PanelsLayout, AcRetailUiWindow::PanelsKey);
	if (TestTrue(TEXT("The panels window's frame builds"), Panels.IsValid()))
	{
		// Its layout hides the window until it opens.
		Panels->SetVisible(AcRetailUiWindow::PanelsKey, true);
		TMap<uint32, uint32> PanelsEdges;
		for (const FAcRetailWindowBar& Bar : Panels->GetWindowBars())
		{
			PanelsEdges.Add(Bar.ElementId, Bar.Edge);
		}
		const TMap<uint32, uint32> PanelsExpected = {{0x1000065Bu, 2u}, {0x1000065Cu, 0u}, {0x1000065Du, 2u},
			{0x1000065Eu, 0u}, {0x1000065Fu, 6u}, {0x10000660u, 6u}, {0x10000661u, 6u}, {0x10000662u, 0u}};
		TestTrue(TEXT("The panels window's bars"), PanelsEdges.OrderIndependentCompareEqual(PanelsExpected));
		// #7028: where the top drag bar ends the top-right corner begins, and that pixel resizes, as stock's does.
		const TArray<FAcRetailWindowBar> PanelsBars = Panels->GetWindowBars();
		const FAcRetailWindowBar* TopBar = PanelsBars.FindByPredicate([](const FAcRetailWindowBar& Bar)
		{
			return Bar.ElementId == 0x1000065Cu;
		});
		if (TestNotNull(TEXT("The panels window's top drag bar"), TopBar))
		{
			const int32 Seam = AcFindRetailWindowBarAt(PanelsBars, FIntPoint(TopBar->Box.Max.X, TopBar->Box.Min.Y + 2));
			TestTrue(TEXT("The pixel past the drag bar is the top-right corner's"),
				PanelsBars.IsValidIndex(Seam) && PanelsBars[Seam].ElementId == 0x1000065Du);
			const int32 Last = AcFindRetailWindowBarAt(PanelsBars, FIntPoint(TopBar->Box.Max.X - 1, TopBar->Box.Min.Y + 2));
			TestTrue(TEXT("The drag bar's last pixel is its own"),
				PanelsBars.IsValidIndex(Last) && PanelsBars[Last].ElementId == 0x1000065Cu);
		}
		FIntRect Container;
		TestTrue(TEXT("The page container stands inside the frame"),
			Panels->FindElementRect(AcRetailUiWindow::PanelsPageContainer, Container) &&
			Container == FIntRect(5, 5, 305, 367));
		const FAcRetailWindowLimits Limits = Panels->GetWindowLimits();
		TestTrue(TEXT("The panels window keeps its width and grows to 1000 tall"),
			Limits.MinWidth == 310 && Limits.MaxWidth == 310 && Limits.MinHeight == 372 && Limits.MaxHeight == 1000);
	}

	// The radar's one drag bar is its move handle.
	const TSharedPtr<IAcOriginalViewRetailWindow> Radar = Retail->CreateRetailWindow(0x21000074u, 0x100006D3u);
	const TArray<FAcRetailWindowBar> RadarBars = Radar ? Radar->GetWindowBars() : TArray<FAcRetailWindowBar>();
	TestTrue(TEXT("The radar is dragged by its move handle"),
		RadarBars.Num() == 1 && RadarBars[0].ElementId == 0x100006A3u && RadarBars[0].Edge == 0u);
	return true;
}

#endif
