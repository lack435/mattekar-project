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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailToolbarTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Toolbar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailToolbarTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the toolbar is not checked"));
		return true;
	}
	// The floating toolbar (re/wire/ui-toolbar.md): its 18 shortcut lists in slot order, two rows of nine inside the
	// 5-pixel frame, and its frame's bars (its top and sides drag it, its bottom resizes it).
	const TSharedPtr<IAcOriginalViewRetailWindow> Toolbar =
		Retail->CreateRetailWindow(AcToolbarRetail::LayoutId, AcToolbarRetail::RootKey);
	if (!TestTrue(TEXT("The toolbar builds"), Toolbar.IsValid()))
	{
		return false;
	}
	FIntRect Rect;
	for (int32 Slot = 0; Slot < 9; ++Slot)
	{
		TestTrue(FString::Printf(TEXT("Shortcut %d stands in row 1"), Slot),
			Toolbar->FindElementRect(AcToolbarRetail::ShortcutLists[Slot], Rect) &&
			Rect.Min == FIntPoint(5 + 6 + 32 * Slot, 5 + 58));
	}
	// The second row shows once the window is resized taller (at 100 the frame's bottom covers it).
	Toolbar->ResizeRoot(FIntPoint(310, 132));
	TestTrue(TEXT("Resized taller, shortcut 10 stands in row 2"),
		Toolbar->FindElementRect(AcToolbarRetail::ShortcutLists[9], Rect) && Rect.Min == FIntPoint(5 + 6, 5 + 90));
	int32 DragBars = 0;
	int32 BottomBars = 0;
	for (const FAcRetailWindowBar& Bar : Toolbar->GetWindowBars())
	{
		DragBars += Bar.Edge == 0u ? 1 : 0;
		BottomBars += Bar.Edge == 6u ? 1 : 0;
	}
	TestTrue(TEXT("The toolbar drags by five bars and resizes by its three bottom ones"), DragBars == 5 && BottomBars == 3);
	const FAcRetailWindowLimits Limits = Toolbar->GetWindowLimits();
	TestTrue(TEXT("Its height runs from 100 to 132"), Limits.MinHeight == 100 && Limits.MaxHeight == 132);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailEnvPanelTest,
	"Mattekar.UI.OriginalView.RetailUiHost.EnvPanel.Layout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailEnvPanelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the environment panel is not checked"));
		return true;
	}
	// The floating environment panel (re/wire/ui-env-panel.md) with its loot page: the page's lists in its 5-pixel
	// frame, the item list a strip that scrolls across by its scrollbar, and the frame's bars.
	const TSharedPtr<IAcOriginalViewRetailWindow> Panel =
		Retail->CreateRetailWindow(AcEnvPanelRetail::LayoutId, AcEnvPanelRetail::RootKey);
	if (!TestTrue(TEXT("The environment panel builds"), Panel.IsValid()))
	{
		return false;
	}
	Panel->SetVisible(AcEnvPanelRetail::RootKey, true);
	for (const uint32 Page : AcEnvPanelRetail::Pages)
	{
		Panel->SetVisible(Page, Page == AcEnvPanelRetail::ExternalContainerPage);
	}
	FIntRect Top;
	FIntRect Items;
	TestTrue(TEXT("The container's own slot stands at the page's top left"),
		Panel->FindElementRect(AcEnvPanelRetail::TopContainerList, Top) && Top.Min == FIntPoint(5 + 5, 5 + 5));
	if (!TestTrue(TEXT("The item list stands under it"), Panel->FindElementRect(AcEnvPanelRetail::ItemList, Items) &&
		Items.Min.Y > Top.Max.Y))
	{
		return false;
	}
	TArray<FAcOriginalViewItemSlot> Slots;
	Slots.SetNum(30);
	Panel->SetItemList(AcEnvPanelRetail::ItemList, Slots);
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	const FIntPoint First = Items.Min + FIntPoint(1, 1);
	TestTrue(TEXT("Its first slot is where the list starts"),
		Panel->FindItemSlotAt(First, ListId, Index) && ListId == AcEnvPanelRetail::ItemList && Index == 0);
	// Thirty 32-pixel slots overflow the strip: its scrollbar's far arrow steps it a slot across.
	FIntRect Bar;
	if (TestTrue(TEXT("The strip's scrollbar shows"), Panel->FindElementRect(AcEnvPanelRetail::ItemListScrollbar, Bar) &&
		Bar.Width() > 0))
	{
		Panel->MovePointer(FIntPoint(Bar.Max.X - 2, Bar.Min.Y + Bar.Height() / 2));
		Panel->PressPointer(0.0);
		Panel->ReleasePointer();
		TestTrue(TEXT("Stepped across, the slot at the list's start is the second"),
			Panel->FindItemSlotAt(First, ListId, Index) && Index == 1);
	}
	int32 DragBars = 0;
	int32 ResizeBars = 0;
	for (const FAcRetailWindowBar& WindowBar : Panel->GetWindowBars())
	{
		DragBars += WindowBar.Edge == 0u ? 1 : 0;
		ResizeBars += WindowBar.Edge != 0u ? 1 : 0;
	}
	TestTrue(TEXT("The panel drags by its top and bottom and resizes by its six side bars"), DragBars == 2 && ResizeBars == 6);
	const FAcRetailWindowLimits Limits = Panel->GetWindowLimits();
	TestTrue(TEXT("Its width runs from 410 to 1000 at a fixed height of 120"), Limits.MinWidth == 410 &&
		Limits.MaxWidth == 1000 && Limits.MinHeight == 120 && Limits.MaxHeight == 120);

	// An empty strip that counts its own places fills its view; resized wider, it fills the wider view.
	const TSharedPtr<IAcOriginalViewRetailWindow> Chest =
		Retail->CreateRetailWindow(AcEnvPanelRetail::LayoutId, AcEnvPanelRetail::RootKey);
	Chest->SetVisible(AcEnvPanelRetail::RootKey, true);
	for (const uint32 Page : AcEnvPanelRetail::Pages)
	{
		Chest->SetVisible(Page, Page == AcEnvPanelRetail::ExternalContainerPage);
	}
	Chest->SetItemList(AcEnvPanelRetail::ItemList, {});
	FIntRect Strip;
	if (TestTrue(TEXT("The empty strip stands"), Chest->FindElementRect(AcEnvPanelRetail::ItemList, Strip)))
	{
		const FIntPoint LastPlace(Strip.Max.X - 20, Strip.Min.Y + 1);
		TestTrue(TEXT("Its view is filled with places"), Chest->FindItemSlotAt(LastPlace, ListId, Index) && Index > 0);
		Chest->ResizeRoot(FIntPoint(800, 120));
		FIntRect Wider;
		TestTrue(TEXT("Resized wider, the strip widens and its new width is filled with places too"),
			Chest->FindElementRect(AcEnvPanelRetail::ItemList, Wider) && Wider.Width() > Strip.Width() &&
			Chest->FindItemSlotAt(FIntPoint(Wider.Max.X - 20, Wider.Min.Y + 1), ListId, Index) && Index > 0);
	}

	// The vendor page (re/wire/ui-vendor.md): its tabs, its goods strip under the type menu, and the type menu's pop-up
	// (its own layout) listing entries 18 pixels apart that are found where they draw.
	for (const uint32 Page : AcEnvPanelRetail::Pages)
	{
		Panel->SetVisible(Page, Page == AcEnvPanelRetail::VendorPage);
	}
	FIntRect Tab;
	FIntRect Menu;
	FIntRect Goods;
	TestTrue(TEXT("The vendor's tabs stand along its top, the type menu under them and the goods under the menu"),
		Panel->FindElementRect(AcVendorRetail::ItemsTab, Tab) && Panel->FindElementRect(AcVendorRetail::TypeMenu, Menu) &&
		Panel->FindElementRect(AcVendorRetail::GoodsList, Goods) && Menu.Min.Y >= Tab.Max.Y && Goods.Min.Y >= Menu.Max.Y);
	const TSharedPtr<IAcOriginalViewRetailWindow> Popup =
		Retail->CreateRetailWindow(AcVendorRetail::MenuLayout, AcVendorRetail::MenuPopupKey);
	if (TestTrue(TEXT("The type menu's pop-up builds"), Popup.IsValid()))
	{
		Popup->SetTextList(AcVendorRetail::MenuPopupList, AcVendorRetail::MenuLayout, AcVendorRetail::MenuPopupEntryKey,
			{TEXT("Armor"), TEXT("Food"), TEXT("Gems")}, 1);
		TestTrue(TEXT("Its second entry is found 18 pixels down"),
			Popup->FindItemSlotAt(FIntPoint(5, 18 + 5), ListId, Index) && ListId == AcVendorRetail::MenuPopupList && Index == 1);
	}

	// The trade page (re/wire/ui-trade.md): the partner's strip on the left half, yours on the right, each finding its
	// slots where they draw.
	for (const uint32 Page : AcEnvPanelRetail::Pages)
	{
		Panel->SetVisible(Page, Page == AcEnvPanelRetail::SecureTradePage);
	}
	FIntRect Partner;
	FIntRect Self;
	if (TestTrue(TEXT("The trade page's partner strip stands left of yours"),
		Panel->FindElementRect(AcTradeRetail::PartnerList, Partner) && Panel->FindElementRect(AcTradeRetail::SelfList, Self) &&
		Partner.Max.X <= Self.Min.X))
	{
		Panel->SetItemList(AcTradeRetail::SelfList, {FAcOriginalViewItemSlot()});
		TestTrue(TEXT("Your strip's first slot is where it starts"),
			Panel->FindItemSlotAt(Self.Min + FIntPoint(1, 1), ListId, Index) && ListId == AcTradeRetail::SelfList && Index == 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailToolbarUseTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ToolbarUse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailToolbarUseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcToolbarRetail::IsUseGhosted;
	constexpr uint32 Creature = 0x10u;
	TestFalse(TEXT("A vendor with remote use is enabled"), IsUseGhosted(Creature, 0x20u, 0u));
	TestTrue(TEXT("An inert creature is ghosted"), IsUseGhosted(Creature, 1u, 0u));
	TestTrue(TEXT("The cannot-use bit wins even with target and remote bits"), IsUseGhosted(Creature, 0x00040021u, 0u));
	TestFalse(TEXT("The wire default has its cannot-use bit clear"), IsUseGhosted(Creature, 0u, 0u));
	TestFalse(TEXT("A nonzero combat use enables the button"), IsUseGhosted(0u, 1u, 3u));
	TestFalse(TEXT("Armour can be equipped"), IsUseGhosted(0x2u, 1u, 0u));
	TestFalse(TEXT("Clothing can be equipped"), IsUseGhosted(0x4u, 1u, 0u));
	TestFalse(TEXT("Jewellery can be equipped"), IsUseGhosted(0x8u, 1u, 0u));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailToolbarSplitTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ToolbarSplit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailToolbarSplitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcToolbarRetail::SplitFromSlider;
	TestEqual(TEXT("The far left splits off 1"), SplitFromSlider(0.0f, 20), 1);
	TestEqual(TEXT("The far right carries the whole stack"), SplitFromSlider(1.0f, 20), 20);
	TestEqual(TEXT("Halfway is one more than half"), SplitFromSlider(0.5f, 20), 11);
	TestEqual(TEXT("A share below one is still 1"), SplitFromSlider(0.04f, 20), 1);
	TestEqual(TEXT("A position past the track is clamped"), SplitFromSlider(1.5f, 20), 20);
	TestEqual(TEXT("A large stack does not overflow"), SplitFromSlider(1.0f, 50000), 50000);
	// The entry box's text, read as wcstoul reads it, within [1, stack].
	using AcToolbarRetail::SplitFromText;
	TestEqual(TEXT("Typed digits are the split"), SplitFromText(TEXT("7"), 20), 7);
	TestEqual(TEXT("An empty box is 1"), SplitFromText(TEXT(""), 20), 1);
	TestEqual(TEXT("0 is 1"), SplitFromText(TEXT("000"), 20), 1);
	TestEqual(TEXT("Above the stack is the stack"), SplitFromText(TEXT("250"), 20), 20);
	TestEqual(TEXT("Only the leading digits count"), SplitFromText(TEXT("12x9"), 20), 12);
	TestEqual(TEXT("Past 32 bits it saturates, then clamps"), SplitFromText(TEXT("99999999999999999999"), 50000), 50000);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailCombatPanelTest,
	"Mattekar.UI.OriginalView.RetailUiHost.CombatPanel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailCombatPanelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the combat panel is not checked"));
		return true;
	}
	namespace Combat = AcCombatPanelRetail;
	// The floating combat panel (re/wire/ui-combat-panel.md) on its spellcasting page: the tabs along its top, the open
	// tab's favorites in the first bank's list, and the Cast button right of the list.
	const TSharedPtr<IAcOriginalViewRetailWindow> Panel = Retail->CreateRetailWindow(Combat::LayoutId, Combat::RootKey);
	if (!TestTrue(TEXT("The combat panel builds"), Panel.IsValid()))
	{
		return false;
	}
	Panel->SetVisible(Combat::RootKey, true);
	Panel->SetVisible(Combat::CombatPage, false);
	Panel->SetVisible(Combat::SpellPage, true);
	for (int32 Bank = 0; Bank < UE_ARRAY_COUNT(Combat::Banks); ++Bank)
	{
		Panel->SetVisible(Combat::Banks[Bank], Bank == 0);
	}
	FIntRect FirstTab;
	FIntRect SecondTab;
	FIntRect List;
	FIntRect Cast;
	TestTrue(TEXT("Tab I stands at the page's top left, tab II beside it"),
		Panel->FindElementRect(Combat::Tabs[0], FirstTab) && Panel->FindElementRect(Combat::Tabs[1], SecondTab) &&
		FirstTab.Min == FIntPoint(5, 5) && SecondTab.Min.X == FirstTab.Max.X);
	if (!TestTrue(TEXT("The spell list stands under the tabs, the Cast button right of it"),
		Panel->FindElementRect(Combat::SpellList, List) && Panel->FindElementRect(Combat::CastButton, Cast) &&
		List.Min.Y >= FirstTab.Max.Y && Cast.Min.X >= List.Max.X))
	{
		return false;
	}
	TArray<FAcOriginalViewItemSlot> Slots;
	Slots.SetNum(3);
	Panel->SetItemList(Combat::SpellList, Slots);
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	TestTrue(TEXT("The second favorite is found a slot along the list"),
		Panel->FindItemSlotAt(List.Min + FIntPoint(32 + 1, 1), ListId, Index) && ListId == Combat::SpellList && Index == 1);
	Slots.SetNum(40);
	Panel->SetItemList(Combat::SpellList, Slots);
	const FIntPoint ListRight(List.Max.X - 2, List.Min.Y + 1);
	TestTrue(TEXT("The last favorite starts outside the scroll view"),
		Panel->FindItemSlotAt(ListRight, ListId, Index) && Index < Slots.Num() - 1);
	Panel->RevealItemListRow(Combat::SpellList, Slots.Num() - 1);
	TestTrue(TEXT("Revealing the last favorite scrolls the horizontal list"),
		Panel->FindItemSlotAt(ListRight, ListId, Index) && ListId == Combat::SpellList && Index == Slots.Num() - 1);
	Panel->MovePointer(Cast.Min + FIntPoint(2, 2));
	TestEqual(TEXT("The Cast button takes a press"), Panel->PressPointer(0.0), Combat::CastButton);
	Panel->ReleasePointer();

	// The combat page: its attack buttons take a press (the attack builds while one is held) and its slider stands.
	Panel->SetVisible(Combat::SpellPage, false);
	Panel->SetVisible(Combat::CombatPage, true);
	FIntRect High;
	FIntRect Slider;
	if (TestTrue(TEXT("The attack buttons and the power slider stand"), Panel->FindElementRect(Combat::HighAttack, High) &&
		Panel->FindElementRect(Combat::PowerSlider, Slider) && Slider.Width() > 0 && High.Min.X >= Slider.Max.X))
	{
		Panel->MovePointer(High.Min + FIntPoint(2, 2));
		TestEqual(TEXT("High takes a press"), Panel->PressPointer(0.0), Combat::HighAttack);
		Panel->ReleasePointer();
	}
	for (const uint32 Checkbox : {Combat::RepeatAttacks, Combat::AutoTarget, Combat::KeepTargetInView})
	{
		FIntRect Box;
		if (TestTrue(TEXT("Each installed checkbox has its own box"), Panel->FindElementRect(Checkbox, Box)))
		{
			Panel->MovePointer(Box.Min + FIntPoint(2, 2));
			TestEqual(TEXT("Click reaches the correct checkbox despite its repeated dot template"),
				Panel->PressPointer(0.0), Checkbox);
			TestEqual(TEXT("A release over that checkbox clicks it"), Panel->ReleasePointer(), Checkbox);
		}
	}
	FIntRect RepeatAttacks;
	if (Panel->FindElementRect(Combat::RepeatAttacks, RepeatAttacks))
	{
		const FString Help = Retail->FormatRetailText(Combat::OptionStringTable, "ID_PlayerOption_AutoRepeatAttack_Help", {});
		Panel->SetElementTooltip(Combat::RepeatAttacks, Help);
		Panel->MovePointer(RepeatAttacks.Min + FIntPoint(2, 2));
		FAcRetailTooltip Tooltip;
		TestTrue(TEXT("The checkbox publishes its installed help in the authored template"), !Help.IsEmpty() &&
			Panel->FindPointerTooltip(Tooltip) && Tooltip.OwnerElementId == Combat::RepeatAttacks &&
			Tooltip.Text == Help && Tooltip.TemplateElementId == 0x10000397u);
	}
	const FAcRetailWindowLimits Limits = Panel->GetWindowLimits();
	TestTrue(TEXT("Its width runs from 410 and its height from 70 to 90"), Limits.MinWidth == 410 &&
		Limits.MinHeight == 70 && Limits.MaxHeight == 90);

	// The power bar: its meter inside its 5-pixel frame.
	const TSharedPtr<IAcOriginalViewRetailWindow> PowerBar =
		Retail->CreateRetailWindow(Combat::PowerBarLayoutId, Combat::PowerBarRootKey);
	if (!TestTrue(TEXT("The power bar builds"), PowerBar.IsValid()))
	{
		return false;
	}
	PowerBar->SetVisible(Combat::PowerBarRootKey, true);
	FIntRect Meter;
	TestTrue(TEXT("The power bar's meter stands inside its frame"),
		PowerBar->FindElementRect(Combat::PowerBarMeter, Meter) && Meter.Min == FIntPoint(5, 5));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailSpellbookTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Spellbook",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailSpellbookTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the spellbook is not checked"));
		return true;
	}
	namespace Spellbook = AcSpellbookRetail;
	// The spellbook page (re/wire/ui-spellbook.md): its two tabs over the page, the spell list of 32-pixel rows under
	// them, the filter check boxes under the list, and the Delete button.
	const TSharedPtr<IAcOriginalViewRetailWindow> Page = Retail->CreateRetailWindow(Spellbook::LayoutId, Spellbook::RootKey);
	if (!TestTrue(TEXT("The spellbook page builds"), Page.IsValid()))
	{
		return false;
	}
	Page->SetVisible(Spellbook::RootKey, true);
	Page->SetVisible(Spellbook::SpellbookPage, true);
	Page->SetVisible(Spellbook::ComponentsPage, false);
	FIntRect Tab;
	FIntRect List;
	FIntRect Delete;
	FIntRect Creature;
	TestTrue(TEXT("The Spellbook tab stands at the top left"), Page->FindElementRect(Spellbook::SpellbookTab, Tab) &&
		Tab.Min == FIntPoint(0, 0));
	if (!TestTrue(TEXT("The list stands under the tabs, the filters and Delete under the list"),
		Page->FindElementRect(Spellbook::SpellList, List) && Page->FindElementRect(Spellbook::DeleteButton, Delete) &&
		Page->FindElementRect(Spellbook::Filters[0].ElementId, Creature) && List.Min.Y >= Tab.Max.Y &&
		Creature.Min.Y >= List.Max.Y && Delete.Min.Y >= List.Max.Y))
	{
		return false;
	}
	TArray<FAcOriginalViewItemSlot> Slots;
	Slots.SetNum(3);
	Slots[1].Name = TEXT("Heal Self I");
	Page->SetItemList(Spellbook::SpellList, Slots);
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	TestTrue(TEXT("The second spell's row is one row down"),
		Page->FindItemSlotAt(List.Min + FIntPoint(100, 32 + 4), ListId, Index) && ListId == Spellbook::SpellList && Index == 1);
	Page->MovePointer(Delete.Min + FIntPoint(4, 4));
	TestEqual(TEXT("Delete takes a press"), Page->PressPointer(0.0), Spellbook::DeleteButton);
	Page->ReleasePointer();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailToolbarDisplacementTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ToolbarDisplacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailToolbarDisplacementTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// GetFirstEmptyShortcutToTheRightOf (re/wire/ui-toolbar.md, "Shortcuts"): right of the drop slot first, then from
	// slot 0 up to and including it.
	TArray<bool> Empty;
	Empty.Init(false, 18);
	const auto Find = [&Empty](int32 Slot)
	{
		return AcToolbarRetail::FindFirstEmptyToTheRight(Slot, Empty.Num(), [&Empty](int32 Index) { return Empty[Index]; });
	};
	TestEqual(TEXT("A full bar has no room"), Find(4), static_cast<int32>(INDEX_NONE));
	Empty[2] = true;
	Empty[9] = true;
	TestEqual(TEXT("The first empty slot right of the drop"), Find(4), 9);
	TestEqual(TEXT("Past the last slot it wraps to the start"), Find(12), 2);
	Empty[9] = false;
	Empty[2] = false;
	Empty[4] = true;
	TestEqual(TEXT("The wrap reaches the drop slot itself"), Find(4), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailTooltipsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Tooltips",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailTooltipsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the toolbar's tooltips are not checked"));
		return true;
	}
	// #5403 (re/wire/ui-tooltips.md): a shortcut holding a stack shows "N <plural>", a single item its name, each in the
	// template its slot names; the template builds from the same art and fits the text.
	const TSharedPtr<IAcOriginalViewRetailWindow> Toolbar =
		Retail->CreateRetailWindow(AcToolbarRetail::LayoutId, AcToolbarRetail::RootKey);
	if (!TestTrue(TEXT("The toolbar builds"), Toolbar.IsValid()))
	{
		return false;
	}
	FAcUiInventoryItem Pyreals;
	Pyreals.Iid = 0x80000401;
	Pyreals.Name = TEXT("Pyreal");
	Pyreals.StackSize = 5;
	FAcUiInventoryItem Axe;
	Axe.Iid = 0x80000402;
	Axe.Name = TEXT("Axe");
	Axe.StackSize = 1;
	FAcOriginalViewItemSlot Stack = AcInventoryRetail::MakeItemSlot(Pyreals, 0, TEXT("Pyreals"));
	Stack.ShortcutNumber = 0;
	FAcOriginalViewItemSlot Single = AcInventoryRetail::MakeItemSlot(Axe, 0);
	Single.ShortcutNumber = 1;
	Toolbar->SetItemList(AcToolbarRetail::ShortcutLists[0], {Stack});
	Toolbar->SetItemList(AcToolbarRetail::ShortcutLists[1], {Single});
	const auto TooltipOver = [&Toolbar](uint32 ElementId, FAcRetailTooltip& OutTooltip)
	{
		FIntRect Rect;
		if (!Toolbar->FindElementRect(ElementId, Rect))
		{
			return false;
		}
		Toolbar->MovePointer(Rect.Min + FIntPoint(4, 4));
		return Toolbar->FindPointerTooltip(OutTooltip);
	};
	FAcRetailTooltip Tooltip;
	if (TestTrue(TEXT("The first shortcut has a tooltip"), TooltipOver(AcToolbarRetail::ShortcutLists[0], Tooltip)))
	{
		TestEqual(TEXT("A stack shows its count and plural"), Tooltip.Text, FString(TEXT("5 Pyreals")));
		const TSharedPtr<IAcOriginalViewRetailWindow> Template =
			Toolbar->CreateTooltipWindow(Tooltip.TemplateLayoutId, Tooltip.TemplateElementId);
		TestTrue(FString::Printf(TEXT("Its template (0x%08X in 0x%08X) builds and fits the text"), Tooltip.TemplateElementId,
			Tooltip.TemplateLayoutId), Template.IsValid() && Template->SetTooltipText(0u, Tooltip.Text) &&
			Template->GetBrush().ImageSize.X > 0.0);
	}
	TestTrue(TEXT("The second shortcut shows its item's name"),
		TooltipOver(AcToolbarRetail::ShortcutLists[1], Tooltip) && Tooltip.Text == TEXT("Axe"));
	// A layout's own tooltip text (StringInfo 0x49, a string-table row): the Inventory's Slots toggle names itself, in the
	// tooltip template it names (another root of the tooltip layout, whose text element its root names by 0x4A).
	const TSharedPtr<IAcOriginalViewRetailWindow> Inventory =
		Retail->CreateRetailWindow(AcInventoryRetail::LayoutId, AcInventoryRetail::RootKey);
	FIntRect Slots;
	if (TestTrue(TEXT("The Inventory builds with its Slots toggle"), Inventory.IsValid() &&
		Inventory->FindElementRect(AcInventoryRetail::SlotsButton, Slots)))
	{
		Inventory->MovePointer(Slots.Min + FIntPoint(2, 2));
		const bool bFound = Inventory->FindPointerTooltip(Tooltip);
		AddInfo(FString::Printf(TEXT("The Slots toggle's tooltip: \"%s\" template 0x%08X in 0x%08X"), *Tooltip.Text,
			Tooltip.TemplateElementId, Tooltip.TemplateLayoutId));
		TestTrue(TEXT("The Slots toggle shows its layout's text"), bFound && !Tooltip.Text.IsEmpty() &&
			Tooltip.OwnerElementId == AcInventoryRetail::SlotsButton && Tooltip.TemplateLayoutId == AcCore::UiTooltipLayoutId);
		const TSharedPtr<IAcOriginalViewRetailWindow> Template = bFound
			? Inventory->CreateTooltipWindow(Tooltip.TemplateLayoutId, Tooltip.TemplateElementId) : nullptr;
		TestTrue(TEXT("in its template, which fits the text"), Template.IsValid() &&
			Template->SetTooltipText(0u, Tooltip.Text) && Template->GetBrush().ImageSize.X > 0.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailItemCooldownsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ItemCooldowns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailItemCooldownsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// #5403 (re/wire/ui-item-cooldowns.md): the stage is truncated remaining / duration x 10 + 1 while the item's group runs.
	FAcItemCooldownsState Cooldowns;
	Cooldowns.bValid = true;
	Cooldowns.Cooldowns.Add({3u, 10.0f, 4.5f});
	Cooldowns.Cooldowns.Add({4u, 10.0f, 10.0f});
	Cooldowns.Cooldowns.Add({5u, 10.0f, 0.2f});
	TestEqual(TEXT("Not running: none"), AcInventoryRetail::GetCooldownStage(Cooldowns, 7), 0);
	TestEqual(TEXT("No group: none"), AcInventoryRetail::GetCooldownStage(Cooldowns, 0), 0);
	TestEqual(TEXT("45% left: the 50% overlay"), AcInventoryRetail::GetCooldownStage(Cooldowns, 3), 5);
	TestEqual(TEXT("Just started: past the 100% overlay's stage"), AcInventoryRetail::GetCooldownStage(Cooldowns, 4), 11);
	TestEqual(TEXT("2% left: the 10% overlay"), AcInventoryRetail::GetCooldownStage(Cooldowns, 5), 1);

	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the slots' cooldown overlays are not checked"));
		return true;
	}
	// The real slot templates carry the overlays (0x1000054F to 0x10000558) and the structure bar they need: a cooling
	// item shows its stage's overlay in a toolbar shortcut and the Inventory's grid; an item not cooling shows none.
	constexpr uint32 FirstOverlay = 0x1000054F;
	const auto ShownOverlay = [](IAcOriginalViewRetailWindow& Window)
	{
		int32 Shown = 0;
		for (uint32 Index = 0; Index < 10; ++Index)
		{
			FIntRect Rect;
			if (Window.FindElementRect(FirstOverlay + Index, Rect))
			{
				Shown = Shown == 0 ? static_cast<int32>(Index) + 1 : -1;
			}
		}
		return Shown;
	};
	FAcUiInventoryItem Kit;
	Kit.Iid = 0x80000403;
	Kit.Name = TEXT("Handy Healing Kit");
	Kit.StackSize = 1;
	Kit.ItemType = 0x80;
	Kit.CooldownId = 3;
	FAcUiInventoryItem Axe;
	Axe.Iid = 0x80000402;
	Axe.Name = TEXT("Axe");
	Axe.ItemType = 0x1;
	for (const TTuple<uint32, uint32, uint32>& Window : {
		MakeTuple(AcToolbarRetail::LayoutId, AcToolbarRetail::RootKey, AcToolbarRetail::ShortcutLists[0]),
		MakeTuple(AcInventoryRetail::LayoutId, AcInventoryRetail::RootKey, AcInventoryRetail::GridList)})
	{
		const TSharedPtr<IAcOriginalViewRetailWindow> Built = Retail->CreateRetailWindow(Window.Get<0>(), Window.Get<1>());
		if (!TestTrue(FString::Printf(TEXT("Window 0x%08X builds"), Window.Get<0>()), Built.IsValid()))
		{
			continue;
		}
		Built->SetItemList(Window.Get<2>(), {AcInventoryRetail::MakeItemSlot(Axe, 0, FString(), &Cooldowns)});
		TestEqual(FString::Printf(TEXT("0x%08X: an item not cooling shows no overlay"), Window.Get<0>()),
			ShownOverlay(*Built), 0);
		Built->SetItemList(Window.Get<2>(), {AcInventoryRetail::MakeItemSlot(Kit, 0, FString(), &Cooldowns)});
		TestEqual(FString::Printf(TEXT("0x%08X: a cooling item shows its stage's overlay"), Window.Get<0>()),
			ShownOverlay(*Built), 5);
	}
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailExaminationTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ExaminationWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailExaminationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the examination window is not checked"));
		return true;
	}
	namespace Exam = AcExaminationRetail;
	// The gameplay layout places the floating examination window (re/wire/ui-examination.md), hidden until an examine.
	const TArray<FAcOriginalViewWindowPlacement> Windows = Retail->FindGameplayWindows(FIntPoint(800, 600));
	const FAcOriginalViewWindowPlacement* Placed = Windows.FindByPredicate(
		[](const FAcOriginalViewWindowPlacement& Window) { return Window.ElementId == AcRetailUiWindow::Examination; });
	TestTrue(TEXT("The gameplay layout places the examination window, window id 7, hidden"), Placed &&
		Placed->Box == FIntRect(180, 128, 490, 528) && Placed->WindowId == 0x07u && !Placed->bShown);

	const TSharedPtr<IAcOriginalViewRetailWindow> Window = Retail->CreateRetailWindow(Exam::LayoutId, Exam::RootKey);
	if (!TestTrue(TEXT("The examination window builds"), Window.IsValid()))
	{
		return false;
	}
	Window->SetVisible(Exam::RootKey, true);
	Window->SetVisible(Exam::ItemPage, true);
	Window->SetVisible(Exam::CreaturePage, false);
	Window->SetVisible(Exam::SpellPage, false);
	FIntRect Name;
	FIntRect Page;
	FIntRect Text;
	FIntRect Inscription;
	FIntRect Signature;
	FIntRect Paper;
	FIntRect Close;
	TestTrue(TEXT("The name stands over the item page"), Window->FindElementRect(Exam::DisplayedName, Name) &&
		Window->FindElementRect(Exam::ItemPage, Page) && Name.Max.Y <= Page.Min.Y);
	TestTrue(TEXT("The item page holds its text, then the inscription and its signature on the paper"),
		Window->FindElementRect(Exam::ItemText, Text) && Window->FindElementRect(Exam::InscriptionText, Inscription) &&
		Window->FindElementRect(Exam::InscriptionSignature, Signature) &&
		Window->FindElementRect(Exam::InscriptionPaper, Paper) && Text.Min.Y >= Page.Min.Y && Text.Max.Y <= Paper.Min.Y &&
		Inscription.Min.Y >= Paper.Min.Y && Signature.Min.Y >= Inscription.Max.Y);
	if (TestTrue(TEXT("The close button stands in the title row"), Window->FindElementRect(Exam::CloseButton, Close) &&
		Close.Min.Y < Page.Min.Y))
	{
		Window->MovePointer(Close.Min + FIntPoint(2, 2));
		TestEqual(TEXT("The close button takes a press"), Window->PressPointer(0.0), Exam::CloseButton);
		Window->ReleasePointer();
	}
	// The text takes the examine lines as a document.
	Window->SetText(Exam::DisplayedName, TEXT("Long Sword"));
	Window->SetTextDocument(Exam::ItemText, {TEXT("Value: 1,234"), TEXT("Burden: 250"), FString(), TEXT("Skill: Sword")});
	Window->ScrollLogToOffset(Exam::ItemText, 0);
	const FAcRetailWindowLimits Limits = Window->GetWindowLimits();
	TestTrue(TEXT("It is at least 310 x 400"), Limits.MinWidth == 310 && Limits.MinHeight == 400);

	// The creature page (BasicCreatureExamineUI) in the item page's place, with the creature's header.
	Window->SetVisible(Exam::ItemPage, false);
	Window->SetVisible(Exam::CreaturePage, true);
	Window->SetVisible(Exam::CreatureHeader, true);
	Window->SetVisible(Exam::CharacterHeader, false);
	FIntRect CreaturePage;
	FIntRect Level;
	FIntRect CreatureType;
	FIntRect Attributes;
	FIntRect MiscInfo;
	FIntRect Allegiance;
	FIntRect CharacterHeader;
	TestTrue(TEXT("The creature page takes the item page's place"), !Window->FindElementRect(Exam::ItemPage, Page) &&
		Window->FindElementRect(Exam::CreaturePage, CreaturePage) && CreaturePage.Min.Y >= Name.Max.Y);
	TestTrue(TEXT("It holds the level, the creature's type, the attributes over the misc list, and the allegiance"),
		Window->FindElementRect(Exam::LevelValue, Level) && Window->FindElementRect(Exam::CreatureType, CreatureType) &&
		Window->FindElementRect(Exam::AttributeList, Attributes) && Window->FindElementRect(Exam::MiscInfoList, MiscInfo) &&
		Window->FindElementRect(Exam::AllegianceText, Allegiance) && Attributes.Min.Y >= CreatureType.Max.Y &&
		MiscInfo.Min.Y >= Allegiance.Max.Y);
	TestFalse(TEXT("The character's header is hidden"), Window->FindElementRect(Exam::CharacterHeader, CharacterHeader));
	// The two lists take their rows from the window's own templates: a label and a value each.
	const auto Row = [](uint32 TemplateKey, const TCHAR* Label, const TCHAR* Value)
	{
		FAcRetailListRow Made;
		Made.TemplateKey = TemplateKey;
		Made.Fields.Add({Exam::RowLabel, FString(Label), {}, {}});
		Made.Fields.Add({Exam::RowValue, FString(Value), {}, {}});
		return Made;
	};
	Window->SetLayoutList(Exam::AttributeList, Exam::LayoutId, {Row(Exam::AttributeRow, TEXT("Strength"), TEXT("70")),
		Row(Exam::AttributeRow, TEXT("Health"), TEXT("21/42 (50 %)"))}, INDEX_NONE);
	Window->SetLayoutList(Exam::MiscInfoList, Exam::LayoutId, {Row(Exam::MiscInfoRow, TEXT(""), TEXT("")),
		Row(Exam::MiscInfoRow, TEXT("Head/Chest/Groin"), TEXT("AL: 0/100/100"))}, INDEX_NONE);
	FIntRect Label;
	FIntRect Value;
	TestTrue(TEXT("An attribute row has its label and value side by side"),
		Window->FindListRowFieldRect(Exam::AttributeList, 1, Exam::RowLabel, Label) &&
		Window->FindListRowFieldRect(Exam::AttributeList, 1, Exam::RowValue, Value) && Label.Min.Y == Value.Min.Y &&
		Label.Min.Y > Attributes.Min.Y);
	TestTrue(TEXT("A misc row has its label left of its value"),
		Window->FindListRowFieldRect(Exam::MiscInfoList, 1, Exam::RowLabel, Label) &&
		Window->FindListRowFieldRect(Exam::MiscInfoList, 1, Exam::RowValue, Value) && Label.Max.X <= Value.Min.X);

	// The character page: the same field with the character's header (heritage, profession, PK status).
	Window->SetVisible(Exam::CreatureHeader, false);
	Window->SetVisible(Exam::CharacterHeader, true);
	FIntRect Heritage;
	FIntRect Profession;
	FIntRect PlayerKiller;
	TestTrue(TEXT("The character's header gives heritage, profession and PK status, one under another"),
		Window->FindElementRect(Exam::HeritageText, Heritage) && Window->FindElementRect(Exam::ProfessionText, Profession) &&
		Window->FindElementRect(Exam::PlayerKillerText, PlayerKiller) && Heritage.Max.Y <= Profession.Min.Y &&
		Profession.Max.Y <= PlayerKiller.Min.Y);
	TestFalse(TEXT("The creature's header is hidden"), Window->FindElementRect(Exam::CreatureType, CreatureType));

	// The spell page (SpellExamineUI): the school and the icon over the mana, duration and range, then the text, and the
	// formula's icons in a one-row list, moved and widened to hold them; a row's overlay shows only where it is ghosted.
	Window->SetVisible(Exam::CreaturePage, false);
	Window->SetVisible(Exam::SpellPage, true);
	FIntRect School;
	FIntRect SpellIcon;
	FIntRect Mana;
	FIntRect Duration;
	FIntRect Range;
	FIntRect SpellText;
	TestTrue(TEXT("The spell page holds the school and the icon over the mana, duration and range, then the text"),
		Window->FindElementRect(Exam::SchoolText, School) && Window->FindElementRect(Exam::SpellIcon, SpellIcon) &&
		Window->FindElementRect(Exam::ManaText, Mana) && Window->FindElementRect(Exam::DurationText, Duration) &&
		Window->FindElementRect(Exam::RangeText, Range) && Window->FindElementRect(Exam::SpellText, SpellText) &&
		School.Max.Y <= Mana.Min.Y && SpellIcon.Max.Y <= Mana.Min.Y && Mana.Min.Y == Duration.Min.Y &&
		Mana.Max.Y <= Range.Min.Y && Range.Max.Y <= SpellText.Min.Y);
	Window->MoveElementTo(Exam::FormulaList, FIntPoint(Exam::FormulaListX - Exam::FormulaIconSize, Exam::FormulaListY));
	Window->ResizeElement(Exam::FormulaList, FIntPoint(3 * Exam::FormulaIconSize, Exam::FormulaIconSize));
	TArray<FAcRetailListRow> Formula;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		FAcRetailListRow& Made = Formula.AddDefaulted_GetRef();
		Made.TemplateKey = Exam::FormulaRow;
		FAcRetailListField& Ghost = Made.Fields.AddDefaulted_GetRef();
		Ghost.ElementId = Exam::FormulaGhost;
		Ghost.bVisible = Index == 1;
	}
	Window->SetLayoutList(Exam::FormulaList, Exam::LayoutId, Formula, INDEX_NONE);
	FIntRect List;
	if (TestTrue(TEXT("The formula list is three icons wide, under the text"), Window->FindElementRect(Exam::FormulaList, List) &&
		List.Width() == 3 * Exam::FormulaIconSize && List.Min.Y >= SpellText.Max.Y))
	{
		for (int32 Index = 0; Index < 3; ++Index)
		{
			FIntRect Icon;
			FIntRect Ghost;
			TestTrue(FString::Printf(TEXT("Formula icon %d stands in its own place, an icon wide"), Index),
				Window->FindListRowFieldRect(Exam::FormulaList, Index, Exam::FormulaRow, Icon) &&
				Icon.Min.X == List.Min.X + Index * Exam::FormulaIconSize && Icon.Width() == Exam::FormulaIconSize &&
				Icon.Height() == Exam::FormulaIconSize);
			TestEqual(FString::Printf(TEXT("Formula icon %d's overlay shows only where it is ghosted"), Index),
				Window->FindListRowFieldRect(Exam::FormulaList, Index, Exam::FormulaGhost, Ghost), Index == 1);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewRetailIndicatorsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.IndicatorsWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewRetailIndicatorsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedRef<const IAcOriginalViewUiAppearance> Retail = IAcOriginalViewUiAppearance::GetRetail();
	if (&Retail.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the indicators window is not checked"));
		return true;
	}
	namespace Indicators = AcIndicatorsRetail;
	// The gameplay layout places the floating indicators (re/wire/ui-indicators.md): window id 12, shown, 150 x 30.
	const TArray<FAcOriginalViewWindowPlacement> Windows = Retail->FindGameplayWindows(FIntPoint(800, 600));
	const FAcOriginalViewWindowPlacement* Placed = Windows.FindByPredicate(
		[](const FAcOriginalViewWindowPlacement& Window) { return Window.ElementId == AcRetailUiWindow::Indicators; });
	TestTrue(TEXT("The gameplay layout places the indicators, window id 12, shown"), Placed &&
		Placed->Box == FIntRect(0, 0, 150, 30) && Placed->WindowId == 0x0Cu && Placed->bShown);

	const TSharedPtr<IAcOriginalViewRetailWindow> Window =
		Retail->CreateRetailWindow(Indicators::LayoutId, Indicators::RootKey);
	if (!TestTrue(TEXT("The indicators window builds"), Window.IsValid()))
	{
		return false;
	}
	Window->SetVisible(Indicators::RootKey, true);
	// The six indicators and the logoff button stand in a row, 20 x 20 each, from x 5.
	const uint32 Row[] = {Indicators::LinkStatus, Indicators::PositiveEffects, Indicators::NegativeEffects,
		Indicators::Vitae, Indicators::Burden, Indicators::MiniGame, Indicators::LogoffButton};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Row); ++Index)
	{
		FIntRect Rect;
		const int32 Left = 5 + 20 * Index;
		TestTrue(FString::Printf(TEXT("Element 0x%08X stands at (%d, 5), 20 x 20"), Row[Index], Left),
			Window->FindElementRect(Row[Index], Rect) && Rect == FIntRect(Left, 5, Left + 20, 25));
	}
	Window->SetState(Indicators::Burden, Indicators::EncumberedState);
	Window->SetState(Indicators::LinkStatus, Indicators::LinkFailingState);
	TestTrue(TEXT("The window draws with its indicators set"), Window->GetBrush().ImageSize.X > 0.0);
	for (const uint32 Button : Row)
	{
		FIntRect Rect;
		if (Window->FindElementRect(Button, Rect))
		{
			Window->SetGhosted(Button, false);
			Window->MovePointer(Rect.Min + FIntPoint(2, 2));
			TestEqual(TEXT("Each enabled small-bar button takes a press"), Window->PressPointer(0.0), Button);
			TestEqual(TEXT("and clicks on release"), Window->ReleasePointer(), Button);
			Window->SetGhosted(Button, true);
			Window->MovePointer(Rect.Min + FIntPoint(2, 2));
			Window->PressPointer(1.0);
			TestEqual(TEXT("A ghosted small-bar button sends no click"), Window->ReleasePointer(), 0u);
		}
	}
	TestFalse(TEXT("Unlocked, it has its drag bars"), Window->GetWindowBars().IsEmpty());
	// The logoff button's question is the client string table's EndCharacterSession confirmation.
	TestTrue(TEXT("The logoff question asks to leave the game world"),
		Retail->FormatRetailText(Indicators::ClientStringTable, Indicators::LogoffQuestionRow, {})
			.StartsWith(TEXT("This will exit your character from the game world.")));
	return true;
}

#endif
