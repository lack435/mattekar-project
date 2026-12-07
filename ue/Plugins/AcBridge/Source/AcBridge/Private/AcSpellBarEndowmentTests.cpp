#include "AcActionBar.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcActionBarDomain.h"
#include "AcActionBarSlotWidget.h"
#include "AcBridgeReader.h"
#include "AcBridgeReaderTestAccess.h"
#include "AcHudLayoutTestViewport.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "Components/SizeBox.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiItemSlot.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #3209: the spell bar's endowment, a wielded caster's built-in spell in a fixed slot at the bar's left, selected and
// cast as retail's endowment icon is (the caster's Use, never the Inventory's double-click that takes it off).

namespace AcSpellBarEndowmentTests
{
	constexpr int64 WandIid = 0x80002F75;
	constexpr int64 WandSpell = 0x51;

	/** Magic stance, tab ActiveTab holding Ids, and the wand's spell as the endowment (selected on SelectedTabs). */
	FAcUiActionBarState Bar(const TArray<int64>& Ids, int32 ActiveTab, int32 SelectedTabs, bool bEndowment = true)
	{
		FAcUiActionBarState State;
		State.bValid = true;
		State.bSpellsValid = true;
		State.Presentation = EAcUiActionBarPresentation::Spell;
		State.ActiveTab = ActiveTab;
		State.Tabs.SetNum(8);
		for (const int64 Id : Ids)
		{
			State.Tabs[ActiveTab].Spells.AddDefaulted_GetRef().SpellId = Id;
		}
		State.Tabs[ActiveTab].SourceCount = Ids.Num();
		State.Endowment.bPresent = bEndowment;
		State.Endowment.ItemIid = bEndowment ? WandIid : 0;
		State.Endowment.Spell.SpellId = bEndowment ? WandSpell : 0;
		State.Endowment.Spell.Name = TEXT("Flame Bolt II");
		State.Endowment.SelectedTabs = SelectedTabs;
		return State;
	}

	void Click(const UAcActionBarSlotWidget& Slot, bool bDouble)
	{
		UAcUiItemSlot* Tile = const_cast<UAcUiItemSlot*>(Slot.GetTile());
		if (Tile == nullptr)
		{
			return;
		}
		FAcUiPayload Payload;
		(bDouble ? Tile->OnSlotDoubleClicked() : Tile->OnSlotClicked()).Broadcast(*Tile, Payload);
	}
}

// The reader takes the bridge's endowment as published, reads a malformed one as none, and an unchanged one not at all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarEndowmentReaderTest,
	"Mattekar.UI.ActionBar.EndowmentReader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarEndowmentReaderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AcBridgeShared* Shared = static_cast<AcBridgeShared*>(FMemory::Malloc(sizeof(AcBridgeShared)));
	FMemory::Memzero(Shared, sizeof(AcBridgeShared));
	ON_SCOPE_EXIT { FMemory::Free(Shared); };
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcSpellEndowmentState& State = Shared->spell_endowment.state;
	State.schema = AC_SPELL_ENDOWMENT_SCHEMA;
	State.flags = AC_SPELL_ENDOWMENT_VALID | AC_SPELL_ENDOWMENT_PRESENT;
	State.bridge_epoch = 3u;
	State.item_iid = 0x80002F75u;
	State.selected_tabs = 1u << 2;
	State.spell.spell_id = 0x51u;
	State.spell.icon_id = 0x06001234u;
	State.spell.flags = AC_ACTION_SPELL_METADATA_VALID;
	FCStringAnsi::Strncpy(State.spell.name, "Flame Bolt II", AC_ACTION_BAR_SPELL_NAME_MAX);
	State.seq = 2u;

	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared);
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	uint32 LastSeq = 0u;
	FAcSpellEndowmentState Read;
	if (!TestTrue(TEXT("a published endowment is read"), Reader.ReadSpellEndowment(LastSeq, Read)))
	{
		return false;
	}
	TestTrue(TEXT("the wand's spell, selected on tab 3"), Read.bValid && Read.bPresent && Read.ItemIid == 0x80002F75u &&
		Read.Spell.SpellId == 0x51u && Read.Spell.Name == TEXT("Flame Bolt II") && Read.SelectedTabs == (1u << 2) &&
		Read.BridgeEpoch == 3u);
	TestFalse(TEXT("an unchanged snapshot is not read again"), Reader.ReadSpellEndowment(LastSeq, Read));

	State.spell.spell_id = 0u;
	State.seq = 4u;
	TestTrue(TEXT("a malformed one is consumed"), Reader.ReadSpellEndowment(LastSeq, Read));
	TestTrue(TEXT("and reads as none"), Read.bValid && !Read.bPresent && Read.ItemIid == 0u);

	State.spell.spell_id = 0x51u;
	State.flags = AC_SPELL_ENDOWMENT_VALID;
	State.seq = 6u;
	TestTrue(TEXT("no wielded caster's spell"), Reader.ReadSpellEndowment(LastSeq, Read) && Read.bValid && !Read.bPresent);
	return true;
}

// The spell arrows' step with the endowment in it, as retail's: it comes before the first spell, and the step wraps.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarEndowmentStepTest,
	"Mattekar.UI.ActionBar.EndowmentStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarEndowmentStepTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr int32 Endowment = UAcActionBarSlotWidget::EndowmentSlotIndex;
	const TArray<int32> Order = {0, 1, 2};
	TestEqual(TEXT("next from the endowment: the first spell"), UAcActionBarWidget::StepWithEndowment(Order, INDEX_NONE, true, true), 0);
	TestEqual(TEXT("back from the endowment: the last spell"), UAcActionBarWidget::StepWithEndowment(Order, INDEX_NONE, true, false), 2);
	TestEqual(TEXT("next from the last spell: the endowment"), UAcActionBarWidget::StepWithEndowment(Order, 2, false, true), Endowment);
	TestEqual(TEXT("back from the first spell: the endowment"), UAcActionBarWidget::StepWithEndowment(Order, 0, false, false), Endowment);
	TestEqual(TEXT("between spells as ever"), UAcActionBarWidget::StepWithEndowment(Order, 0, false, true), 1);
	TestEqual(TEXT("nothing selected: the endowment first"), UAcActionBarWidget::StepWithEndowment(Order, INDEX_NONE, false, true),
		Endowment);
	TestEqual(TEXT("a tab with no spells: the endowment"), UAcActionBarWidget::StepWithEndowment({}, INDEX_NONE, true, true),
		Endowment);
	TestEqual(TEXT("a reading order that is not index order (a block of cells)"),
		UAcActionBarWidget::StepWithEndowment({0, 2, 4, 1, 3}, 4, false, true), 1);
	return true;
}

// The endowment's slot at the bar's left: shown while a wielded caster has a spell (in magic stance), a click selects it
// on the open tab and a double-click or the cast key casts it, through the endowment's own request and never a favorite's;
// the spell arrows step through it. No caster's spell, or another stance, shows nothing and sends nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarEndowmentTest,
	"Mattekar.UI.ActionBar.Endowment",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarEndowmentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSpellBarEndowmentTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the endowment's slot checks are skipped"));
		return true;
	}
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	FAcUiActionBarState Snapshot = Bar({100, 101, 102}, 2, 0);
	Domain->TestActionBar = &Snapshot;
	TArray<FString> Sent;
	Domain->TestEndowmentSender = [&Sent](uint32 Operation, int32 Tab, int64 ItemIid)
	{
		Sent.Add(Operation == AC_SPELL_ENDOWMENT_OP_SELECT ? FString::Printf(TEXT("select endowment %lld tab %d"), ItemIid, Tab)
			: FString::Printf(TEXT("cast endowment %lld"), ItemIid));
		return true;
	};
	Domain->TestSpellSelectionSender = [&Sent](int64 SpellId)
	{
		Sent.Add(FString::Printf(TEXT("select %lld"), SpellId));
		return true;
	};
	Domain->TestSpellCastSender = [&Sent](int64 SpellId)
	{
		Sent.Add(FString::Printf(TEXT("cast %lld"), SpellId));
		return true;
	};
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcActionBarWidget* SpellBar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), SpellBar))
	{
		return false;
	}
	ON_SCOPE_EXIT { SpellBar->RemoveFromParent(); };
	Manager->Present(SpellBar);
	SpellBar->SetActionBarDomain(Domain);
	SpellBar->ApplyActionBar(Snapshot);
	const auto Paint = [&Viewport]()
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
	};
	Paint();

	UAcActionBarSlotWidget* Endowment = SpellBar->GetEndowmentSlot();
	const UAcActionBarSlotWidget* FirstSpell = SpellBar->GetSpellSlot(0);
	if (!TestTrue(TEXT("the endowment's slot and the first spell's"), Endowment != nullptr && FirstSpell != nullptr))
	{
		return false;
	}
	TestEqual(TEXT("named for tooling"), Endowment->GetFName(), FName(TEXT("SpellEndowmentSlot")));
	TestTrue(TEXT("shown while the wielded caster has a spell"), SpellBar->IsEndowmentShown() &&
		SpellBar->EndowmentBox->GetVisibility() != ESlateVisibility::Collapsed);
	TestEqual(TEXT("it shows the caster's spell"), Endowment->GetDisplayedSpell().SpellId, WandSpell);
	const double EndowmentX = Endowment->GetCachedGeometry().GetAbsolutePosition().X;
	const double FirstSpellX = FirstSpell->GetCachedGeometry().GetAbsolutePosition().X;
	TestTrue(FString::Printf(TEXT("at the row's left, before the first spell (%.0f < %.0f)"), EndowmentX, FirstSpellX),
		EndowmentX + 40.0 < FirstSpellX);
	TestNull(TEXT("it never drags (it is the caster's, not a favorite)"), Endowment->MakeSpellDrag());
	TestFalse(TEXT("not selected while tab 3's selection is not it"), Endowment->GetTile()->IsSelected());

	Click(*Endowment, false);
	TestEqual(TEXT("a click selects it on the open tab"), Sent, TArray<FString>({TEXT("select endowment 2147495797 tab 2")}));
	Sent.Reset();
	Click(*Endowment, true);
	TestEqual(TEXT("a double-click casts it: the caster's use, no favorite cast"), Sent,
		TArray<FString>({TEXT("cast endowment 2147495797")}));
	Sent.Reset();

	// Retail keeps one selection per tab: tab 3's is the endowment now.
	Snapshot = Bar({100, 101, 102}, 2, 1 << 2);
	SpellBar->ApplyActionBar(Snapshot);
	TestTrue(TEXT("selected on tab 3"), Endowment->GetTile()->IsSelected());
	TestTrue(TEXT("the cast key casts it"), SpellBar->CastSelectedSpell());
	TestEqual(TEXT("as the endowment"), Sent, TArray<FString>({TEXT("cast endowment 2147495797")}));
	Sent.Reset();
	UAcUiButton* Previous = SpellBar->GetPreviousSpellButton();
	UAcUiButton* Next = SpellBar->GetNextSpellButton();
	if (!TestTrue(TEXT("the spell arrows"), Previous != nullptr && Next != nullptr))
	{
		return false;
	}
	Next->OnClicked.Broadcast();
	Previous->OnClicked.Broadcast();
	TestEqual(TEXT("from the endowment: next is the first spell, back is the last"), Sent,
		TArray<FString>({TEXT("select 100"), TEXT("select 102")}));
	Sent.Reset();
	Snapshot = Bar({100, 101, 102}, 2, 0);
	Snapshot.Tabs[2].SelectedSpellId = 102;
	SpellBar->ApplyActionBar(Snapshot);
	Next->OnClicked.Broadcast();
	TestEqual(TEXT("next from the last spell: the endowment"), Sent, TArray<FString>({TEXT("select endowment 2147495797 tab 2")}));
	Sent.Reset();
	TestTrue(TEXT("the cast key casts the selected spell as ever"), SpellBar->CastSelectedSpell());
	TestEqual(TEXT("a favorite's cast"), Sent, TArray<FString>({TEXT("cast 102")}));
	Sent.Reset();

	// An empty tab still has the endowment to step to.
	Snapshot = Bar({}, 4, 1 << 4);
	SpellBar->ApplyActionBar(Snapshot);
	TestTrue(TEXT("an empty tab with the endowment: the arrows are on"), Previous->GetIsEnabled() && Next->GetIsEnabled());

	// No caster's spell: nothing shows, nothing is sent, and the arrows step the spells alone.
	Snapshot = Bar({100, 101, 102}, 2, 0, false);
	Snapshot.Tabs[2].SelectedSpellId = 102;
	SpellBar->ApplyActionBar(Snapshot);
	Paint();
	TestFalse(TEXT("no caster's spell: not shown"), SpellBar->IsEndowmentShown());
	TestEqual(TEXT("its box takes no room"), SpellBar->EndowmentBox->GetVisibility(), ESlateVisibility::Collapsed);
	TestFalse(TEXT("nothing to select"), SpellBar->SelectEndowment());
	TestFalse(TEXT("or cast"), SpellBar->CastEndowment());
	Next->OnClicked.Broadcast();
	TestEqual(TEXT("the arrows wrap over the spells alone"), Sent, TArray<FString>({TEXT("select 100")}));
	Sent.Reset();

	// Out of magic stance the spell pane, the endowment with it, is not shown.
	Snapshot = Bar({100}, 2, 0);
	Snapshot.Presentation = EAcUiActionBarPresentation::Melee;
	Snapshot.bCombatValid = true;
	SpellBar->ApplyActionBar(Snapshot);
	TestFalse(TEXT("melee stance: not shown"), SpellBar->IsEndowmentShown());
	TestFalse(TEXT("and not cast"), SpellBar->CastEndowment());
	TestTrue(TEXT("nothing was sent"), Sent.IsEmpty());
	return true;
}

#endif
