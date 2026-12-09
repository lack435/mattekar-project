#include "AcItemExamineLines.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterDomain.h"
#include "AcCharacterModel.h"
#include "AcItemTooltipText.h"
#include "AcNativeItemDetailProjection.h"
#include "AcNativeUiEvent.h"
#include "AcUiInventoryModel.h"
#include "AcUiModelTestAccess.h"
#include "Kit/AcUiRichTooltip.h"
#include "ac_bridge_protocol.h"

#include "Misc/AutomationTest.h"

// #4641: the rest of retail's item examine lines (the v164 item-lines record), built straight from a detail as the
// Inventory tooltip and the target frame's Details both build them.
namespace AcItemExamineLinesTests
{
	constexpr int32 ShieldSkill = 48;

	FAcUiInventoryDetail Appraised()
	{
		FAcUiInventoryDetail Out;
		Out.Iid = 0x80000201;
		Out.PlayerEpoch = 1;
		Out.Values.SetNumZeroed(AC_ITEM_DETAIL_VALUE_COUNT);
		Out.AppraisalState = EAcUiInventoryDetailState::Known;
		Out.MagicState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
		Out.EnchantState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
		Out.Extras.Lines.Present = AC_ITEM_LINES_READ;
		return Out;
	}

	FString RowValue(const FAcUiRichTooltipContent& Content, const TCHAR* Label)
	{
		const FAcUiRichTooltipLine* Row = Content.Lines.FindByPredicate([Label](const FAcUiRichTooltipLine& Line)
		{
			return Line.Kind == EAcUiRichTooltipLineKind::Row && Line.Text.ToString() == Label;
		});
		return Row != nullptr ? Row->Value.ToString() : FString();
	}

	/** A character whose Shield skill is Effective, in Class. */
	UAcCharacterModel* CharacterWithShield(int32 Effective, EAcCharacterAdvancementClass Class)
	{
		UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
		FAcCharacterSkillValue Shield;
		Shield.Id = ShieldSkill;
		Shield.Name = TEXT("Shield");
		Shield.BaseValue = Effective;
		Shield.EffectiveValue = Effective;
		Shield.AdvancementClass = Class;
		FAcUiModelTestAccess::SetCharacter(*Domain->GetModel(), 80, 0, 0, 0, {}, {}, {Shield}, {}, {});
		return Domain->GetModel();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeShieldProfileTest,
	"Mattekar.UI.ItemExamineLines.NativeShieldProfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeShieldProfileTest::RunTest(const FString&)
{
	using namespace AcItemExamineLinesTests;
	FAcNativeAppraisal Appraisal;
	Appraisal.Profile.WireSuccess = 1;
	Appraisal.Profile.Integers.Entries = {{25, 30}, {28, 180}};
	Appraisal.ItemType = 2;
	Appraisal.ValidLocations = 0x200000;
	const AcCore::FClientRuleProfile& Rules = AcCore::FindClientRuleProfile("darkdestiny.xyz", 9000);
	const FAcUiInventoryItem Item;
	FAcUiInventoryDetail Detail = Appraised();
	Detail.AppraisalPresentMask = AcAppraisalField::ArmorLevel;
	Detail.ArmorLevel = 180;
	AcItemExamineLines::FContext Context{Item, &Detail, nullptr, nullptr,
		CharacterWithShield(100, EAcCharacterAdvancementClass::Trained)};
	Context.bRetailExamination = true;
	Detail.Extras = AcProjectNativeItemDetail(Appraisal, 1).Extras;
	FAcUiRichTooltipContent Out;
	AcItemExamineLines::AppendWeapon(Context, Out);
	TestEqual(TEXT("Retail uses the appraisal's armor level"), RowValue(Out, TEXT("Base Shield Level")), FString(TEXT("180")));

	Detail.Extras = AcProjectNativeItemDetail(Appraisal, 1, Rules).Extras;
	Out = {};
	AcItemExamineLines::AppendWeapon(Context, Out);
	TestEqual(TEXT("Dark Destiny uses item level"), RowValue(Out, TEXT("Base Shield Level")), FString(TEXT("30")));
	TestEqual(TEXT("The effective value caps at the profiled base"),
		RowValue(Out, TEXT("Effective Shield Level ")), FString(TEXT("30 (with Shield skill)")));

	Appraisal.Profile.Integers.Entries.erase(25);
	Detail.Extras = AcProjectNativeItemDetail(Appraisal, 1, Rules).Extras;
	Out = {};
	AcItemExamineLines::AppendWeapon(Context, Out);
	TestEqual(TEXT("No item level yields the standalone coverage note"), Out.ToText().ToString(), FString(TEXT("Covers Front")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemExamineLinesCoverageTest,
	"Mattekar.UI.ItemExamineLines.WearableCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemExamineLinesCoverageTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FAcUiInventoryItem Item;
	FAcUiInventoryDetail Detail = AcItemExamineLinesTests::Appraised();
	Detail.Extras.Lines.ValidLocations = 0xEu;
	Detail.Extras.Lines.ClothingPriority = 0x28u; // Baggy Tunic
	FAcUiRichTooltipContent Out;
	AcItemExamineLines::AppendBasics({Item, &Detail}, Out);
	TestTrue(TEXT("The tunic lists its coverage without the extra abdomen equip slot"),
		Out.Lines.ContainsByPredicate([](const FAcUiRichTooltipLine& Line)
		{
			return Line.Text.ToString() == TEXT("Covers Chest, Upper Arms");
		}));
	Detail.Extras.Lines.ValidLocations = 0x23u;
	Detail.Extras.Lines.ClothingPriority = 0u;
	Out = {};
	AcItemExamineLines::AppendBasics({Item, &Detail}, Out);
	TestEqual(TEXT("Zero priority still covers head and hands, but not the chest layer"),
		Out.ToText().ToString(), FString(TEXT("Covers Head, Hands")));
	Detail.Extras.Lines.ClothingPriority.Reset();
	Out = {};
	AcItemExamineLines::AppendBasics({Item, &Detail}, Out);
	TestTrue(TEXT("An unknown coverage record adds no lines"), Out.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemExamineLinesWeaponTest,
	"Mattekar.UI.ItemExamineLines.WeaponBlock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemExamineLinesWeaponTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemExamineLinesTests;
	const FAcUiInventoryItem Item;

	// A shield: its armor level as the base, and the player's Shield skill (halved unless specialized) up to it.
	FAcUiInventoryDetail Shield = Appraised();
	Shield.AppraisalPresentMask |= AcAppraisalField::ArmorLevel;
	Shield.ArmorLevel = 200;
	Shield.Extras.Lines.Present |= AC_ITEM_LINES_EQUIP;
	Shield.Extras.Lines.ValidLocations = 0x200000u;
	FAcUiRichTooltipContent Out;
	AcItemExamineLines::AppendWeapon({Item, &Shield, nullptr, nullptr, CharacterWithShield(300, EAcCharacterAdvancementClass::Trained)}, Out);
	TestEqual(TEXT("its base shield level"), RowValue(Out, TEXT("Base shield level")), FString(TEXT("200")));
	TestEqual(TEXT("a trained 300 holds 150"), RowValue(Out, TEXT("Effective shield")), FString(TEXT("150")));
	Out = FAcUiRichTooltipContent();
	AcItemExamineLines::AppendWeapon({Item, &Shield, nullptr, nullptr, CharacterWithShield(300, EAcCharacterAdvancementClass::Specialized)}, Out);
	TestEqual(TEXT("specialized, capped at the shield's own"), RowValue(Out, TEXT("Effective shield")), FString(TEXT("200")));
	Shield.AppraisalPresentMask &= ~AcAppraisalField::ArmorLevel;
	Out = FAcUiRichTooltipContent();
	AcItemExamineLines::AppendWeapon({Item, &Shield}, Out);
	TestEqual(TEXT("an unread level is unknown"), RowValue(Out, TEXT("Shield level")), FString(TEXT("Unknown")));

	// A bow: its elemental bonus after its damage, its range after its speed, then what it fires.
	FAcUiInventoryDetail Bow = Appraised();
	Bow.AppraisalPresentMask |= AcAppraisalField::Weapon;
	Bow.WeaponDamage = 20;
	Bow.WeaponTime = 40;
	Bow.DamageType = 0x10;  // fire
	FAcItemLines& Lines = Bow.Extras.Lines;
	Lines.Present |= AC_ITEM_LINES_EQUIP | AC_ITEM_LINES_RANGE | AC_ITEM_LINES_ELEMENTAL_BONUS;
	Lines.ValidLocations = 0x400000u;
	Lines.AmmoType = 1;
	Lines.ElementalDamageBonus = 12;
	Lines.MaxVelocity = 30.0;
	Lines.bVelocityEstimated = true;
	Out = FAcUiRichTooltipContent();
	AcItemExamineLines::AppendWeapon({Item, &Bow}, Out);
	const FString Text = Out.ToText().ToString();
	TestTrue(TEXT("its elemental bonus, in its damage type"), RowValue(Out, TEXT("Elemental bonus")).StartsWith(TEXT("+12")));
	TestTrue(TEXT("between damage and speed"), Text.Find(TEXT("Damage bonus")) < Text.Find(TEXT("Elemental bonus")) &&
		Text.Find(TEXT("Elemental bonus")) < Text.Find(TEXT("Speed")));
	TestEqual(TEXT("its range from its velocity, estimated"), RowValue(Out, TEXT("Range")),
		FString(TEXT("85 yds (based on Strength 100)")));
	TestTrue(TEXT("what it fires, last"), Text.EndsWith(TEXT("Uses arrows as ammunition.")));
	TestEqual(TEXT("a launcher's damage is a bonus, with no damage type"), RowValue(Out, TEXT("Damage bonus")),
		FString(TEXT("20")));
	TestTrue(TEXT("and no plain damage row"), RowValue(Out, TEXT("Damage")).IsEmpty());
	Bow.WeaponDamage = 0;
	Out = FAcUiRichTooltipContent();
	AcItemExamineLines::AppendWeapon({Item, &Bow}, Out);
	TestEqual(TEXT("retail shows a launcher's bonus at 0"), RowValue(Out, TEXT("Damage bonus")), FString(TEXT("0")));
	Bow.WeaponDamage = 20;
	Lines.ValidLocations = 0x800000u;
	Lines.Present &= ~AC_ITEM_LINES_RANGE;
	Out = FAcUiRichTooltipContent();
	AcItemExamineLines::AppendWeapon({Item, &Bow}, Out);
	TestTrue(TEXT("ammunition names its launcher"), Out.ToText().ToString().Contains(TEXT("Used as ammunition by bows.")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemExamineLinesRangeTest,
	"Mattekar.UI.ItemExamineLines.MissileRange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemExamineLinesRangeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// v^2 / 9.8 x 1.094 yards, at most 85; under 10 rounded up, else down to a multiple of 5.
	TestEqual(TEXT("capped at 85"), AcItemTooltipText::MissileRangeYards(40.0), 85);
	TestEqual(TEXT("20 m/s: 44.7 yards, down to 40"), AcItemTooltipText::MissileRangeYards(20.0), 40);
	TestEqual(TEXT("8 m/s: 7.1 yards, up to 8"), AcItemTooltipText::MissileRangeYards(8.0), 8);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailExamineWeaponArmorTextTest,
	"Mattekar.UI.ItemExamineLines.RetailWeaponArmorText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailExamineWeaponArmorTextTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemExamineLinesTests;
	const FAcUiInventoryItem Item;
	FAcUiInventoryDetail Detail = Appraised();
	FAcCharacterSkillValue HeavyWeapons;
	HeavyWeapons.Id = 44;
	HeavyWeapons.Name = TEXT("Heavy Weapons");
	FAcCharacterSkillValue MissileWeapons;
	MissileWeapons.Id = 47;
	MissileWeapons.Name = TEXT("Missile Weapons");
	UAcCharacterDomain* Character = FAcUiModelTestAccess::MakeCharacterDomain();
	FAcUiModelTestAccess::SetCharacter(*Character->GetModel(), 80, 0, 0, 0, {}, {}, {HeavyWeapons, MissileWeapons}, {}, {});
	AcItemExamineLines::FContext Context{Item, &Detail, nullptr, nullptr, Character->GetModel()};
	Context.bRetailExamination = true;
	Detail.AppraisalPresentMask = AcAppraisalField::Weapon;
	Detail.WeaponSkill = HeavyWeapons.Id;
	Detail.WeaponDamage = 10;
	Detail.DamageVariance = 0.5f;
	Detail.DamageType = 4;
	Detail.WeaponTime = 35;
	Detail.Extras.Lines.WeaponType = 7;
	FAcUiRichTooltipContent Out;
	AcItemExamineLines::AppendWeapon(Context, Out);
	TestEqual(TEXT("Training Stick skill suffix"), RowValue(Out, TEXT("Skill")), FString(TEXT("Heavy Weapons (Staff)")));
	TestEqual(TEXT("Training Stick damage"), RowValue(Out, TEXT("Damage")), FString(TEXT("5 - 10, Bludgeoning")));
	TestEqual(TEXT("Training Stick speed"), RowValue(Out, TEXT("Speed")), FString(TEXT("Average (35)")));

	Detail.WeaponSkill = MissileWeapons.Id;
	Detail.WeaponDamage = 0;
	Detail.DamageMod = 1.8f;
	Detail.WeaponTime = 120;
	FAcItemLines& Lines = Detail.Extras.Lines;
	Lines.WeaponType = 9;
	Lines.Present |= AC_ITEM_LINES_EQUIP | AC_ITEM_LINES_RANGE;
	Lines.ValidLocations = 0x400000u;
	Lines.AmmoType = 2;
	Lines.MaxVelocity = 27.0;
	Out = {};
	AcItemExamineLines::AppendWeapon(Context, Out);
	TestEqual(TEXT("Heavy Crossbow skill suffix"), RowValue(Out, TEXT("Skill")), FString(TEXT("Missile Weapons (Crossbow)")));
	TestEqual(TEXT("Launcher shows zero as a damage bonus"), RowValue(Out, TEXT("Damage Bonus")), FString(TEXT("0")));
	TestEqual(TEXT("Heavy Crossbow modifier"), RowValue(Out, TEXT("Damage Modifier")), FString(TEXT("+80%.")));
	TestEqual(TEXT("Heavy Crossbow speed"), RowValue(Out, TEXT("Speed")), FString(TEXT("Very Slow (120)")));
	TestEqual(TEXT("Heavy Crossbow range"), RowValue(Out, TEXT("Range")), FString(TEXT("80 yds.")));

	Detail.AppraisalPresentMask = AcAppraisalField::ArmorLevel | AcAppraisalField::ArmorMods;
	Detail.ArmorLevel = 150;
	Detail.ArmorMods = {1.3f, 0.8f, 0.79999994f, 0.4f, -0.5f, 2.5f, 0.0f, 1.0f};
	Out = {};
	AcItemExamineLines::AppendArmor(Context, Out);
	TestEqual(TEXT("Sollerets armor level"), RowValue(Out, TEXT("Armor Level")), FString(TEXT("150")));
	TestEqual(TEXT("Stock adjective and spacing"), RowValue(Out, TEXT("Slashing")), FString(TEXT("Above Average  (195)")));
	TestEqual(TEXT("At the boundary"), RowValue(Out, TEXT("Piercing")), FString(TEXT("Average  (120)")));
	TestEqual(TEXT("One float below rounds to the same integer"), RowValue(Out, TEXT("Bludgeoning")),
		FString(TEXT("Below Average  (120)")));
	TestTrue(TEXT("Negative fire protection replaces the label with its warning"), RowValue(Out, TEXT("Fire")).IsEmpty() &&
		Out.ToText().ToString().Contains(TEXT("Your armor is flammable.  (-75)")));
	TestEqual(TEXT("Cap at twice the armor level"), RowValue(Out, TEXT("Acid")), FString(TEXT("Unparalleled  (300)")));
	TestEqual(TEXT("Stock zero protection"), RowValue(Out, TEXT("Electric")), FString(TEXT("No  (0)")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemExamineLinesRequirementsTest,
	"Mattekar.UI.ItemExamineLines.RequirementsAndUse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemExamineLinesRequirementsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemExamineLinesTests;
	const FAcUiInventoryItem Item;
	FAcUiInventoryDetail Ring = Appraised();
	FAcItemLines& Lines = Ring.Extras.Lines;
	Lines.Present |= AC_ITEM_LINES_ALLOWED_WIELDER | AC_ITEM_LINES_ALLOWED_ACTIVATOR | AC_ITEM_LINES_ALLEGIANCE_RANK |
		AC_ITEM_LINES_HERITAGE | AC_ITEM_LINES_ATTRIBUTE | AC_ITEM_LINES_VITAL | AC_ITEM_LINES_CLOAK;
	Lines.AllegianceRank = 5;
	Lines.HeritageName = TEXT("Aluvian");
	Lines.AttributeName = TEXT("Strength");
	Lines.AttributeLevel = 200;
	Lines.VitalName = TEXT("Health");
	Lines.VitalLevel = 150;
	FAcUiRichTooltipContent Out;
	AcItemExamineLines::AppendRequirements({Item, &Ring}, Out);
	const FString Text = Out.ToText().ToString();
	TestTrue(TEXT("no name: the original owner wields it"), Text.Contains(TEXT("Wield: The original owner")));
	TestTrue(TEXT("Allegiance Rank, heritage, an attribute and a vital, in retail's order"),
		Text.Find(TEXT("Allegiance Rank 5")) < Text.Find(TEXT("Activation: Aluvian")) &&
		Text.Find(TEXT("Activation: Aluvian")) < Text.Find(TEXT("Strength 200")) &&
		Text.Find(TEXT("Strength 200")) < Text.Find(TEXT("Health 150")));
	TestTrue(TEXT("the cloak's proc, with the item level, before the activation rows"),
		Text.Contains(TEXT("reduce an incoming attack by 200 damage")) &&
		Text.Find(TEXT("200 damage")) < Text.Find(TEXT("Allegiance Rank 5")));
	TestTrue(TEXT("and whom it activates for"), Text.Contains(TEXT("Only its original owner can activate it.")));
	Lines.Present |= AC_ITEM_LINES_ALLOWED_NAME;
	Lines.AllowedName = TEXT("Rethae");
	Out = FAcUiRichTooltipContent();
	AcItemExamineLines::AppendRequirements({Item, &Ring}, Out);
	TestTrue(TEXT("named"), Out.ToText().ToString().Contains(TEXT("Only Rethae can activate it.")));

	Ring.Extras.PresentMask |= AC_ITEM_DETAIL_EXTRA_READ;
	Ring.Extras.ItemFlags |= AC_ITEM_DETAIL_ITEM_RARE_TIMER;
	Out = FAcUiRichTooltipContent();
	AcItemExamineLines::AppendUse({Item, &Ring}, Out);
	const FString Use = Out.ToText().ToString();
	TestTrue(TEXT("a timed rare's rule"), Use.Contains(TEXT("3-minute timer")));

	// A salvage's workmanship is its total over the items it came from, worded by the nearest whole.
	FAcUiInventoryDetail Salvage = Appraised();
	Salvage.AppraisalPresentMask |= AcAppraisalField::Workmanship;
	Salvage.Workmanship = 31;
	Salvage.Extras.Lines.Present |= AC_ITEM_LINES_SALVAGED;
	Salvage.Extras.Lines.SalvagedCount = 4;
	Out = FAcUiRichTooltipContent();
	AcItemExamineLines::AppendBasics({Item, &Salvage}, Out);
	TestEqual(TEXT("7.75 is worded as 8"), RowValue(Out, TEXT("Workmanship")),
		AcItemTooltipText::Workmanship(7.75).ToString());
	TestTrue(TEXT("with its count"), RowValue(Out, TEXT("Salvaged from")) == TEXT("4 items") &&
		AcItemTooltipText::Workmanship(7.75).ToString().StartsWith(AcItemTooltipText::WorkmanshipWord(8).ToString()));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
