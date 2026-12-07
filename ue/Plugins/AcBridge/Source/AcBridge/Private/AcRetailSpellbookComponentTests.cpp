#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeSubsystem.h"
#include "AcMagicDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailSpellbookDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcSpellbookRetailLayout.h"
#include "AcUiFocusPolicy.h"
#include "AcUiSlateTestHost.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

namespace
{
	class FAcComponentFieldWindow final : public IAcOriginalViewRetailWindow
	{
	public:
		bool FindListRowFieldRect(uint32 ListId, int32 Index, uint32 FieldId, FIntRect& OutRect) const override
		{
			if (ListId == AcSpellbookRetail::ComponentList && Index == 0 && FieldId == AcSpellbookRetail::ComponentLevel)
			{
				OutRect = FIntRect(220, 40, 265, 56);
				return true;
			}
			return false;
		}
		void SetMeterValue(uint32 ElementId, float Value) override {}
		void SetText(uint32 ElementId, const FString& Text) override {}
		void SetState(uint32 ElementId, uint32 State) override {}
		void SetVisible(uint32 ElementId, bool bVisible) override {}
		const FSlateBrush& GetBrush() override { return Brush; }

	private:
		FSlateBrush Brush;
	};

	/** Records how the spellbook paints its filter check boxes. */
	class FAcFilterBoxWindow final : public IAcOriginalViewRetailWindow
	{
	public:
		void SetMeterValue(uint32 ElementId, float Value) override {}
		void SetText(uint32 ElementId, const FString& Text) override {}
		void SetState(uint32 ElementId, uint32 State) override { States.Add(ElementId, State); }
		void SetVisible(uint32 ElementId, bool bVisible) override {}
		void SetHighlighted(uint32 ElementId, bool bHighlighted) override { Highlights.Add(ElementId, bHighlighted); }
		const FSlateBrush& GetBrush() override { return Brush; }

		TMap<uint32, bool> Highlights;
		TMap<uint32, uint32> States;

	private:
		FSlateBrush Brush;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailSpellbookComponentInputTest,
	"Mattekar.UI.OriginalView.RetailUiHost.SpellbookComponents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailSpellbookComponentInputTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcRetailSpellbookDomain* Domain = Bridge ? Bridge->GetDomain<UAcRetailSpellbookDomain>() : nullptr;
	UAcMagicDomain* Magic = Bridge ? Bridge->GetDomain<UAcMagicDomain>() : nullptr;
	if (!TestNotNull(TEXT("A game world has the hosted spellbook"), Domain) ||
		!TestNotNull(TEXT("and its Magic domain"), Magic))
	{
		return false;
	}
	// This fixture exercises the retail mailbox even when the editor was launched for native PIE.
	UAcBridgeSubsystem* MagicSubsystem = Magic->Subsystem;
	Magic->Subsystem = nullptr;
	ON_SCOPE_EXIT { Magic->Subsystem = MagicSubsystem; };
	UAcRetailWindowSurface* Surface = Domain->EnsureSurfaceOrNull();
	if (!TestNotNull(TEXT("The spellbook creates its retail surface"), Surface))
	{
		return false;
	}
	Domain->Window = MakeShared<FAcComponentFieldWindow>();
	Domain->SetOpen(true);
	Domain->SwitchTab(true);
	constexpr uint32 CopperScarab = 686;
	Domain->ComponentRows = {{CopperScarab, 0x80000201}};
	AcSpellbookSnapshot& Snapshot = Magic->RetailSpellbook;
	Snapshot.flags = AC_SPELLBOOK_FILTER_VALID | AC_SPELLBOOK_COMPONENTS_VALID;
	Snapshot.bridge_epoch = 1;
	Snapshot.player_epoch = 2;
	Snapshot.player_iid = 3;
	Snapshot.component_count = 1;
	Snapshot.components[0] = {CopperScarab, 12};
	const TSharedRef<SWidget> Widget = Surface->TakeWidget();
	ON_SCOPE_EXIT
	{
		Domain->Release();
		Surface->ReleaseSlateResources(true);
	};
	FAcUiSlateTestHost Host(Widget);
	FSlateApplication& Slate = FSlateApplication::Get();
	const auto Begin = [Surface]
	{
		return Surface->OnSlotEditPressed(AcSpellbookRetail::ComponentList, 0, FIntPoint(240, 46));
	};
	const auto OwnsKeyboard = [&Slate, &Widget]
	{
		return AcUiFocusPolicy::IsInsideKeyboardOwner(Slate, Widget.Get());
	};
	if (!TestTrue(TEXT("Pressing the buy-to field starts the edit"), Begin()) ||
		!TestTrue(TEXT("The field keeps Slate keyboard focus"), Surface->HasKeyboardFocus()) ||
		!TestTrue(TEXT("The game and Decal see a registered keyboard owner"), OwnsKeyboard()))
	{
		return false;
	}

	const uint32 User = Slate.GetUserIndexForKeyboard();
	const FKeyEvent Digit(EKeys::Four, FModifierKeysState(), User, false, 0, 0);
	TestTrue(TEXT("The shortcut digit is consumed by the field"), Slate.ProcessKeyDownEvent(Digit));
	Slate.ProcessKeyUpEvent(Digit);
	FAcUiSlateTestHost::Type(TEXT("a407"));
	TestEqual(TEXT("Typing digits replaces the saved amount and ignores letters"),
		Domain->ComponentEditText, FString(TEXT("407")));
	FAcUiSlateTestHost::PressKey(EKeys::BackSpace);
	TestEqual(TEXT("Backspace edits the active field"), Domain->ComponentEditText, FString(TEXT("40")));
	TestTrue(TEXT("The shell sends Escape to the editing field first"), Surface->DismissForEscape());
	TestEqual(TEXT("Escape closes the draft"), Domain->EditingComponentClass, 0u);
	TestTrue(TEXT("Escape drops the edited text"), Domain->ComponentEditText.IsEmpty());
	TestFalse(TEXT("Escape releases keyboard ownership"), OwnsKeyboard());
	TestTrue(TEXT("Escape submits no edit"), Magic->PendingSpellbookEdits.IsEmpty());

	TestTrue(TEXT("The field can be opened again"), Begin());
	FAcUiSlateTestHost::Type(TEXT("37"));
	TestEqual(TEXT("The next edit gets its own typed value"), Domain->ComponentEditText, FString(TEXT("37")));
	FAcUiSlateTestHost::PressEnter();
	TestEqual(TEXT("Enter finishes the edit"), Domain->EditingComponentClass, 0u);
	TestFalse(TEXT("Enter releases keyboard ownership"), OwnsKeyboard());
	if (TestEqual(TEXT("Enter submits one change"), Magic->PendingSpellbookEdits.Num(), 1))
	{
		TestEqual(TEXT("The change keeps both digits"), Magic->PendingSpellbookEdits[0].value, 37);
	}

	TestTrue(TEXT("The field can start a third draft"), Begin());
	FAcUiSlateTestHost::Type(TEXT("52"));
	Domain->SyncComponents(IAcOriginalViewUiAppearance::GetRetail().Get());
	TestFalse(TEXT("The component disappearing releases the keyboard"), OwnsKeyboard());
	TestEqual(TEXT("An edit to a missing component is cancelled"), Magic->PendingSpellbookEdits.Num(), 1);

	Domain->ComponentRows = {{CopperScarab, 0x80000201}};
	TestTrue(TEXT("The returning field can start a fresh draft"), Begin());
	FAcUiSlateTestHost::Type(TEXT("18"));
	Domain->Release();
	TestFalse(TEXT("Releasing the page drops keyboard ownership"), OwnsKeyboard());
	TestEqual(TEXT("Releasing the page cancels the new draft"), Magic->PendingSpellbookEdits.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailSpellbookLevelRepairTest,
	"Mattekar.UI.OriginalView.RetailUiHost.SpellbookLevelRepair",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailSpellbookLevelRepairTest::RunTest(const FString&)
{
	UAcMagicDomain* Magic = NewObject<UAcMagicDomain>(GetTransientPackage());
	constexpr uint32 CopperScarab = 686;
	AcSpellbookSnapshot& Snapshot = Magic->RetailSpellbook;
	Snapshot.flags = AC_SPELLBOOK_FILTER_VALID | AC_SPELLBOOK_COMPONENTS_VALID;
	Snapshot.bridge_epoch = 1;
	Snapshot.player_epoch = 2;
	Snapshot.player_iid = 3;
	Snapshot.component_count = 1;
	Snapshot.components[0] = {CopperScarab, -7};
	TestEqual(TEXT("The invalid row displays zero"), Magic->RefreshSpellbookComponentLevel(CopperScarab), 0);
	Magic->RefreshSpellbookComponentLevel(CopperScarab);
	if (!TestEqual(TEXT("Repeated redraws queue one repair"), Magic->PendingSpellbookEdits.Num(), 1))
	{
		return false;
	}
	const AcSpellbookRequest& Repair = Magic->PendingSpellbookEdits[0];
	TestEqual(TEXT("The request guards the observed level"), Repair.value, -7);
	TestEqual(TEXT("The repair is conditional"), Repair.operation, static_cast<uint32>(AC_SPELLBOOK_REPAIR_COMPONENT_LEVEL));
	TestEqual(TEXT("The repair addresses the carried class"), Repair.id, CopperScarab);
	Magic->PendingSpellbookEdits.Reset();
	Magic->RefreshSpellbookComponentLevel(CopperScarab);
	TestTrue(TEXT("An unchanged invalid level does not resubmit after dispatch"), Magic->PendingSpellbookEdits.IsEmpty());
	Snapshot.components[0].level = 12;
	TestEqual(TEXT("The next live valid value reads through"), Magic->RefreshSpellbookComponentLevel(CopperScarab), 12);
	Snapshot.components[0].level = -7;
	Magic->RefreshSpellbookComponentLevel(CopperScarab);
	TestEqual(TEXT("A later invalid observation may be repaired"), Magic->PendingSpellbookEdits.Num(), 1);
	TestTrue(TEXT("A manual edit still queues"), Magic->SetSpellbookComponentLevel(CopperScarab, 42));
	TestEqual(TEXT("The queued explicit edit remains visible"), Magic->RefreshSpellbookComponentLevel(CopperScarab), 42);
	return true;
}

// #5942: retail's F5 and F6 on the hosted spellbook (re/wire/ui-spellbook.md, "The F5 and F6 keys"): each opens the page
// on its tab, switches to its tab when the page shows the other, and closes the page only when its tab is showing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailSpellbookTabKeysTest,
	"Mattekar.UI.OriginalView.RetailUiHost.SpellbookTabKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailSpellbookTabKeysTest::RunTest(const FString& Parameters)
{
	UAcRetailSpellbookDomain* Spellbook = NewObject<UAcRetailSpellbookDomain>(GetTransientPackage());
	const auto Shows = [Spellbook](bool bComponents)
	{
		return Spellbook->IsOpen() && Spellbook->IsComponentsTabShown() == bComponents;
	};
	Spellbook->ToggleTab(true);
	TestTrue(TEXT("F6 opens the page on Components"), Shows(true));
	Spellbook->ToggleTab(true);
	TestFalse(TEXT("F6 again closes it"), Spellbook->IsOpen());
	Spellbook->ToggleTab(false);
	TestTrue(TEXT("F5 opens it on the Spellbook tab"), Shows(false));
	Spellbook->ToggleTab(true);
	TestTrue(TEXT("F6 then switches to Components and the page stays open"), Shows(true));
	Spellbook->ToggleTab(false);
	TestTrue(TEXT("F5 over Components switches back"), Shows(false));
	Spellbook->ToggleTab(false);
	TestFalse(TEXT("and F5 again closes it"), Spellbook->IsOpen());
	return true;
}

// #6727: the panel repaints a button from its highlighted flag on every pointer enter and leave, so a filter box
// painted only through its state lost its check as soon as the pointer left it. The sync must set the flag.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailSpellbookFilterBoxesTest,
	"Mattekar.UI.OriginalView.RetailUiHost.SpellbookFilterBoxes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailSpellbookFilterBoxesTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcRetailSpellbookDomain* Domain = Bridge ? Bridge->GetDomain<UAcRetailSpellbookDomain>() : nullptr;
	UAcMagicDomain* Magic = Bridge ? Bridge->GetDomain<UAcMagicDomain>() : nullptr;
	if (!TestNotNull(TEXT("A game world has the hosted spellbook"), Domain) ||
		!TestNotNull(TEXT("and its Magic domain"), Magic))
	{
		return false;
	}
	// Read the filter word from the retail snapshot even when the editor was launched for native PIE.
	UAcBridgeSubsystem* MagicSubsystem = Magic->Subsystem;
	Magic->Subsystem = nullptr;
	ON_SCOPE_EXIT { Magic->Subsystem = MagicSubsystem; };
	const TSharedRef<FAcFilterBoxWindow> Window = MakeShared<FAcFilterBoxWindow>();
	Domain->Window = Window;
	ON_SCOPE_EXIT { Domain->Window.Reset(); };

	constexpr uint32 ItemBit = 0x2u;
	constexpr uint32 LevelOneBit = AcSpellbookRetail::FirstLevelBit;
	AcSpellbookSnapshot& Snapshot = Magic->RetailSpellbook;
	Snapshot.flags = AC_SPELLBOOK_FILTER_VALID;
	Snapshot.filters = ItemBit | LevelOneBit;
	Domain->SyncSpellbook();
	uint32 LevelOneBox = 0;
	for (const AcSpellbookRetail::FFilter& Filter : AcSpellbookRetail::Filters)
	{
		const bool bChecked = Filter.Bit == ItemBit || Filter.Bit == LevelOneBit;
		const bool* Highlighted = Window->Highlights.Find(Filter.ElementId);
		TestTrue(FString::Printf(TEXT("Box 0x%08X carries its check in the highlighted flag"), Filter.ElementId),
			Highlighted && *Highlighted == bChecked);
		TestFalse(FString::Printf(TEXT("Box 0x%08X gets no bare state a pointer move would repaint"), Filter.ElementId),
			Window->States.Contains(Filter.ElementId));
		if (Filter.Bit == LevelOneBit)
		{
			LevelOneBox = Filter.ElementId;
		}
	}
	Snapshot.filters = ItemBit;
	Domain->SyncSpellbook();
	TestFalse(TEXT("Clearing level I unchecks its box"), Window->Highlights.FindRef(LevelOneBox));
	return true;
}

#endif
