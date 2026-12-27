#include "AcSpellBarWindows.h"
#include "AcTestScratch.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcBridgeInputWriter.h"
#include "AcActionBarMetrics.h"
#include "AcActionBarSlotWidget.h"
#include "AcBridgeInputWriter.h"
#include "AcHudLayoutTestViewport.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcNativePlayerState.h"
#include "AcNotificationsDomain.h"
#include "AcSpellDragOperation.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Kit/AcUiItemSlot.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #2590 PR5: gaps between spells in Split mode, through the spell bar as the player meets it: the profile's cells drawn
// as empty wells among the spells, a spell removed elsewhere leaving a gap, a slide into a gap that keeps the server's
// order sending nothing, an order-changing drop sending one PLACE_IN_TAB at the right position (its cells kept once
// APPLIED, dropped on a refusal), a move from another tab naming its source, the arrows and the slot keys skipping gaps.

namespace AcSpellBarGapsTests
{
	constexpr uint32 Gid = 0x50000041u;

	void Fill(FAcUiActionBarState& State, int32 Tab, const TArray<int64>& Ids)
	{
		State.Tabs[Tab].Spells.Reset();
		for (const int64 Id : Ids)
		{
			FAcUiActionBarSpell& Spell = State.Tabs[Tab].Spells.AddDefaulted_GetRef();
			Spell.SpellId = Id;
			Spell.Name = FString::Printf(TEXT("Spell %lld"), Id);
		}
		State.Tabs[Tab].SourceCount = State.Tabs[Tab].Spells.Num();
	}

	/** The spell bar in magic stance, tab 1 open: tab 1 {10, 20}, tab 2 {30, 40}. */
	FAcUiActionBarState Bar()
	{
		FAcUiActionBarState State;
		State.bValid = true;
		State.bSpellsValid = true;
		State.bCombatValid = true;
		State.Presentation = EAcUiActionBarPresentation::Spell;
		State.ActiveTab = 0;
		State.Tabs.SetNum(8);
		Fill(State, 0, {10, 20});
		Fill(State, 1, {30, 40});
		return State;
	}

	/** The split spell bar on a painted test viewport, its character file holding ActionBarJson as the ActionBar entry. */
	struct FFixture
	{
		FString Root = FPaths::Combine(AcTestScratch::Dir(), TEXT("SpellBarGaps"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
		UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
		UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>(GetTransientPackage());
		FAcUiActionBarState Snapshot = Bar();
		UAcActionBarWidget* SpellBar = nullptr;
		TArray<FString> Sent;
		uint32 NextSeq = 2u;
		int32 Posted = 0;

		explicit FFixture(const FString& ActionBarJson)
		{
			FAcLocalAccountScope Scope;
			Scope.Token = TEXT("v1-00000000000000cb");
			Scope.bWritable = true;
			FFileHelper::SaveStringToFile(FString::Printf(
				TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"inherits\":true,\"panels\":{\"ActionBar\":%s}}"),
				*ActionBarJson),
				*FPaths::Combine(Root, TEXT("Accounts"), Scope.Token, TEXT("Layout"), FString::Printf(TEXT("%08X.json"), Gid)),
				FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			Manager->GetLayoutProfiles().SetRoot(Root);
			Manager->ActivateLayoutProfile(Scope, Gid);
			Domain->SetNotificationsForTesting(Notifications);
			Notifications->OnPosted().AddLambda([this](const FText&) { ++Posted; });
			Windows().BindForTesting(Viewport.World, Manager);
			SpellBar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
			SpellBar->SetActionBarDomain(Domain);
			Manager->Present(SpellBar);
			Domain->BindForTesting(SpellBar, &Snapshot);
			Tick();
		}

		~FFixture()
		{
			Windows().Teardown();
			SpellBar->RemoveFromParent();
			Domain->BindForTesting(nullptr, nullptr);
			Manager->GetLayoutProfiles().Deactivate();
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		}

		uint32 Next()
		{
			const uint32 Seq = NextSeq;
			NextSeq += 2u;
			return Seq;
		}

		UAcSpellBarWindows& Windows() const { return Domain->EnsureSpellBarWindows(); }

		/** The domain's tick (the windows follow the mode and the bar), then the bar shows the snapshot and paints. */
		void Tick() const
		{
			Windows().TickWindows(true);
			Windows().TickDispatch(FPlatformTime::Seconds());
			SpellBar->RefreshSplitView();
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}

		/** Tab (1-8)'s cells as the profile holds them ("none" without). */
		FString SavedCells(int32 Tab) const
		{
			const FAcLayoutEntry* Entry = Manager->GetLayoutProfiles().Find(AcLayoutProfileFormat::SpellBarPanelKey);
			TArray<FAcLayoutSpellTab> Tabs;
			if (Entry != nullptr && Entry->FindSpellTabs(Tabs))
			{
				for (const FAcLayoutSpellTab& Held : Tabs)
				{
					if (Held.Tab == Tab && Held.bHasCells)
					{
						return Show(Held.Cells);
					}
				}
			}
			return TEXT("none");
		}

		/** A spell's drag as a slot of tab SourceTab (INDEX_NONE: the spellbook) makes it. */
		UAcSpellDragOperation* Drag(int64 SpellId, int32 SourceTab) const
		{
			UAcSpellDragOperation* Operation = NewObject<UAcSpellDragOperation>(GetTransientPackage());
			Operation->SpellId = SpellId;
			Operation->Source = SourceTab == INDEX_NONE ? EAcSpellDragSource::Spellbook : EAcSpellDragSource::ActionBar;
			Operation->SourceTab = SourceTab;
			return Operation;
		}

		/** Where slot Index sits on the bar's grid (layout units). */
		FVector2D SlotPosition(int32 Index) const
		{
			const UAcActionBarSlotWidget* SlotWidget = SpellBar->GetSpellSlot(Index);
			const UCanvasPanelSlot* CanvasSlot = SlotWidget != nullptr ? Cast<UCanvasPanelSlot>(SlotWidget->Slot) : nullptr;
			return CanvasSlot != nullptr ? CanvasSlot->GetPosition() : FVector2D(-1.0, -1.0);
		}

		static FString Show(const TArray<int32>& Cells)
		{
			TArray<FString> Parts;
			for (const int32 Cell : Cells)
			{
				Parts.Add(Cell == 0 ? TEXT("_") : FString::FromInt(Cell));
			}
			return FString::Join(Parts, TEXT(" "));
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarGapsTest,
	"Mattekar.UI.ActionBar.SplitGaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarGapsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSpellBarGapsTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the spell bar gap checks are skipped"));
		return true;
	}
	// Saved at login: tab 1's cells 10 _ 99 20, where 99 is a spell this character no longer has on the tab.
	FFixture Fixture(TEXT(R"({"spellBarMode":"split","spellTabs":[{"tab":1,"cells":[10,0,99,20]}]})"));
	UAcActionBarWidget* SpellBar = Fixture.SpellBar;
	const double Pitch = AcActionBarMetrics::SlotSize;
	Fixture.Domain->TestSpellTabSender = [&Fixture](uint32 Tab)
	{
		Fixture.Sent.Add(FString::Printf(TEXT("tab %u"), Tab));
		return Fixture.Next();
	};
	Fixture.Domain->TestFavoriteSender = [&Fixture](uint32 Op, uint32 SpellId, uint32 Tab, uint32 Position, uint32 Count,
		uint32 SourceTabPlusOne)
	{
		Fixture.Sent.Add(Op == AC_SPELL_FAVORITE_OP_PLACE_IN_TAB
			? FString::Printf(TEXT("place-in-tab %u tab %u at %u count %u%s"), SpellId, Tab, Position, Count,
				SourceTabPlusOne != 0u ? *FString::Printf(TEXT(" from %u"), SourceTabPlusOne - 1u) : TEXT(""))
			: FString::Printf(TEXT("op %u %u tab %u at %u"), Op, SpellId, Tab, Position));
		return Fixture.Next();
	};
	Fixture.Domain->TestSpellCastSender = [&Fixture](int64 SpellId)
	{
		Fixture.Sent.Add(FString::Printf(TEXT("cast %lld"), SpellId));
		return true;
	};
	Fixture.Domain->TestSpellSelectionSender = [&Fixture](int64 SpellId)
	{
		Fixture.Sent.Add(FString::Printf(TEXT("select %lld"), SpellId));
		return true;
	};
	const auto Answer = [&Fixture](uint32 Result)
	{
		FAcSpellFavoriteAckState Ack;
		Ack.RequestSeq = Fixture.Domain->FavoriteEdit.GetPendingSeq();
		Ack.Result = Result;
		Fixture.Domain->SettleFavoriteEdit(true, Ack, FPlatformTime::Seconds());
		Fixture.Windows().TickDispatch(FPlatformTime::Seconds());
	};
	// A point Fraction across cell Cell of the bar's one row, half way down (screen space).
	const auto CellPoint = [SpellBar, Pitch](int32 Cell, double Fraction)
	{
		const FGeometry& Geometry = SpellBar->SpellSlots->GetCachedGeometry();
		return FVector2D(Geometry.LocalToAbsolute(FVector2D((Cell + Fraction) * Pitch, Pitch * 0.5)));
	};

	// Rendering: the stale id is a gap; each spell in its cell, wells in the gaps.
	TestTrue(TEXT("the split view shows cells"), SpellBar->AreCellsShown());
	TestEqual(TEXT("login with stale cells: the stale id is a gap"), FFixture::Show(SpellBar->GetShownCells()),
		FString(TEXT("10 _ _ 20")));
	TestEqual(TEXT("the second spell sits in cell 3"), SpellBar->GetSlotCell(1), 3);
	TestTrue(TEXT("drawn there"), Fixture.SlotPosition(1).Equals(FVector2D(3.0 * Pitch, 0.0), 0.5));
	TestTrue(TEXT("empty wells stand in the gaps"), SpellBar->WellCells.Contains(1) && SpellBar->WellCells.Contains(2));
	TestEqual(TEXT("the reconciled cells are saved"), Fixture.SavedCells(1), FString(TEXT("10 _ _ 20")));

	// The pointer: over a gap it drops into it; over a spell's leading half it inserts before it.
	int32 Cell = INDEX_NONE;
	bool bIntoGap = false;
	TestTrue(TEXT("a pointer over cell 1"), SpellBar->GetSpellCellDropAt(CellPoint(1, 0.5), Cell, bIntoGap));
	TestTrue(TEXT("is into that gap"), Cell == 1 && bIntoGap);
	SpellBar->GetSpellCellDropAt(CellPoint(3, 0.25), Cell, bIntoGap);
	TestTrue(TEXT("over 20's leading half: before its cell"), Cell == 3 && !bIntoGap);
	SpellBar->PreviewSpellCellDrop(Fixture.Drag(20, 0), 1, true);
	TestEqual(TEXT("a gap drop rings its well"), SpellBar->GetShownGapCell(), 1);
	TestEqual(TEXT("and shows no insertion bar"), SpellBar->GetShownInsertIndex(), int32(INDEX_NONE));
	SpellBar->PreviewSpellCellDrop(nullptr, INDEX_NONE, false);
	TestEqual(TEXT("cleared"), SpellBar->GetShownGapCell(), int32(INDEX_NONE));

	// A slide into an adjacent gap keeps the server's order: nothing is sent; the cells are saved.
	TestEqual(TEXT("20 slides into cell 1"), SpellBar->DeliverSpellCellDrop(*Fixture.Drag(20, 0), 1, true),
		EAcUiItemSlotDrop::Accept);
	Fixture.Tick();
	TestTrue(TEXT("nothing sent"), Fixture.Sent.IsEmpty());
	TestEqual(TEXT("10 20, the gaps gone from the end"), FFixture::Show(SpellBar->GetShownCells()), FString(TEXT("10 20")));
	TestEqual(TEXT("no gap left to save"), Fixture.SavedCells(1), FString(TEXT("none")));

	// An order-changing drop: 10 into cell 4, after 20. One PLACE_IN_TAB, 10 lifted first so position 2.
	TestEqual(TEXT("10 into cell 4"), SpellBar->DeliverSpellCellDrop(*Fixture.Drag(10, 0), 4, true),
		EAcUiItemSlotDrop::Accept);
	TestEqual(TEXT("one request on tab 1 at position 2"), Fixture.Sent,
		TArray<FString>({TEXT("place-in-tab 10 tab 0 at 2 count 2")}));
	TestEqual(TEXT("while it waits the bar keeps the game's order"), FFixture::Show(SpellBar->GetShownCells()),
		FString(TEXT("10 20")));
	Answer(AC_SPELL_FAVORITE_RESULT_APPLIED);
	Fill(Fixture.Snapshot, 0, {20, 10});
	Fixture.Tick();
	TestEqual(TEXT("APPLIED: the new order in the dropped cells"), FFixture::Show(SpellBar->GetShownCells()),
		FString(TEXT("_ 20 _ _ 10")));
	TestEqual(TEXT("and saved"), Fixture.SavedCells(1), FString(TEXT("_ 20 _ _ 10")));
	Fixture.Sent.Reset();

	// A refusal drops the drop's cells: nothing changes.
	TestEqual(TEXT("20 into cell 6"), SpellBar->DeliverSpellCellDrop(*Fixture.Drag(20, 0), 6, true),
		EAcUiItemSlotDrop::Accept);
	TestEqual(TEXT("one request"), Fixture.Sent.Num(), 1);
	TestTrue(TEXT("its cells wait"), Fixture.Windows().GetPendingCellsTab() == 0);
	const int32 PostedBefore = Fixture.Posted;
	Answer(AC_SPELL_FAVORITE_RESULT_STALE);
	Fixture.Tick();
	TestTrue(TEXT("refused: dropped, and the player told"), Fixture.Windows().GetPendingCellsTab() == INDEX_NONE &&
		Fixture.Posted > PostedBefore);
	TestEqual(TEXT("the cells are as they were"), FFixture::Show(SpellBar->GetShownCells()), FString(TEXT("_ 20 _ _ 10")));
	TestEqual(TEXT("and so is the profile"), Fixture.SavedCells(1), FString(TEXT("_ 20 _ _ 10")));
	Fixture.Sent.Reset();

	// The arrows skip gaps, in reading order; a slot key casts its cell's spell, a gap nothing.
	Fixture.Snapshot.Tabs[0].SelectedSpellId = 20;
	Fixture.Tick();
	SpellBar->StepSpellSelection(true);
	TestEqual(TEXT("next from 20 skips two gaps to 10"), Fixture.Sent, TArray<FString>({TEXT("select 10")}));
	Fixture.Sent.Reset();
	SpellBar->CastKeySlot(0);
	TestTrue(TEXT("key 1 is a gap: nothing cast"), Fixture.Sent.IsEmpty());
	SpellBar->CastKeySlot(4);
	TestEqual(TEXT("key 5 casts the spell in cell 5"), Fixture.Sent, TArray<FString>({TEXT("cast 10")}));
	Fixture.Sent.Reset();

	// A spell removed elsewhere (the game's own bar, another client) leaves a gap.
	Fill(Fixture.Snapshot, 0, {10});
	Fixture.Tick();
	TestEqual(TEXT("20 removed elsewhere: a gap where it was"), FFixture::Show(SpellBar->GetShownCells()),
		FString(TEXT("_ _ _ _ 10")));
	TestEqual(TEXT("saved"), Fixture.SavedCells(1), FString(TEXT("_ _ _ _ 10")));

	// A spell from another window's tab into a gap: one PLACE_IN_TAB naming its source.
	TestEqual(TEXT("30 from tab 2 into cell 1"), SpellBar->DeliverSpellCellDrop(*Fixture.Drag(30, 1), 1, true),
		EAcUiItemSlotDrop::Accept);
	TestEqual(TEXT("placed at 0 on tab 1, out of tab 2"), Fixture.Sent,
		TArray<FString>({TEXT("place-in-tab 30 tab 0 at 0 count 1 from 1")}));
	Answer(AC_SPELL_FAVORITE_RESULT_APPLIED);
	Fill(Fixture.Snapshot, 0, {30, 10});
	Fill(Fixture.Snapshot, 1, {40});
	Fixture.Tick();
	TestEqual(TEXT("it lands in its gap"), FFixture::Show(SpellBar->GetShownCells()), FString(TEXT("_ 30 _ _ 10")));
	TestEqual(TEXT("and leaves a gap on the tab it left"), Fixture.SavedCells(2), FString(TEXT("_ 40")));
	Fixture.Sent.Reset();
	TestEqual(TEXT("a spell this tab already holds, from another tab, is refused"),
		SpellBar->DeliverSpellCellDrop(*Fixture.Drag(10, 1), 2, true), EAcUiItemSlotDrop::Reject);
	TestTrue(TEXT("and sends nothing"), Fixture.Sent.IsEmpty());

	// A profile copied in while a drop waits: the drop's cells were the old profile's, so its answer keeps nothing and
	// the server's order reconciles against the copied cells.
	{
		FAcLocalAccountScope Scope;
		Scope.Token = TEXT("v1-00000000000000cb");
		FFileHelper::SaveStringToFile(TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"inherits\":true,\"panels\":")
			TEXT("{\"ActionBar\":{\"spellBarMode\":\"split\",\"spellTabs\":[{\"tab\":1,\"cells\":[30,0,10]}]}}}"),
			*FPaths::Combine(Fixture.Root, TEXT("Accounts"), Scope.Token, TEXT("Layout"), TEXT("50000042.json")),
			FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}
	TestEqual(TEXT("10 into cell 0"), SpellBar->DeliverSpellCellDrop(*Fixture.Drag(10, 0), 0, true),
		EAcUiItemSlotDrop::Accept);
	TestEqual(TEXT("its cells wait"), Fixture.Windows().GetPendingCellsTab(), 0);
	FString CopyError;
	TestTrue(TEXT("another character's layout is copied in"),
		Fixture.Manager->GetLayoutProfiles().CopyFromCharacter(0x50000042u, CopyError));
	Fixture.Tick();
	TestEqual(TEXT("the copy drops the waiting cells"), Fixture.Windows().GetPendingCellsTab(), int32(INDEX_NONE));
	Answer(AC_SPELL_FAVORITE_RESULT_APPLIED);
	Fill(Fixture.Snapshot, 0, {10, 30});
	Fixture.Tick();
	TestEqual(TEXT("the answer keeps nothing: the copied cells meet the new order"), Fixture.SavedCells(1),
		FString(TEXT("_ 10 30")));
	Fixture.Sent.Reset();

	// Single mode is the dense bar: no cells, the profile's kept for the next Split.
	Fixture.Manager->GetLayoutProfiles().SetSpellBarMode(EAcSpellBarMode::Single, FPlatformTime::Seconds());
	Fixture.Tick();
	TestFalse(TEXT("Single: no cells"), SpellBar->AreCellsShown());
	TestEqual(TEXT("the spells abut"), SpellBar->GetSlotCell(1), 1);
	TestEqual(TEXT("the cells stay saved"), Fixture.SavedCells(1), FString(TEXT("_ 10 30")));
	return true;
}

// The native session answers an edit of a split bar only through the bar: it is asked once, and the drop's cells wait for
// the order they say.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarNativeSplitTest, "Mattekar.UI.ActionBar.NativeSplitDrop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarNativeSplitTest::RunTest(const FString&)
{
	using namespace AcSpellBarGapsTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the split bar's drops are skipped"));
		return true;
	}
	FFixture Fixture(TEXT(R"({"spellBarMode":"split","spellTabs":[{"tab":1,"cells":[10,0,0,20]}]})"));
	Fixture.Domain->TestNativeFavoriteSender = [&Fixture](const FAcNativeFavoriteEdit& Edit)
	{
		Fixture.Sent.Add(FString::Printf(TEXT("%u at %d"), Edit.SpellId, Edit.Position));
		return true;
	};
	UAcSpellDragOperation* Drag = NewObject<UAcSpellDragOperation>();
	Drag->SpellId = 30;
	TestTrue(TEXT("a new spell before the second"), Fixture.SpellBar->DeliverSpellDrop(*Drag, 1) == EAcUiItemSlotDrop::Accept);
	Fixture.Tick();
	Fixture.Tick();
	TestEqual(TEXT("is asked for once"), FString::Join(Fixture.Sent, TEXT(", ")), FString(TEXT("30 at 1")));
	TestTrue(TEXT("and awaited"), Fixture.Domain->AwaitsSpellBar());
	UAcSpellDragOperation* SecondDrag = NewObject<UAcSpellDragOperation>();
	SecondDrag->SpellId = 40;
	TestEqual(TEXT("a second drop is refused while native cells are pending"),
		Fixture.SpellBar->GetSpellDropVerdict(*SecondDrag, 0), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("and delivering it is rejected"),
		Fixture.SpellBar->DeliverSpellDrop(*SecondDrag, 0), EAcUiItemSlotDrop::Reject);
	TestFalse(TEXT("PlaceOnTab also blocks while pending cells wait"),
		Fixture.Windows().PlaceOnTab(0, 40, 0, {40, 10, 20}));
	TestFalse(TEXT("AppendToTab also blocks while pending cells wait"),
		Fixture.Windows().AppendToTab(0, 40));
	TestEqual(TEXT("nothing extra was sent"), FString::Join(Fixture.Sent, TEXT(", ")), FString(TEXT("30 at 1")));
	TestEqual(TEXT("pending cells stay intact"), Fixture.Windows().GetPendingCellsTab(), 0);
	Fill(Fixture.Snapshot, 0, {10, 30, 20});
	Fixture.Tick();
	TestFalse(TEXT("until the bar shows it"), Fixture.Domain->AwaitsSpellBar());
	TestEqual(TEXT("with the gaps it left"), Fixture.SavedCells(1), FString(TEXT("10 _ _ 30 20")));
	return true;
}

// A slot keeps its bar when the bar is constructed again (presented anew, lifted): its click, cast and drag still reach
// the bar (#2538 dropped the owner on destruct, which left every slot dead after the first re-present).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarSlotsSurviveRepresentTest,
	"Mattekar.UI.ActionBar.SlotsSurviveRepresent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarSlotsSurviveRepresentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSpellBarGapsTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the slot check is skipped"));
		return true;
	}
	FFixture Fixture(TEXT(R"({"spellBarMode":"split"})"));
	UAcActionBarWidget* SpellBar = Fixture.SpellBar;
	TestNotNull(TEXT("a slot's drag before"), SpellBar->GetSpellSlot(0) != nullptr ? SpellBar->GetSpellSlot(0)->MakeSpellDrag()
		: nullptr);
	SpellBar->RemoveFromParent();
	PaintHudLayoutTestViewport(Fixture.Viewport, FIntPoint(1920, 1080));
	Fixture.Manager->Present(SpellBar);
	Fixture.Tick();
	UAcActionBarSlotWidget* First = SpellBar->GetSpellSlot(0);
	TestNotNull(TEXT("and after the bar is presented again"), First != nullptr ? First->MakeSpellDrag() : nullptr);
	return true;
}

#endif
