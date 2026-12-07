#include "AcMagicSpellOrder.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcMagicWidget.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTextField.h"

#include "Blueprint/WidgetTree.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

// The Spellbook lists spells by line, each line by level (a line's renamed levels with it), and its search matches the
// line; its school and level filters are the character's, saved in the layout profile.

namespace AcMagicSpellbookTests
{
	constexpr int32 SelfTargeted = 0x0008;

	FAcMagicSpellValue Spell(int64 SpellId, const TCHAR* Name, int32 Level, int64 Category, int64 IconId,
		int32 Bitfield = 0, int32 School = 1)
	{
		FAcMagicSpellValue Value;
		Value.SpellId = SpellId;
		Value.Name = Name;
		Value.Level = Level;
		Value.Power = Level * 50;
		Value.Category = Category;
		Value.IconId = IconId;
		Value.Bitfield = Bitfield;
		Value.School = School;
		Value.bLearned = true;
		return Value;
	}

	/** Frost Bolt I, II, VII (Icy Torment) and VIII; Strength Self and Other (one category); two cantrips; out of order. */
	TArray<FAcMagicSpellValue> Book()
	{
		return {
			Spell(1, TEXT("Icy Torment"), 7, 119, 0x1379),
			Spell(2, TEXT("Strength Other II"), 2, 1, 0x138C, 0, 4),
			Spell(3, TEXT("Frost Bolt II"), 2, 119, 0x1379),
			Spell(4, TEXT("Incantation of Frost Bolt"), 8, 119, 0x1379),
			Spell(5, TEXT("Might of the Lugians"), 7, 1, 0x138C, SelfTargeted, 4),
			Spell(6, TEXT("Strength Self I"), 1, 1, 0x138C, SelfTargeted, 4),
			Spell(7, TEXT("Frost Bolt I"), 1, 119, 0x1379),
			Spell(8, TEXT("Major Strength"), 2, 261, 0x2000, 0, 4),
			Spell(9, TEXT("Acid Arc I"), 1, 117, 0x2723),
			Spell(10, TEXT("Minor Strength"), 1, 261, 0x2000, 0, 4),
			Spell(11, TEXT("Strength Other Incantation"), 6, 1, 0x138C, 0, 4),
		};
	}

	/** A window manager with a writable profile active for Gid under its own transient folder. */
	struct FProfile
	{
		FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("SpellbookFilters"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();

		/** AccountPanels: the account default's `panels` members (JSON text), written before the profile activates. */
		explicit FProfile(const FString& AccountPanels = FString())
		{
			WindowManager->GetLayoutProfiles().SetRoot(Root);
			if (!AccountPanels.IsEmpty())
			{
				FFileHelper::SaveStringToFile(FString::Printf(
					TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"panels\":{%s}}"), *AccountPanels),
					*FPaths::Combine(Root, TEXT("Accounts"), TEXT("v1-00000000000000fa"), TEXT("Layout"),
						TEXT("default.json")));
			}
			Activate(0x50000031u);
		}

		void Activate(uint32 Gid) const
		{
			FAcLocalAccountScope Scope;
			Scope.Token = TEXT("v1-00000000000000fa");
			Scope.bWritable = true;
			WindowManager->ActivateLayoutProfile(Scope, Gid);
		}

		~FProfile()
		{
			WindowManager->GetLayoutProfiles().Deactivate();
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		}
	};

	/** The spell ids the window's shown rows carry, top to bottom. */
	TArray<int64> ShownSpells(UAcMagicWidget& Magic)
	{
		TArray<int64> Shown;
		for (int32 Slot = 0;; ++Slot)
		{
			const UAcUiListRow* Row = Cast<UAcUiListRow>(
				Magic.WidgetTree->FindWidget(FName(*FString::Printf(TEXT("MagicSpellRow%d"), Slot))));
			if (!Row)
			{
				break;
			}
			if (Row->IsVisible())
			{
				Shown.Add(Row->GetPayload().Id);
			}
		}
		return Shown;
	}

	bool IsChecked(UAcMagicWidget& Magic, const TCHAR* Name)
	{
		const UAcUiCheckBox* Check = Cast<UAcUiCheckBox>(Magic.WidgetTree->FindWidget(Name));
		return Check && Check->IsChecked();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicSpellOrderTest,
	"Mattekar.UI.Magic.Spellbook.OrderByLine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicSpellOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMagicSpellbookTests;
	TestEqual(TEXT("a numeral names its line"), AcMagicSpellOrder::LineNameFromSpellName(TEXT("Frost Bolt VI")),
		FString(TEXT("Frost Bolt")));
	TestEqual(TEXT("so does Incantation of"), AcMagicSpellOrder::LineNameFromSpellName(TEXT("Incantation of Frost Bolt")),
		FString(TEXT("Frost Bolt")));
	TestEqual(TEXT("and a closing Incantation"),
		AcMagicSpellOrder::LineNameFromSpellName(TEXT("Strength Other Incantation")), FString(TEXT("Strength Other")));
	TestEqual(TEXT("a word that only ends in a numeral's letters is no numeral"),
		AcMagicSpellOrder::LineNameFromSpellName(TEXT("Thew")), FString());
	TestEqual(TEXT("a name with none says none"), AcMagicSpellOrder::LineNameFromSpellName(TEXT("Icy Torment")),
		FString());

	TArray<FAcMagicSpellValue> Spells = Book();
	Spells.Add(Spell(12, TEXT("Frost Bolt III"), 3, 119, 0x1379));
	Spells.Last().bLearned = false;
	TArray<int32> Order;
	AcMagicSpellOrder::Arrange(Spells, Order);
	TArray<int64> Ids;
	for (const int32 Index : Order)
	{
		Ids.Add(Spells[Index].SpellId);
	}
	// Acid Arc; Frost Bolt I, II, VII, VIII; the cantrips by their lowest's name (Minor Strength); then Strength Other,
	// Strength Self, each by level.
	TestEqual(TEXT("lines by name, each by level, the renamed levels with their line"), Ids,
		TArray<int64>({9, 7, 3, 1, 4, 10, 8, 2, 11, 6, 5}));
	TestEqual(TEXT("Icy Torment is Frost Bolt's"), Spells[0].LineName, FString(TEXT("Frost Bolt")));
	TestEqual(TEXT("Might of the Lugians is Strength Self's, not Strength Other's"), Spells[4].LineName,
		FString(TEXT("Strength Self")));
	TestTrue(TEXT("a line no name names has no line name"), Spells[7].LineName.IsEmpty());
	TestTrue(TEXT("an unlearned spell is not listed"), !Ids.Contains(12) && Spells.Last().LineName.IsEmpty());

	// Category 0 (none given): a name's line still groups its levels; a spell whose name says none stays its own line.
	TArray<FAcMagicSpellValue> Uncategorized = {Spell(21, TEXT("Old Bolt II"), 2, 0, 0), Spell(22, TEXT("Aardvark"), 5, 0, 0),
		Spell(23, TEXT("Old Bolt I"), 1, 0, 0), Spell(24, TEXT("Zebra"), 1, 0, 0)};
	AcMagicSpellOrder::Arrange(Uncategorized, Order);
	Ids.Reset();
	for (const int32 Index : Order)
	{
		Ids.Add(Uncategorized[Index].SpellId);
	}
	TestEqual(TEXT("without a category, by name and line"), Ids, TArray<int64>({22, 23, 21, 24}));
	TestTrue(TEXT("and no line taken from another spell"), Uncategorized[1].LineName.IsEmpty() &&
		Uncategorized[3].LineName.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileSpellFiltersTest,
	"Mattekar.UI.LayoutProfile.SpellFilters.PerCharacterAndLenient",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileSpellFiltersTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMagicSpellbookTests;
	FProfile Profile;
	FAcLayoutProfileStore& Store = Profile.WindowManager->GetLayoutProfiles();
	TArray<int32> Schools;
	TArray<int32> Levels;
	TestFalse(TEXT("a new character hides nothing"), Profile.WindowManager->GetSpellFilters(Schools, Levels));
	TestTrue(TEXT("hiding Item and levels I-II is recorded"), Store.SetSpellFilters({3}, {2, 1}, 0.0));
	TestTrue(TEXT("and written"), Store.Flush());

	Profile.Activate(0x50000032u);
	TestFalse(TEXT("another character on the account hides nothing"), Profile.WindowManager->GetSpellFilters(Schools, Levels));

	Profile.Activate(0x50000031u);
	TestTrue(TEXT("the first character reads its filters back"), Profile.WindowManager->GetSpellFilters(Schools, Levels) &&
		Schools == TArray<int32>({3}) && Levels == TArray<int32>({1, 2}));
	TestTrue(TEXT("its Magic window moves"), Store.SetPanelPlacement(TEXT("Magic"), FVector2D(0.5, 0.5), nullptr, 0.0));
	TestTrue(TEXT("Edit HUD's Reset drops the place"), Store.ResetPlacements({FName(TEXT("Magic"))}, 0.0));
	TestTrue(TEXT("and keeps the filters"), Profile.WindowManager->GetSpellFilters(Schools, Levels) && Schools.Num() == 1);

	TestTrue(TEXT("showing everything again applies"), Store.SetSpellFilters({}, {}, 0.0));
	const FAcLayoutEntry* Entry = Store.Find(TEXT("Magic"));
	TestTrue(TEXT("and drops the field"), Entry && !Entry->Extra->HasField(AcLayoutProfileFormat::SpellFiltersField));
	TestFalse(TEXT("a value no reader reads is refused"), Store.SetSpellFilters({0}, {}, 0.0));

	// Lenient: a malformed value reads as nothing hidden and is not a reason to reject the file.
	FAcLayoutEntry Malformed;
	TSharedRef<FJsonObject> Filters = MakeShared<FJsonObject>();
	Filters->SetStringField(TEXT("hiddenSchools"), TEXT("war"));
	Malformed.Extra->SetObjectField(AcLayoutProfileFormat::SpellFiltersField, Filters);
	Malformed.FindSpellFilters(Schools, Levels);
	TestTrue(TEXT("a malformed list hides nothing"), Schools.IsEmpty() && Levels.IsEmpty());
	Malformed.Extra->SetStringField(AcLayoutProfileFormat::SpellFiltersField, TEXT("not an object"));
	TestFalse(TEXT("nor does a spellFilters that is not an object"), Malformed.FindSpellFilters(Schools, Levels));
	TestTrue(TEXT("both lists empty"), Schools.IsEmpty() && Levels.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicSpellbookWindowTest,
	"Mattekar.UI.Magic.Spellbook.LineSearchAndSavedFilters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicSpellbookWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMagicSpellbookTests;
	FProfile Profile;
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	Domain->BindWindowManagerForTesting(Profile.WindowManager);
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), Book());
	const auto MakeWindow = [&]()
	{
		UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
		Profile.WindowManager->Present(Magic);
		Magic->SetMagicDomain(Domain);
		FAcUiModelTestAccess::SetMagicWidget(*Domain, Magic);
		Magic->SetMagicOpen(true);
		return Magic;
	};
	UAcMagicWidget* Magic = MakeWindow();
	ON_SCOPE_EXIT
	{
		FAcUiModelTestAccess::SetMagicWidget(*Domain, nullptr);
		Domain->BindWindowManagerForTesting(nullptr);
	};
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	TestEqual(TEXT("the book lists by line, then level"), ShownSpells(*Magic),
		TArray<int64>({9, 7, 3, 1, 4, 10, 8, 2, 11, 6, 5}));

	UAcUiTextField* Search = Cast<UAcUiTextField>(Magic->WidgetTree->FindWidget(TEXT("MagicSearch")));
	if (!TestNotNull(TEXT("the search is built"), Search))
	{
		return false;
	}
	Search->OnTextChanged.Broadcast(FText::FromString(TEXT("frost bolt")));
	TestEqual(TEXT("a search for the line finds every level, its renamed ones too"), ShownSpells(*Magic),
		TArray<int64>({7, 3, 1, 4}));
	Search->OnTextChanged.Broadcast(FText::GetEmpty());

	// A player's filters are saved; the next session's window (a new one) shows them.
	Magic->SetFilter(true, 1, false);
	Magic->SetFilter(false, 2, false);
	TestEqual(TEXT("War and level II hidden"), ShownSpells(*Magic), TArray<int64>({10, 11, 6, 5}));
	TArray<int32> Schools;
	TArray<int32> Levels;
	TestTrue(TEXT("the filters are in the profile"), Profile.WindowManager->GetSpellFilters(Schools, Levels) &&
		Schools == TArray<int32>({1}) && Levels == TArray<int32>({2}));
	Magic->RemoveFromParent();
	Magic = MakeWindow();
	TestFalse(TEXT("a new window shows War cleared"), IsChecked(*Magic, TEXT("MagicSchool1")));
	TestFalse(TEXT("and level II"), IsChecked(*Magic, TEXT("MagicLevel2")));
	TestTrue(TEXT("and the rest checked"), IsChecked(*Magic, TEXT("MagicSchool4")) && IsChecked(*Magic, TEXT("MagicLevel1")));
	TestEqual(TEXT("and lists what they allow"), ShownSpells(*Magic), TArray<int64>({10, 11, 6, 5}));

	// Another character's profile, pushed: its own filters (none).
	Profile.Activate(0x50000032u);
	Magic->FollowSavedSpellFilters();
	TestTrue(TEXT("another character shows everything"), IsChecked(*Magic, TEXT("MagicSchool1")) &&
		IsChecked(*Magic, TEXT("MagicLevel2")) && ShownSpells(*Magic).Num() == 11);
	Magic->RemoveFromParent();
	return true;
}

// Saving filters never loses what this build cannot show, and a save that changes nothing leaves an inherited entry
// inherited.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicSpellFiltersKeepWhatTheyHoldTest,
	"Mattekar.UI.Magic.Spellbook.SavedFiltersKeepWhatTheyHold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicSpellFiltersKeepWhatTheyHoldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMagicSpellbookTests;
	{
		// An empty object on the account default: showing everything again is no change, and writes nothing.
		FProfile Profile(TEXT(R"("Magic":{"anchor":[0.6,0.2],"spellFilters":{}})"));
		FAcLayoutProfileStore& Store = Profile.WindowManager->GetLayoutProfiles();
		TestTrue(TEXT("Magic follows the account default"), Store.FindSource(TEXT("Magic")) == EAcLayoutSource::Account);
		TestTrue(TEXT("clearing clear filters applies"), Store.SetSpellFilters({}, {}, 0.0));
		TestFalse(TEXT("and writes nothing"), Store.HasPendingWrite());
		TestTrue(TEXT("so Magic still follows the account default"),
			Store.FindSource(TEXT("Magic")) == EAcLayoutSource::Account);
	}
	{
		// A later build's school (9) and field, beside a malformed level list: a check box change keeps both.
		FProfile Profile(TEXT(R"("Magic":{"spellFilters":{"hiddenSchools":[9],"hiddenLevels":"bad","sortBy":"line"}})"));
		FHudLayoutTestViewport Viewport;
		UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
		Domain->BindWindowManagerForTesting(Profile.WindowManager);
		FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), Book());
		UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
		if (!TestNotNull(TEXT("the magic window is created"), Magic))
		{
			Domain->BindWindowManagerForTesting(nullptr);
			return false;
		}
		ON_SCOPE_EXIT
		{
			Magic->RemoveFromParent();
			Domain->BindWindowManagerForTesting(nullptr);
		};
		Profile.WindowManager->Present(Magic);
		Magic->SetMagicDomain(Domain);
		TestTrue(TEXT("every school this build shows starts checked"), IsChecked(*Magic, TEXT("MagicSchool1")) &&
			IsChecked(*Magic, TEXT("MagicSchool5")));
		Magic->SetFilter(true, 1, false);
		TArray<int32> Schools;
		TArray<int32> Levels;
		TestTrue(TEXT("War is saved hidden beside the later school"), Profile.WindowManager->GetSpellFilters(Schools, Levels) &&
			Schools.Contains(1) && Schools.Contains(9) && Schools.Num() == 2);
		const FAcLayoutEntry* Entry = Profile.WindowManager->GetLayoutProfiles().Find(TEXT("Magic"));
		const TSharedPtr<FJsonObject>* Filters = nullptr;
		TestTrue(TEXT("and the later field is kept"), Entry &&
			Entry->Extra->TryGetObjectField(AcLayoutProfileFormat::SpellFiltersField, Filters) && Filters &&
			(*Filters)->HasField(TEXT("sortBy")));
		Magic->SetFilter(true, 1, true);
		TestTrue(TEXT("showing War again still keeps the later school"),
			Profile.WindowManager->GetSpellFilters(Schools, Levels) && Schools == TArray<int32>({9}));
	}
	return true;
}

#endif
