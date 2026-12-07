#include "AcActionBar.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcActionBarDomain.h"
#include "AcActionBarSlotWidget.h"
#include "AcHudLayoutTestViewport.h"
#include "AcSpellDragOperation.h"
#include "AcUiWindowManager.h"
#include "Components/ScrollBox.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiTabStrip.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #2248: the spell bar keeps its row on an empty tab (its width, the eight tab numbers, empty slots and a drop
// that lands), and a tab with more spells than the bar shows scrolls, a drop while scrolled landing where the
// pointer is.

namespace AcActionBarScrollTests
{
	FAcUiActionBarState SpellBar(int32 Count, int32 ActiveTab)
	{
		FAcUiActionBarState Bar;
		Bar.bValid = true;
		Bar.bSpellsValid = true;
		Bar.Presentation = EAcUiActionBarPresentation::Spell;
		Bar.ActiveTab = ActiveTab;
		Bar.Tabs.SetNum(8);
		FAcUiActionBarTab& Tab = Bar.Tabs[ActiveTab];
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FAcUiActionBarSpell& Spell = Tab.Spells.AddDefaulted_GetRef();
			Spell.SpellId = 100 + Index;
			Spell.Name = FString::Printf(TEXT("Spell %d"), Index + 1);
		}
		Tab.SourceCount = Count;
		return Bar;
	}

	UAcSpellDragOperation* Drag(int64 SpellId)
	{
		UAcSpellDragOperation* Operation = NewObject<UAcSpellDragOperation>();
		Operation->SpellId = SpellId;
		Operation->Source = EAcSpellDragSource::Spellbook;
		return Operation;
	}

	/** A placed favorite as the bridge was asked for it. */
	struct FPlaced
	{
		uint32 SpellId = 0;
		uint32 Tab = 0;
		uint32 Position = 0;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarEmptyTabTest,
	"Mattekar.UI.ActionBar.EmptyTabKeepsBar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarEmptyTabTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarScrollTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted bar is not measured"));
		return true;
	}
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	FAcUiActionBarState Snapshot = SpellBar(3, 0);
	Domain->TestActionBar = &Snapshot;
	TArray<FPlaced> Placed;
	Domain->TestFavoriteSender = [&Placed](uint32 Op, uint32 SpellId, uint32 Tab, uint32 Position, uint32 Count,
		uint32 /* SourceTabPlusOne */)
	{
		(void)Count;
		if (Op == AC_SPELL_FAVORITE_OP_PLACE)
		{
			Placed.Add({SpellId, Tab, Position});
		}
		return 2u;
	};
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcActionBarWidget* Bar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), Bar))
	{
		return false;
	}
	ON_SCOPE_EXIT { Bar->RemoveFromParent(); };
	Manager->Present(Bar);
	Bar->SetActionBarDomain(Domain);
	const FIntPoint Size(1920, 1080);
	const auto Paint = [&Viewport, &Size]()
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, Size);
		}
	};
	Bar->ApplyActionBar(Snapshot);
	Paint();
	const FAcHudPanelLayoutFacts Full = Bar->MeasureLayoutFacts();
	if (!TestTrue(TEXT("a tab of three spells is laid out"), Full.bHasLiveRect))
	{
		return false;
	}
	TestEqual(TEXT("720 wide"), Full.LiveRectLocal.GetSize().X, 720.0, 0.5);
	TestEqual(TEXT("its row filled with empty slots after the spells"), Bar->ShownWellCount, 9);

	Snapshot = SpellBar(0, 1);
	Bar->ApplyActionBar(Snapshot);
	Paint();
	const FAcHudPanelLayoutFacts Empty = Bar->MeasureLayoutFacts();
	TestTrue(FString::Printf(TEXT("an empty tab keeps the bar's size (%.1f x %.1f, was %.1f x %.1f)"),
		Empty.LiveRectLocal.GetSize().X, Empty.LiveRectLocal.GetSize().Y, Full.LiveRectLocal.GetSize().X,
		Full.LiveRectLocal.GetSize().Y), Empty.bHasLiveRect && Empty.LiveRectLocal.GetSize().Equals(Full.LiveRectLocal.GetSize(), 0.5));
	TestEqual(TEXT("with a whole row of empty slots"), Bar->ShownWellCount, 12);
	UAcUiTabStrip* Tabs = Bar->GetSpellTabStrip();
	if (TestTrue(TEXT("and its eight tab numbers"), Tabs && Tabs->GetTabCount() == 8))
	{
		for (int32 Tab = 0; Tab < 8; ++Tab)
		{
			const UButton* Button = Tabs->GetTabButton(Tab);
			TestTrue(FString::Printf(TEXT("tab %d is laid out"), Tab + 1), Button &&
				Button->GetCachedGeometry().GetLocalSize().X > 8.0f && Button->GetCachedGeometry().GetLocalSize().Y > 8.0f);
		}
		TestEqual(TEXT("the empty tab is the open one"), Tabs->GetSelectedIndex(), 1);
	}
	// A drop anywhere over the row lands at the tab's start (PLACE at 0: the append).
	const FGeometry& Row = Bar->SpellScroll->GetCachedGeometry();
	const FVector2D Middle = Row.GetAbsolutePosition() + Row.GetAbsoluteSize() * 0.5;
	const int32 Index = Bar->GetSpellInsertIndexAt(Middle);
	TestEqual(TEXT("the pointer over the empty row is the tab's start"), Index, 0);
	TestTrue(TEXT("a learned spell's drop is accepted"), Bar->DeliverSpellDrop(*Drag(50), Index) == EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("and asks for it at the empty tab's start"), Placed.Num() == 1 && Placed[0].SpellId == 50u &&
		Placed[0].Tab == 1u && Placed[0].Position == 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarScrollTest,
	"Mattekar.UI.ActionBar.LongTabScrolls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarScrollTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarScrollTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted bar is not measured"));
		return true;
	}
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	FAcUiActionBarState Snapshot = SpellBar(20, 0);
	Domain->TestActionBar = &Snapshot;
	TArray<FPlaced> Placed;
	Domain->TestFavoriteSender = [&Placed](uint32 Op, uint32 SpellId, uint32 Tab, uint32 Position, uint32 Count,
		uint32 /* SourceTabPlusOne */)
	{
		(void)Count;
		if (Op == AC_SPELL_FAVORITE_OP_PLACE)
		{
			Placed.Add({SpellId, Tab, Position});
		}
		return 2u;
	};
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcActionBarWidget* Bar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), Bar))
	{
		return false;
	}
	ON_SCOPE_EXIT { Bar->RemoveFromParent(); };
	Manager->Present(Bar);
	Bar->SetActionBarDomain(Domain);
	const FIntPoint Size(1920, 1080);
	const auto Paint = [&Viewport, &Size]()
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, Size);
		}
	};
	Bar->ApplyActionBar(Snapshot);
	Paint();
	UScrollBox* Scroll = Bar->SpellScroll;
	const FAcHudPanelLayoutFacts Facts = Bar->MeasureLayoutFacts();
	TestEqual(TEXT("twenty spells keep the 720 bar"), Facts.LiveRectLocal.GetSize().X, 720.0, 0.5);
	TestTrue(FString::Printf(TEXT("and fit its zone's height with the scroll bar (%.1f)"), Facts.LiveRectLocal.GetSize().Y),
		Facts.LiveRectLocal.GetSize().Y <= 108.0 + 0.5);
	const double ScrollingHeight = Facts.LiveRectLocal.GetSize().Y;
	TestEqual(TEXT("no empty slots past a full row"), Bar->ShownWellCount, 0);
	if (!TestTrue(TEXT("the bar scrolls"), Scroll && Scroll->GetScrollOffsetOfEnd() > 100.0f))
	{
		return false;
	}
	TestEqual(TEXT("it starts at its first spell"), Scroll->GetScrollOffset(), 0.0f);

	// #2335: the slots abut, so a slot is 54 units of the scroll. Scroll by five and a half slots, off a slot's edge.
	constexpr float Pitch = 54.0f;
	Scroll->SetScrollOffset(5.5f * Pitch);
	Paint();
	TestTrue(TEXT("scrolled by five and a half slots"), FMath::IsNearlyEqual(Scroll->GetScrollOffset(), 5.5f * Pitch, 0.5f));
	// The pointer over slot 9's left half (now the bar's fourth place) inserts before it, at 8.
	const UAcActionBarSlotWidget* Ninth = Bar->GetSpellSlot(8);
	if (!TestNotNull(TEXT("slot 9"), Ninth))
	{
		return false;
	}
	const FGeometry& Slot = Ninth->GetCachedGeometry();
	const FGeometry& Row = Scroll->GetCachedGeometry();
	TestTrue(TEXT("slot 9 is in view now"), Slot.GetAbsolutePosition().X >= Row.GetAbsolutePosition().X &&
		Slot.GetAbsolutePosition().X + Slot.GetAbsoluteSize().X <= Row.GetAbsolutePosition().X + Row.GetAbsoluteSize().X);
	const FVector2D LeftHalf = Slot.GetAbsolutePosition() + Slot.GetAbsoluteSize() * FVector2D(0.25, 0.5);
	const int32 Index = Bar->GetSpellInsertIndexAt(LeftHalf);
	TestEqual(TEXT("the pointer there inserts before slot 9"), Index, 8);
	// Its right half inserts after it, at 9, and so does slot 10's left half: the edge they share has no gap.
	TestEqual(TEXT("the pointer over slot 9's right half inserts after it"),
		Bar->GetSpellInsertIndexAt(Slot.GetAbsolutePosition() + Slot.GetAbsoluteSize() * FVector2D(0.75, 0.5)), 9);
	if (const UAcActionBarSlotWidget* Tenth = Bar->GetSpellSlot(9))
	{
		const FGeometry& Next = Tenth->GetCachedGeometry();
		TestEqual(TEXT("slot 10 starts where slot 9 ends"), static_cast<double>(Next.GetAbsolutePosition().X),
			static_cast<double>(Slot.GetAbsolutePosition().X + Slot.GetAbsoluteSize().X), 0.5);
		TestEqual(TEXT("the pointer over slot 10's left half inserts before it"),
			Bar->GetSpellInsertIndexAt(Next.GetAbsolutePosition() + Next.GetAbsoluteSize() * FVector2D(0.25, 0.5)), 9);
	}
	// A slot cut off by the bar's left edge still maps: the pointer just inside the row, over slot 6's visible
	// half (its left half scrolled away), inserts after it. The slots scrolled out of view are culled from the paint
	// and keep the geometry they were last painted at, over this very place: the mapping never reads it (#2335).
	TestEqual(TEXT("the pointer at the row's left edge, over slot 6's right half, inserts after it"),
		Bar->GetSpellInsertIndexAt(FVector2D(Row.GetAbsolutePosition().X + 6.0, Slot.GetAbsolutePosition().Y + 10.0)), 6);
	TestTrue(TEXT("a drop there is accepted"), Bar->DeliverSpellDrop(*Drag(999), Index) == EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("and asks for position 8"), Placed.Num() == 1 && Placed[0].SpellId == 999u && Placed[0].Position == 8u);

	// Another tab opens at its start; a short one keeps the bar's height (the scroll bar's room stays).
	Snapshot = SpellBar(20, 2);
	Bar->ApplyActionBar(Snapshot);
	TestEqual(TEXT("another tab opens at its first spell"), Scroll->GetScrollOffset(), 0.0f);
	Snapshot = SpellBar(2, 3);
	Bar->ApplyActionBar(Snapshot);
	Paint();
	TestEqual(TEXT("a tab that fits is as tall as one that scrolls"), Bar->MeasureLayoutFacts().LiveRectLocal.GetSize().Y,
		ScrollingHeight, 0.5);
	return true;
}

// #2318: a switch between a tab that scrolls and an empty one never moves the bar, not even for the frame right
// after it. The scroll bar's own visibility follows a frame behind its content (SScrollBox sets its state as it
// ticks), so a row whose height followed it jumped up and back for a frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarTabSwitchHeightTest,
	"Mattekar.UI.ActionBar.TabSwitchKeepsHeight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarTabSwitchHeightTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarScrollTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted bar is not measured"));
		return true;
	}
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	FAcUiActionBarState Snapshot = SpellBar(20, 0);
	Domain->TestActionBar = &Snapshot;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcActionBarWidget* Bar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), Bar))
	{
		return false;
	}
	ON_SCOPE_EXIT { Bar->RemoveFromParent(); };
	Manager->Present(Bar);
	Bar->SetActionBarDomain(Domain);
	const FIntPoint Size(1920, 1080);
	Bar->ApplyActionBar(Snapshot);
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		PaintHudLayoutTestViewport(Viewport, Size);
	}
	const FAcHudPanelLayoutFacts Settled = Bar->MeasureLayoutFacts();
	if (!TestTrue(TEXT("the scrolling tab is laid out"), Settled.bHasLiveRect &&
		Bar->SpellScroll && Bar->SpellScroll->GetScrollOffsetOfEnd() > 100.0f))
	{
		return false;
	}
	TestEqual(TEXT("its frame is as tall as it asks to be"), Settled.LiveRectLocal.GetSize().Y, Settled.CurrentSize.Y, 0.5);
	const auto Check = [this, Bar, &Settled](const TCHAR* When)
	{
		const FAcHudPanelLayoutFacts Facts = Bar->MeasureLayoutFacts();
		TestEqual(FString::Printf(TEXT("%s: the desired height"), When), Facts.CurrentSize.Y, Settled.CurrentSize.Y, 0.5);
		TestTrue(FString::Printf(TEXT("%s: the frame (%.1f,%.1f %.1fx%.1f, was %.1f,%.1f %.1fx%.1f)"), When,
			Facts.LiveRectLocal.Min.X, Facts.LiveRectLocal.Min.Y, Facts.LiveRectLocal.GetSize().X, Facts.LiveRectLocal.GetSize().Y,
			Settled.LiveRectLocal.Min.X, Settled.LiveRectLocal.Min.Y, Settled.LiveRectLocal.GetSize().X,
			Settled.LiveRectLocal.GetSize().Y), Facts.bHasLiveRect &&
			Facts.LiveRectLocal.Min.Equals(Settled.LiveRectLocal.Min, 0.5) &&
			Facts.LiveRectLocal.GetSize().Equals(Settled.LiveRectLocal.GetSize(), 0.5));
	};
	for (int32 Round = 0; Round < 2; ++Round)
	{
		// To the empty tab: the frame right after the switch, then settled; and back.
		Snapshot = SpellBar(0, 1);
		Bar->ApplyActionBar(Snapshot);
		PaintHudLayoutTestViewport(Viewport, Size);
		Check(TEXT("the frame after a switch to the empty tab"));
		PaintHudLayoutTestViewport(Viewport, Size);
		PaintHudLayoutTestViewport(Viewport, Size);
		Check(TEXT("the empty tab, settled"));
		Snapshot = SpellBar(20, 0);
		Bar->ApplyActionBar(Snapshot);
		PaintHudLayoutTestViewport(Viewport, Size);
		Check(TEXT("the frame after a switch back to the scrolling tab"));
		PaintHudLayoutTestViewport(Viewport, Size);
		PaintHudLayoutTestViewport(Viewport, Size);
		Check(TEXT("the scrolling tab, settled"));
	}
	return true;
}

// #2335 (review 24): the spell bar's slots abut with no gap, as the Inventory's do: each slot is the 54 unit tile and
// the next starts where it ends, so the pitch is the slot's size; the 720 bar shows twelve of them between its tab
// arrows (#2412), which sit at the row's ends inside the bar, level with the slots and clear of them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarSlotPitchTest,
	"Mattekar.UI.ActionBar.SlotPitchIsSlotSize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarSlotPitchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarScrollTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted bar is not measured"));
		return true;
	}
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	FAcUiActionBarState Snapshot = SpellBar(12, 0);
	Domain->TestActionBar = &Snapshot;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcActionBarWidget* Bar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), Bar))
	{
		return false;
	}
	ON_SCOPE_EXIT { Bar->RemoveFromParent(); };
	Manager->Present(Bar);
	Bar->SetActionBarDomain(Domain);
	const FIntPoint Size(1280, 720);
	Bar->ApplyActionBar(Snapshot);
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		PaintHudLayoutTestViewport(Viewport, Size);
	}
	TestEqual(TEXT("the bar keeps its 720 width"), Bar->MeasureLayoutFacts().LiveRectLocal.GetSize().X, 720.0, 0.5);
	for (int32 Index = 0; Index < 12; ++Index)
	{
		const UAcActionBarSlotWidget* SlotWidget = Bar->GetSpellSlot(Index);
		if (!TestNotNull(FString::Printf(TEXT("slot %d"), Index + 1), SlotWidget))
		{
			return false;
		}
		const FGeometry& Geometry = SlotWidget->GetCachedGeometry();
		TestEqual(FString::Printf(TEXT("slot %d is the 54 unit tile"), Index + 1), static_cast<double>(Geometry.GetLocalSize().X), 54.0, 0.01);
		if (const UAcActionBarSlotWidget* Next = Bar->GetSpellSlot(Index + 1))
		{
			TestEqual(FString::Printf(TEXT("slot %d's pitch is its size"), Index + 1),
				static_cast<double>(Next->GetCachedGeometry().GetAbsolutePosition().X - Geometry.GetAbsolutePosition().X),
				static_cast<double>(Geometry.GetAbsoluteSize().X), 0.01);
		}
	}
	// Twelve spells fill the row exactly: the bar does not scroll, and no empty slot follows.
	TestTrue(TEXT("twelve spells fit without scrolling"), Bar->SpellScroll && Bar->SpellScroll->GetScrollOffsetOfEnd() <= 0.0f);
	TestEqual(TEXT("and leave no empty slots"), Bar->ShownWellCount, 0);
	// #2412: the arrows at the ends, inside the bar's frame, level with the slots and clear of them.
	const UAcUiButton* Previous = Bar->GetPreviousSpellButton();
	const UAcUiButton* Next = Bar->GetNextSpellButton();
	const UAcActionBarSlotWidget* FirstSlot = Bar->GetSpellSlot(0);
	const UAcActionBarSlotWidget* LastSlot = Bar->GetSpellSlot(11);
	if (!TestTrue(TEXT("both spell arrows and the row's ends"), Previous && Next && FirstSlot && LastSlot))
	{
		return false;
	}
	const FGeometry& BarGeometry = Bar->SpellScroll->GetCachedGeometry();
	const double Scale = BarGeometry.GetAbsoluteSize().X / FMath::Max(BarGeometry.GetLocalSize().X, 1.0f);
	const FVector2D PreviousAt = Previous->GetCachedGeometry().GetAbsolutePosition();
	const FVector2D PreviousSize = Previous->GetCachedGeometry().GetAbsoluteSize();
	const FVector2D NextAt = Next->GetCachedGeometry().GetAbsolutePosition();
	const FVector2D NextSize = Next->GetCachedGeometry().GetAbsoluteSize();
	const FVector2D FirstAt = FirstSlot->GetCachedGeometry().GetAbsolutePosition();
	const FVector2D LastEnd = LastSlot->GetCachedGeometry().GetAbsolutePosition() + LastSlot->GetCachedGeometry().GetAbsoluteSize();
	TestEqual(TEXT("the previous arrow is 29 units wide"), PreviousSize.X / Scale, 29.0, 0.5);
	TestEqual(TEXT("as tall as a slot"), PreviousSize.Y / Scale, 54.0, 0.5);
	TestTrue(TEXT("the previous arrow is left of the first slot"), PreviousAt.X + PreviousSize.X <= FirstAt.X + 0.01);
	TestTrue(TEXT("the next arrow right of the last"), NextAt.X >= LastEnd.X - 0.01);
	TestEqual(TEXT("level with the slots"), PreviousAt.Y, FirstAt.Y, 0.5);
	TestEqual(TEXT("both of them"), NextAt.Y, FirstAt.Y, 0.5);
	const FVector2D FrameAt = Bar->SpellScroll->GetParent()->GetCachedGeometry().GetAbsolutePosition();
	const FVector2D FrameEnd = FrameAt + Bar->SpellScroll->GetParent()->GetCachedGeometry().GetAbsoluteSize();
	TestTrue(TEXT("both inside the row"), PreviousAt.X >= FrameAt.X - 0.01 && NextAt.X + NextSize.X <= FrameEnd.X + 0.01);
	return true;
}

#endif
