#include "AcEditHudDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudPanel.h"
#include "AcItemShortcut.h"
#include "AcJumpBar.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcMenuBarWidget.h"
#include "AcPresentationFrame.h"
#include "AcUiCommandPointer.h"
#include "AcUiDockingTestFixture.h"
#include "AcUiHudSnap.h"
#include "AcUiHudZones.h"
#include "AcUiWindowManager.h"

#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiPointerTestWindow.h"

// ADR 0046 section 5 (P5-2, #2304): Edit HUD's snapping and overlap warning on live panels. A HUD element's
// drag snaps to a margin and to its home zone (which drops its saved place, so it follows its zone again) and
// holds still under the bypass (Alt), at 1080p and at 1280x720 with UI Scale 1.25; a saved bar over the menu
// bar is flagged and never rewritten; windows and dock guests never snap. Profiles live under the automation
// transient folder.

namespace AcEditHudSnapTests
{
	constexpr uint32 Gid = 0x50000011u;

	FAcLocalAccountScope Writable()
	{
		FAcLocalAccountScope Scope;
		Scope.Token = TEXT("v1-00000000000000ee");
		Scope.bWritable = true;
		return Scope;
	}

	/** A window manager with Gid's profile active under its own root, and an Edit HUD domain on it. */
	struct FSnapMode
	{
		FHudLayoutTestViewport Viewport;
		FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("EditHudSnap"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcEditHudDomain* Domain = NewObject<UAcEditHudDomain>();

		FSnapMode()
		{
			WindowManager->GetLayoutProfiles().SetRoot(Root);
			WindowManager->ActivateLayoutProfile(Writable(), Gid);
			Domain->ConnectForTesting(*WindowManager, Viewport.World, nullptr, Gid, []() { return false; });
		}

		~FSnapMode()
		{
			Domain->Deinitialize();
			WindowManager->GetLayoutProfiles().Deactivate();
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		}

		FAcLayoutProfileStore& Store() { return WindowManager->GetLayoutProfiles(); }

		/** One frame in world: the domain's overlap pass runs. */
		void Tick()
		{
			FAcFrameContextV2 Ctx;
			Ctx.bInWorld = true;
			Ctx.PlayerGuid = Gid;
			Ctx.World = Viewport.World;
			Domain->TickDomain(Ctx, 0.016f);
		}

		FString CharacterFileText() const
		{
			TArray<FString> Files;
			IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*.json"), true, false);
			Files.Sort();
			FString All;
			for (const FString& File : Files)
			{
				FString Text;
				FFileHelper::LoadFileToString(Text, *File);
				All += File + TEXT("\n") + Text;
			}
			return All;
		}
	};

	FBox2D FrameOf(const UAcHudPanel& Panel)
	{
		FBox2D Rect(ForceInit);
		Panel.GetFrameCanvasRect(Rect);
		return Rect;
	}

	/**
	 * A title drag by Delta along ac_ui's own plan, recorded by the session as a player's drop, with the bypass when
	 * asked; the window painted after it. The plan, whose Expected and Snap the drag must match.
	 */
	AcUiPointer::FPlan DragTitle(FAutomationTestBase& Test, UAcHudPanel& Panel,
		const AcUiPointerTests::FUiPointerTestWindow& Window, const FVector2D& Delta, bool bBypass)
	{
		AcUiPointer::FRequest Request;
		Request.bDrag = true;
		Request.DeltaUnits = Delta;
		Request.bBypassSnap = bBypass;
		AcUiPointer::FPlan Plan;
		if (const TCHAR* Refusal = AcUiPointer::PlanRequest(Panel, Request, Plan))
		{
			Test.AddError(FString::Printf(TEXT("the drag was refused: %s"), Refusal));
			return Plan;
		}
		// The plan's own press, steps and release, delivered to the panel as Slate would route them to its handle
		// (the routing itself is ac_ui's, tested in Mattekar.UI.Pointer), Alt held for the bypass. Outside any
		// tooling scope, so the session records the drop as the player's.
		const FModifierKeysState Modifiers(false, false, false, false, bBypass, false, false, false, false);
		const auto Event = [&Modifiers](const FVector2D& Position, const FVector2D& Last, bool bHeld, bool bEffecting)
		{
			TSet<FKey> Pressed;
			if (bHeld)
			{
				Pressed.Add(EKeys::LeftMouseButton);
			}
			return FPointerEvent(0, 0, Position, Last, Pressed, bEffecting ? EKeys::LeftMouseButton : EKeys::Invalid,
				0.0f, Modifiers);
		};
		const FGeometry& Geometry = Panel.GetCachedGeometry();
		const TArray<FVector2D>& Points = Plan.Points;
		Panel.NativeOnPreviewMouseButtonDown(Geometry, Event(Points[0], Points[0], true, true));
		Test.TestTrue(TEXT("the handle takes the press"), Panel.IsDraggingLayout());
		for (int32 Index = 1; Index + 1 < Points.Num(); ++Index)
		{
			Panel.NativeOnMouseMove(Geometry, Event(Points[Index], Points[Index - 1], true, false));
		}
		Panel.NativeOnMouseButtonUp(Geometry, Event(Points.Last(), Points[FMath::Max(0, Points.Num() - 2)], false, true));
		Test.TestFalse(TEXT("and lets go"), Panel.IsDraggingLayout());
		Window.Paint();
		Window.Paint();
		return Plan;
	}

	FString Describe(const FBox2D& Rect)
	{
		return FString::Printf(TEXT("(%.1f, %.1f)-(%.1f, %.1f)"), Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y);
	}
}

// The jump meter in Edit HUD, dragged as a player drags it (along ac_ui's plan): 5 short of the right margin it
// lands on it; with the bypass held it moves exactly by the delta; dropped near its home zone it goes home, and the profile
// forgets its place (it follows its zone again). The plan's expected place is where it lands each time.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudSnapHudElementTest,
	"Mattekar.UI.EditHud.Snap.HudElementDrag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudSnapHudElementTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudSnapTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted drags are skipped"));
		return true;
	}
	struct FCase
	{
		FIntPoint Pixels;
		float Scale = 1.0f;
	};
	for (const FCase& Case : {FCase{FIntPoint(1920, 1080), 1.0f}, FCase{FIntPoint(1280, 720), 1.25f}})
	{
		const FString At = FString::Printf(TEXT("%dx%d at UI Scale %.2f"), Case.Pixels.X, Case.Pixels.Y, Case.Scale);
		const FVector2D Canvas = FVector2D(Case.Pixels) / Case.Scale;
		FSnapMode Mode;
		UAcJumpBarWidget* JumpBar = CreateWidget<UAcJumpBarWidget>(Mode.Viewport.World, UAcJumpBarWidget::StaticClass());
		if (!TestNotNull(TEXT("the jump meter is created"), JumpBar))
		{
			return false;
		}
		ON_SCOPE_EXIT { JumpBar->RemoveFromParent(); };
		Mode.WindowManager->Present(JumpBar);
		JumpBar->SetChargeState(true, 0.5f);
		const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, Case.Pixels, Case.Scale);
		Window.Paint();
		if (!TestTrue(At + TEXT(": Edit HUD opens"), Mode.Domain->Begin()))
		{
			return false;
		}
		Window.Paint();
		Window.Paint();
		TestTrue(At + TEXT(": the jump meter snaps in Edit HUD"), JumpBar->IsEditHudSnapping());
		const FBox2D Start = FrameOf(*JumpBar);
		if (!TestTrue(FString::Printf(TEXT("%s: the meter is laid out on its canvas, %s"), *At, *Describe(Start)),
			Start.bIsValid && Start.GetSize().X > 1.0))
		{
			return false;
		}

		// Its right edge 5 short of the right margin (away from its home, which at 1024 units is the left margin): on it.
		AcUiPointer::FPlan Plan = DragTitle(*this, *JumpBar, Window, FVector2D(Canvas.X - 24.0 - 5.0 - Start.Max.X, 0.0), false);
		FBox2D After = FrameOf(*JumpBar);
		TestTrue(FString::Printf(TEXT("%s: the plan says the margin"), *At), Plan.bHasSnap &&
			Plan.Snap.X == EAcUiHudSnapTarget::Margin);
		TestTrue(FString::Printf(TEXT("%s: the meter is on the right margin, %s"), *At, *Describe(After)),
			FMath::IsNearlyEqual(After.Max.X, Canvas.X - 24.0, 0.5));
		TestTrue(FString::Printf(TEXT("%s: where the plan expected (%s)"), *At, *Plan.Expected.ToString()),
			After.Min.Equals(Plan.Expected, 0.5));
		TestTrue(At + TEXT(": the session holds its place"), Mode.Store().Find(TEXT("JumpBar")) != nullptr &&
			Mode.Store().Find(TEXT("JumpBar"))->bHasAnchor);

		// With the bypass held: exactly by the delta, on no grid or margin.
		const FBox2D Before = After;
		Plan = DragTitle(*this, *JumpBar, Window, FVector2D(3.0, 5.0), true);
		After = FrameOf(*JumpBar);
		TestTrue(FString::Printf(TEXT("%s: the plan says nothing snapped"), *At), Plan.bHasSnap &&
			Plan.Snap.X == EAcUiHudSnapTarget::None && Plan.Snap.Y == EAcUiHudSnapTarget::None);
		TestTrue(FString::Printf(TEXT("%s: the bypass moves it by the delta, %s"), *At, *Describe(After)),
			After.Min.Equals(Before.Min + FVector2D(3.0, 5.0), 0.5));

		// Near its home zone: home, and the profile forgets its place.
		FVector2D Home;
		if (!TestTrue(At + TEXT(": the meter has a home"), AcUiHudSnap::FindHomeTopLeft(TEXT("JumpBar"), After.GetSize(), Canvas, Home)))
		{
			return false;
		}
		Plan = DragTitle(*this, *JumpBar, Window, Home + FVector2D(5.0, -4.0) - After.Min, false);
		After = FrameOf(*JumpBar);
		TestTrue(FString::Printf(TEXT("%s: the plan says home"), *At), Plan.bHasSnap && Plan.Snap.IsHome());
		TestTrue(FString::Printf(TEXT("%s: the meter is home at %s, %s"), *At, *Home.ToString(), *Describe(After)),
			After.Min.Equals(Home, 0.5));
		const FAcLayoutEntry* Entry = Mode.Store().Find(TEXT("JumpBar"));
		TestTrue(At + TEXT(": its saved place is dropped, so it follows its zone"), Entry == nullptr || !Entry->bHasAnchor);
		TestEqual(At + TEXT(": placed by its zone again"), static_cast<int32>(JumpBar->GetPlacementOrigin()),
			static_cast<int32>(EAcHudPlacementOrigin::Authored));
		TestTrue(At + TEXT(": Cancel"), Mode.Domain->Cancel());
		TestFalse(At + TEXT(": out of Edit HUD nothing snaps"), JumpBar->IsEditHudSnapping());
	}
	return true;
}

// Q5(a) and Q12(a): a saved item shortcuts bar over the menu bar (#2245) is flagged on both, in the warning
// outline, while Edit HUD is open; Done is allowed and writes nothing; the saved place is never rewritten, and the
// flags clear on leaving.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudSnapOverlapTest,
	"Mattekar.UI.EditHud.Snap.OverlapWarnsAndKeepsSavedPlace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudSnapOverlapTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudSnapTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted overlap is skipped"));
		return true;
	}
	FSnapMode Mode;
	const FVector2D View(1920.0, 1080.0);
	FBox2D MenuZone;
	AcUiHudZones::FindReservedRect(TEXT("MenuBar"), View, MenuZone);
	// The bar's saved centre over the menu bar's left half, as #2245's player had it.
	const FVector2D Centre = MenuZone.GetCenter() + FVector2D(-60.0, -20.0);
	const FVector2D SavedAnchor(Centre.X / View.X, Centre.Y / View.Y);
	Mode.Store().SetPanelPlacement(TEXT("ItemShortcuts"), SavedAnchor, nullptr, 1.0);
	Mode.Store().Flush();
	const FString FileBefore = Mode.CharacterFileText();
	TestTrue(TEXT("the saved bar is on disk"), FileBefore.Contains(TEXT("ItemShortcuts")));

	UAcMenuBarWidget* MenuBar = CreateWidget<UAcMenuBarWidget>(Mode.Viewport.World, UAcMenuBarWidget::StaticClass());
	UAcItemShortcutWidget* Shortcuts = CreateWidget<UAcItemShortcutWidget>(Mode.Viewport.World, UAcItemShortcutWidget::StaticClass());
	if (!TestTrue(TEXT("the menu bar and the item shortcuts are created"), MenuBar && Shortcuts))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		MenuBar->RemoveFromParent();
		Shortcuts->RemoveFromParent();
	};
	Mode.WindowManager->Present(MenuBar);
	Mode.WindowManager->Present(Shortcuts);
	const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	Window.Paint();
	Mode.Tick();
	TestFalse(TEXT("out of Edit HUD nothing is flagged"), Shortcuts->IsEditHudOverlapping() || MenuBar->IsEditHudOverlapping());
	if (!TestTrue(TEXT("Edit HUD opens"), Mode.Domain->Begin()))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	Mode.Tick();
	FBox2D ShortcutsFrame;
	FBox2D MenuFrame;
	const bool bShown = Shortcuts->GetEditHudFrame(ShortcutsFrame) && MenuBar->GetEditHudFrame(MenuFrame);
	if (!TestTrue(FString::Printf(TEXT("both show in Edit HUD: the bar %s, the menu bar %s"), *Describe(ShortcutsFrame),
		*Describe(MenuFrame)), bShown))
	{
		return false;
	}
	TestTrue(TEXT("the bar over the menu bar is flagged"), Shortcuts->IsEditHudOverlapping());
	TestTrue(TEXT("and so is the menu bar"), MenuBar->IsEditHudOverlapping());
	const FAcLayoutEntry* Entry = Mode.Store().Find(TEXT("ItemShortcuts"));
	TestTrue(TEXT("the saved place is not moved"), Entry != nullptr && Entry->bHasAnchor && Entry->Anchor.Equals(SavedAnchor, 1e-6));
	TestTrue(TEXT("Done is allowed"), Mode.Domain->Done());
	TestEqual(TEXT("and rewrites nothing"), Mode.CharacterFileText(), FileBefore);
	TestFalse(TEXT("the flags clear on leaving"), Shortcuts->IsEditHudOverlapping() || MenuBar->IsEditHudOverlapping());
	return true;
}

// Windows and dock guests never snap, in Edit HUD too: a window's title drag lands exactly where the pointer put
// it (off the grid, kept inside the viewport at its own size, where ac_ui's plan expects it), and neither the
// Inventory nor its docked loot window snaps a place.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudSnapWindowsNeverSnapTest,
	"Mattekar.UI.EditHud.Snap.WindowsAndDockGuestsNeverSnap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudSnapWindowsNeverSnapTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted drag is skipped"));
		return true;
	}
	FDockFixture Fixture;
	if (!Fixture.Open(*this, true))
	{
		return false;
	}
	UAcEditHudDomain* Domain = NewObject<UAcEditHudDomain>();
	Domain->ConnectForTesting(*Fixture.WindowManager, Fixture.Viewport.World, nullptr, 0x50000001u, []() { return false; });
	ON_SCOPE_EXIT { Domain->Deinitialize(); };
	const FAcUiToolingLayoutScope Tooling;
	Fixture.OpenChest();
	Fixture.Settle();
	Fixture.Paint();
	if (!TestTrue(TEXT("Edit HUD opens"), Domain->Begin()))
	{
		return false;
	}
	TestTrue(TEXT("the loot window is docked as a guest"), Fixture.Dock(GTray).bDocked);
	TestFalse(TEXT("the Inventory, a window, does not snap"), Fixture.Inventory->IsEditHudSnapping());
	TestFalse(TEXT("nor does its dock guest"), Fixture.Tray->IsEditHudSnapping());
	for (UAcHudPanel* Panel : {static_cast<UAcHudPanel*>(Fixture.Inventory), static_cast<UAcHudPanel*>(Fixture.Tray)})
	{
		FAcUiHudSnapResult Snap;
		Panel->ResolveLayoutDragTopLeft(FVector2D(27.0, 501.0), GView, FVector2D(300.0, 200.0), false, Snap);
		TestTrue(FString::Printf(TEXT("%s keeps the place it is put at"), *Panel->GetHudPanelId().ToString()),
			Snap.TopLeft.Equals(FVector2D(27.0, 501.0), 0.001) && Snap.X == EAcUiHudSnapTarget::None &&
			Snap.Y == EAcUiHudSnapTarget::None);
	}
	FVector2D Title;
	if (!TestTrue(TEXT("the docked Inventory has a title bar to drag"), Fixture.Inventory->GetWindowFrame()->FindTitleDragPoint(Title)))
	{
		return false;
	}
	// Right 151 (off the grid) and down past the bottom: taken from its dock it has its own 680 back (docking shrank
	// it to 634), so the clamp keeps its top at 1080 - 680. ac_ui's plan expects the same place.
	const FVector2D Delta(151.0, 500.0);
	AcUiPointer::FRequest Request;
	Request.bDrag = true;
	Request.DeltaUnits = Delta;
	AcUiPointer::FPlan Plan;
	TestNull(TEXT("the Inventory's title drag plans"), AcUiPointer::PlanRequest(*Fixture.Inventory, Request, Plan));
	FDockFixture::Drag(*Fixture.Inventory, Title, Delta);
	Fixture.Settle();
	const FVector2D TopLeft(GHostDocked.Min.X + Delta.X, GView.Y - 680.0);
	TestTrue(FString::Printf(TEXT("the Inventory is exactly where it was dropped, clamped at its own size, %s"),
		*Describe(Fixture.InventoryRect())), Fixture.InventoryRect().Min.Equals(TopLeft, 0.05));
	TestTrue(FString::Printf(TEXT("where the plan expected (%s)"), *Plan.Expected.ToString()),
		Plan.bHasExpected && Plan.Expected.Equals(TopLeft, 0.05) && !Plan.bHasSnap);
	TestTrue(TEXT("Cancel"), Domain->Cancel());
	return true;
}

// #2316: the grid's size is a machine setting the Edit HUD box sets: 8 by default, saved in MattekarUser.ini's
// [Mattekar.EditHud] (a test file here), read again by a new domain, and what a live HUD element's drag snaps to at
// each size; Off still snaps to the margin. A size off the list is refused, a bad saved one reads as 8, and a tooling op
// applies it for the run without saving.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEditHudGridSettingTest,
	"Mattekar.UI.EditHud.GridSettingPersistsAndSnaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEditHudGridSettingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEditHudSnapTests;
	FConfigFile File;
	FSnapMode Mode;
	Mode.Domain->SetGridConfigForTesting(&File);
	TestEqual(TEXT("8 by default"), Mode.Domain->GetGridSize(), 8);
	TestFalse(TEXT("7 is refused"), Mode.Domain->SetGridSize(7));
	TestEqual(TEXT("and changes nothing"), Mode.Domain->GetGridSize(), 8);
	TestTrue(TEXT("16 is taken"), Mode.Domain->SetGridSize(16));
	FString Saved;
	TestTrue(TEXT("and saved"), File.GetString(TEXT("Mattekar.EditHud"), TEXT("GridSize"), Saved) && Saved == TEXT("16"));
	{
		UAcEditHudDomain* Again = NewObject<UAcEditHudDomain>();
		Again->SetGridConfigForTesting(&File);
		TestEqual(TEXT("a new domain reads it"), Again->GetGridSize(), 16);
	}
	{
		const FAcUiToolingLayoutScope Tooling;
		TestTrue(TEXT("a tooling op sets Off"), Mode.Domain->SetGridSize(0));
		TestEqual(TEXT("which applies"), Mode.Domain->GetGridSize(), 0);
		TestTrue(TEXT("but is not saved"), File.GetString(TEXT("Mattekar.EditHud"), TEXT("GridSize"), Saved) && Saved == TEXT("16"));
	}
	{
		FConfigFile Bad;
		Bad.SetString(TEXT("Mattekar.EditHud"), TEXT("GridSize"), TEXT("12"));
		UAcEditHudDomain* Odd = NewObject<UAcEditHudDomain>();
		Odd->SetGridConfigForTesting(&Bad);
		TestEqual(TEXT("a saved size off the list reads as 8"), Odd->GetGridSize(), 8);
	}

	// A live element's drag snaps to the grid in effect.
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the live drag is skipped"));
		return true;
	}
	UAcJumpBarWidget* JumpBar = CreateWidget<UAcJumpBarWidget>(Mode.Viewport.World, UAcJumpBarWidget::StaticClass());
	if (!TestNotNull(TEXT("the jump meter is created"), JumpBar))
	{
		return false;
	}
	ON_SCOPE_EXIT { JumpBar->RemoveFromParent(); };
	Mode.WindowManager->Present(JumpBar);
	JumpBar->SetChargeState(true, 0.5f);
	const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	if (!TestTrue(TEXT("Edit HUD opens"), Mode.Domain->Begin()))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	const FVector2D Canvas(1920.0, 1080.0);
	const FVector2D FrameSize = FrameOf(*JumpBar).GetSize();
	const FVector2D Loose(1003.0, 507.0);
	struct FCase
	{
		int32 Grid;
		FVector2D Expected;
		EAcUiHudSnapTarget Target;
	};
	for (const FCase& Case : {FCase{0, Loose, EAcUiHudSnapTarget::None}, FCase{4, FVector2D(1004.0, 508.0), EAcUiHudSnapTarget::Grid},
		FCase{8, FVector2D(1000.0, 504.0), EAcUiHudSnapTarget::Grid}, FCase{16, FVector2D(1008.0, 512.0), EAcUiHudSnapTarget::Grid},
		FCase{32, FVector2D(992.0, 512.0), EAcUiHudSnapTarget::Grid}})
	{
		TestTrue(FString::Printf(TEXT("grid %d set"), Case.Grid), Mode.Domain->SetGridSize(Case.Grid));
		FAcUiHudSnapResult Snap;
		JumpBar->ResolveLayoutDragTopLeft(Loose, Canvas, FrameSize, false, Snap);
		TestTrue(FString::Printf(TEXT("grid %d: the meter's drag lands at (%.1f, %.1f)"), Case.Grid, Snap.TopLeft.X, Snap.TopLeft.Y),
			Snap.TopLeft.Equals(Case.Expected, 0.01) && Snap.X == Case.Target && Snap.Y == Case.Target);
	}
	FAcUiHudSnapResult Snap;
	Mode.Domain->SetGridSize(0);
	JumpBar->ResolveLayoutDragTopLeft(FVector2D(27.0, 507.0), Canvas, FrameSize, false, Snap);
	TestTrue(TEXT("Off still takes the left margin"), FMath::IsNearlyEqual(Snap.TopLeft.X, 24.0, 0.01) &&
		Snap.X == EAcUiHudSnapTarget::Margin);
	JumpBar->ResolveLayoutDragTopLeft(FVector2D(27.0, 507.0), Canvas, FrameSize, true, Snap);
	TestTrue(TEXT("and Alt still bypasses it"), FMath::IsNearlyEqual(Snap.TopLeft.X, 27.0, 0.01) && Snap.X == EAcUiHudSnapTarget::None);
	TestTrue(TEXT("Cancel"), Mode.Domain->Cancel());
	TestEqual(TEXT("Cancel keeps the grid: a machine setting, not the session's"), Mode.Domain->GetGridSize(), 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
