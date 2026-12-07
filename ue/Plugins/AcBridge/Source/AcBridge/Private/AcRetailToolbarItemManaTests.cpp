#include "AcToolbarRetailLayout.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReader.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcUiModel.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#include "AcBridgeReaderTestAccess.h"
#include "AcUiModelTestAccess.h"

// #5403: retail's toolbar mana meter on the hosted toolbar. The client's own toolbar asks for a selected item's mana and
// the bridge publishes the answer with the selection (v186); the meter shows at its fraction only for an answer about the
// selected item that succeeded (re/wire/ui-toolbar.md, "Meters").

// A toolbar window that keeps what it was told to show and the meters' values.
class FAcRecordingToolbarWindow final : public IAcOriginalViewRetailWindow
{
public:
	void SetMeterValue(uint32 ElementId, float Value) override { Meters.Add(ElementId, Value); }
	void SetText(uint32 ElementId, const FString& Text) override {}
	void SetState(uint32 ElementId, uint32 State) override {}
	void SetVisible(uint32 ElementId, bool bVisible) override { Visible.Add(ElementId, bVisible); }
	const FSlateBrush& GetBrush() override { return Brush; }

	bool IsShown(uint32 ElementId) const
	{
		const bool* bShown = Visible.Find(ElementId);
		return bShown && *bShown;
	}

	TMap<uint32, bool> Visible;
	TMap<uint32, float> Meters;

private:
	FSlateBrush Brush;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailToolbarItemManaMeterTest,
	"Mattekar.UI.OriginalView.RetailUiHost.ToolbarItemMana",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailToolbarItemManaMeterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	namespace Retail = AcToolbarRetail;
	FAcUiSelection Wand;
	Wand.bValid = true;
	Wand.bHasTarget = true;
	Wand.SelectedIid = 0x80001234;
	Wand.bItemManaValid = true;
	Wand.ItemManaFraction = 0.4f;

	FAcRecordingToolbarWindow Window;
	Retail::ShowObjectMeters(Window, Wand);
	TestTrue(TEXT("An item whose mana is known shows the mana meter"), Window.IsShown(Retail::ManaMeter));
	const float* Mana = Window.Meters.Find(Retail::ManaMeter);
	TestTrue(TEXT("at the item's fraction"), Mana && FMath::IsNearlyEqual(*Mana, 0.4f));
	TestFalse(TEXT("and no health meter"), Window.IsShown(Retail::HealthMeter));
	TestFalse(TEXT("over the field's overlay"), Window.IsShown(Retail::FieldOverlay));

	// No mana answer for the selection (none yet, or the item has no mana): the meter stays hidden and the overlay shows.
	FAcUiSelection Unknown = Wand;
	Unknown.bItemManaValid = false;
	Unknown.ItemManaFraction = 0.0f;
	FAcRecordingToolbarWindow Plain;
	Retail::ShowObjectMeters(Plain, Unknown);
	TestFalse(TEXT("Without its mana the meter is hidden"), Plain.IsShown(Retail::ManaMeter));
	TestFalse(TEXT("and takes no value"), Plain.Meters.Contains(Retail::ManaMeter));
	TestTrue(TEXT("and the overlay shows"), Plain.IsShown(Retail::FieldOverlay));

	// A creature's health still shows its own meter, not the mana meter.
	FAcUiSelection Creature = Unknown;
	Creature.bHealthValid = true;
	Creature.HealthFraction = 0.75f;
	FAcRecordingToolbarWindow Hurt;
	Retail::ShowObjectMeters(Hurt, Creature);
	TestTrue(TEXT("A creature shows its health meter"), Hurt.IsShown(Retail::HealthMeter));
	TestFalse(TEXT("and no mana meter"), Hurt.IsShown(Retail::ManaMeter));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSelectionItemManaTest,
	"Mattekar.UI.RetailToolbar.SelectionItemMana",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSelectionItemManaTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AcBridgeShared* Shared = static_cast<AcBridgeShared*>(FMemory::Malloc(sizeof(AcBridgeShared)));
	FMemory::Memzero(Shared, sizeof(AcBridgeShared));
	ON_SCOPE_EXIT { FMemory::Free(Shared); };
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared);
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	UAcUiModel* Model = NewObject<UAcUiModel>(GetTransientPackage());

	constexpr uint32 Wand = 0x80001234u;
	uint32 LastSeq = 0u;
	// Publish a selection of Wand with Mana beside it, as the bridge does under the selection's seqlock, and present
	// what the reader copies out.
	const auto Publish = [&](uint32 ManaFlags, uint32 ManaIid, float Fraction)
	{
		Shared->selection.seq += 2u;
		Shared->selection.flags = AC_SEL_VALID | AC_SEL_HAS_TARGET;
		Shared->selection.selected_iid = Wand;
		Shared->selection_mana = AcSelectionMana{ManaFlags, ManaIid, Fraction, 0u};
		FAcSelectionState State;
		if (!Reader.ReadSelection(LastSeq, State))
		{
			return false;
		}
		FAcUiModelTestAccess::ApplySelectionState(*Model, MoveTemp(State));
		return true;
	};

	if (!TestTrue(TEXT("The selection reads"), Publish(AC_SEL_MANA_VALID, Wand, 0.6f)))
	{
		return false;
	}
	TestTrue(TEXT("A successful answer about the selection is its mana"), Model->GetSelection().bItemManaValid);
	TestTrue(TEXT("at its fraction"), FMath::IsNearlyEqual(Model->GetSelection().ItemManaFraction, 0.6f));

	Publish(AC_SEL_MANA_VALID, 0x80005678u, 0.6f);
	TestFalse(TEXT("An answer about another object is not the selection's"), Model->GetSelection().bItemManaValid);
	TestEqual(TEXT("and carries no fraction"), Model->GetSelection().ItemManaFraction, 0.0f);

	Publish(0u, Wand, 0.6f);
	TestFalse(TEXT("A record without VALID (a failed answer) is no mana"), Model->GetSelection().bItemManaValid);

	Publish(AC_SEL_MANA_VALID, Wand, 1.0f);
	TestTrue(TEXT("A later answer shows again"), Model->GetSelection().bItemManaValid &&
		FMath::IsNearlyEqual(Model->GetSelection().ItemManaFraction, 1.0f));
	return true;
}

#endif
