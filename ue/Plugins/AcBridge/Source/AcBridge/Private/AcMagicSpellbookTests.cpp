#include "AcMagicSpellOrder.h"
#include "AcTestScratch.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcMagicWidget.h"
#include "AcMagicWidgetParts.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTabStrip.h"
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
	constexpr int32 HelpfulBit = 0x0004;
	constexpr int32 SelfTargeted = 0x0008;
	constexpr int32 ReversedBit = 0x0010;
	constexpr int32 FellowshipBit = 0x2000;
	constexpr int32 CreatureTarget = 0x10;
	constexpr int32 ArmorTarget = 0x06;
	constexpr int32 WeaponTarget = 0x101;
	constexpr int32 WeaponCasterTarget = 0x8101;
	constexpr int32 CasterTarget = 0x8000;
	constexpr int32 LockTarget = 0x280;
	constexpr int32 PortalTarget = 0x10000;
	constexpr int32 LifestoneTarget = 0x10000000;

	FAcMagicSpellValue Spell(int64 SpellId, const TCHAR* Name, int32 Level, int64 Category, int64 IconId,
		int32 Bitfield = 0, int32 School = 1, int32 TargetType = 0)
	{
		FAcMagicSpellValue Value;
		Value.SpellId = SpellId;
		Value.Name = Name;
		Value.Level = Level;
		Value.Power = Level * 50;
		Value.Category = Category;
		Value.IconId = IconId;
		Value.Bitfield = Bitfield;
		Value.bHelpful = (Bitfield & HelpfulBit) != 0;
		Value.TargetType = TargetType;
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
		FString Root = FPaths::Combine(AcTestScratch::Dir(), TEXT("SpellbookFilters"),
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

	// #9042: a level or school with no check box is listed whatever the check boxes say, unless its other one is hidden.
	TArray<FAcMagicSpellValue> Custom = {Spell(41, TEXT("Alpha"), 9, 501, 1), Spell(42, TEXT("Beta"), 0, 502, 1),
		Spell(43, TEXT("Gamma"), 10, 503, 1), Spell(44, TEXT("Omega"), 1, 504, 1, 0, 6)};
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), Custom);
	TestEqual(TEXT("levels IX, 0 and 10 and school 6 are listed"), ShownSpells(*Magic), TArray<int64>({41, 42, 43, 44}));
	Magic->SetFilter(true, 1, false);
	TestEqual(TEXT("War hidden leaves the custom school"), ShownSpells(*Magic), TArray<int64>({44}));
	Magic->SetFilter(false, 1, false);
	TestEqual(TEXT("and level I hides its level I spell"), ShownSpells(*Magic).Num(), 0);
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

// #9857: self/other classification comes from the spell table's Bitfield and TargetType, never the English name.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicSpellTargetClassificationTest,
	"Mattekar.UI.Magic.Spellbook.TargetFilterClassification",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicSpellTargetClassificationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMagicSpellbookTests;
	const auto ExpectGroups = [this](const TCHAR* Label, const FAcMagicSpellValue& Value, bool bSelf, bool bOther, bool bCombat)
	{
		TestTrue(FString::Printf(TEXT("%s matches All"), Label),
			AcMagicWidgetParts::MatchesSpellTargetFilter(Value, EAcSpellTargetFilter::All));
		TestEqual(FString::Printf(TEXT("%s Self"), Label),
			AcMagicWidgetParts::MatchesSpellTargetFilter(Value, EAcSpellTargetFilter::Self), bSelf);
		TestEqual(FString::Printf(TEXT("%s Other"), Label),
			AcMagicWidgetParts::MatchesSpellTargetFilter(Value, EAcSpellTargetFilter::Other), bOther);
		TestEqual(FString::Printf(TEXT("%s CombatAndUtility"), Label),
			AcMagicWidgetParts::MatchesSpellTargetFilter(Value, EAcSpellTargetFilter::CombatAndUtility), bCombat);
	};

	// Standard self and other buffs, including renamed level VII spells and misleading English names.
	ExpectGroups(TEXT("Strength Self I"),
		Spell(2, TEXT("Strength Self I"), 1, 1, 0x138C, HelpfulBit | SelfTargeted, 4, CreatureTarget), true, false, false);
	ExpectGroups(TEXT("Might of the Lugians (renamed VII self buff)"),
		Spell(2087, TEXT("Might of the Lugians"), 7, 1, 0x138C, HelpfulBit | SelfTargeted, 4, CreatureTarget), true, false, false);
	ExpectGroups(TEXT("Strength Other I"),
		Spell(1, TEXT("Strength Other I"), 1, 1, 0x138C, HelpfulBit, 4, CreatureTarget), false, true, false);
	ExpectGroups(TEXT("Boon of Refinement (renamed VII other buff)"),
		Spell(2058, TEXT("Boon of Refinement"), 7, 1, 0x138C, HelpfulBit, 4, CreatureTarget), false, true, false);
	ExpectGroups(TEXT("English name saying 'Self' on a War bolt"),
		Spell(9001, TEXT("Flame Bolt Self I"), 1, 10, 0x1379, 0, 1, CreatureTarget), false, false, true);
	ExpectGroups(TEXT("English name saying 'Fireball' with Self+Helpful flags"),
		Spell(9002, TEXT("Fireball"), 1, 1, 0x138C, HelpfulBit | SelfTargeted, 4, CreatureTarget), true, false, false);

	// Fellowship buffs and weapon auras: cast on self/other as beneficial creature spells.
	ExpectGroups(TEXT("Fellowship Heal I"),
		Spell(2981, TEXT("Fellowship Heal I"), 1, 90, 0x1380, HelpfulBit | SelfTargeted | FellowshipBit, 2, CreatureTarget), true, false, false);
	ExpectGroups(TEXT("Fellowship Alchemy Mastery I"),
		Spell(2982, TEXT("Fellowship Alchemy Mastery I"), 1, 91, 0x1381, HelpfulBit | SelfTargeted | FellowshipBit, 4, CreatureTarget), true, false, false);
	ExpectGroups(TEXT("Aura of Blood Drinker Self I"),
		Spell(35, TEXT("Aura of Blood Drinker Self I"), 1, 92, 0x1382, HelpfulBit | SelfTargeted, 3, CreatureTarget), true, false, false);
	ExpectGroups(TEXT("Aura of Blood Drinker Other I"),
		Spell(5990, TEXT("Aura of Blood Drinker Other I"), 1, 92, 0x1382, HelpfulBit, 3, CreatureTarget), false, true, false);

	// Helpful player-redirectable equipment enchantments belong under BOTH Self and Other.
	ExpectGroups(TEXT("Impenetrability I (armor buff)"),
		Spell(51, TEXT("Impenetrability I"), 1, 20, 0x1385, HelpfulBit, 3, ArmorTarget), true, true, false);
	ExpectGroups(TEXT("Blade Bane I (armor bane)"),
		Spell(37, TEXT("Blade Bane I"), 1, 21, 0x1386, HelpfulBit, 3, ArmorTarget), true, true, false);
	ExpectGroups(TEXT("Olthoi's Bane (renamed VII armor bane)"),
		Spell(2092, TEXT("Olthoi's Bane"), 7, 21, 0x1386, HelpfulBit, 3, ArmorTarget), true, true, false);
	ExpectGroups(TEXT("Prodigal Blood Drinker (weapon buff 0x101)"),
		Spell(3688, TEXT("Prodigal Blood Drinker"), 7, 23, 0x1386, HelpfulBit, 3, WeaponTarget), true, true, false);
	ExpectGroups(TEXT("Minor Hermetic Link (weapon/caster buff 0x8101)"),
		Spell(3199, TEXT("Minor Hermetic Link"), 1, 24, 0x1386, HelpfulBit, 3, WeaponCasterTarget), true, true, false);
	ExpectGroups(TEXT("Major Spirit Thirst (caster buff 0x8000)"),
		Spell(3250, TEXT("Major Spirit Thirst"), 1, 25, 0x1386, HelpfulBit, 3, CasterTarget), true, true, false);

	// Harmful item spells, lock spells, War, Void, debuffs, portals, and recalls stay in Combat & Utility only.
	ExpectGroups(TEXT("Brittlemail I (harmful armor spell)"),
		Spell(52, TEXT("Brittlemail I"), 1, 26, 0x1385, ReversedBit, 3, ArmorTarget), false, false, true);
	ExpectGroups(TEXT("Blade Lure I (harmful armor lure)"),
		Spell(38, TEXT("Blade Lure I"), 1, 27, 0x1386, ReversedBit, 3, ArmorTarget), false, false, true);
	ExpectGroups(TEXT("Blood Loather I (harmful weapon spell)"),
		Spell(1600, TEXT("Blood Loather I"), 1, 28, 0x1386, ReversedBit, 3, WeaponTarget), false, false, true);
	ExpectGroups(TEXT("Lure Blade I (harmful weapon/caster spell)"),
		Spell(1601, TEXT("Lure Blade I"), 1, 29, 0x1386, ReversedBit, 3, WeaponCasterTarget), false, false, true);
	ExpectGroups(TEXT("Hermetic Void I (harmful caster spell)"),
		Spell(1602, TEXT("Hermetic Void I"), 1, 30, 0x1386, 0, 3, CasterTarget), false, false, true);
	ExpectGroups(TEXT("Strengthen Lock I (lock spell)"),
		Spell(149, TEXT("Strengthen Lock I"), 1, 22, 0x1387, 0, 3, LockTarget), false, false, true);
	ExpectGroups(TEXT("Hypothetical helpful lock spell (0x280)"),
		Spell(9003, TEXT("Helpful Lock"), 1, 22, 0x1387, HelpfulBit, 3, LockTarget), false, false, true);
	ExpectGroups(TEXT("Flame Bolt I (War)"),
		Spell(27, TEXT("Flame Bolt I"), 1, 10, 0x1379, 0, 1, CreatureTarget), false, false, true);
	ExpectGroups(TEXT("Frost Ring I (untargeted AoE War)"),
		Spell(91, TEXT("Frost Ring I"), 1, 11, 0x1379, 0, 1, 0), false, false, true);
	ExpectGroups(TEXT("Nether Bolt I (Void)"),
		Spell(5349, TEXT("Nether Bolt I"), 1, 12, 0x1379, 0, 5, CreatureTarget), false, false, true);
	ExpectGroups(TEXT("Primary Portal Recall"),
		Spell(48, TEXT("Primary Portal Recall"), 1, 30, 0x1388, SelfTargeted, 3, PortalTarget), false, false, true);
	ExpectGroups(TEXT("Lifestone Recall"),
		Spell(1635, TEXT("Lifestone Recall"), 1, 31, 0x1389, SelfTargeted, 3, PortalTarget), false, false, true);
	ExpectGroups(TEXT("Primary Portal Tie"),
		Spell(47, TEXT("Primary Portal Tie"), 1, 32, 0x138A, 0, 3, PortalTarget), false, false, true);
	ExpectGroups(TEXT("Lifestone Tie"),
		Spell(1634, TEXT("Lifestone Tie"), 1, 33, 0x138B, 0, 3, LifestoneTarget), false, false, true);
	ExpectGroups(TEXT("Quest recall with Creature TargetType and Helpful=0"),
		Spell(2931, TEXT("Aerlinthe Recall"), 1, 34, 0x138B, SelfTargeted, 3, CreatureTarget), false, false, true);
	ExpectGroups(TEXT("Imperil Other I (Life debuff)"),
		Spell(25, TEXT("Imperil Other I"), 1, 40, 0x138D, ReversedBit, 2, CreatureTarget), false, false, true);
	ExpectGroups(TEXT("Weakness Self I (self debuff)"),
		Spell(4, TEXT("Weakness Self I"), 1, 41, 0x138E, SelfTargeted | ReversedBit, 4, CreatureTarget), false, false, true);
	return true;
}

// #9857: the target filter combines with school, level, and search, persists per character in the layout profile
// (never touching the server filter word), and reads leniently while keeping sibling/unknown fields.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicSpellTargetFilterWindowAndProfileTest,
	"Mattekar.UI.Magic.Spellbook.TargetFilterCombinesAndPersists",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicSpellTargetFilterWindowAndProfileTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMagicSpellbookTests;
	const TArray<FAcMagicSpellValue> TargetBook = {
		Spell(1, TEXT("Armor Self I"), 1, 10, 0x1380, HelpfulBit | SelfTargeted, 2, CreatureTarget),
		Spell(2, TEXT("Armor Other I"), 1, 10, 0x1380, HelpfulBit, 2, CreatureTarget),
		Spell(3, TEXT("Might of the Lugians"), 7, 11, 0x138C, HelpfulBit | SelfTargeted, 4, CreatureTarget),
		Spell(4, TEXT("Boon of Refinement"), 7, 11, 0x138C, HelpfulBit, 4, CreatureTarget),
		Spell(5, TEXT("Fellowship Heal I"), 1, 12, 0x1381, HelpfulBit | SelfTargeted | FellowshipBit, 2, CreatureTarget),
		Spell(6, TEXT("Flame Bolt I"), 1, 13, 0x1379, 0, 1, CreatureTarget),
		Spell(7, TEXT("Impenetrability I"), 1, 14, 0x1385, HelpfulBit, 3, ArmorTarget),
		Spell(8, TEXT("Primary Portal Recall"), 1, 15, 0x1388, SelfTargeted, 3, PortalTarget),
		Spell(9, TEXT("Blade Bane I"), 1, 16, 0x1386, HelpfulBit, 3, ArmorTarget),
		Spell(10, TEXT("Brittlemail I"), 1, 17, 0x1385, ReversedBit, 3, ArmorTarget),
	};

	FProfile Profile;
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	Domain->BindWindowManagerForTesting(Profile.WindowManager);
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), TargetBook);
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
	UAcUiTabStrip* TargetStrip = Cast<UAcUiTabStrip>(Magic->WidgetTree->FindWidget(TEXT("MagicTargetFilter")));
	UAcUiTextField* Search = Cast<UAcUiTextField>(Magic->WidgetTree->FindWidget(TEXT("MagicSearch")));
	if (!TestTrue(TEXT("target strip and search are built"), TargetStrip && Search))
	{
		return false;
	}
	TestEqual(TEXT("starts on All"), TargetStrip->GetSelectedIndex(), 0);
	TestEqual(TEXT("all 10 spells shown"), ShownSpells(*Magic).Num(), 10);

	// 1-click Self filter isolates self buffs, fellowship heals, and helpful armor/weapon buffs (Impenetrability, Blade Bane).
	const uint32 InitialFilterMask = Domain->GetSpellbookFilterMask();
	TargetStrip->SelectTab(static_cast<int32>(EAcSpellTargetFilter::Self));
	TestEqual(TEXT("Self filter lists Self buffs plus redirectable armor buffs"), ShownSpells(*Magic),
		TArray<int64>({1, 9, 5, 7, 3}));
	TestTrue(TEXT("saved in the character's layout profile"),
		Profile.WindowManager->GetSpellTargetFilter() == EAcSpellTargetFilter::Self);
	TestEqual(TEXT("server filter mask is untouched"), Domain->GetSpellbookFilterMask(), InitialFilterMask);

	// Combines with school, level, and search.
	Magic->SetFilter(true, 4, false); // hide Creature
	Magic->SetFilter(true, 3, false); // hide Item
	TestEqual(TEXT("Self + hide Creature/Item leaves Life self spells"), ShownSpells(*Magic), TArray<int64>({1, 5}));
	Search->OnTextChanged.Broadcast(FText::FromString(TEXT("fellowship")));
	TestEqual(TEXT("Self + hide Creature/Item + search narrows to Fellowship Heal"), ShownSpells(*Magic), TArray<int64>({5}));
	Search->OnTextChanged.Broadcast(FText::GetEmpty());
	Magic->SetFilter(true, 4, true);
	Magic->SetFilter(true, 3, true);
	Magic->SetFilter(false, 1, false); // hide level I
	TestEqual(TEXT("Self + hide level I leaves Might of the Lugians"), ShownSpells(*Magic), TArray<int64>({3}));
	Magic->SetFilter(false, 1, true);

	// Other also includes helpful armor/weapon buffs (double membership), while Combat & Utility holds War, Brittlemail, Portal.
	TargetStrip->SelectTab(static_cast<int32>(EAcSpellTargetFilter::Other));
	TestEqual(TEXT("Other filter lists Other buffs plus redirectable armor buffs"), ShownSpells(*Magic),
		TArray<int64>({2, 9, 4, 7}));
	TargetStrip->SelectTab(static_cast<int32>(EAcSpellTargetFilter::CombatAndUtility));
	TestEqual(TEXT("Combat & Utility lists War, Brittlemail, and Portal spells"), ShownSpells(*Magic),
		TArray<int64>({10, 6, 8}));

	// ShowSpell clears target filter when the target spell is hidden by it.
	Magic->ShowSpell(1);
	TestTrue(TEXT("ShowSpell resets target filter to All"),
		Magic->GetTargetFilter() == EAcSpellTargetFilter::All && TargetStrip->GetSelectedIndex() == 0);
	TestEqual(TEXT("and selects Armor Self I"), Magic->GetSelectedSpellId(), static_cast<int64>(1));

	// Persists across window recreation and stays isolated per character.
	Magic->SetTargetFilter(EAcSpellTargetFilter::Self);
	TestTrue(TEXT("profile flushes to disk"), Profile.WindowManager->GetLayoutProfiles().Flush());
	Magic->RemoveFromParent();
	Magic = MakeWindow();
	TargetStrip = Cast<UAcUiTabStrip>(Magic->WidgetTree->FindWidget(TEXT("MagicTargetFilter")));
	TestTrue(TEXT("a new window restores Self"),
		Magic->GetTargetFilter() == EAcSpellTargetFilter::Self && TargetStrip && TargetStrip->GetSelectedIndex() == 1);
	TestEqual(TEXT("and lists Self plus redirectable armor buffs"), ShownSpells(*Magic),
		TArray<int64>({1, 9, 5, 7, 3}));

	// Edit HUD Reset keeps the target filter.
	FAcLayoutProfileStore& Store = Profile.WindowManager->GetLayoutProfiles();
	TestTrue(TEXT("Magic moves"), Store.SetPanelPlacement(TEXT("Magic"), FVector2D(0.5, 0.5), nullptr, 0.0));
	TestTrue(TEXT("Edit HUD Reset drops the place"), Store.ResetPlacements({FName(TEXT("Magic"))}, 0.0));
	TestTrue(TEXT("and keeps target filter"), Profile.WindowManager->GetSpellTargetFilter() == EAcSpellTargetFilter::Self);

	// Another character on the same account starts at All.
	Profile.Activate(0x50000032u);
	TestTrue(TEXT("another character starts at All"),
		Magic->GetTargetFilter() == EAcSpellTargetFilter::All && ShownSpells(*Magic).Num() == 10);

	// Returning to character 1 restores Self; resetting to All drops spellFilters when nothing else is held.
	Profile.Activate(0x50000031u);
	TestTrue(TEXT("first character still has Self"), Magic->GetTargetFilter() == EAcSpellTargetFilter::Self);
	Magic->SetTargetFilter(EAcSpellTargetFilter::All);
	const FAcLayoutEntry* Entry = Store.Find(TEXT("Magic"));
	TestTrue(TEXT("clearing back to All drops empty spellFilters"),
		Entry && !Entry->Extra->HasField(AcLayoutProfileFormat::SpellFiltersField));
	Magic->RemoveFromParent();

	// Lenient read, sibling preservation, and no-op leaving inherited account default untouched.
	{
		FProfile Inherited(TEXT(R"("Magic":{"anchor":[0.6,0.2],"spellFilters":{"target":"future_mode","hiddenSchools":[2],"keepMe":1}})"));
		FAcLayoutProfileStore& InheritedStore = Inherited.WindowManager->GetLayoutProfiles();
		TestTrue(TEXT("unknown target reads leniently as All"),
			Inherited.WindowManager->GetSpellTargetFilter() == EAcSpellTargetFilter::All);
		TestTrue(TEXT("setting All is a no-op"), InheritedStore.SetSpellTargetFilter(EAcSpellTargetFilter::All, 0.0));
		TestFalse(TEXT("and writes nothing"), InheritedStore.HasPendingWrite());
		TestTrue(TEXT("so Magic stays inherited"), InheritedStore.FindSource(TEXT("Magic")) == EAcLayoutSource::Account);

		TestTrue(TEXT("setting Other writes target"), InheritedStore.SetSpellTargetFilter(EAcSpellTargetFilter::Other, 0.0));
		TArray<int32> Schools;
		TArray<int32> Levels;
		TestTrue(TEXT("keeping hiddenSchools"), Inherited.WindowManager->GetSpellFilters(Schools, Levels) &&
			Schools == TArray<int32>({2}));
		const FAcLayoutEntry* Written = InheritedStore.Find(TEXT("Magic"));
		const TSharedPtr<FJsonObject>* Filters = nullptr;
		TestTrue(TEXT("and keeping unknown sibling fields"), Written &&
			Written->Extra->TryGetObjectField(AcLayoutProfileFormat::SpellFiltersField, Filters) && Filters &&
			(*Filters)->HasField(TEXT("keepMe")));

		// Malformed non-string target and non-object spellFilters both read leniently as All.
		FAcLayoutEntry Malformed;
		TSharedRef<FJsonObject> BadObj = MakeShared<FJsonObject>();
		BadObj->SetNumberField(TEXT("target"), 42);
		Malformed.Extra->SetObjectField(AcLayoutProfileFormat::SpellFiltersField, BadObj);
		TestTrue(TEXT("non-string target reads as All"), Malformed.GetSpellTargetFilter() == EAcSpellTargetFilter::All);
		Malformed.Extra->SetStringField(AcLayoutProfileFormat::SpellFiltersField, TEXT("bad"));
		TestTrue(TEXT("non-object spellFilters reads as All"), Malformed.GetSpellTargetFilter() == EAcSpellTargetFilter::All);
	}
	return true;
}

#endif
