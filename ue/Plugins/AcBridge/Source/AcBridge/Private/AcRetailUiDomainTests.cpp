#include "AcRetailUiDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcUiDialog.h"
#include "AcHudLayoutTestViewport.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailDialogSurface.h"
#include "AcRetailSocialDomain.h"
#include "AcRetailUiHostWidget.h"
#include "AcRetailWindowSurface.h"
#include "Kit/AcUiItemSlot.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/PanelWidget.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Slate/SceneViewport.h"
#include "Styling/SlateBrush.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Package.h"
#include "Widgets/SWidget.h"
#include "Widgets/SViewport.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiHostWindowsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Windows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiHostWindowsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcRetailUiDomain* Domain = NewObject<UAcRetailUiDomain>();
	UImage* Radar = NewObject<UImage>();
	UImage* RebuiltRadar = NewObject<UImage>();
	UImage* Vitals = NewObject<UImage>();
	Domain->HostWindow(AcRetailUiWindow::Radar, *Radar);
	Domain->HostWindow(AcRetailUiWindow::StackedVitals, *Vitals);
	TestTrue(TEXT("a hosted window is held"), Domain->IsHosted(*Radar) && Domain->IsHosted(*Vitals));
	// An owner rebuilt after a reconnect hosts a new surface for the same window: the old one goes.
	Domain->HostWindow(AcRetailUiWindow::Radar, *RebuiltRadar);
	TestFalse(TEXT("the replaced surface is let go"), Domain->IsHosted(*Radar));
	TestTrue(TEXT("the new surface is held"), Domain->IsHosted(*RebuiltRadar));
	// Losing the bridge tears the owners down without a tick: the host lets go of everything.
	Domain->OnBridgeLost();
	TestFalse(TEXT("bridge loss releases every surface"), Domain->IsHosted(*RebuiltRadar) || Domain->IsHosted(*Vitals));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiHostCleanFeedTest,
	"Mattekar.UI.OriginalView.RetailUiHost.CleanFeed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiHostCleanFeedTest::RunTest(const FString&)
{
	UAcRetailUiHostWidget* Host = NewObject<UAcRetailUiHostWidget>(GetTransientPackage());
	Host->Initialize();
	UImage* Radar = NewObject<UImage>();
	UImage* Chat = NewObject<UImage>();
	Host->Place(*Radar, FIntPoint(24, 32), true);
	Host->Place(*Chat, FIntPoint(64, 96), false);
	const TSharedRef<SWidget> SlateHost = Host->TakeWidget();
	const UWidget* RadarFrame = Radar->GetParent();
	const UWidget* ChatFrame = Chat->GetParent();
	if (!TestNotNull(TEXT("Shown window has a frame"), RadarFrame) ||
		!TestNotNull(TEXT("Hidden window has a frame"), ChatFrame))
	{
		return false;
	}
	TestTrue(TEXT("The host paints before clean feed"), SlateHost->GetVisibility().IsVisible());

	Host->SetCleanFeed(true);
	Host->Place(*Radar, FIntPoint(24, 32), true);
	TestFalse(TEXT("The Slate host is collapsed while owners still place windows"), SlateHost->GetVisibility().IsVisible());
	TestTrue(TEXT("Both windows stay on the host"), Host->Holds(*Radar) && Host->Holds(*Chat));
	TestTrue(TEXT("The shown window keeps its frame visibility"), RadarFrame->IsVisible());
	TestFalse(TEXT("The hidden window keeps its frame visibility"), ChatFrame->IsVisible());

	Host->SetCleanFeed(false);
	TestTrue(TEXT("The host paints again"), SlateHost->GetVisibility().IsVisible());
	TestTrue(TEXT("Both windows retain their original frames"),
		Radar->GetParent() == RadarFrame && Chat->GetParent() == ChatFrame);
	return true;
}

struct FAcRetailUiDomainTestAccess
{
	static bool HasRetailWindow(const UAcRetailUiDomain& Domain, uint32 ElementId)
	{
		return Domain.RetailWindows.Contains(ElementId);
	}

	static bool HasControls(const UAcRetailUiDomain& Domain, uint32 ElementId)
	{
		return Domain.Controls.Contains(ElementId);
	}

	static void AddControlsSlot(UAcRetailUiDomain& Domain, uint32 ElementId)
	{
		Domain.Controls.Add(ElementId, nullptr);
	}

	static void SetPanelHost(UAcRetailUiDomain& Domain, UAcRetailUiHostWidget& Host,
		const TSharedRef<IAcOriginalViewRetailWindow>& Shell)
	{
		Domain.Host = &Host;
		Domain.Defaults.Add({AcRetailUiWindow::Panels, 0, FIntRect(20, 20, 340, 420), false});
		Domain.Shells.Add(AcRetailUiWindow::Panels, Shell);
	}

	static UImage* FindPanelShellImage(const UAcRetailUiDomain& Domain)
	{
		return Domain.ShellImages.FindRef(AcRetailUiWindow::Panels);
	}

	static void SetHost(UAcRetailUiDomain& Domain, UAcRetailUiHostWidget& Host,
		TArray<FAcOriginalViewWindowPlacement> Defaults)
	{
		Domain.Host = &Host;
		Domain.Defaults = MoveTemp(Defaults);
	}
};

/** The Z order of the canvas slot a hosted window's frame stands in; INDEX_NONE when it has none. */
static int32 FindFrameZOrder(const UWidget& Window)
{
	const UWidget* Frame = Window.GetParent();
	const UCanvasPanelSlot* FrameSlot = Frame ? Cast<UCanvasPanelSlot>(Frame->Slot) : nullptr;
	return FrameSlot ? FrameSlot->GetZOrder() : INDEX_NONE;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiHostStackingTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Stacking",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiHostStackingTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Viewport;
	UAcRetailUiDomain* Domain = NewObject<UAcRetailUiDomain>();
	UAcRetailUiHostWidget* Host = CreateWidget<UAcRetailUiHostWidget>(Viewport.World,
		UAcRetailUiHostWidget::StaticClass());
	if (!TestNotNull(TEXT("the host exists"), Host))
	{
		return false;
	}
	// The gameplay layout's order, bottom first (re/wire/ui-layout-state.md "The windows"): the combat panel is drawn
	// before the toolbar.
	FAcRetailUiDomainTestAccess::SetHost(*Domain, *Host, {
		{AcRetailUiWindow::MainChat, 0x08, FIntRect(0, 668, 410, 768), true},
		{AcRetailUiWindow::CombatPanel, 0x0F, FIntRect(207, 512, 817, 602), false},
		{AcRetailUiWindow::Toolbar, 0x0A, FIntRect(714, 668, 1024, 768), true},
	});
	// #6692: the toolbar is hosted at login, the combat panel only when the player enters a combat stance, later.
	UImage* Toolbar = NewObject<UImage>();
	UImage* CombatPanel = NewObject<UImage>();
	UImage* Dialog = NewObject<UImage>();
	Domain->HostWindow(AcRetailUiWindow::Toolbar, *Toolbar);
	Domain->HostWindow(AcRetailUiWindow::CombatPanel, *CombatPanel);
	Domain->HostDialog(*Dialog, FIntPoint(200, 100));
	TestTrue(TEXT("the toolbar stands over the combat panel hosted after it"),
		FindFrameZOrder(*Toolbar) > FindFrameZOrder(*CombatPanel) && FindFrameZOrder(*CombatPanel) != INDEX_NONE);
	TestTrue(TEXT("a dialog stands over every window"), FindFrameZOrder(*Dialog) > FindFrameZOrder(*Toolbar));
	Domain->OnBridgeLost();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiHostRekeyTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Rekey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiHostRekeyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcRetailUiDomain* Domain = NewObject<UAcRetailUiDomain>();
	UImage* Vitals = NewObject<UImage>();
	Domain->HostWindow(AcRetailUiWindow::StackedVitals, *Vitals);
	FAcRetailUiDomainTestAccess::AddControlsSlot(*Domain, AcRetailUiWindow::StackedVitals);
	// The same surface hosted as the other vitals window (#5723): nothing of the first window stays behind.
	Domain->HostWindow(AcRetailUiWindow::SideBySideVitals, *Vitals);
	TestTrue(TEXT("The surface is held as the new window"), Domain->IsHosted(*Vitals));
	TestTrue(TEXT("The new window's retail window is kept"),
		FAcRetailUiDomainTestAccess::HasRetailWindow(*Domain, AcRetailUiWindow::SideBySideVitals));
	TestFalse(TEXT("The old window's retail window goes"),
		FAcRetailUiDomainTestAccess::HasRetailWindow(*Domain, AcRetailUiWindow::StackedVitals));
	TestFalse(TEXT("The old window's bars go"),
		FAcRetailUiDomainTestAccess::HasControls(*Domain, AcRetailUiWindow::StackedVitals));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiHostPanelPagesTest,
	"Mattekar.UI.OriginalView.RetailUiHost.PanelPages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiHostPanelPagesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// The panels window shows one page at a time (gmPanelUI): a page opened over another takes the window, and the
	// other's owner is told to close it.
	UAcRetailUiDomain* Domain = NewObject<UAcRetailUiDomain>();
	UImage* Inventory = NewObject<UImage>();
	UImage* Spellbook = NewObject<UImage>();
	int32 InventoryCloses = 0;
	int32 SpellbookCloses = 0;
	const auto CloseInventory = [&InventoryCloses]() { ++InventoryCloses; };
	const auto CloseSpellbook = [&SpellbookCloses]() { ++SpellbookCloses; };
	Domain->HostPanelPage(*Inventory, nullptr, CloseInventory);
	Domain->HostPanelPage(*Inventory, nullptr, CloseInventory);
	TestTrue(TEXT("An open page is hosted, its owner hosting it every frame"), Domain->IsHosted(*Inventory) &&
		InventoryCloses == 0);
	Domain->HostPanelPage(*Spellbook, nullptr, CloseSpellbook);
	TestTrue(TEXT("A page opened over it takes the window"), Domain->IsHosted(*Spellbook) && !Domain->IsHosted(*Inventory));
	TestEqual(TEXT("and the page before is told to close, once"), InventoryCloses, 1);
	// A replaced page whose owner has not closed it yet does not take the window back.
	Domain->HostPanelPage(*Inventory, nullptr, CloseInventory);
	TestTrue(TEXT("A replaced page still open does not take the window back"), Domain->IsHosted(*Spellbook) &&
		!Domain->IsHosted(*Inventory) && SpellbookCloses == 0);
	// The closed page's owner releases it: the page showing stays.
	Domain->ReleasePanelPage(*Inventory);
	TestTrue(TEXT("Releasing a replaced page leaves the page showing"), Domain->IsHosted(*Spellbook));
	Domain->ReleasePanelPage(*Spellbook);
	TestFalse(TEXT("Releasing the page showing hides the window"), Domain->IsHosted(*Spellbook));
	Domain->HostPanelPage(*Inventory, nullptr, CloseInventory);
	TestEqual(TEXT("Opening a page with none showing closes nothing"), SpellbookCloses, 0);
	// A replaced page let go of outright (its owner left the host before releasing it) shows again when it returns.
	Domain->HostPanelPage(*Spellbook, nullptr, CloseSpellbook);
	Domain->ReleaseWindow(*Inventory);
	Domain->ReleasePanelPage(*Spellbook);
	Domain->HostPanelPage(*Inventory, nullptr, CloseInventory);
	TestTrue(TEXT("A replaced page released outright shows again"), Domain->IsHosted(*Inventory));
	return true;
}

namespace
{
	class FAcTestPanelViewport final : public FSceneViewport
	{
	public:
		explicit FAcTestPanelViewport(const TSharedRef<SViewport>& ViewportWidget)
			: FSceneViewport(static_cast<FViewportClient*>(nullptr), ViewportWidget)
		{
			SizeX = 1024;
			SizeY = 768;
		}
	};

	class FAcTestPanelArt final : public IAcOriginalViewRetailWindow
	{
	public:
		void SetMeterValue(uint32, float) override {}
		void SetText(uint32, const FString&) override {}
		void SetState(uint32, uint32) override {}
		void SetVisible(uint32, bool) override {}
		bool SetDialogText(const FString&) override { return true; }

		bool ResizeRoot(const FIntPoint& Size) override
		{
			Brush.ImageSize = FVector2D(Size == FIntPoint::ZeroValue ? FIntPoint(320, 400) : Size);
			return true;
		}

		bool FindElementRect(uint32 ElementId, FIntRect& OutRect) const override
		{
			if (ElementId == AcCore::UiDialogBox)
			{
				OutRect = FIntRect(200, 235, 600, 366);
				return true;
			}
			if (ElementId != AcRetailUiWindow::PanelsPageContainer)
			{
				return false;
			}
			OutRect = FIntRect(6, 20, 308, 390);
			return true;
		}

		const FSlateBrush& GetBrush() override
		{
			PaintedSize = Brush.ImageSize;
			return Brush;
		}

		FVector2D GetPaintedSize() const { return PaintedSize; }

	private:
		FSlateBrush Brush;
		FVector2D PaintedSize = FVector2D::ZeroVector;
	};

	class FAcTestDialogAppearance final : public IAcOriginalViewUiAppearance
	{
	public:
		FAcTestDialogAppearance() { Art->ResizeRoot(FIntPoint(800, 600)); }
		FAcUiItemArt ResolveItemArt(const FAcUiInventoryItem&, EAcOriginalViewItemArtUse) const override { return {}; }
		FSlateFontInfo ResolveFont(FName, const FSlateFontInfo& Font) const override { return Font; }

		TSharedPtr<IAcOriginalViewRetailWindow> CreateRetailWindow(uint32 LayoutId, uint32 RootKey) const override
		{
			return LayoutId == AcCore::UiDialogLayoutId && RootKey == AcCore::UiConfirmationDialogRoot
				? TSharedPtr<IAcOriginalViewRetailWindow>(Art) : nullptr;
		}

	private:
		TSharedRef<FAcTestPanelArt> Art = MakeShared<FAcTestPanelArt>();
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiHostDialogFirstFrameTest,
	"Mattekar.UI.OriginalView.RetailUiHost.DialogFirstFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiHostDialogFirstFrameTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Viewport;
	const TSharedRef<SViewport> SlateViewport = SNew(SViewport);
	const TSharedRef<FAcTestPanelViewport> Pixels = MakeShared<FAcTestPanelViewport>(SlateViewport);
	const TGuardValue<FSceneViewport*> ViewportSize(Viewport.World->GetGameViewport()->Viewport, &Pixels.Get());
	UAcRetailUiDomain* Domain = NewObject<UAcRetailUiDomain>();
	UAcRetailUiHostWidget* Host = CreateWidget<UAcRetailUiHostWidget>(Viewport.World);
	if (!TestNotNull(TEXT("the viewport host exists"), Host))
	{
		return false;
	}
	FAcRetailUiDomainTestAccess::SetHost(*Domain, *Host, {});
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Host);
	if (!TestTrue(TEXT("the host viewport has non-unit DPI"), Scale > 0 && !FMath::IsNearlyEqual(Scale, 1.0f)))
	{
		return false;
	}

	UWorld* DetachedWorld = CreateHudLayoutTestWorld();
	UAcRetailDialogSurface* Dialog = NewObject<UAcRetailDialogSurface>(DetachedWorld);
	Dialog->Initialize();
	ON_SCOPE_EXIT
	{
		Dialog->HideDialog();
		Domain->OnBridgeLost();
		DestroyHudLayoutTestWorld(DetachedWorld);
	};
	TestEqual(TEXT("the dialog's owner has no viewport scale"), UWidgetLayoutLibrary::GetViewportScale(Dialog), 1.0f);

	const FAcTestDialogAppearance Appearance;
	if (!TestTrue(TEXT("the confirmation opens"),
		Dialog->ShowDialog(*Domain, Appearance, AcCore::UiConfirmationDialogRoot, TEXT("Log off?"))))
	{
		return false;
	}
	TestTrue(TEXT("the confirmation is attached to the viewport host"), Host->Holds(*Dialog));
	Host->ForceLayoutPrepass();
	const UPanelWidget* Root = Cast<UPanelWidget>(Dialog->GetRootWidget());
	const UImage* Image = Root ? Cast<UImage>(Root->GetChildAt(0)) : nullptr;
	const UWidget* Blocker = Root ? Root->GetChildAt(1) : nullptr;
	const UCanvasPanelSlot* BlockerSlot = Blocker ? Cast<UCanvasPanelSlot>(Blocker->Slot) : nullptr;
	if (TestNotNull(TEXT("the hosted dialog image exists"), Image))
	{
		TestTrue(TEXT("the first prepass uses the viewport scale for the dialog image"),
			Image->GetDesiredSize().Equals(FVector2D(800, 600) / Scale, 0.01));
	}
	if (TestNotNull(TEXT("the hosted dialog blocker exists"), BlockerSlot))
	{
		TestTrue(TEXT("the blocker is positioned and sized in the same scale on the first prepass"),
			BlockerSlot->GetPosition().Equals(FVector2D(200, 235) / Scale, 0.01) &&
			BlockerSlot->GetSize().Equals(FVector2D(400, 131) / Scale, 0.01));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiHostPanelFirstFrameTest,
	"Mattekar.UI.OriginalView.RetailUiHost.PanelFirstFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiHostPanelFirstFrameTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Viewport;
	const TSharedRef<SViewport> SlateViewport = SNew(SViewport);
	const TSharedRef<FAcTestPanelViewport> Pixels = MakeShared<FAcTestPanelViewport>(SlateViewport);
	const TGuardValue<FSceneViewport*> ViewportSize(Viewport.World->GetGameViewport()->Viewport, &Pixels.Get());
	UAcRetailUiDomain* Domain = NewObject<UAcRetailUiDomain>();
	UAcRetailUiHostWidget* Host = CreateWidget<UAcRetailUiHostWidget>(Viewport.World,
		UAcRetailUiHostWidget::StaticClass());
	UAcRetailWindowSurface* Contracts = CreateWidget<UAcRetailWindowSurface>(Viewport.World,
		UAcRetailWindowSurface::StaticClass());
	if (!TestNotNull(TEXT("the panels host exists"), Host) ||
		!TestNotNull(TEXT("the incoming surface exists"), Contracts))
	{
		return false;
	}
	const TSharedRef<FAcTestPanelArt> Shell = MakeShared<FAcTestPanelArt>();
	const TSharedRef<FAcTestPanelArt> ContractsArt = MakeShared<FAcTestPanelArt>();
	FAcRetailUiDomainTestAccess::SetPanelHost(*Domain, *Host, Shell);
	UImage* Attributes = NewObject<UImage>();
	Domain->HostPanelPage(*Attributes, nullptr, []() {});
	ContractsArt->ResizeRoot(FIntPoint(300, 600));
	Contracts->Bind(ContractsArt);
	Contracts->Present();
	TestFalse(TEXT("the incoming page starts without Slate content"), Contracts->GetCachedWidget().IsValid());
	Domain->HostPanelPage(*Contracts, ContractsArt, []() {});
	TestTrue(TEXT("Contracts replaces Attributes in the handoff"), Host->Holds(*Contracts) && !Host->Holds(*Attributes));
	TestEqual(TEXT("the incoming page presents at the shell's container size on that call"),
		ContractsArt->GetPaintedSize(), FVector2D(302, 370));
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Host);
	TestTrue(TEXT("the viewport uses a non-unit DPI scale"), Scale > 0.0f && !FMath::IsNearlyEqual(Scale, 1.0f));
	if (UImage* ShellImage = FAcRetailUiDomainTestAccess::FindPanelShellImage(*Domain);
		TestNotNull(TEXT("the incoming page has its shell"), ShellImage) && Scale > 0.0f)
	{
		Host->ForceLayoutPrepass();
		TestTrue(TEXT("the shell matches the full panel size after the first prepass"),
			ShellImage->GetDesiredSize().Equals(FVector2D(320, 400) / Scale, 0.01));
	}

	const TSharedRef<FAcTestPanelArt> NewArt = MakeShared<FAcTestPanelArt>();
	Contracts->Bind(NewArt);
	Domain->HostPanelPage(*Contracts, NewArt, []() {});
	TestEqual(TEXT("different art on the same surface also presents at the container size"),
		NewArt->GetPaintedSize(), FVector2D(302, 370));
	Domain->OnBridgeLost();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiHostEnvironmentReopenTest,
	"Mattekar.UI.OriginalView.RetailUiHost.EnvironmentReopenFirstFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiHostEnvironmentReopenTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Viewport;
	const TSharedRef<SViewport> SlateViewport = SNew(SViewport);
	const TSharedRef<FAcTestPanelViewport> Pixels = MakeShared<FAcTestPanelViewport>(SlateViewport);
	const TGuardValue<FSceneViewport*> ViewportSize(Viewport.World->GetGameViewport()->Viewport, &Pixels.Get());
	UAcRetailUiHostWidget* Host = CreateWidget<UAcRetailUiHostWidget>(Viewport.World);
	UAcRetailWindowSurface* Surface = CreateWidget<UAcRetailWindowSurface>(Viewport.World);
	if (!TestNotNull(TEXT("the viewport host"), Host) || !TestNotNull(TEXT("the environment surface"), Surface))
	{
		return false;
	}
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Host);
	if (!TestTrue(TEXT("the host uses non-unit DPI"), Scale > 0.0f && !FMath::IsNearlyEqual(Scale, 1.0f)))
	{
		return false;
	}
	const FIntPoint Size(610, 120);
	const FIntPoint Position(388, 544);
	const TSharedRef<FAcTestPanelArt> Art = MakeShared<FAcTestPanelArt>();
	Art->ResizeRoot(Size);
	Surface->Bind(Art);
	const TSharedRef<SWidget> SlateHost = Host->TakeWidget();
	Host->Place(*Surface, Position, true);
	ON_SCOPE_EXIT { Host->Remove(*Surface); };
	Surface->Present();
	SlateHost->SlatePrepass(1.0f);
	const UPanelWidget* Root = Cast<UPanelWidget>(Surface->GetRootWidget());
	const UImage* Image = Root ? Cast<UImage>(Root->GetChildAt(0)) : nullptr;
	if (!TestNotNull(TEXT("the environment image"), Image))
	{
		return false;
	}
	const FVector2D SettledSize = Image->GetDesiredSize();
	TestTrue(TEXT("the settled art occupies its pixel size"), SettledSize.Equals(FVector2D(Size) / Scale, 0.01));

	Host->Remove(*Surface);
	Surface->ReleaseSlateResources(true);
	Surface->Present();
	Host->Place(*Surface, Position, true);
	SlateHost->SlatePrepass(1.0f);
	const UPanelWidget* Frame = Surface->GetParent();
	const UCanvasPanelSlot* FrameSlot = Frame ? Cast<UCanvasPanelSlot>(Frame->Slot) : nullptr;
	if (TestNotNull(TEXT("the environment window is reattached"), FrameSlot))
	{
		TestTrue(TEXT("the first prepass starts at its saved origin"),
			FrameSlot->GetPosition().Equals(FVector2D(Position) / Scale, 0.01));
	}
	TestTrue(TEXT("the first image and mouse area after reattach keep the settled size"),
		Image->GetDesiredSize().Equals(SettledSize, 0.01) && Surface->GetDesiredSize().Equals(SettledSize, 0.01));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiHostPopupFirstFrameTest,
	"Mattekar.UI.OriginalView.RetailUiHost.PopupFirstFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiHostPopupFirstFrameTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Viewport;
	const TSharedRef<SViewport> SlateViewport = SNew(SViewport);
	const TSharedRef<FAcTestPanelViewport> Pixels = MakeShared<FAcTestPanelViewport>(SlateViewport);
	const TGuardValue<FSceneViewport*> ViewportSize(Viewport.World->GetGameViewport()->Viewport, &Pixels.Get());
	UAcRetailWindowSurface* Parent = CreateWidget<UAcRetailWindowSurface>(Viewport.World);
	UAcRetailWindowSurface* Popup = CreateWidget<UAcRetailWindowSurface>(Viewport.World);
	if (!TestNotNull(TEXT("parent surface"), Parent) || !TestNotNull(TEXT("popup surface"), Popup))
	{
		return false;
	}
	const TSharedRef<SWidget> ParentWidget = Parent->TakeWidget();
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(Parent);
	if (!TestTrue(TEXT("the viewport uses a non-unit DPI scale"), Scale > 0 && !FMath::IsNearlyEqual(Scale, 1.0f)))
	{
		return false;
	}
	const TSharedRef<FAcTestPanelArt> PopupArt = MakeShared<FAcTestPanelArt>();
	Popup->Bind(PopupArt);
	const FIntPoint Origin(10, 20);
	const auto CheckPresentation = [this, Parent, Popup, Origin, Scale](const FIntPoint& Size)
	{
		const UCanvasPanelSlot* Slot = Cast<UCanvasPanelSlot>(Popup->Slot);
		const UPanelWidget* Root = Cast<UPanelWidget>(Popup->GetRootWidget());
		const UImage* Image = Root ? Cast<UImage>(Root->GetChildAt(0)) : nullptr;
		if (TestNotNull(TEXT("popup attached"), Slot) && TestNotNull(TEXT("popup image created"), Image))
		{
			TestTrue(TEXT("placed at the requested origin"), Slot->GetPosition().Equals(FVector2D(Origin) / Scale));
			TestTrue(TEXT("interactive bounds use the final menu size immediately"),
				!Slot->GetAutoSize() && Slot->GetSize().Equals(FVector2D(Size) / Scale));
			TestTrue(TEXT("the first brush matches the popup slot in viewport units"),
				FVector2D(Image->GetBrush().ImageSize).Equals(Slot->GetSize()));
			Parent->ForceLayoutPrepass();
			TestTrue(TEXT("first prepass keeps the final image size"), Image->GetDesiredSize().Equals(Slot->GetSize()));
		}
	};
	PopupArt->ResizeRoot(FIntPoint(120, 72));
	Parent->SetPopup(Popup, Origin);
	CheckPresentation(FIntPoint(120, 72));

	PopupArt->ResizeRoot(FIntPoint(120, 90));
	Parent->SetPopup(Popup, Origin);
	CheckPresentation(FIntPoint(120, 90));

	Parent->SetPopup(nullptr, FIntPoint::ZeroValue);
	TestNull(TEXT("close detaches the menu"), Popup->GetParent());
	Parent->SetPopup(Popup, Origin);
	CheckPresentation(FIntPoint(120, 90));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailSocialImmediateReopenTest,
	"Mattekar.UI.OriginalView.RetailUiHost.SocialImmediateReopen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailSocialImmediateReopenTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcRetailUiDomain* Host = NewObject<UAcRetailUiDomain>();
	UAcRetailSocialDomain* Social = NewObject<UAcRetailSocialDomain>();
	UAcRetailWindowSurface* SocialPage = NewObject<UAcRetailWindowSurface>();
	UImage* Inventory = NewObject<UImage>();
	Social->SetOpen(true);
	Social->HostSurface(*Host, *SocialPage);
	TestTrue(TEXT("Social starts in the panels window"), Host->IsHosted(*SocialPage));
	Host->HostPanelPage(*Inventory, nullptr, []() {});
	TestTrue(TEXT("Replacing Social closes it and leaves Inventory visible"),
		!Social->IsOpen() && !Host->IsHosted(*SocialPage) && Host->IsHosted(*Inventory));

	// Reopen before any closed-state tick could release the displaced page.
	Social->ShowTab(2);
	Social->HostSurface(*Host, *SocialPage);
	TestTrue(TEXT("Social can reopen immediately and retake the panels window"),
		Social->IsOpen() && Host->IsHosted(*SocialPage) && !Host->IsHosted(*Inventory));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiRememberedPanelPageTest,
	"Mattekar.UI.OriginalView.RetailUiHost.RememberedPanelPage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiRememberedPanelPageTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcRetailUiDomain* Domain = NewObject<UAcRetailUiDomain>();
	UImage* Skills = NewObject<UImage>();
	UImage* Information = NewObject<UImage>();
	UImage* Inventory = NewObject<UImage>();
	int32 Reopens = 0;
	const auto ShowSkills = [&]()
	{
		Domain->HostPanelPage(*Skills, nullptr, FAcRetailPanelPageActions{
			[&]() { Domain->ReleasePanelPage(*Skills); }, [&]() { ++Reopens; }, false});
	};
	const auto ShowInformation = [&]()
	{
		Domain->HostPanelPage(*Information, nullptr, FAcRetailPanelPageActions{
			[&]() { Domain->ReleasePanelPage(*Information); }, {}, true});
	};
	ShowSkills();
	ShowInformation();
	ShowInformation();
	TestTrue(TEXT("The information page covers the skills page"),
		Domain->IsHosted(*Information) && !Domain->IsHosted(*Skills));
	Domain->ReleasePanelPage(*Information);
	TestEqual(TEXT("Closing information restores the page its owner closed"), Reopens, 1);
	ShowSkills();
	ShowInformation();
	Domain->HostPanelPage(*Inventory, nullptr, []() {});
	Domain->ReleasePanelPage(*Inventory);
	TestEqual(TEXT("Replacing information drops the covered page"), Reopens, 1);
	ShowSkills();
	ShowInformation();
	Domain->OnBridgeLost();
	Domain->ReleasePanelPage(*Information);
	TestEqual(TEXT("Bridge loss does not reopen a page from the old session"), Reopens, 1);
	return true;
}

// #5403: one tooltip over the hosted windows at a time, the last one shown; an owner takes away only its own, and a
// window let go of takes its tooltip with it. The host draws it in its own paint, after (over) every window it holds.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailUiHostTooltipTest,
	"Mattekar.UI.OriginalView.RetailUiHost.OneTooltip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailUiHostTooltipTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcRetailUiDomain* Domain = NewObject<UAcRetailUiDomain>();
	UImage* Toolbar = NewObject<UImage>();
	UImage* Radar = NewObject<UImage>();
	Domain->HostWindow(AcRetailUiWindow::Toolbar, *Toolbar);
	Domain->HostWindow(AcRetailUiWindow::Radar, *Radar);
	const FSlateBrush Brush;
	Domain->ShowTooltip(*Toolbar, Brush, FVector2D(10.0, 10.0));
	Domain->ShowTooltip(*Radar, Brush, FVector2D(20.0, 10.0));
	TestTrue(TEXT("The last tooltip shown is the one"), Domain->GetTooltipOwner() == Radar);
	Domain->HideTooltip(*Toolbar);
	TestTrue(TEXT("Another owner cannot take it away"), Domain->GetTooltipOwner() == Radar);
	Domain->HideTooltip(*Radar);
	TestNull(TEXT("Its owner can"), Domain->GetTooltipOwner());
	Domain->ShowTooltip(*Toolbar, Brush, FVector2D(10.0, 10.0));
	Domain->ReleaseWindow(*Toolbar);
	TestNull(TEXT("A window let go of takes its tooltip"), Domain->GetTooltipOwner());
	// A window a widget of its own shows the tooltip for (the Inventory's surface inside its window) takes it too.
	UImage* Inner = NewObject<UImage>(Radar);
	Domain->ShowTooltip(*Inner, Brush, FVector2D(20.0, 10.0));
	Domain->ReleaseWindow(*Toolbar);
	TestTrue(TEXT("Another window's release leaves it"), Domain->GetTooltipOwner() == Inner);
	Domain->ReleaseWindow(*Radar);
	TestNull(TEXT("Its own window's release takes it"), Domain->GetTooltipOwner());

	// The host's canvas: what stands on it, and the tooltip it draws over it.
	UAcRetailUiHostWidget* Host = NewObject<UAcRetailUiHostWidget>(GetTransientPackage());
	Host->Initialize();
	Host->Place(*Toolbar, FIntPoint(0, 0), true);
	TestTrue(TEXT("A placed window stands on the host"), Host->Contains(*Toolbar));
	TestFalse(TEXT("Another does not"), Host->Contains(*Radar));
	Host->SetTooltip(&Brush, FVector2D(10.0, 10.0));
	TestTrue(TEXT("The host shows the tooltip"), Host->IsTooltipShown());
	Host->SetTooltip(nullptr, FVector2D::ZeroVector);
	TestFalse(TEXT("and takes it away"), Host->IsTooltipShown());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
