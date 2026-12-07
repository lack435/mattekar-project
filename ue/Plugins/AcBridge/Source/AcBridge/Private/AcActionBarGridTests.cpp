#include "AcActionBar.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcActionBarDomain.h"
#include "AcActionBarSlotWidget.h"
#include "AcEditHudDomain.h"
#include "AcHudLayoutTestViewport.h"
#include "AcHudResizeGripTestHelpers.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcUiPointerTestWindow.h"
#include "AcUiWindowManager.h"
#include "Components/ScrollBox.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Kit/AcUiButton.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

// #2528 S2: the spell bar resizes in Edit HUD as a grid and scrolls the way its element option says.

namespace AcActionBarGridTests
{
	constexpr uint32 Gid = 0x50000032u;
	const TCHAR* const Token = TEXT("v1-00000000000000f2");
	constexpr double Pitch = 54.0;

	FAcUiActionBarState SpellBar(int32 Count)
	{
		FAcUiActionBarState Bar;
		Bar.bValid = true;
		Bar.bSpellsValid = true;
		Bar.bCombatValid = true;
		Bar.Presentation = EAcUiActionBarPresentation::Spell;
		Bar.ActiveTab = 0;
		Bar.Tabs.SetNum(8);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FAcUiActionBarSpell& Spell = Bar.Tabs[0].Spells.AddDefaulted_GetRef();
			Spell.SpellId = 100 + Index;
			Spell.Name = FString::Printf(TEXT("Spell %d"), Index + 1);
		}
		Bar.Tabs[0].SourceCount = Count;
		return Bar;
	}

	/** A profile root of its own, Gid's profile active on a window manager, an Edit HUD domain on it, and the bar. */
	struct FBarMode
	{
		FHudLayoutTestViewport Viewport;
		FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("ActionBarGrid"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcEditHudDomain* EditHud = NewObject<UAcEditHudDomain>();
		UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
		FAcUiActionBarState Snapshot = SpellBar(30);
		UAcActionBarWidget* Bar = nullptr;

		FBarMode()
		{
			FAcLocalAccountScope Account;
			Account.Token = Token;
			Account.bWritable = true;
			WindowManager->GetLayoutProfiles().SetRoot(Root);
			WindowManager->ActivateLayoutProfile(Account, Gid);
			EditHud->ConnectForTesting(*WindowManager, Viewport.World, nullptr, Gid, []() { return false; });
			Bar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
			if (Bar)
			{
				WindowManager->Present(Bar);
				Bar->SetActionBarDomain(Domain);
			}
		}

		~FBarMode()
		{
			if (Bar)
			{
				Bar->RemoveFromParent();
			}
			EditHud->Deinitialize();
			WindowManager->GetLayoutProfiles().Deactivate();
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		}

		FString CharacterFileText() const
		{
			FString Text;
			FFileHelper::LoadFileToString(Text, *FPaths::Combine(Root, TEXT("Accounts"), Token, TEXT("Layout"),
				FString::Printf(TEXT("%08X.json"), Gid)));
			return Text;
		}

		FBox2D Frame() const
		{
			FBox2D Rect(ForceInit);
			Bar->GetFrameCanvasRect(Rect);
			return Rect;
		}

		FVector2D BottomLeft() const
		{
			const FBox2D Rect = Frame();
			return FVector2D(Rect.Min.X, Rect.Max.Y);
		}

		/** Spell Index's slot in absolute (Slate) space. */
		FGeometry SlotGeometry(int32 Index) const
		{
			const UAcActionBarSlotWidget* SlotWidget = Bar->GetSpellSlot(Index);
			return SlotWidget ? SlotWidget->GetCachedGeometry() : FGeometry();
		}

		/** A press on the grip, a move of Delta canvas layout units, and the release, as the pointer would make them. */
		bool DragGrip(const FVector2D& Delta) const
		{
			FAcHudPanelResizeFacts Facts;
			TSharedPtr<SWidget> Target;
			if (!Bar->FindLayoutResizePoint(Facts, Target) || !Bar->IsLayoutResizeHandleHit(Facts.PressScreen))
			{
				return false;
			}
			const auto Event = [](const FVector2D& Position, bool bHeld)
			{
				TSet<FKey> Pressed;
				if (bHeld)
				{
					Pressed.Add(EKeys::LeftMouseButton);
				}
				return FPointerEvent(0, 0, Position, Position, Pressed, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
			};
			UAcHudPanel& Panel = *Bar;
			const FVector2D Release = Facts.PressScreen + Delta * Facts.LayoutScale;
			if (!Panel.NativeOnPreviewMouseButtonDown(Panel.GetCachedGeometry(), Event(Facts.PressScreen, true)).IsEventHandled())
			{
				return false;
			}
			Panel.NativeOnMouseMove(Panel.GetCachedGeometry(), Event(Release, true));
			Panel.NativeOnMouseButtonUp(Panel.GetCachedGeometry(), Event(Release, false));
			return true;
		}
	};
}

// In Edit HUD the spell bar's top-right grip resizes it in whole slots, its bottom-left corner staying put even as its
// tab arrows leave the row for the header: dragged to 4x3 it fills down each column (spell 2 under spell 1), Done
// writes the slot area as its `size`; a second session's resize is undone by Cancel; Reset element puts back the 720
// bar. In melee stance the grip is not offered, and the combat pane keeps its 720.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarGridResizeTest,
	"Mattekar.UI.ActionBar.EditHudGripResizesTheGrid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarGridResizeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarGridTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted bar is skipped"));
		return true;
	}
	FBarMode Mode;
	if (!TestNotNull(TEXT("the bar is created"), Mode.Bar))
	{
		return false;
	}
	Mode.Domain->TestActionBar = &Mode.Snapshot;
	Mode.Bar->ApplyActionBar(Mode.Snapshot);
	const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	Window.Paint();
	TestEqual(TEXT("12x1 by default"), Mode.Bar->GetGridShape(), FIntPoint(12, 1));
	TestEqual(TEXT("720 wide, as ever"), Mode.Frame().GetSize().X, 720.0, 0.5);
	TestFalse(TEXT("locked, the grip is not there"), Mode.DragGrip(FVector2D(-8.0 * Pitch, -2.0 * Pitch)));
	if (!TestTrue(TEXT("Edit HUD opens"), Mode.EditHud->Begin()))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	TestTrue(TEXT("the bar keeps Size % beside its resize"), Mode.Bar->CanScaleElement());
	const FVector2D Corner = Mode.BottomLeft();
	if (!TestTrue(TEXT("the grip drags up and left"), Mode.DragGrip(FVector2D(-8.0 * Pitch, -2.0 * Pitch))))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	TestEqual(TEXT("to 4x3"), Mode.Bar->GetGridShape(), FIntPoint(4, 3));
	TestTrue(FString::Printf(TEXT("its bottom-left corner stayed put (%s to %s)"), *Corner.ToString(),
		*Mode.BottomLeft().ToString()), Mode.BottomLeft().Equals(Corner, 0.5));
	const FGeometry First = Mode.SlotGeometry(0);
	const FGeometry Second = Mode.SlotGeometry(1);
	const FGeometry Fourth = Mode.SlotGeometry(3);
	TestTrue(TEXT("filled down each column: spell 2 is under spell 1"),
		FMath::IsNearlyEqual(First.GetAbsolutePosition().X, Second.GetAbsolutePosition().X, 0.5f) &&
		Second.GetAbsolutePosition().Y > First.GetAbsolutePosition().Y + 10.0f);
	TestTrue(TEXT("and spell 4 starts the next column"), Fourth.GetAbsolutePosition().X > First.GetAbsolutePosition().X + 10.0f &&
		FMath::IsNearlyEqual(Fourth.GetAbsolutePosition().Y, First.GetAbsolutePosition().Y, 0.5f));
	const UAcUiButton* NextSpell = Mode.Bar->GetNextSpellButton();
	TestTrue(TEXT("the spell arrows went up into the header"), NextSpell && NextSpell->IsVisible() &&
		NextSpell->GetCachedGeometry().GetAbsolutePosition().Y < First.GetAbsolutePosition().Y);
	TestTrue(TEXT("Done"), Mode.EditHud->Done());
	const FString Written = Mode.CharacterFileText();
	TestTrue(FString::Printf(TEXT("Done wrote its slot area, 216x162, as its size: %s"), *Written),
		Written.Contains(TEXT("\"ActionBar\"")) && Written.Contains(TEXT("216")) && Written.Contains(TEXT("162")));

	// Another session: a resize, then Cancel.
	if (!TestTrue(TEXT("Edit HUD opens again"), Mode.EditHud->Begin()))
	{
		return false;
	}
	Window.Paint();
	TestTrue(TEXT("the grip drags right a slot"), Mode.DragGrip(FVector2D(Pitch, 0.0)));
	Window.Paint();
	TestEqual(TEXT("to 5x3"), Mode.Bar->GetGridShape(), FIntPoint(5, 3));
	TestTrue(TEXT("Cancel"), Mode.EditHud->Cancel());
	Window.Paint();
	Window.Paint();
	TestEqual(TEXT("Cancel puts back the saved 4x3"), Mode.Bar->GetGridShape(), FIntPoint(4, 3));
	TestTrue(TEXT("and the file still says 216x162"), Mode.CharacterFileText() == Written);

	// Reset element: the game default, today's bar.
	if (!TestTrue(TEXT("Edit HUD opens a third time"), Mode.EditHud->Begin()))
	{
		return false;
	}
	TestTrue(TEXT("Reset element"), Mode.EditHud->ResetElement(TEXT("ActionBar")));
	Window.Paint();
	Window.Paint();
	TestEqual(TEXT("puts it back at 12x1"), Mode.Bar->GetGridShape(), FIntPoint(12, 1));
	TestEqual(TEXT("720 wide"), Mode.Frame().GetSize().X, 720.0, 0.5);
	TestTrue(TEXT("Done"), Mode.EditHud->Done());

	// Melee stance: the combat pane keeps its 720 and the grip is not offered.
	Mode.Snapshot.Presentation = EAcUiActionBarPresentation::Melee;
	Mode.Bar->ApplyActionBar(Mode.Snapshot);
	if (!TestTrue(TEXT("Edit HUD opens a fourth time"), Mode.EditHud->Begin()))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	TestEqual(TEXT("the combat pane is 720 wide"), Mode.Frame().GetSize().X, 720.0, 0.5);
	FAcHudPanelResizeFacts Facts;
	TSharedPtr<SWidget> Target;
	TestFalse(TEXT("and offers no grip"), Mode.Bar->FindLayoutResizePoint(Facts, Target));
	TestTrue(TEXT("Cancel"), Mode.EditHud->Cancel());
	return true;
}

// The element option `scroll` = vertical turns the bar's scroll box up and down and fills it across each row; a drag
// near its bottom edge scrolls it down, and a drop on a spell scrolled into view lands by its row and half. The option
// `arrows` = hidden takes the spell arrows away. Cancel puts both back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarVerticalScrollTest,
	"Mattekar.UI.ActionBar.VerticalScrollOption",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarVerticalScrollTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarGridTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted bar is skipped"));
		return true;
	}
	FBarMode Mode;
	if (!TestNotNull(TEXT("the bar is created"), Mode.Bar))
	{
		return false;
	}
	Mode.Domain->TestActionBar = &Mode.Snapshot;
	Mode.Bar->ApplyActionBar(Mode.Snapshot);
	const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	Window.Paint();
	if (!TestTrue(TEXT("Edit HUD opens"), Mode.EditHud->Begin()))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	TestTrue(TEXT("the grip drags to 4x3"), Mode.DragGrip(FVector2D(-8.0 * Pitch, -2.0 * Pitch)));
	TestTrue(TEXT("Vertical"), Mode.EditHud->SetElementOption(TEXT("ActionBar"), TEXT("scroll"), 1));
	Window.Paint();
	Window.Paint();
	UScrollBox* Scroll = Mode.Bar->SpellScroll;
	if (!TestTrue(TEXT("the bar scrolls up and down"), Mode.Bar->IsVerticalScroll() && Scroll &&
		Scroll->GetOrientation() == Orient_Vertical))
	{
		return false;
	}
	TestEqual(TEXT("still 4x3"), Mode.Bar->GetGridShape(), FIntPoint(4, 3));
	const FGeometry First = Mode.SlotGeometry(0);
	const FGeometry Second = Mode.SlotGeometry(1);
	TestTrue(TEXT("filled across each row: spell 2 is right of spell 1"),
		FMath::IsNearlyEqual(First.GetAbsolutePosition().Y, Second.GetAbsolutePosition().Y, 0.5f) &&
		Second.GetAbsolutePosition().X > First.GetAbsolutePosition().X + 10.0f);
	TestTrue(TEXT("thirty spells in rows of four scroll"), Scroll->GetScrollOffsetOfEnd() > Pitch);
	TestEqual(TEXT("from the top"), Scroll->GetScrollOffset(), 0.0f);

	// A drag near the bottom edge scrolls down.
	const FGeometry& View = Scroll->GetCachedGeometry();
	const FVector2D NearBottom = FVector2D(View.LocalToAbsolute(FVector2D(View.GetLocalSize().X * 0.5, View.GetLocalSize().Y - 6.0)));
	Mode.Bar->ScrollSpellBarForDrag(NearBottom);
	TestTrue(TEXT("a drag near the bottom edge scrolls down"), Scroll->GetScrollOffset() > 0.0f);

	// Scrolled two rows down, spell 14 (row 3, column 2) is in view: its left half inserts before it, its right half after.
	Scroll->SetScrollOffset(static_cast<float>(2.0 * Pitch));
	Window.Paint();
	Window.Paint();
	const FGeometry Fourteenth = Mode.SlotGeometry(13);
	const FVector2D At = FVector2D(Fourteenth.GetAbsolutePosition());
	const FVector2D Size = FVector2D(Fourteenth.GetAbsoluteSize());
	TestTrue(TEXT("spell 14 is in view"), At.Y >= View.GetAbsolutePosition().Y - 0.5);
	TestEqual(TEXT("its left half inserts before it"), Mode.Bar->GetSpellInsertIndexAt(At + Size * FVector2D(0.25, 0.8)), 13);
	TestEqual(TEXT("its right half after it, whatever the height"),
		Mode.Bar->GetSpellInsertIndexAt(At + Size * FVector2D(0.75, 0.2)), 14);

	// Hidden spell arrows.
	TestTrue(TEXT("Spell arrows: Hidden"), Mode.EditHud->SetElementOption(TEXT("ActionBar"), TEXT("arrows"), 1));
	Window.Paint();
	const UAcUiButton* NextSpell = Mode.Bar->GetNextSpellButton();
	TestTrue(TEXT("the spell arrows are gone"), Mode.Bar->AreSpellArrowsShown() == false && NextSpell && !NextSpell->IsVisible());

	TestTrue(TEXT("Cancel"), Mode.EditHud->Cancel());
	Window.Paint();
	Window.Paint();
	TestTrue(TEXT("Cancel puts back the sideways scroll"), !Mode.Bar->IsVerticalScroll() &&
		Scroll->GetOrientation() == Orient_Horizontal);
	TestEqual(TEXT("the 12x1 bar"), Mode.Bar->GetGridShape(), FIntPoint(12, 1));
	TestTrue(TEXT("and its arrows"), Mode.Bar->AreSpellArrowsShown() && NextSpell && NextSpell->IsVisible());
	return true;
}

// Against the canvas's right edge, a 12x1 bar has no room for a 13th slot in its row (its arrows take 60 units), but
// grown to two rows its arrows go up into the header, and the room they leave takes a 13th column: 13x2.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarGridRoomTest,
	"Mattekar.UI.ActionBar.GripUsesRoomTheArrowsLeave",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarGridRoomTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarGridTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted bar is skipped"));
		return true;
	}
	FBarMode Mode;
	if (!TestNotNull(TEXT("the bar is created"), Mode.Bar))
	{
		return false;
	}
	Mode.Domain->TestActionBar = &Mode.Snapshot;
	Mode.Bar->ApplyActionBar(Mode.Snapshot);
	const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	Window.Paint();
	if (!TestTrue(TEXT("Edit HUD opens"), Mode.EditHud->Begin()))
	{
		return false;
	}
	Window.Paint();
	TestTrue(TEXT("the bar goes to the right edge"), Mode.Bar->SetHudLayoutScreenPosition(FVector2D(1200.0, 800.0), false));
	Window.Paint();
	Window.Paint();
	TestEqual(TEXT("its right edge is the canvas's"), Mode.Frame().Max.X, 1920.0, 0.5);
	TestTrue(TEXT("the grip drags up and right"), Mode.DragGrip(FVector2D(Pitch * 1.2, -Pitch)));
	Window.Paint();
	Window.Paint();
	TestEqual(TEXT("13x2: the column the row arrows' room makes"), Mode.Bar->GetGridShape(), FIntPoint(13, 2));
	TestTrue(FString::Printf(TEXT("still on the canvas (%s)"), *Mode.Frame().ToString()), Mode.Frame().Max.X <= 1920.5);
	TestTrue(TEXT("Cancel"), Mode.EditHud->Cancel());
	return true;
}

// #2584 (review 29: "spellbar, similar issue with the grab handle being tiny"): in Edit HUD the spell bar's grip sits
// above the frame in the name bar's row, clear of the slots, the frame, the name bar and its settings button, at least
// 20 px on screen and found by the pointer, at 1920x1080 and at 1280x720 with UI Scale 0.75: at the default 12x1, at
// 1x1 (a frame narrower than its name bar), at 1x1 against the canvas's right edge (the row then runs from the right:
// the grip at the edge, the name bar before it), and at 1x1 against the canvas's top and in its top-right corner (no
// room above: the grip beside the frame), always on the canvas; Cancel puts the bar back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarGripClearTest,
	"Mattekar.UI.ActionBar.EditHudGripClearOfTheSlots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarGripClearTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarGridTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted bar is skipped"));
		return true;
	}
	struct FCase
	{
		FIntPoint Pixels;
		float UiScale = 1.0f;
	};
	for (const FCase& Case : {FCase{FIntPoint(1920, 1080), 1.0f}, FCase{FIntPoint(1280, 720), 0.75f}})
	{
		const float PaintScale = AcHudResizeGripTests::PaintScaleFor(Case.Pixels, Case.UiScale);
		const FString At = FString::Printf(TEXT("%dx%d at UI Scale %.2f (paint scale %.3f)"), Case.Pixels.X, Case.Pixels.Y,
			Case.UiScale, PaintScale);
		FBarMode Mode;
		if (!TestNotNull(At + TEXT(": the bar is created"), Mode.Bar))
		{
			return false;
		}
		Mode.Domain->TestActionBar = &Mode.Snapshot;
		Mode.Bar->ApplyActionBar(Mode.Snapshot);
		const AcUiPointerTests::FUiPointerTestWindow Window(Mode.Viewport.Layer, Case.Pixels, PaintScale);
		Window.Paint();
		Window.Paint();
		if (!TestTrue(At + TEXT(": Edit HUD opens"), Mode.EditHud->Begin()))
		{
			return false;
		}
		Window.Paint();
		Window.Paint();
		const auto ClearOf = [&Mode]()
		{
			TArray<FString> Names = {TEXT("SpellSlotArea"), TEXT("HudDragHandle"), TEXT("HudElementSettingsBox")};
			for (int32 Index = 0; const UAcActionBarSlotWidget* SlotWidget = Mode.Bar->GetSpellSlot(Index); ++Index)
			{
				Names.Add(SlotWidget->GetName());
			}
			return Names;
		};
		const auto ExpectClear = [this, &Mode, &Window, &ClearOf, PaintScale](const FString& Where)
		{
			FBox2D Grip(ForceInit);
			if (!AcHudResizeGripTests::ExpectGripClear(*this, Where, *Mode.Bar, Window, ClearOf(), Grip))
			{
				return;
			}
			const FBox2D Frame(Mode.Frame().Min * PaintScale, Mode.Frame().Max * PaintScale);
			TestFalse(FString::Printf(TEXT("%s: the grip (%s) is outside the frame (%s)"), *Where, *Grip.ToString(),
				*Frame.ToString()), AcHudResizeGripTests::Overlaps(Grip, Frame));
			TestTrue(FString::Printf(TEXT("%s: the grip (%s) is on the canvas"), *Where, *Grip.ToString()),
				Grip.Min.X >= -0.5 && Grip.Min.Y >= -0.5 && Grip.Max.X <= Window.Size.X + 0.5);
		};
		ExpectClear(At + TEXT(", 12x1"));
		if (!TestTrue(At + TEXT(": the grip drags to 1x1"), Mode.DragGrip(FVector2D(-11.0 * Pitch, 0.0))))
		{
			return false;
		}
		Window.Paint();
		Window.Paint();
		TestEqual(At + TEXT(": 1x1"), Mode.Bar->GetGridShape(), FIntPoint(1, 1));
		TestTrue(FString::Printf(TEXT("%s: the frame narrowed (the grip holds no width: %s)"), *At,
			*Mode.Frame().GetSize().ToString()), Mode.Frame().GetSize().X < 200.0);
		ExpectClear(At + TEXT(", 1x1"));
		TestTrue(At + TEXT(": the bar goes to the right edge"), Mode.Bar->SetHudLayoutScreenPosition(
			FVector2D(Case.Pixels.X, Case.Pixels.Y * 0.5), false));
		Window.Paint();
		Window.Paint();
		ExpectClear(At + TEXT(", 1x1 at the right edge"));
		// No room above the frame (the canvas's top): the grip goes beside it, under the name bar's row.
		TestTrue(At + TEXT(": the bar goes to the top edge"), Mode.Bar->SetHudLayoutScreenPosition(
			FVector2D(Case.Pixels.X * 0.5, 0.0), false));
		Window.Paint();
		Window.Paint();
		TestEqual(At + TEXT(": its top is the canvas's"), Mode.Frame().Min.Y, 0.0, 0.5);
		ExpectClear(At + TEXT(", 1x1 at the top edge"));
		TestTrue(At + TEXT(": the bar goes to the top-right corner"), Mode.Bar->SetHudLayoutScreenPosition(
			FVector2D(Case.Pixels.X, 0.0), false));
		Window.Paint();
		Window.Paint();
		ExpectClear(At + TEXT(", 1x1 in the top-right corner"));
		TestTrue(At + TEXT(": Cancel"), Mode.EditHud->Cancel());
		Window.Paint();
		TestEqual(At + TEXT(": Cancel puts back 12x1"), Mode.Bar->GetGridShape(), FIntPoint(12, 1));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS