#include "AcRetailWindowSurface.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiHostWidget.h"
#include "Brushes/SlateNoResource.h"
#include "Input/Events.h"
#include "Input/HittestGrid.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Rendering/DrawElements.h"
#include "Styling/WidgetStyle.h"
#include "Types/PaintArgs.h"
#include "UObject/Package.h"
#include "Widgets/SVirtualWindow.h"

// A window with one button that takes every press: the click is the button's when its release comes.
class FAcPressOnlyRetailWindow final : public IAcOriginalViewRetailWindow
{
public:
	void SetMeterValue(uint32 ElementId, float Value) override {}
	void SetText(uint32 ElementId, const FString& Text) override {}
	void SetState(uint32 ElementId, uint32 State) override {}
	void SetVisible(uint32 ElementId, bool bVisible) override {}
	bool FindElementRect(uint32 ElementId, FIntRect& OutRect) const override
	{
		if (ElementId != Button)
		{
			return false;
		}
		OutRect = FIntRect(0, 0, 50, 10);
		return true;
	}
	uint32 PressPointer(double Now) override
	{
		bPressed = true;
		return Button;
	}
	uint32 ReleasePointer() override
	{
		const bool bWasPressed = bPressed;
		bPressed = false;
		return bWasPressed ? Button : 0u;
	}
	const FSlateBrush& GetBrush() override { return Brush; }

	static constexpr uint32 Button = 0x10000057u;

private:
	FSlateNoResource Brush;
	bool bPressed = false;
};

static FPointerEvent AcLeftPointer(bool bHeld, const FVector2D& Screen = FVector2D(4.0, 4.0))
{
	TSet<FKey> Pressed;
	if (bHeld)
	{
		Pressed.Add(EKeys::LeftMouseButton);
	}
	return FPointerEvent(0, Screen, Screen, Pressed, EKeys::LeftMouseButton, 0.0f,
		FModifierKeysState());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailWindowSurfaceRepeatPressTest,
	"Mattekar.UI.OriginalView.RetailUiHost.FixedPositionRepeatPress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailWindowSurfaceRepeatPressTest::RunTest(const FString&)
{
	UAcRetailWindowSurface* Surface = NewObject<UAcRetailWindowSurface>();
	Surface->Initialize();
	const TSharedRef<SWidget> Slate = Surface->TakeWidget();
	Surface->Bind(MakeShared<FAcPressOnlyRetailWindow>());
	TArray<uint32> Clicks;
	Surface->OnButtonClicked = [&Clicks](uint32 ElementId) { Clicks.Add(ElementId); };

	const FGeometry Geometry;
	const FPointerEvent Down = AcLeftPointer(true);
	const FPointerEvent Up = AcLeftPointer(false);
	Slate->OnMouseButtonDown(Geometry, Down);
	Slate->OnMouseButtonUp(Geometry, Up);
	// Windows sends the second down event of a fast pair to Slate as a double-click.
	const FReply Repeat = Slate->OnMouseButtonDoubleClick(Geometry, Down);
	TestTrue(TEXT("The second press acquires capture at the same pointer position"), Repeat.GetMouseCaptor() == Slate);
	Slate->OnMouseButtonUp(Geometry, Up);
	TestEqual(TEXT("Both releases click the same button without a mouse move"), Clicks,
		TArray<uint32>{FAcPressOnlyRetailWindow::Button, FAcPressOnlyRetailWindow::Button});

	Surface->OnDoubleClicked = [](const FIntPoint&) { return true; };
	const FReply Dedicated = Slate->OnMouseButtonDoubleClick(Geometry, Down);
	TestTrue(TEXT("A dedicated double-click consumes the press without ordinary button capture"),
		Dedicated.IsEventHandled() && !Dedicated.GetMouseCaptor());
	Slate->OnMouseButtonUp(Geometry, Up);
	TestEqual(TEXT("The dedicated gesture does not cause an ordinary click on release"), Clicks.Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailWindowSurfaceRebindTest,
	"Mattekar.UI.OriginalView.RetailUiHost.SurfaceKeepsPressAcrossRebind",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailWindowSurfaceRebindTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcRetailWindowSurface* Surface = NewObject<UAcRetailWindowSurface>(GetTransientPackage());
	Surface->Initialize();
	const TSharedRef<SWidget> Slate = Surface->TakeWidget();
	TArray<FString> Heard;
	Surface->OnButtonPressed = [&Heard](uint32 ElementId) { Heard.Add(FString::Printf(TEXT("press %x"), ElementId)); };
	Surface->OnButtonReleased = [&Heard](uint32 ElementId) { Heard.Add(FString::Printf(TEXT("release %x"), ElementId)); };
	Surface->OnButtonClicked = [&Heard](uint32 ElementId) { Heard.Add(FString::Printf(TEXT("click %x"), ElementId)); };
	const TSharedPtr<IAcOriginalViewRetailWindow> Window = MakeShared<FAcPressOnlyRetailWindow>();
	const FGeometry Geometry;

	// The owners bind their window every frame: a press held across frames still clicks and releases.
	Surface->Bind(Window);
	Slate->OnMouseButtonDown(Geometry, AcLeftPointer(true));
	Surface->Bind(Window);
	Slate->OnMouseButtonUp(Geometry, AcLeftPointer(false));
	TestEqual(TEXT("A press held across a rebind of the same window clicks and releases"), Heard,
		TArray<FString>{TEXT("press 10000057"), TEXT("release 10000057"), TEXT("click 10000057")});

	// Taking the window away mid-press lets the button go (a held attack must not stay held).
	Heard.Reset();
	Slate->OnMouseButtonDown(Geometry, AcLeftPointer(true));
	Surface->Bind(nullptr);
	Slate->OnMouseButtonUp(Geometry, AcLeftPointer(false));
	TestEqual(TEXT("Unbinding mid-press releases the button once and clicks nothing"), Heard,
		TArray<FString>{TEXT("press 10000057"), TEXT("release 10000057")});
	return true;
}

// A window of two 10-pixel item slots side by side in list 0x500.
class FAcTwoSlotRetailWindow final : public IAcOriginalViewRetailWindow
{
public:
	void SetMeterValue(uint32 ElementId, float Value) override {}
	void SetText(uint32 ElementId, const FString& Text) override {}
	void SetState(uint32 ElementId, uint32 State) override {}
	void SetVisible(uint32 ElementId, bool bVisible) override {}
	bool FindItemSlotAt(const FIntPoint& Pixel, uint32& OutListId, int32& OutIndex) const override
	{
		if (Pixel.X < 0 || Pixel.X >= 20 || Pixel.Y < 0 || Pixel.Y >= 10)
		{
			return false;
		}
		OutListId = 0x500u;
		OutIndex = Pixel.X / 10;
		return true;
	}
	const FSlateBrush& GetBrush() override { return Brush; }

private:
	FSlateNoResource Brush;
};

static FPointerEvent AcPointerAt(const FVector2D& Screen)
{
	return FPointerEvent(0, Screen, Screen, TSet<FKey>(), EKeys::Invalid, 0.0f, FModifierKeysState());
}

// #5403: the owner hears which item slot the pointer is over as it changes (a hovered stack's plural is asked for its
// tooltip), and that it is over none once the pointer leaves.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailWindowSurfaceSlotHoverTest,
	"Mattekar.UI.OriginalView.RetailUiHost.SurfaceSlotHover",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailWindowSurfaceSlotHoverTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcRetailWindowSurface* Surface = NewObject<UAcRetailWindowSurface>(GetTransientPackage());
	Surface->Initialize();
	const TSharedRef<SWidget> Slate = Surface->TakeWidget();
	TArray<FString> Heard;
	Surface->OnSlotHovered = [&Heard](uint32 ListId, int32 Index) { Heard.Add(FString::Printf(TEXT("%x %d"), ListId, Index)); };
	Surface->Bind(MakeShared<FAcTwoSlotRetailWindow>());
	const FGeometry Geometry;
	Slate->OnMouseMove(Geometry, AcPointerAt(FVector2D(4.0, 4.0)));
	Slate->OnMouseMove(Geometry, AcPointerAt(FVector2D(5.0, 4.0)));
	Slate->OnMouseMove(Geometry, AcPointerAt(FVector2D(14.0, 4.0)));
	Slate->OnMouseMove(Geometry, AcPointerAt(FVector2D(30.0, 4.0)));
	Slate->OnMouseMove(Geometry, AcPointerAt(FVector2D(4.0, 4.0)));
	Slate->OnMouseLeave(AcPointerAt(FVector2D(40.0, 4.0)));
	TestEqual(TEXT("Each change of the slot under the pointer is heard once, and its leaving"), Heard,
		TArray<FString>{TEXT("500 0"), TEXT("500 1"), TEXT("0 -1"), TEXT("500 0"), TEXT("0 -1")});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailWindowSurfaceTransformedPointerTest,
	"Mattekar.UI.OriginalView.RetailUiHost.SurfaceTransformedPointer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailWindowSurfaceTransformedPointerTest::RunTest(const FString&)
{
	UAcRetailWindowSurface* Surface = NewObject<UAcRetailWindowSurface>(GetTransientPackage());
	Surface->Initialize();
	const TSharedRef<SWidget> Slate = Surface->TakeWidget();
	Surface->Bind(MakeShared<FAcTwoSlotRetailWindow>());
	int32 HoveredSlot = INDEX_NONE;
	Surface->OnSlotHovered = [&HoveredSlot](uint32, int32 Index) { HoveredSlot = Index; };
	const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(20.0, 10.0),
		FSlateLayoutTransform(2.0f, FVector2D(100.0, 50.0)));
	// A scaled and translated surface receives the second slot at this screen point.
	// No cached widget geometry was populated: the event's transform is authoritative.
	Slate->OnMouseMove(Geometry, AcPointerAt(FVector2D(128.0, 58.0)));
	TestEqual(TEXT("the pointer uses the event transform"), HoveredSlot, 1);
	return true;
}

// #6646: a window Width x 10 whose elements take the pointer left of TakesBelowX, where a press presses its one button.
class FAcPassRetailWindow final : public IAcOriginalViewRetailWindow
{
public:
	FAcPassRetailWindow(int32 Width, int32 InTakesBelowX)
		: Brush(FVector2D(Width, 10.0)), TakesBelowX(InTakesBelowX)
	{
	}
	void SetMeterValue(uint32 ElementId, float Value) override {}
	void SetText(uint32 ElementId, const FString& Text) override {}
	void SetState(uint32 ElementId, uint32 State) override {}
	void SetVisible(uint32 ElementId, bool bVisible) override {}
	bool TakesPointerAt(const FIntPoint& Pixel) const override { return Pixel.X < TakesBelowX; }
	void MovePointer(const FIntPoint& Pixel) override { Pointer = Pixel; }
	uint32 PressPointer(double Now) override
	{
		bPressed = TakesPointerAt(Pointer);
		return bPressed ? Button : 0u;
	}
	uint32 ReleasePointer() override
	{
		const bool bWasPressed = bPressed;
		bPressed = false;
		return bWasPressed ? Button : 0u;
	}
	const FSlateBrush& GetBrush() override { return Brush; }

	static constexpr uint32 Button = 0x10000057u;

private:
	FSlateNoResource Brush;
	int32 TakesBelowX = 0;
	FIntPoint Pointer{0, 0};
	bool bPressed = false;
};

// Lays out and paints the host once in a window of Size standing at Desktop, so its widgets have the desktop geometry a
// press is tested against (a window away from the desktop's corner tells it from the window-relative paint geometry).
static TSharedRef<SVirtualWindow> AcPaintRetailHost(UAcRetailUiHostWidget& Host, const FVector2D& Size,
	const FVector2D& Desktop)
{
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(Size);
	Window->SetContent(Host.TakeWidget());
	Window->SlatePrepass(1.0f);
	FHittestGrid Grid;
	Grid.SetHittestArea(FVector2D::ZeroVector, Size);
	FSlateWindowElementList Elements(Window);
	const FPaintArgs Args(nullptr, Grid, Desktop, FApp::GetCurrentTime(), FApp::GetDeltaTime());
	Window->Paint(Args, FGeometry::MakeRoot(Size, FSlateLayoutTransform()), FSlateRect(FVector2D::ZeroVector, Size),
		Elements, 0, FWidgetStyle(), true);
	return Window;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailWindowSurfaceOverlapTest,
	"Mattekar.UI.OriginalView.RetailUiHost.PressPassesToWindowBeneath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailWindowSurfaceOverlapTest::RunTest(const FString&)
{
	UAcRetailUiHostWidget* Host = NewObject<UAcRetailUiHostWidget>(GetTransientPackage());
	UAcRetailWindowSurface* Toolbar = NewObject<UAcRetailWindowSurface>(GetTransientPackage());
	UAcRetailWindowSurface* Page = NewObject<UAcRetailWindowSurface>(GetTransientPackage());
	Host->Initialize();
	Toolbar->Initialize();
	Page->Initialize();
	// The toolbar (32 wide) takes the pointer everywhere; the page over it (40 wide) only left of 20.
	Toolbar->Bind(MakeShared<FAcPassRetailWindow>(32, 32));
	Page->Bind(MakeShared<FAcPassRetailWindow>(40, 20));
	Host->Place(*Toolbar, FIntPoint(0, 0), true, 0);
	Host->Place(*Page, FIntPoint(0, 0), true, 1);
	const TSharedRef<SWidget> ToolbarWidget = Toolbar->TakeWidget();
	const TSharedRef<SWidget> PageWidget = Page->TakeWidget();
	Toolbar->Present();
	Page->Present();
	const FVector2D Desktop(300.0, 200.0);
	const TSharedRef<SVirtualWindow> Window = AcPaintRetailHost(*Host, FVector2D(64.0, 16.0), Desktop);
	const FGeometry ToolbarGeometry = Toolbar->GetTickSpaceGeometry();
	const FGeometry PageGeometry = Page->GetTickSpaceGeometry();
	if (!TestTrue(TEXT("both windows were laid out"), ToolbarGeometry.GetLocalSize().X > 0.0 &&
		PageGeometry.GetLocalSize().X > 0.0))
	{
		return false;
	}
	int32 PageClicks = 0;
	int32 ToolbarClicks = 0;
	int32 EditPresses = 0;
	bool bEditConsumesPress = false;
	bool bPageOwnerTakes = false;
	Page->OnButtonClicked = [&PageClicks](uint32) { ++PageClicks; };
	Page->OnPressed = [&bPageOwnerTakes](const FIntPoint&) { return bPageOwnerTakes; };
	Toolbar->OnButtonClicked = [&ToolbarClicks](uint32) { ++ToolbarClicks; };
	Toolbar->OnEditPressed = [&EditPresses, &bEditConsumesPress](const FIntPoint&)
	{
		++EditPresses;
		return bEditConsumesPress;
	};

	const FVector2D Own = Desktop + FVector2D(4.0, 4.0);
	const FReply OwnPress = PageWidget->OnMouseButtonDown(PageGeometry, AcLeftPointer(true, Own));
	TestTrue(TEXT("the page's own element takes its press"), OwnPress.GetMouseCaptor() == PageWidget);
	PageWidget->OnMouseButtonUp(PageGeometry, AcLeftPointer(false, Own));
	TestTrue(TEXT("and clicks there, with nothing passed beneath"), PageClicks == 1 && ToolbarClicks == 0 && EditPresses == 0);

	const FVector2D Open = Desktop + FVector2D(28.0, 4.0);
	const FReply Passed = PageWidget->OnMouseButtonDown(PageGeometry, AcLeftPointer(true, Open));
	TestTrue(TEXT("where nothing of the page takes the point, the toolbar beneath takes the press"),
		Passed.GetMouseCaptor() == ToolbarWidget);
	TestEqual(TEXT("the toolbar can finish an edit before the press"), EditPresses, 1);
	ToolbarWidget->OnMouseButtonUp(ToolbarGeometry, AcLeftPointer(false, Open));
	TestEqual(TEXT("the toolbar's button clicks on the release"), ToolbarClicks, 1);

	bEditConsumesPress = true;
	const FReply Edit = PageWidget->OnMouseButtonDown(PageGeometry, AcLeftPointer(true, Open));
	TestTrue(TEXT("a toolbar edit that takes the passed press presses no button"), Edit.IsEventHandled() && !Edit.GetMouseCaptor());
	bEditConsumesPress = false;

	bPageOwnerTakes = true;
	const FReply Owned = PageWidget->OnMouseButtonDown(PageGeometry, AcLeftPointer(true, Open));
	TestTrue(TEXT("a press the page's owner takes (a tab) stays with the page"),
		Owned.IsEventHandled() && !Owned.GetMouseCaptor() && EditPresses == 2);
	bPageOwnerTakes = false;

	// A right press follows the same rule: its owner first, then the window beneath.
	int32 PageRightPresses = 0;
	int32 ToolbarRightPresses = 0;
	bool bPageKeepsRight = true;
	Page->OnRightPressed = [&PageRightPresses, &bPageKeepsRight](const FIntPoint&)
	{
		++PageRightPresses;
		return bPageKeepsRight;
	};
	Toolbar->OnRightPressed = [&ToolbarRightPresses](const FIntPoint&)
	{
		++ToolbarRightPresses;
		return true;
	};
	const FPointerEvent Right(0, Open, Open, TSet<FKey>{EKeys::RightMouseButton}, EKeys::RightMouseButton, 0.0f,
		FModifierKeysState());
	PageWidget->OnMouseButtonDown(PageGeometry, Right);
	TestTrue(TEXT("a right press the page's owner takes stays with the page"),
		PageRightPresses == 1 && ToolbarRightPresses == 0);
	bPageKeepsRight = false;
	const FReply RightPassed = PageWidget->OnMouseButtonDown(PageGeometry, Right);
	TestTrue(TEXT("one it declines goes on to the toolbar beneath"),
		RightPassed.IsEventHandled() && PageRightPresses == 2 && ToolbarRightPresses == 1);

	const FReply Miss = PageWidget->OnMouseButtonDown(PageGeometry, AcLeftPointer(true, Desktop + FVector2D(36.0, 4.0)));
	TestTrue(TEXT("with nothing beneath, the page still keeps the press from the world"),
		Miss.IsEventHandled() && !Miss.GetMouseCaptor() && EditPresses == 2);
	TestEqual(TEXT("no press clicked again"), PageClicks + ToolbarClicks, 2);
	return true;
}

#endif
