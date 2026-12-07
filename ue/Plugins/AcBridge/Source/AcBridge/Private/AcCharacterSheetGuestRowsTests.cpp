#include "AcCharacterSheet.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterSheetTestAccess.h"
#include "AcHousingDomain.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTextField.h"

#include "Blueprint/WidgetTree.h"
#include "Misc/ScopeExit.h"

// Housing review 12, H4: the Property tab's guests are kit list rows (Social's rosters' pattern). A
// click selects one; Remove guest and the one storage toggle act on the selected guest by the model's
// name for them, the toggle labelled from their access; the selection survives a rebuild that keeps
// the guest and clears when they leave; the name field only adds. The sheet decides its buttons with a
// Housing domain of the test's own, and what it asks that domain to do is recorded instead of sent.

namespace AcCharacterSheetGuestRowsTests
{
	using Access = FAcCharacterSheetWidgetTestAccess;

	template <typename WidgetType>
	WidgetType* Find(const UAcCharacterSheetWidget& Sheet, const TCHAR* Name)
	{
		return Cast<WidgetType>(Sheet.WidgetTree->FindWidget(FName(Name)));
	}

	/** The guest rows the Property tab shows now, in order: "Name:access(selected)". */
	FString ShownGuests(const UAcCharacterSheetWidget& Sheet)
	{
		TArray<FString> Rows;
		for (int32 Index = 0;; ++Index)
		{
			const UAcUiListRow* Row = Find<UAcUiListRow>(Sheet, *FString::Printf(TEXT("CharacterGuestRow%d"), Index));
			if (Row == nullptr)
			{
				break;
			}
			if (Row->GetParent() != nullptr)
			{
				Rows.Add(Row->GetCellText(0).ToString() + TEXT(":") + Row->GetCellText(1).ToString() +
					(Row->IsSelected() ? TEXT("(selected)") : TEXT("")));
			}
		}
		return FString::Join(Rows, TEXT(", "));
	}

	/** Click a guest row as the player does (the row's own click, carrying its payload). */
	bool ClickGuestRow(const UAcCharacterSheetWidget& Sheet, int32 Index)
	{
		UAcUiListRow* Row = Find<UAcUiListRow>(Sheet, *FString::Printf(TEXT("CharacterGuestRow%d"), Index));
		if (Row == nullptr)
		{
			return false;
		}
		Row->OnClicked.Broadcast();
		return true;
	}

	void Click(const UAcCharacterSheetWidget& Sheet, const TCHAR* Name)
	{
		if (UAcUiButton* Button = Find<UAcUiButton>(Sheet, Name))
		{
			Button->OnClicked.Broadcast();
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterSheetGuestRowsTest,
	"Mattekar.UI.CharacterSheet.GuestRows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterSheetGuestRowsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetGuestRowsTests;
	using namespace AcCharacterSheetTestData;

	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcHousingDomain* HousingDomain = FAcUiModelTestAccess::MakeHousingDomain();
	UAcHousingModel& Housing = *HousingDomain->GetModel();
	UAcTitleModel* Titles = NewObject<UAcTitleModel>(GetTransientPackage());
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *WindowManager, Domain, Preferences);
	if (Sheet == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	TArray<FString> Sent;
	Access::UseHousingDomain(*Sheet, *HousingDomain);
	Access::RecordHousingSubmissions(*Sheet, [&Sent](uint32 Action, bool bValue, const FString& Name)
	{
		const TCHAR* What = Action == AC_HOUSING_ACTION_ADD_GUEST ? TEXT("add")
			: Action == AC_HOUSING_ACTION_REMOVE_GUEST ? TEXT("remove")
			: Action == AC_HOUSING_ACTION_SET_GUEST_STORAGE ? (bValue ? TEXT("allow storage") : TEXT("remove storage"))
			: Action == AC_HOUSING_ACTION_BOOT_PLAYER ? TEXT("boot")
			: Action == AC_HOUSING_ACTION_BOOT_ALL ? TEXT("boot everyone")
			: TEXT("other");
		Sent.Add(FString::Printf(TEXT("%s %s"), What, *Name));
	});
	Sheet->SetCharacterSheetOpen(true);
	FillCharacter(*Domain->GetModel());
	Access::SetTitleAndHousingModels(*Sheet, Titles, &Housing);
	FillHouse(Housing);
	Sheet->SelectTab(EAcCharacterSheetTab::Property);
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));

	TestEqual(TEXT("the guests are rows, none selected"), ShownGuests(*Sheet),
		FString(TEXT("Ander:Guest, Bree:Guest and storage")));
	UAcUiButton* Remove = Find<UAcUiButton>(*Sheet, TEXT("CharacterGuestRemove"));
	UAcUiButton* Storage = Find<UAcUiButton>(*Sheet, TEXT("CharacterGuestStorage"));
	if (!TestTrue(TEXT("Remove guest and the storage toggle are kit buttons"), Remove != nullptr && Storage != nullptr))
	{
		return false;
	}
	TestFalse(TEXT("nothing selected: Remove guest is off"), Remove->GetIsEnabled());
	TestFalse(TEXT("and so is the storage toggle"), Storage->GetIsEnabled());
	UAcUiButton* Boot = Find<UAcUiButton>(*Sheet, TEXT("CharacterGuestBoot"));
	if (!TestNotNull(TEXT("Boot guest is a kit button"), Boot))
	{
		return false;
	}
	TestFalse(TEXT("nothing selected: Boot guest is off"), Boot->GetIsEnabled());
	TestTrue(TEXT("Boot everyone needs no selection (nor the access list)"),
		Find<UAcUiButton>(*Sheet, TEXT("CharacterBootAll")) != nullptr &&
		Find<UAcUiButton>(*Sheet, TEXT("CharacterBootAll"))->GetIsEnabled());
	TestFalse(TEXT("an empty name field: Boot player is off"),
		Find<UAcUiButton>(*Sheet, TEXT("CharacterBootNamed"))->GetIsEnabled());
	// Boot everyone sits with the other boots beside Add guest, not in the Danger zone's row (whose copy
	// says its actions can't be undone; a boot can).
	const UAcUiButton* BootAll = Find<UAcUiButton>(*Sheet, TEXT("CharacterBootAll"));
	const UAcUiButton* Add = Find<UAcUiButton>(*Sheet, TEXT("CharacterGuestAdd"));
	const UAcUiButton* RemoveAll = Find<UAcUiButton>(*Sheet, TEXT("CharacterRemoveAllGuests"));
	TestTrue(TEXT("Boot everyone shares Add guest's row"), BootAll != nullptr && Add != nullptr &&
		BootAll->GetParent() != nullptr && BootAll->GetParent() == Add->GetParent());
	TestTrue(TEXT("and not the Danger zone's"), BootAll != nullptr && RemoveAll != nullptr &&
		BootAll->GetParent() != RemoveAll->GetParent());
	const UAcUiListRow* FirstRow = Find<UAcUiListRow>(*Sheet, TEXT("CharacterGuestRow0"));
	TestTrue(TEXT("a guest row never takes the keyboard (as Social's rows)"),
		FirstRow != nullptr && !FirstRow->GetIsFocusable());

	// A click selects the row; the actions then act on that guest, by the model's name.
	TestTrue(TEXT("Ander's row is clicked"), ClickGuestRow(*Sheet, 0));
	TestEqual(TEXT("a click selects the row"), ShownGuests(*Sheet),
		FString(TEXT("Ander:Guest(selected), Bree:Guest and storage")));
	TestTrue(TEXT("Remove guest is on for the selected guest"), Remove->GetIsEnabled());
	TestEqual(TEXT("a guest without storage: the toggle allows it"), Storage->GetLabel().ToString(),
		FString(TEXT("Allow storage")));
	TestTrue(TEXT("and is on"), Storage->GetIsEnabled());
	TestTrue(TEXT("and so is Boot guest"), Boot->GetIsEnabled());
	Click(*Sheet, TEXT("CharacterGuestRemove"));
	Click(*Sheet, TEXT("CharacterGuestStorage"));
	Click(*Sheet, TEXT("CharacterGuestBoot"));
	TestEqual(TEXT("Remove, the toggle and Boot send the selected guest's name"), FString::Join(Sent, TEXT("; ")),
		FString(TEXT("remove Ander; allow storage Ander; boot Ander")));
	Sent.Reset();

	TestTrue(TEXT("Bree's row is clicked"), ClickGuestRow(*Sheet, 1));
	TestEqual(TEXT("a second click moves the selection"), ShownGuests(*Sheet),
		FString(TEXT("Ander:Guest, Bree:Guest and storage(selected)")));
	TestEqual(TEXT("a guest with storage: the toggle removes it"), Storage->GetLabel().ToString(),
		FString(TEXT("Remove storage access")));
	Click(*Sheet, TEXT("CharacterGuestStorage"));
	TestEqual(TEXT("which is sent for Bree"), FString::Join(Sent, TEXT("; ")), FString(TEXT("remove storage Bree")));
	Sent.Reset();

	// A rebuild that keeps Bree keeps her selected, wherever her row now is; the toggle follows her access.
	FAcUiModelTestAccess::SetHousingAccess(Housing, false, true, false,
		{ Guest(0x50000005, TEXT("Aaron"), false), Guest(0x50000002, TEXT("Bree"), false),
			Guest(0x50000003, TEXT("Ander"), false) });
	TestEqual(TEXT("the selection survives a rebuild"), ShownGuests(*Sheet),
		FString(TEXT("Aaron:Guest, Ander:Guest, Bree:Guest(selected)")));
	TestEqual(TEXT("the toggle's label follows her access"), Storage->GetLabel().ToString(),
		FString(TEXT("Allow storage")));
	Click(*Sheet, TEXT("CharacterGuestRemove"));
	TestEqual(TEXT("and still acts on her"), FString::Join(Sent, TEXT("; ")), FString(TEXT("remove Bree")));
	Sent.Reset();

	// She leaves: the selection clears and nothing acts on anyone.
	FAcUiModelTestAccess::SetHousingAccess(Housing, false, true, false,
		{ Guest(0x50000005, TEXT("Aaron"), false), Guest(0x50000003, TEXT("Ander"), false) });
	TestEqual(TEXT("the selection clears when the guest leaves"), ShownGuests(*Sheet),
		FString(TEXT("Aaron:Guest, Ander:Guest")));
	TestEqual(TEXT("and is gone"), Access::SelectedGuestIid(*Sheet), static_cast<int64>(0));
	TestFalse(TEXT("Remove guest is off again"), Remove->GetIsEnabled());
	Click(*Sheet, TEXT("CharacterGuestRemove"));
	Click(*Sheet, TEXT("CharacterGuestStorage"));
	Click(*Sheet, TEXT("CharacterGuestBoot"));
	TestTrue(TEXT("with nothing selected nothing is sent"), Sent.IsEmpty());

	// Add guest still takes the name field, whatever row is selected.
	TestTrue(TEXT("Aaron's row is clicked"), ClickGuestRow(*Sheet, 0));
	UAcUiTextField* Name = Find<UAcUiTextField>(*Sheet, TEXT("CharacterGuestName"));
	if (!TestNotNull(TEXT("the name field"), Name))
	{
		return false;
	}
	Name->SetText(FText::FromString(TEXT("Dara")));
	Name->OnTextChanged.Broadcast(FText::FromString(TEXT("Dara")));
	Click(*Sheet, TEXT("CharacterGuestAdd"));
	TestEqual(TEXT("Add guest sends the typed name"), FString::Join(Sent, TEXT("; ")), FString(TEXT("add Dara")));
	Sent.Reset();
	// Boot player boots whoever the field names (a visitor to an open house is on no list); Boot everyone, all.
	TestTrue(TEXT("a typed name: Boot player is on"),
		Find<UAcUiButton>(*Sheet, TEXT("CharacterBootNamed"))->GetIsEnabled());
	Click(*Sheet, TEXT("CharacterBootNamed"));
	Click(*Sheet, TEXT("CharacterBootAll"));
	TestEqual(TEXT("Boot player sends the typed name, Boot everyone none"), FString::Join(Sent, TEXT("; ")),
		FString(TEXT("boot Dara; boot everyone ")));
	TestEqual(TEXT("and leaves the selection alone"), ShownGuests(*Sheet),
		FString(TEXT("Aaron:Guest(selected), Ander:Guest")));

	// No guests: no rows, and the selection goes with them.
	FAcUiModelTestAccess::SetHousingAccess(Housing, false, true, false, {});
	TestTrue(TEXT("no guests: no rows"), ShownGuests(*Sheet).IsEmpty());
	TestEqual(TEXT("and no selection"), Access::SelectedGuestIid(*Sheet), static_cast<int64>(0));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
