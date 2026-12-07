#include "AcInventoryWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryDomain.h"
#include "AcItemTooltipText.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiRichTooltip.h"
#include "ac_bridge_protocol.h"

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"
#include "AcUiModelTestAccess.h"

// ADR 0046 P3-14c: the item tooltip's design pass. The retail examine panel's words and thresholds,
// then the tooltip per item kind: a weapon's and armor's numbers coloured by their enchantments, its
// spells and the enchantments on it, what it takes to wield and use, the comparison's changes, the
// states, the copy rules, and the screen budget (#2238: every state fits). The Inventory is open on a domain
// with no bridge whose Magic and Character models the test fills as snapshots would.

namespace AcItemTooltipTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int64 ItemIid = 0x80000101;
	constexpr int64 WornIid = 0x80000102;
	constexpr int32 HeavyWeaponsSkill = 44;
	constexpr int32 MeleeDefenseSkill = 6;
	constexpr int32 ArcaneLoreSkill = 14;

	/** The Inventory with Magic and Character models the tooltip reads. */
	struct FTooltipWindow
	{
		FHudLayoutTestViewport Viewport;
		UAcInventoryDomain* Domain = nullptr;
		UAcUiWindowManager* WindowManager = nullptr;
		UAcInventoryWidget* Inventory = nullptr;
		UAcMagicDomain* Magic = nullptr;
		UAcCharacterDomain* Character = nullptr;

		bool Open(FAutomationTestBase& Test)
		{
			Inventory = OpenInventory(Test, Viewport, Domain, WindowManager);
			if (Inventory == nullptr)
			{
				return false;
			}
			Magic = FAcUiModelTestAccess::MakeMagicDomain();
			Character = FAcUiModelTestAccess::MakeCharacterDomain();
			FAcInventoryDomainTestAccess::ConnectModels(*Domain, Magic, Character);
			return true;
		}

		~FTooltipWindow()
		{
			if (Domain != nullptr)
			{
				FAcInventoryDomainTestAccess::ConnectModels(*Domain, nullptr, nullptr);
			}
			if (Inventory != nullptr)
			{
				Inventory->RemoveFromParent();
			}
		}

		UAcUiInventoryModel& Model() const { return *Domain->GetModel(); }

		/** Publish Items (the item under test first) and cache Details. */
		void Show(TArray<FAcUiInventoryItem> Items, TArray<FAcUiInventoryDetail> Details) const
		{
			Publish(Model(), MoveTemp(Items));
			for (FAcUiInventoryDetail& Detail : Details)
			{
				UAcUiInventoryModel::RecomputeOverallState(Detail);
				Model().SetItemDetail(Detail);
			}
		}

		FAcUiRichTooltipContent Tooltip(int64 Iid = ItemIid, bool bFullDetail = false) const
		{
			return Inventory->BuildItemTooltip(Iid, bFullDetail);
		}

		/** A level-80 character with Heavy Weapons, Melee Defense and Arcane Lore. */
		void SetSkills(int32 HeavyWeapons = 300, int32 ArcaneLore = 150) const
		{
			auto Skill = [](int32 Id, const TCHAR* Name, int32 Base, int32 Effective, EAcCharacterAdvancementClass Class)
			{
				FAcCharacterSkillValue Value;
				Value.Id = Id;
				Value.Name = Name;
				Value.BaseValue = Base;
				Value.EffectiveValue = Effective;
				Value.AdvancementClass = Class;
				return Value;
			};
			FAcCharacterStatValue Strength;
			Strength.Id = 1;
			Strength.Name = TEXT("Strength");
			Strength.BaseValue = 100;
			Strength.EffectiveValue = 150;
			FAcCharacterStatValue Health;
			Health.Id = 1;
			Health.Kind = EAcCharacterStatKind::Vital;
			Health.Name = TEXT("Health");
			Health.BaseValue = 150;
			Health.EffectiveValue = 250;
			FAcUiModelTestAccess::SetCharacter(*Character->GetModel(), 80, 0, 0, 0, {Strength}, {Health},
				{Skill(HeavyWeaponsSkill, TEXT("Heavy Weapons"), HeavyWeapons - 50, HeavyWeapons, EAcCharacterAdvancementClass::Trained),
					Skill(MeleeDefenseSkill, TEXT("Melee Defense"), 200, 250, EAcCharacterAdvancementClass::Specialized),
					Skill(ArcaneLoreSkill, TEXT("Arcane Lore"), ArcaneLore, ArcaneLore, EAcCharacterAdvancementClass::Trained)},
				{}, {});
		}
	};

	FAcUiInventoryItem Item(int64 Iid = ItemIid, const TCHAR* Name = TEXT("Frost Atlan Axe"), int32 Ordinal = 0)
	{
		FAcUiInventoryItem Out = MakeItem(Iid, Name, PlayerIid, Ordinal);
		Out.ValidWieldLocations = 0x100000;
		return Out;
	}

	FAcUiInventoryItem Worn(int64 Iid = WornIid, const TCHAR* Name = TEXT("Fire Axe"))
	{
		FAcUiInventoryItem Out = MakeItem(Iid, Name, PlayerIid, 1);
		Out.bWielded = true;
		Out.CurrentWieldLocation = 0x100000;
		return Out;
	}

	/** An appraised detail with nothing in it yet. */
	FAcUiInventoryDetail Detail(int64 Iid = ItemIid)
	{
		FAcUiInventoryDetail Out;
		Out.Iid = Iid;
		Out.PlayerEpoch = 1;
		Out.Values.SetNumZeroed(AC_ITEM_DETAIL_VALUE_COUNT);
		Out.AppraisalState = EAcUiInventoryDetailState::Known;
		Out.MagicState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
		Out.EnchantState = static_cast<int32>(AC_ITEM_DETAIL_KNOWN);
		return Out;
	}

	void SetValue(FAcUiInventoryDetail& Out, int32 Slot, int32 Value)
	{
		Out.Values[Slot] = Value;
		Out.ValuePresentMask |= 1 << Slot;
	}

	void SetWeapon(FAcUiInventoryDetail& Out, int32 Damage, float Variance, int32 Time, float DamageMod = 1.0f,
		float Offense = 1.0f, float Defense = 1.0f)
	{
		Out.AppraisalPresentMask |= AcAppraisalField::Weapon | AcAppraisalField::WeaponDefense;
		Out.WeaponDamage = Damage;
		Out.DamageVariance = Variance;
		Out.WeaponTime = Time;
		Out.DamageMod = DamageMod;
		Out.WeaponOffense = Offense;
		Out.WeaponDefense = Defense;
		Out.DamageType = 0x001;
		Out.WeaponSkill = HeavyWeaponsSkill;
	}

	void SetArmor(FAcUiInventoryDetail& Out, int32 ArmorLevel, TArray<float> Mods)
	{
		Out.AppraisalPresentMask |= AcAppraisalField::ArmorLevel | AcAppraisalField::ArmorMods;
		Out.ArmorLevel = ArmorLevel;
		Out.ArmorMods = MoveTemp(Mods);
	}

	FAcMagicSpellValue Spell(int64 Id, const TCHAR* Name, const FString& Description = FString(), bool bHelpful = true)
	{
		FAcMagicSpellValue Out;
		Out.SpellId = Id;
		Out.Name = Name;
		Out.Description = Description;
		Out.Level = 6;
		Out.bHelpful = bHelpful;
		return Out;
	}

	/** v107 (#1915): every retail extra line at once (the budget's worst case adds these). */
	void SetExtras(FAcUiInventoryDetail& Out)
	{
		FAcItemDetailExtras& Extras = Out.Extras;
		Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_READ | AC_ITEM_DETAIL_EXTRA_IMBUED_EFFECTS |
			AC_ITEM_DETAIL_EXTRA_REQUIREMENT_2 | AC_ITEM_DETAIL_EXTRA_REQUIREMENT_3 | AC_ITEM_DETAIL_EXTRA_REQUIREMENT_4 |
			AC_ITEM_DETAIL_EXTRA_MISSILE_DEFENSE | AC_ITEM_DETAIL_EXTRA_MAGIC_DEFENSE | AC_ITEM_DETAIL_EXTRA_MANA_CONVERSION |
			AC_ITEM_DETAIL_EXTRA_ELEMENTAL_DAMAGE | AC_ITEM_DETAIL_EXTRA_CASTER_DAMAGE_TYPE | AC_ITEM_DETAIL_EXTRA_ITEM_LEVEL |
			AC_ITEM_DETAIL_EXTRA_BONDED | AC_ITEM_DETAIL_EXTRA_RARE_ID;
		Extras.ItemFlags = AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD | AC_ITEM_DETAIL_ITEM_RETAINED | AC_ITEM_DETAIL_ITEM_DYEABLE |
			AC_ITEM_DETAIL_ITEM_UNENCHANTABLE;
		Extras.Bonded = 1;
		Extras.RareId = 7;
		Extras.ImbuedEffects = 0x1u | 0x4u;
		Extras.Requirements[0] = {7, 0, 100};
		Extras.Requirements[1] = {8, MeleeDefenseSkill, 3};
		Extras.Requirements[2] = {2, HeavyWeaponsSkill, 250};
		Extras.MissileDefense = 1.05f;
		Extras.MagicDefense = 1.1f;
		Extras.ManaConversion = 0.06f;
		Extras.ElementalDamage = 1.16f;
		Extras.CasterDamageType = 0x8;
		Extras.RatingMask = (1u << AC_ITEM_DETAIL_RATING_DAMAGE) | (1u << AC_ITEM_DETAIL_RATING_CRIT) |
			(1u << AC_ITEM_DETAIL_RATING_HEAL_BOOST) | (1u << AC_ITEM_DETAIL_RATING_VITALITY);
		Extras.Ratings[AC_ITEM_DETAIL_RATING_DAMAGE] = 3;
		Extras.Ratings[AC_ITEM_DETAIL_RATING_CRIT] = 2;
		Extras.Ratings[AC_ITEM_DETAIL_RATING_HEAL_BOOST] = 1;
		Extras.Ratings[AC_ITEM_DETAIL_RATING_VITALITY] = 5;
		Extras.ItemLevel = 3;
		Extras.ItemMaxLevel = 5;
		SetValue(Out, AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET, 17);
		SetValue(Out, AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS, 12);
		SetValue(Out, AC_ITEM_DETAIL_VALUE_ITEM_MANA_COST, 100);
	}

	/** The longest description the bridge carries: 191 bytes, cut, with the reader's "..." after it. */
	FString LongestDescription(int32 Index)
	{
		FString Out = FString::Printf(TEXT("%d. "), Index);
		while (Out.Len() < 191)
		{
			Out += TEXT("Increases the wielder's resistance to magical attack and the power of every ward it bears. ");
		}
		return Out.Left(191).TrimEnd() + TEXT("...");
	}

	const FAcUiRichTooltipLine* FindRow(const FAcUiRichTooltipContent& Content, const FString& Label)
	{
		return Content.Lines.FindByPredicate([&Label](const FAcUiRichTooltipLine& Line)
		{
			return Line.Kind == EAcUiRichTooltipLineKind::Row && Line.Text.ToString() == Label;
		});
	}

	FString RowValue(const FAcUiRichTooltipContent& Content, const FString& Label)
	{
		const FAcUiRichTooltipLine* Row = FindRow(Content, Label);
		return Row != nullptr ? Row->Value.ToString() : FString(TEXT("<missing>"));
	}

	EAcUiTone RowTone(const FAcUiRichTooltipContent& Content, const FString& Label)
	{
		const FAcUiRichTooltipLine* Row = FindRow(Content, Label);
		return Row != nullptr ? Row->Tone : EAcUiTone::Muted;
	}

	int32 IndexOf(const FAcUiRichTooltipContent& Content, const FString& Text)
	{
		return Content.Lines.IndexOfByPredicate([&Text](const FAcUiRichTooltipLine& Line)
		{
			return Line.Text.ToString() == Text;
		});
	}

	int32 CountKind(const FAcUiRichTooltipContent& Content, EAcUiRichTooltipLineKind Kind)
	{
		int32 Count = 0;
		for (const FAcUiRichTooltipLine& Line : Content.Lines)
		{
			Count += Line.Kind == Kind ? 1 : 0;
		}
		return Count;
	}

	/**
	 * The worst case the tooltip must fit: every group full, a comparison, a long inscription; with
	 * bDescriptions, every spell's description as long as the bridge carries (full detail's worst).
	 */
	void ShowWorstCase(const FTooltipWindow& Window, bool bDescriptions = false)
	{
		Window.SetSkills();
		TArray<FAcMagicSpellValue> Spells;
		FAcUiInventoryDetail Worst = Detail();
		SetWeapon(Worst, 54, 0.5f, 45, 1.2f, 1.12f, 1.15f);
		SetArmor(Worst, 272, {1.2f, 1.0f, 0.8f, 0.6f, 0.4f, 2.0f, 1.6f, -0.2f});
		for (int32 Index = 0; Index < 12; ++Index)
		{
			Spells.Add(Spell(1000 + Index, *FString::Printf(TEXT("Legendary Spell Name Number %d"), Index),
				bDescriptions ? LongestDescription(Index) : FString()));
			Worst.Spells.Add(1000 + Index);
		}
		for (int32 Index = 0; Index < 9; ++Index)
		{
			Spells.Add(Spell(2000 + Index, *FString::Printf(TEXT("Aura of Long Enchantment %d"), Index),
				bDescriptions ? LongestDescription(100 + Index) : FString()));
			Worst.Spells.Add(static_cast<int64>(0x80000000u | static_cast<uint32>(2000 + Index)));
		}
		FAcUiModelTestAccess::SetMagic(*Window.Magic->GetModel(), MoveTemp(Spells));
		SetValue(Worst, AC_ITEM_DETAIL_VALUE_CURRENT_MANA, 1200);
		SetValue(Worst, AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA, 2000);
		SetValue(Worst, AC_ITEM_DETAIL_VALUE_SPELLCRAFT, 313);
		SetValue(Worst, AC_ITEM_DETAIL_VALUE_MATERIAL_TYPE, 64);
		SetValue(Worst, AC_ITEM_DETAIL_VALUE_GEM_COUNT, 2);
		SetValue(Worst, AC_ITEM_DETAIL_VALUE_GEM_TYPE, 22);
		SetValue(Worst, AC_ITEM_DETAIL_VALUE_TINKER_COUNT, 3);
		SetValue(Worst, AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS, 2);
		SetValue(Worst, AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE, HeavyWeaponsSkill);
		SetValue(Worst, AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY, 385);
		SetValue(Worst, AC_ITEM_DETAIL_VALUE_ARCANE_LORE, 121);
		SetValue(Worst, AC_ITEM_DETAIL_VALUE_SKILL_LEVEL_LIMIT, 292);
		SetValue(Worst, AC_ITEM_DETAIL_VALUE_ACTIVATION_SKILL, MeleeDefenseSkill);
		Worst.Value = 123456;
		Worst.Encumbrance = 1350;
		Worst.Workmanship = 10;
		Worst.AppraisalPresentMask |= AcAppraisalField::Value | AcAppraisalField::Encumbrance | AcAppraisalField::Workmanship;
		Worst.Text = TEXT("Forged in the deep halls for the guard of the last Atlan king, and carried by every captain since.");
		SetExtras(Worst);
		// #2238: every examine line at once, as the gallery's worst case has them.
		Worst.Extras.Examine.Present = AC_ITEM_EXAMINE_DESCRIPTION | AC_ITEM_EXAMINE_TINKER |
			AC_ITEM_EXAMINE_IMBUER | AC_ITEM_EXAMINE_XP | AC_ITEM_EXAMINE_CLEAVE | AC_ITEM_EXAMINE_SLAYER |
			AC_ITEM_EXAMINE_UNIQUE | AC_ITEM_EXAMINE_PLAYER_DAMAGE | AC_ITEM_EXAMINE_COOLDOWN;
		Worst.Extras.Examine.Slayer = TEXT("Olthoi slayer");
		Worst.Extras.Examine.UniqueCount = 1;
		Worst.Extras.Examine.PlayerDamage = 1.08f;
		Worst.Extras.Examine.CooldownSeconds = 300.0;
		Worst.Extras.Examine.ResistanceType = 8;
		Worst.Extras.Examine.Description = TEXT("An ancient weapon from the deep halls, carried through generations of war.");
		Worst.Extras.Examine.LastTinkeredBy = TEXT("TinkerOne");
		Worst.Extras.Examine.ImbuedBy = TEXT("ImbuerTwo");
		Worst.Extras.Examine.NextLevelExperience = 1000000;
		Worst.Extras.Examine.CleaveCount = 3;
		Worst.Extras.Examine.Special = 0xFF;
		FAcUiInventoryDetail Other = Detail(WornIid);
		SetWeapon(Other, 40, 0.3f, 50, 1.1f, 1.05f, 1.05f);
		SetArmor(Other, 200, {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f});
		Other.Value = 5000;
		Other.Encumbrance = 900;
		Other.Workmanship = 6;
		Other.AppraisalPresentMask |= AcAppraisalField::Value | AcAppraisalField::Encumbrance | AcAppraisalField::Workmanship;
		Window.Show({Item(ItemIid, TEXT("Legendary Frost Atlan Battle Axe of the Deep")), Worn()}, {Worst, Other});
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemTooltipTextTest,
	"Mattekar.UI.Inventory.ItemTooltipText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemTooltipTextTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemTooltipText;
	// Protections: the panel's thresholds by the modifier's size, the armor it amounts to beside the word.
	const TPair<float, const TCHAR*> Words[] = {
		{0.0f, TEXT("None")}, {0.0002f, TEXT("None")}, {-0.0002f, TEXT("None")}, {0.0003f, TEXT("Poor")},
		{-0.0003f, TEXT("Harmful")}, {0.39f, TEXT("Poor")}, {0.4f, TEXT("Below average")},
		{0.79999995f, TEXT("Below average")}, {0.8f, TEXT("Average")},
		{0.81f, TEXT("Average")}, {1.19f, TEXT("Average")}, {1.2f, TEXT("Above average")}, {1.59f, TEXT("Above average")},
		{1.6f, TEXT("Excellent")}, {1.99f, TEXT("Excellent")}, {2.0f, TEXT("Unparalleled")}, {3.5f, TEXT("Unparalleled")},
	};
	for (const TPair<float, const TCHAR*>& Word : Words)
	{
		TestEqual(FString::Printf(TEXT("protection %.4f"), Word.Key), ProtectionWord(Word.Key).ToString(), FString(Word.Value));
	}
	TestEqual(TEXT("the stock Cuirass at 0.8f"), Protection(90, 0.8f).ToString(), FString(TEXT("Average (72)")));
	TestEqual(TEXT("the stock enchanted Basinet at 0.8f"), Protection(340, 0.8f).ToString(),
		FString(TEXT("Average (272)")));
	TestEqual(TEXT("one float lower rounds to the same armor"), Protection(340, 0.79999995f).ToString(),
		FString(TEXT("Below average (272)")));
	TestEqual(TEXT("the armor it amounts to"), Protection(272, 1.2f).ToString(), FString(TEXT("Above average (326)")));
	TestEqual(TEXT("clamped at twice the level"), Protection(100, 3.0f).ToString(), FString(TEXT("Unparalleled (200)")));
	TestEqual(TEXT("a harmful one, negative"), Protection(272, -0.2f).ToString(), FString(TEXT("Harmful (-54)")));
	TestEqual(TEXT("none has no number"), Protection(272, 0.0f).ToString(), FString(TEXT("None")));
	TestEqual(TEXT("no armor level: the word alone"), Protection(0, 1.2f).ToString(), FString(TEXT("Above average")));
	// Speed: the panel's words by weapon time.
	const TPair<int32, const TCHAR*> Speeds[] = {
		{10, TEXT("Very fast")}, {11, TEXT("Fast")}, {30, TEXT("Fast")}, {31, TEXT("Average")}, {49, TEXT("Average")},
		{50, TEXT("Slow")}, {79, TEXT("Slow")}, {80, TEXT("Very slow")},
	};
	for (const TPair<int32, const TCHAR*>& Speed : Speeds)
	{
		TestEqual(FString::Printf(TEXT("speed %d"), Speed.Key), SpeedWord(Speed.Key).ToString(), FString(Speed.Value));
	}
	TestEqual(TEXT("speed with its time"), Speed(40).ToString(), FString(TEXT("Average (40)")));
	// Workmanship 0..11: none below 1, clamped to Priceless above 10.
	TestTrue(TEXT("no workmanship at 0"), Workmanship(0.0).IsEmpty());
	const TCHAR* const Made[] = {TEXT("Poorly crafted"), TEXT("Well-crafted"), TEXT("Finely crafted"),
		TEXT("Exquisitely crafted"), TEXT("Magnificent"), TEXT("Nearly flawless"), TEXT("Flawless"), TEXT("Utterly flawless"),
		TEXT("Incomparable"), TEXT("Priceless"), TEXT("Priceless")};
	for (int32 Level = 1; Level <= 11; ++Level)
	{
		TestEqual(FString::Printf(TEXT("workmanship %d"), Level), Workmanship(Level).ToString(),
			FString::Printf(TEXT("%s (%d)"), Made[Level - 1], Level));
	}
	TestEqual(TEXT("a salvage bag's average keeps two places"), Workmanship(7.25).ToString(), FString(TEXT("Flawless (7.25)")));
	// Percentages: whole for attack and damage, a tenth for defense.
	TestEqual(TEXT("attack bonus"), Bonus(1.12).ToString(), FString(TEXT("+12%")));
	TestEqual(TEXT("a penalty"), Bonus(0.9).ToString(), FString(TEXT("-10%")));
	TestEqual(TEXT("defense bonus to a tenth"), SmallBonus(1.15).ToString(), FString(TEXT("+15.0%")));
	TestTrue(TEXT("no bonus at 1"), IsNoBonus(1.0) && !IsNoBonus(1.001));
	// Damage: least to most.
	TestEqual(TEXT("a range"), DamageRange(27, 0.5).ToString(), FString(TEXT("13.5-27")));
	TestEqual(TEXT("three figures"), DamageRange(9, 0.333).ToString(), FString(TEXT("6-9")));
	TestEqual(TEXT("no variance: one number"), DamageRange(26, 0.0).ToString(), FString(TEXT("26")));
	TestEqual(TEXT("a material"), MaterialName(64).ToString(), FString(TEXT("Steel")));
	TestTrue(TEXT("an unknown material has no name"), MaterialName(0).IsEmpty() && MaterialName(78).IsEmpty());
	TestEqual(TEXT("time left"), TimeLeft(2530.0).ToString(), FString(TEXT("42:10 left")));
	// #3802: a length of time in retail's examine words: whole seconds always, larger units when not zero.
	TestEqual(TEXT("seconds"), Duration(30.0).ToString(), FString(TEXT("30s")));
	TestEqual(TEXT("truncated, as retail does"), Duration(29.9).ToString(), FString(TEXT("29s")));
	TestEqual(TEXT("minutes and seconds"), Duration(90.0).ToString(), FString(TEXT("1m 30s")));
	TestEqual(TEXT("a zero unit between is left out"), Duration(3600.0).ToString(), FString(TEXT("1h 0s")));
	TestEqual(TEXT("days"), Duration(2.0 * 86400.0 + 3.0 * 3600.0).ToString(), FString(TEXT("2d 3h 0s")));
	TestEqual(TEXT("a month is 30 days"), Duration(31.0 * 86400.0).ToString(), FString(TEXT("1mo 1d 0s")));
	TestEqual(TEXT("nothing"), Duration(0.0).ToString(), FString(TEXT("0s")));
	// v107 (#1915): retail's set names, ratings, mana rate, imbues and Properties words.
	TestEqual(TEXT("a set"), SetName(17).ToString(), FString(TEXT("Tinker's")));
	TestEqual(TEXT("the table's last set"), SetName(130).ToString(), FString(TEXT("Shimmering Shadows")));
	TestTrue(TEXT("an id retail lacks has no name"), SetName(3).IsEmpty() && SetName(34).IsEmpty() && SetName(131).IsEmpty());
	TestEqual(TEXT("mana per seconds"), ManaCostPerSeconds(12).ToString(), FString(TEXT("1 point per 12 seconds")));
	TestEqual(TEXT("one second"), ManaCostPerSeconds(1).ToString(), FString(TEXT("1 point per 1 second")));
	FAcItemDetailExtras Extras;
	Extras.PresentMask = AC_ITEM_DETAIL_EXTRA_READ;
	TestTrue(TEXT("no ratings: no line"), Ratings(Extras).IsEmpty());
	Extras.RatingMask = (1u << AC_ITEM_DETAIL_RATING_CRIT) | (1u << AC_ITEM_DETAIL_RATING_DAMAGE) |
		(1u << AC_ITEM_DETAIL_RATING_OVERPOWER) | (1u << AC_ITEM_DETAIL_RATING_VITALITY) |
		(1u << AC_ITEM_DETAIL_RATING_LIFE_RESIST);
	Extras.Ratings[AC_ITEM_DETAIL_RATING_CRIT] = 2;
	Extras.Ratings[AC_ITEM_DETAIL_RATING_DAMAGE] = 3;
	Extras.Ratings[AC_ITEM_DETAIL_RATING_OVERPOWER] = 1;
	Extras.Ratings[AC_ITEM_DETAIL_RATING_VITALITY] = 5;
	Extras.Ratings[AC_ITEM_DETAIL_RATING_LIFE_RESIST] = 0;
	TestEqual(TEXT("ratings in retail's order, Vitality apart, a zero left out"), Ratings(Extras).ToString(),
		FString(TEXT("Dam 3, Crit 2, Overpower% 1")));
	TestEqual(TEXT("imbues in retail's order"), ImbueWords(0x80000000u | 0x80u | 0x1u).ToString(),
		FString(TEXT("Critical Strike, Cold Rending, Phantasmal")));
	TestTrue(TEXT("no imbue: no words"), ImbueWords(0u).IsEmpty());
	TestTrue(TEXT("no properties"), Properties(Extras).IsEmpty());
	Extras.PresentMask |= AC_ITEM_DETAIL_EXTRA_BONDED | AC_ITEM_DETAIL_EXTRA_ATTUNED | AC_ITEM_DETAIL_EXTRA_RARE_ID;
	Extras.ItemFlags = AC_ITEM_DETAIL_ITEM_UNENCHANTABLE | AC_ITEM_DETAIL_ITEM_IVORYABLE | AC_ITEM_DETAIL_ITEM_CANNOT_BE_SOLD;
	Extras.Bonded = -2;
	Extras.Attuned = 1;
	Extras.RareId = 1234;
	TestEqual(TEXT("properties in retail's order"), Properties(Extras).ToString(),
		FString(TEXT("Unenchantable, Attuned, Destroyed on Death, Ivoryable, Rare #1,234, Cannot be sold")));
	Extras.PresentMask &= ~AC_ITEM_DETAIL_EXTRA_READ;
	TestFalse(TEXT("an unread group claims no flag"), Properties(Extras).ToString().Contains(TEXT("Unenchantable")));
	return true;
}

// A melee weapon: its skill by name, damage least to most with its type, modifier and bonuses in the
// panel's percentages (none at +0%), speed in words, each coloured by the enchantments on it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemTooltipWeaponTest,
	"Mattekar.UI.Inventory.ItemTooltip.Weapon",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemTooltipWeaponTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemTooltipTests;
	FTooltipWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.SetSkills();
	FAcUiInventoryDetail Axe = Detail();
	SetWeapon(Axe, 27, 0.5f, 40, 1.0f, 1.12f, 1.15f);
	// Blood Drinker (damage, beneficial) and a harmful speed enchantment.
	Axe.WeaponEnchantBits = static_cast<int32>(AC_ITEM_DETAIL_WEAPON_ENCHANT_DAMAGE |
		(AC_ITEM_DETAIL_WEAPON_ENCHANT_DAMAGE << AC_ITEM_DETAIL_ENCHANT_BENEFICIAL_SHIFT) | AC_ITEM_DETAIL_WEAPON_ENCHANT_SPEED);
	Window.Show({Item()}, {Axe});
	const FAcUiRichTooltipContent Content = Window.Tooltip();
	TestEqual(TEXT("its skill by name"), RowValue(Content, TEXT("Skill")), FString(TEXT("Heavy Weapons")));
	TestEqual(TEXT("damage least to most, with its type"), RowValue(Content, TEXT("Damage")), FString(TEXT("13.5-27, slashing")));
	TestEqual(TEXT("raised damage is green"), RowTone(Content, TEXT("Damage")), EAcUiTone::Positive);
	TestEqual(TEXT("speed in words"), RowValue(Content, TEXT("Speed")), FString(TEXT("Average (40)")));
	TestEqual(TEXT("a harmful speed enchantment is red"), RowTone(Content, TEXT("Speed")), EAcUiTone::Negative);
	TestEqual(TEXT("attack bonus"), RowValue(Content, TEXT("Attack bonus")), FString(TEXT("+12%")));
	TestEqual(TEXT("an unenchanted stat is plain"), RowTone(Content, TEXT("Attack bonus")), EAcUiTone::Normal);
	TestEqual(TEXT("melee defense to a tenth"), RowValue(Content, TEXT("Melee defense bonus")), FString(TEXT("+15.0%")));
	TestNull(TEXT("no damage modifier at +0%"), FindRow(Content, TEXT("Damage modifier")));
	TestNull(TEXT("no armor block for a weapon"), FindRow(Content, TEXT("Armor level")));

	FAcUiModelTestAccess::SetCharacter(*Window.Character->GetModel(), 1, 0, 0, 0, {}, {}, {}, {}, {});
	TestNull(TEXT("a skill the character model cannot name is left out"), FindRow(Window.Tooltip(), TEXT("Skill")));
	return true;
}

// Armor: its level and a line per damage type in the panel's words with the armor each amounts to,
// raised and lowered by enchantments in green and red, a negative protection always red; none at level 0.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemTooltipArmorTest,
	"Mattekar.UI.Inventory.ItemTooltip.Armor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemTooltipArmorTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemTooltipTests;
	FTooltipWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiInventoryDetail Helm = Detail();
	SetArmor(Helm, 272, {1.2f, 1.0f, 0.8f, 0.6f, 0.4f, 0.0f, 2.0f, -0.2f});
	// Impenetrability (armor level raised) and a lure on slashing (lowered).
	Helm.ArmorEnchantBits = static_cast<int32>(AC_ITEM_DETAIL_ARMOR_ENCHANT_ARMOR_LEVEL |
		(AC_ITEM_DETAIL_ARMOR_ENCHANT_ARMOR_LEVEL << AC_ITEM_DETAIL_ENCHANT_BENEFICIAL_SHIFT) | AC_ITEM_DETAIL_ARMOR_ENCHANT_SLASH);
	Window.Show({Item(ItemIid, TEXT("Helm"))}, {Helm});
	const FAcUiRichTooltipContent Content = Window.Tooltip();
	TestEqual(TEXT("armor level"), RowValue(Content, TEXT("Armor level")), FString(TEXT("272")));
	TestEqual(TEXT("raised: green"), RowTone(Content, TEXT("Armor level")), EAcUiTone::Positive);
	TestEqual(TEXT("slashing in words and armor"), RowValue(Content, TEXT("Slashing")), FString(TEXT("Above average (326)")));
	TestEqual(TEXT("lowered: red"), RowTone(Content, TEXT("Slashing")), EAcUiTone::Negative);
	TestEqual(TEXT("piercing"), RowValue(Content, TEXT("Piercing")), FString(TEXT("Average (272)")));
	TestEqual(TEXT("acid none"), RowValue(Content, TEXT("Acid")), FString(TEXT("None")));
	TestEqual(TEXT("electric at the cap"), RowValue(Content, TEXT("Electric")), FString(TEXT("Unparalleled (544)")));
	TestEqual(TEXT("a negative nether"), RowValue(Content, TEXT("Nether")), FString(TEXT("Harmful (-54)")));
	TestEqual(TEXT("a negative protection is red with no enchantment"), RowTone(Content, TEXT("Nether")), EAcUiTone::Negative);
	TestTrue(TEXT("the protections follow armor level"), IndexOf(Content, TEXT("Armor level")) < IndexOf(Content, TEXT("Slashing")));
	TestTrue(TEXT("fire before cold, as the panel lists them"), IndexOf(Content, TEXT("Fire")) < IndexOf(Content, TEXT("Cold")));

	Helm.ArmorLevel = 0;
	Window.Show({Item(ItemIid, TEXT("Helm"))}, {Helm});
	TestNull(TEXT("the panel hides armor at level 0"), FindRow(Window.Tooltip(), TEXT("Slashing")));
	return true;
}

// Magic: the item's own spells by name, Active in horn gold while it works on the wearer, an unnamed
// one as "Unknown spell" (never an id), the list capped with "and N more", then mana and spellcraft,
// and the warnings an empty item or an unread group needs; an item known to have none has no section.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemTooltipMagicTest,
	"Mattekar.UI.Inventory.ItemTooltip.Magic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemTooltipMagicTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemTooltipTests;
	FTooltipWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcMagicEffectValue Sustained;
	Sustained.SpellId = 10;
	Sustained.SourceObjectId = ItemIid;
	Sustained.Lifetime = EAcMagicEffectLifetime::SourceSustained;
	FAcUiModelTestAccess::SetMagic(*Window.Magic->GetModel(),
		{Spell(10, TEXT("Major Strength")), Spell(11, TEXT("Minor Focus"))}, {Sustained});
	FAcUiInventoryItem Ring = Item(ItemIid, TEXT("Ring"));
	Ring.bWielded = true;
	Ring.CurrentWieldLocation = 0x40000;
	FAcUiInventoryDetail Magic = Detail();
	Magic.Spells = {10, 11, 4};
	SetValue(Magic, AC_ITEM_DETAIL_VALUE_CURRENT_MANA, 1200);
	SetValue(Magic, AC_ITEM_DETAIL_VALUE_MAXIMUM_MANA, 2000);
	SetValue(Magic, AC_ITEM_DETAIL_VALUE_SPELLCRAFT, 313);
	Window.Show({Ring}, {Magic});
	FAcUiRichTooltipContent Content = Window.Tooltip();
	TestTrue(TEXT("a Spells section"), IndexOf(Content, TEXT("Spells")) != INDEX_NONE);
	TestEqual(TEXT("a spell working on the wearer is Active"), RowValue(Content, TEXT("Major Strength")), FString(TEXT("Active")));
	TestEqual(TEXT("in horn gold"), RowTone(Content, TEXT("Major Strength")), EAcUiTone::Accent);
	TestEqual(TEXT("one not known to work says nothing"), RowValue(Content, TEXT("Minor Focus")), FString());
	TestEqual(TEXT("an unnamed spell"), RowValue(Content, TEXT("Unknown spell")), FString());
	TestEqual(TEXT("in the muted tone"), RowTone(Content, TEXT("Unknown spell")), EAcUiTone::Muted);
	TestEqual(TEXT("mana as left of capacity"), RowValue(Content, TEXT("Mana")), FString(TEXT("1,200 / 2,000")));
	TestEqual(TEXT("spellcraft"), RowValue(Content, TEXT("Spellcraft")), FString(TEXT("313")));
	TestTrue(TEXT("names before mana"), IndexOf(Content, TEXT("Minor Focus")) < IndexOf(Content, TEXT("Mana")));
	TestFalse(TEXT("no id in the words"), Content.ToText().ToString().Contains(TEXT("0x")));

	SetValue(Magic, AC_ITEM_DETAIL_VALUE_CURRENT_MANA, 0);
	Window.Show({Ring}, {Magic});
	TestTrue(TEXT("a worn item out of mana says its spells stopped"),
		IndexOf(Window.Tooltip(), TEXT("Out of mana: its spells have stopped.")) != INDEX_NONE);

	Magic.Spells.Reset();
	for (int32 Index = 0; Index < 11; ++Index)
	{
		Magic.Spells.Add(10);
	}
	Window.Show({Ring}, {Magic});
	Content = Window.Tooltip();
	TestTrue(TEXT("eight named, then how many more"), IndexOf(Content, TEXT("and 3 more")) != INDEX_NONE);

	Magic.Spells.Reset();
	Magic.ValuePresentMask = 0;
	Window.Show({Ring}, {Magic});
	TestEqual(TEXT("an item known to have no spells has no section"), IndexOf(Window.Tooltip(), TEXT("Spells")), INDEX_NONE);
	Magic.MagicState = static_cast<int32>(AC_ITEM_DETAIL_FAILED);
	Window.Show({Ring}, {Magic});
	TestTrue(TEXT("an unread group says so"), IndexOf(Window.Tooltip(), TEXT("Its spells could not be read.")) != INDEX_NONE);
	return true;
}

// Enchantments on the item (listed with the active flag): under their own heading, with the time left
// when a wielded item's aura is timed on the player, else Active; a harmful one red; capped at six.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemTooltipEnchantmentsTest,
	"Mattekar.UI.Inventory.ItemTooltip.Enchantments",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemTooltipEnchantmentsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemTooltipTests;
	FTooltipWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcMagicEffectValue Aura;
	Aura.SpellId = 20;
	Aura.Lifetime = EAcMagicEffectLifetime::Timed;
	Aura.Classification = EAcMagicEffectClassification::Beneficial;
	Aura.RemainingSeconds = 2530.0f;
	FAcMagicEffectValue Curse;
	Curse.SpellId = 21;
	Curse.Lifetime = EAcMagicEffectLifetime::Timed;
	Curse.Classification = EAcMagicEffectClassification::Harmful;
	Curse.RemainingSeconds = 60.0f;
	FAcUiModelTestAccess::SetMagic(*Window.Magic->GetModel(),
		{Spell(20, TEXT("Aura of Blood Drinker VI")), Spell(21, TEXT("Brittlemail VI")), Spell(22, TEXT("Impenetrability VI"))},
		{Aura, Curse});
	constexpr int64 Flag = static_cast<int64>(0x80000000u);
	FAcUiInventoryDetail Axe = Detail(WornIid);
	Axe.Spells = {Flag | 20, Flag | 21, Flag | 22};
	Window.Show({Worn()}, {Axe});
	FAcUiRichTooltipContent Content = Window.Tooltip(WornIid);
	TestTrue(TEXT("an Enchantments section"), IndexOf(Content, TEXT("Enchantments")) != INDEX_NONE);
	TestEqual(TEXT("not under Spells"), IndexOf(Content, TEXT("Spells")), INDEX_NONE);
	TestTrue(TEXT("a wielded item's timed aura shows its time left"),
		RowValue(Content, TEXT("Aura of Blood Drinker VI")).EndsWith(TEXT(" left")));
	TestEqual(TEXT("in horn gold"), RowTone(Content, TEXT("Aura of Blood Drinker VI")), EAcUiTone::Accent);
	TestEqual(TEXT("a harmful one is red"), RowTone(Content, TEXT("Brittlemail VI")), EAcUiTone::Negative);

	TestEqual(TEXT("one cast on the item itself is Active"), RowValue(Content, TEXT("Impenetrability VI")), FString(TEXT("Active")));
	// v107 (#1915): the enchantment's own spell says which way it cuts, on the player or not: an
	// item-cast Brittlemail that is on nobody is still red.
	FAcUiModelTestAccess::SetMagic(*Window.Magic->GetModel(),
		{Spell(20, TEXT("Aura of Blood Drinker VI")), Spell(21, TEXT("Brittlemail VI"), FString(), false)}, {});
	FAcUiInventoryDetail Helm = Detail(WornIid);
	Helm.Spells = {Flag | 20, Flag | 21};
	Window.Show({Worn()}, {Helm});
	Content = Window.Tooltip(WornIid);
	TestEqual(TEXT("an item-cast harmful enchantment is red"), RowTone(Content, TEXT("Brittlemail VI")), EAcUiTone::Negative);
	TestEqual(TEXT("an item-cast helpful one stays gold"), RowTone(Content, TEXT("Aura of Blood Drinker VI")), EAcUiTone::Accent);
	FAcUiModelTestAccess::SetMagic(*Window.Magic->GetModel(),
		{Spell(20, TEXT("Aura of Blood Drinker VI")), Spell(21, TEXT("Brittlemail VI")), Spell(22, TEXT("Impenetrability VI"))},
		{Aura, Curse});


	FAcUiInventoryItem Unworn = Worn();
	Unworn.bWielded = false;
	Unworn.CurrentWieldLocation = 0;
	Window.Show({Unworn}, {Axe});
	TestEqual(TEXT("an unworn item's enchantment has no timer"),
		RowValue(Window.Tooltip(WornIid), TEXT("Aura of Blood Drinker VI")), FString(TEXT("Active")));

	Axe.Spells.Reset();
	for (int32 Index = 0; Index < 9; ++Index)
	{
		Axe.Spells.Add(Flag | 22);
	}
	Window.Show({Worn()}, {Axe});
	TestTrue(TEXT("six, then how many more"), IndexOf(Window.Tooltip(WornIid), TEXT("and 3 more")) != INDEX_NONE);
	Axe.Flags = AC_ITEM_DETAIL_FLAG_SPELLS_TRUNCATED;
	Window.Show({Worn()}, {Axe});
	TestTrue(TEXT("a clipped list claims no exact count"),
		IndexOf(Window.Tooltip(WornIid), TEXT("and more than can be listed")) != INDEX_NONE);
	return true;
}

// Requirements: the wield requirement by kind (skill, base skill, level, training), then activation
// (Arcane Lore, the activation skill by name), each Warning where the player is known to fall short.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemTooltipRequirementsTest,
	"Mattekar.UI.Inventory.ItemTooltip.Requirements",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemTooltipRequirementsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemTooltipTests;
	FTooltipWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiInventoryDetail Axe = Detail();
	SetValue(Axe, AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS, 2);
	SetValue(Axe, AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE, HeavyWeaponsSkill);
	SetValue(Axe, AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY, 385);
	SetValue(Axe, AC_ITEM_DETAIL_VALUE_ARCANE_LORE, 121);
	SetValue(Axe, AC_ITEM_DETAIL_VALUE_SKILL_LEVEL_LIMIT, 292);
	SetValue(Axe, AC_ITEM_DETAIL_VALUE_ACTIVATION_SKILL, MeleeDefenseSkill);
	Window.SetSkills(300, 150);
	Window.Show({Item()}, {Axe});
	FAcUiRichTooltipContent Content = Window.Tooltip();
	TestTrue(TEXT("a Requirements section"), IndexOf(Content, TEXT("Requirements")) != INDEX_NONE);
	TestEqual(TEXT("a base skill requirement"), RowValue(Content, TEXT("Wield")), FString(TEXT("Base Heavy Weapons 385")));
	TestEqual(TEXT("unmet: a warning"), RowTone(Content, TEXT("Wield")), EAcUiTone::Warning);
	const TArray<FAcUiRichTooltipLine> Activation = Content.Lines.FilterByPredicate([](const FAcUiRichTooltipLine& Line)
	{
		return Line.Kind == EAcUiRichTooltipLineKind::Row && Line.Text.ToString() == TEXT("Activation");
	});
	TestTrue(TEXT("Arcane Lore, met"), Activation.Num() == 2 && Activation[0].Value.ToString() == TEXT("Arcane Lore 121") &&
		Activation[0].Tone == EAcUiTone::Normal);
	TestTrue(TEXT("the activation skill by name, unmet"), Activation.Num() == 2 &&
		Activation[1].Value.ToString() == TEXT("Melee Defense 292") && Activation[1].Tone == EAcUiTone::Warning);

	Axe.Values[AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS] = 1;
	Axe.Values[AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY] = 250;
	Window.Show({Item()}, {Axe});
	Content = Window.Tooltip();
	TestEqual(TEXT("a buffed skill requirement"), RowValue(Content, TEXT("Wield")), FString(TEXT("Heavy Weapons 250")));
	TestEqual(TEXT("met: plain"), RowTone(Content, TEXT("Wield")), EAcUiTone::Normal);
	Axe.Values[AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS] = 7;
	Axe.Values[AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY] = 100;
	Window.Show({Item()}, {Axe});
	Content = Window.Tooltip();
	TestTrue(TEXT("a level requirement, unmet at 80"), RowValue(Content, TEXT("Wield")) == TEXT("Level 100") &&
		RowTone(Content, TEXT("Wield")) == EAcUiTone::Warning);
	Axe.Values[AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS] = 8;
	Axe.Values[AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE] = MeleeDefenseSkill;
	Axe.Values[AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY] = 3;
	Window.Show({Item()}, {Axe});
	TestEqual(TEXT("a training requirement"), RowValue(Window.Tooltip(), TEXT("Wield")), FString(TEXT("Specialized Melee Defense")));
	Axe.Values[AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS] = 6;
	Axe.Values[AC_ITEM_DETAIL_VALUE_WIELD_SKILL_TYPE] = 1;
	Axe.Values[AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY] = 200;
	Window.Show({Item()}, {Axe});
	Content = Window.Tooltip();
	TestTrue(TEXT("a base vital requirement, unmet"), RowValue(Content, TEXT("Wield")) == TEXT("Base Health 200") &&
		RowTone(Content, TEXT("Wield")) == EAcUiTone::Warning);

	// Without the character, a level is still named, never judged.
	FAcInventoryDomainTestAccess::ConnectModels(*Window.Domain, Window.Magic, nullptr);
	Axe.Values[AC_ITEM_DETAIL_VALUE_WIELD_REQUIREMENTS] = 7;
	Axe.Values[AC_ITEM_DETAIL_VALUE_WIELD_DIFFICULTY] = 100;
	Window.Show({Item()}, {Axe});
	Content = Window.Tooltip();
	TestTrue(TEXT("unknown: plain"), RowValue(Content, TEXT("Wield")) == TEXT("Level 100") &&
		RowTone(Content, TEXT("Wield")) == EAcUiTone::Normal);
	return true;
}

// Compared with what it would replace: only what changes, most telling first, at most six then "and N
// more changes", each in the stat's own unit and green where better; the comparison starts a column.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemTooltipComparisonTest,
	"Mattekar.UI.Inventory.ItemTooltip.Comparison",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemTooltipComparisonTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemTooltipTests;
	FTooltipWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	AcUiPresentation::SetTextScaleOverride(1.0f);
	const FItemComparisons Shown(true);
	FAcUiInventoryDetail Mine = Detail();
	SetWeapon(Mine, 30, 0.5f, 40, 1.0f, 1.12f, 1.15f);
	FAcUiInventoryDetail Theirs = Detail(WornIid);
	SetWeapon(Theirs, 26, 0.5f, 45, 1.0f, 1.10f, 1.15f);
	Window.Show({Item(), Worn()}, {Mine, Theirs});
	FAcUiRichTooltipContent Content = Window.Tooltip();
	const int32 Compared = IndexOf(Content, TEXT("Compared with Fire Axe"));
	TestTrue(TEXT("the comparison names what it would replace"), Compared != INDEX_NONE);
	TestTrue(TEXT("and starts the second column"), Compared > 0 &&
		Content.Lines[Compared - 1].Kind == EAcUiRichTooltipLineKind::ColumnBreak);
	auto Delta = [&Content, Compared](const TCHAR* Label) -> const FAcUiRichTooltipLine*
	{
		for (int32 Index = Compared + 1; Index < Content.Lines.Num(); ++Index)
		{
			if (Content.Lines[Index].Kind == EAcUiRichTooltipLineKind::Row && Content.Lines[Index].Text.ToString() == Label)
			{
				return &Content.Lines[Index];
			}
		}
		return nullptr;
	};
	const FAcUiRichTooltipLine* Damage = Delta(TEXT("Damage"));
	TestTrue(TEXT("more damage, green"), Damage != nullptr && Damage->Value.ToString() == TEXT("+4") && Damage->Tone == EAcUiTone::Positive);
	const FAcUiRichTooltipLine* Speed = Delta(TEXT("Speed"));
	TestTrue(TEXT("faster is better"), Speed != nullptr && Speed->Value.ToString() == TEXT("-5") && Speed->Tone == EAcUiTone::Positive);
	const FAcUiRichTooltipLine* Attack = Delta(TEXT("Attack bonus"));
	TestTrue(TEXT("a bonus in percentage points"), Attack != nullptr && Attack->Value.ToString() == TEXT("+2%"));
	TestNull(TEXT("an unchanged stat is left out"), Delta(TEXT("Melee defense bonus")));
	TestNull(TEXT("so is an unchanged variance"), Delta(TEXT("Variance")));

	// Settings > Interface's Item Comparisons off (its default): the item's own lines, no comparison.
	{
		const FItemComparisons Hidden(false);
		Window.Show({Item(), Worn()}, {Mine, Theirs});
		const FAcUiRichTooltipContent Plain = Window.Tooltip();
		TestEqual(TEXT("off, there is no comparison"), IndexOf(Plain, TEXT("Compared with Fire Axe")), INDEX_NONE);
		TestTrue(TEXT("and nothing in its place"), Plain.Lines.Num() > 0 && Plain.Lines.Num() < Content.Lines.Num());
	}

	SetArmor(Mine, 300, {1.2f, 1.2f, 1.2f, 1.2f, 1.2f, 1.2f, 1.2f, 1.2f});
	SetArmor(Theirs, 200, {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f});
	Window.Show({Item(), Worn()}, {Mine, Theirs});
	Content = Window.Tooltip();
	TestTrue(TEXT("six changes, then how many more"), IndexOf(Content, TEXT("and 6 more changes")) != INDEX_NONE);
	const int32 First = IndexOf(Content, TEXT("Compared with Fire Axe")) + 1;
	TestTrue(TEXT("armor level first"), Content.Lines.IsValidIndex(First) && Content.Lines[First].Text.ToString() == TEXT("Armor level"));
	return true;
}

// The states: an unappraised item says how to get its details, one on its way says so, a failed
// appraisal says how to try again, a stack says how many; none of them leaves a stray rule.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemTooltipStatesTest,
	"Mattekar.UI.Inventory.ItemTooltip.States",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemTooltipStatesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemTooltipTests;
	FTooltipWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiInventoryItem Scrolls = MakeItem(ItemIid, TEXT("Scroll of Blood Drinker VI"), PlayerIid, 0, 5);
	Scrolls.BaseValue = 1500;
	Scrolls.BaseBurden = 30;
	Scrolls.MetadataFlags = AC_INVENTORY_META_BURDEN_VALUE;
	Window.Show({Scrolls}, {});
	FAcUiRichTooltipContent Content = Window.Tooltip();
	TestTrue(TEXT("a stack says how many"), IndexOf(Content, TEXT("Stack of 5 (holds 100)")) != INDEX_NONE);
	TestEqual(TEXT("its value before any appraisal"), RowValue(Content, TEXT("Value")), FString(TEXT("1,500")));
	TestTrue(TEXT("unappraised: how to get the details"), Content.Lines.Last().Text.ToString().Contains(TEXT("for its full details")));

	FAcInventoryDomainTestAccess::SetPendingDetail(*Window.Domain, ItemIid);
	TestEqual(TEXT("on its way"), Window.Tooltip().Lines.Last().Text.ToString(), FString(TEXT("Appraising...")));
	FAcInventoryDomainTestAccess::SetPendingDetail(*Window.Domain, 0);

	FAcUiInventoryDetail Failed = Detail();
	UAcUiInventoryModel::MarkAppraisalFailed(Failed, AC_UI_DETAIL_ERR_APPRAISAL_TIMEOUT);
	Window.Show({Scrolls}, {Failed});
	Content = Window.Tooltip();
	TestTrue(TEXT("failed: how to try again, as a warning"), Content.Lines.Last().Tone == EAcUiTone::Warning &&
		Content.Lines.Last().Text.ToString().Contains(TEXT("took too long")));
	for (int32 Index = 1; Index < Content.Lines.Num(); ++Index)
	{
		TestFalse(TEXT("never two rules together"), Content.Lines[Index].Kind == EAcUiRichTooltipLineKind::Separator &&
			Content.Lines[Index - 1].Kind == EAcUiRichTooltipLineKind::Separator);
	}
	TestTrue(TEXT("and never ends in one"), Content.Lines.Last().Kind != EAcUiRichTooltipLineKind::Separator);
	return true;
}

// The copy rules (ADR 0046 section 9) on the fullest tooltip: no hex or raw ids, grouped numbers,
// sentence-case labels short enough never to crowd their values.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemTooltipCopyRulesTest,
	"Mattekar.UI.Inventory.ItemTooltip.CopyRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemTooltipCopyRulesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemTooltipTests;
	FTooltipWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	ShowWorstCase(Window);
	const FAcUiRichTooltipContent Content = Window.Tooltip();
	const FString Text = Content.ToText().ToString();
	TestFalse(TEXT("no hex"), Text.Contains(TEXT("0x")));
	TestTrue(TEXT("grouped numbers"), RowValue(Content, TEXT("Value")) == TEXT("123,456"));
	TestEqual(TEXT("gems with their kind"), RowValue(Content, TEXT("Gems")), FString(TEXT("2 (Fire Opal)")));
	TestEqual(TEXT("tinkering counted in words"), RowValue(Content, TEXT("Tinkered")), FString(TEXT("3 times")));
	TestEqual(TEXT("workmanship in words"), RowValue(Content, TEXT("Workmanship")), FString(TEXT("Priceless (10)")));
	for (const FAcUiRichTooltipLine& Line : Content.Lines)
	{
		if (Line.Kind != EAcUiRichTooltipLineKind::Row || Line.Icon != nullptr || Line.Text.ToString().Contains(TEXT(" Spell Name ")) ||
			Line.Text.ToString().Contains(TEXT("Enchantment")))
		{
			continue;
		}
		const FString Label = Line.Text.ToString();
		TestTrue(FString::Printf(TEXT("'%s' is at most 20 characters"), *Label), Label.Len() <= 20);
		TestTrue(FString::Printf(TEXT("'%s' starts with a capital"), *Label), !Label.IsEmpty() && FChar::IsUpper(Label[0]));
	}
	return true;
}

// The height budget (#2238): the fullest tooltip, without Ctrl and with it, fits the screen at Text
// Scale 1.0 and 1.5, on a 1280x720 screen at UI Scale 1.25 (1536 x 864 layout units) and a 1920x1080 one
// at UI Scale 1.0, measured as Slate lays it out. Without Ctrl it stays compact (at most three columns);
// with Ctrl it keeps every description whole where they fit, and shortens them at a word, with "...",
// only where they do not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemTooltipBudgetTest,
	"Mattekar.UI.Inventory.ItemTooltip.Budget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemTooltipBudgetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemTooltipTests;
	FTooltipWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	const TOptional<FVector2D> PriorViewport = UAcTooltipWidget::GetViewportOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(PriorScale);
		UAcTooltipWidget::SetViewportOverride(PriorViewport);
	};
	const FItemComparisons ComparisonsShown(true);
	auto Measure = [](const FAcUiRichTooltipContent& Part)
	{
		UAcUiRichTooltip* Body = NewObject<UAcUiRichTooltip>(GetTransientPackage());
		const TSharedRef<SWidget> Slate = Body->TakeWidget();
		Body->SetContent(Part);
		Slate->SlatePrepass(1.0f);
		return Slate->GetDesiredSize();
	};
	TArray<FString> Descriptions;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		Descriptions.Add(LongestDescription(Index));
	}
	for (int32 Index = 0; Index < 6; ++Index)
	{
		Descriptions.Add(LongestDescription(100 + Index));
	}
	struct FScreen
	{
		const TCHAR* Name;
		FVector2D Units;
	};
	for (const FScreen& Screen : {FScreen{TEXT("1280x720 at UI Scale 1.25"), FVector2D(1536.0, 864.0)},
		FScreen{TEXT("1920x1080"), FVector2D(1920.0, 1080.0)}})
	{
		UAcTooltipWidget::SetViewportOverride(Screen.Units);
		const FVector2D Room = UAcTooltipWidget::GetRichTooltipRoom(*Window.Inventory);
		for (const float Scale : {1.0f, 1.5f})
		{
			AcUiPresentation::SetTextScaleOverride(Scale);
			const FString Where = FString::Printf(TEXT("%s, Text Scale %.1f"), Screen.Name, Scale);
			ShowWorstCase(Window, true);
			const FAcUiRichTooltipContent Everyday = Window.Tooltip();
			const FAcUiRichTooltipContent Full = Window.Tooltip(ItemIid, true);
			const FVector2D EverydaySize = Measure(Everyday);
			const FVector2D FullSize = Measure(Full);
			TestTrue(FString::Printf(TEXT("%s: the everyday tooltip fits"), *Where),
				EverydaySize.X <= Room.X && EverydaySize.Y <= Room.Y);
			TestTrue(FString::Printf(TEXT("%s: full detail fits"), *Where), FullSize.X <= Room.X && FullSize.Y <= Room.Y);
			TestTrue(FString::Printf(TEXT("%s: the everyday tooltip is compact"), *Where),
				CountKind(Everyday, EAcUiRichTooltipLineKind::ColumnBreak) <= 2);
			TestTrue(FString::Printf(TEXT("%s: without Ctrl, no more columns than with it"), *Where),
				CountKind(Everyday, EAcUiRichTooltipLineKind::ColumnBreak) <= CountKind(Full, EAcUiRichTooltipLineKind::ColumnBreak));
			const FString FullText = Full.ToText().ToString();
			TestTrue(FString::Printf(TEXT("%s: full detail keeps the Properties"), *Where),
				FullText.Contains(TEXT("Properties: ")) && !Everyday.ToText().ToString().Contains(TEXT("Properties: ")));
			// A description shows whole, or cut at a word with "..." after it, or (the last steps) not at all.
			int32 Whole = 0;
			int32 Shown = 0;
			for (const FString& Description : Descriptions)
			{
				const FAcUiRichTooltipLine* ShownLine = Full.Lines.FindByPredicate([&Description](const FAcUiRichTooltipLine& Line)
				{
					return Line.Kind == EAcUiRichTooltipLineKind::Note && Line.Text.ToString().Left(5) == Description.Left(5);
				});
				if (ShownLine == nullptr)
				{
					continue;
				}
				++Shown;
				const FString Text = ShownLine->Text.ToString();
				Whole += Text == Description ? 1 : 0;
				if (Text != Description)
				{
					const FString Kept = Text.LeftChop(3);
					TestTrue(FString::Printf(TEXT("%s: '%s' is cut at a word, with ..."), *Where, *Text),
						Text.EndsWith(TEXT("...")) && Description.StartsWith(Kept) &&
						(Description.Len() == Kept.Len() || !FChar::IsAlpha(Description[Kept.Len()])));
				}
			}
			AddInfo(FString::Printf(TEXT("%s: everyday %.0f x %.0f in %d columns, full detail %.0f x %.0f in %d (room %.0f x %.0f); descriptions: %d of %d shown, %d whole"),
				*Where, EverydaySize.X, EverydaySize.Y, CountKind(Everyday, EAcUiRichTooltipLineKind::ColumnBreak) + 1,
				FullSize.X, FullSize.Y, CountKind(Full, EAcUiRichTooltipLineKind::ColumnBreak) + 1, Room.X, Room.Y, Shown, Descriptions.Num(), Whole));
			if (Screen.Units.X >= 1920.0)
			{
				TestEqual(FString::Printf(TEXT("%s: every description shows whole"), *Where), Whole, Descriptions.Num());
			}
			TestEqual(FString::Printf(TEXT("%s: a description left out is said so"), *Where),
				FullText.Contains(TEXT("Not every spell description fits on screen.")), Shown < Descriptions.Num());
			// #3174: the comparison comes after every line of the item's own (its inscription, description and
			// status, the Ctrl hint last), in the last column, which it has to itself where the room allows.
			for (const FAcUiRichTooltipContent* Part : {&Everyday, &Full})
			{
				const TCHAR* Which = Part == &Everyday ? TEXT("everyday") : TEXT("full detail");
				const int32 Compared = IndexOf(*Part, TEXT("Compared with Fire Axe"));
				TestTrue(FString::Printf(TEXT("%s, %s: the comparison is there"), *Where, Which), Compared > 0);
				const bool bOwnColumn = Compared > 0 && Part->Lines[Compared - 1].Kind == EAcUiRichTooltipLineKind::ColumnBreak;
				if (Screen.Units.X >= 1920.0 && Scale < 1.25f)
				{
					TestTrue(FString::Printf(TEXT("%s, %s: with room, it starts a column"), *Where, Which), bOwnColumn);
				}
				for (int32 Index = Compared + 1; Compared > 0 && Index < Part->Lines.Num(); ++Index)
				{
					TestNotEqual(FString::Printf(TEXT("%s, %s: it is in the last column"), *Where, Which), Part->Lines[Index].Kind,
						EAcUiRichTooltipLineKind::ColumnBreak);
					const FString Line = Part->Lines[Index].Text.ToString();
					TestFalse(FString::Printf(TEXT("%s, %s: '%s' is not the item's own"), *Where, Which, *Line),
						Line.StartsWith(TEXT("Forged in the deep halls")) || Line.StartsWith(TEXT("An ancient weapon")) ||
						Line.StartsWith(TEXT("Hold Ctrl")) || Line.StartsWith(TEXT("Not every spell")));
				}
				AddInfo(FString::Printf(TEXT("%s, %s: the comparison %s"), *Where, Which,
					bOwnColumn ? TEXT("has a column of its own") : TEXT("follows the item's lines")));
			}
			const int32 Hint = IndexOf(Everyday, TEXT("Hold Ctrl for more detail."));
			TestTrue(FString::Printf(TEXT("%s: the Ctrl hint ends the item's lines, Ctrl set apart"), *Where),
				Hint != INDEX_NONE && Everyday.Lines.IsValidIndex(Hint + 1) &&
				(Everyday.Lines[Hint + 1].Kind == EAcUiRichTooltipLineKind::ColumnBreak ||
					Everyday.Lines[Hint + 1].Text.ToString() == TEXT("Compared with Fire Axe")) &&
				Everyday.Lines[Hint].Emphasis.ToString() == TEXT("Ctrl"));
		}
	}
	return true;
}

// Full detail (review F4, Ctrl held): each listed spell's description as a muted note right under its
// row, for the item's own spells and the enchantments on it alike; without Ctrl, none of them, and a
// muted last line says Ctrl would show more, only when it would. The caps stay.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemTooltipFullDetailTest,
	"Mattekar.UI.Inventory.ItemTooltip.FullDetail",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemTooltipFullDetailTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemTooltipTests;
	FTooltipWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	const FString Strength = TEXT("Increases the wearer's Strength by 20 points.");
	const FString Drinker = TEXT("Increases the damage of a weapon by 20 points.");
	FAcUiModelTestAccess::SetMagic(*Window.Magic->GetModel(), {Spell(10, TEXT("Major Strength"), Strength),
		Spell(11, TEXT("Minor Focus")), Spell(20, TEXT("Aura of Blood Drinker VI"), Drinker)});
	constexpr int64 Flag = static_cast<int64>(0x80000000u);
	FAcUiInventoryDetail Ring = Detail();
	Ring.Spells = {10, 11, Flag | 20};
	Window.Show({Item(ItemIid, TEXT("Ring"))}, {Ring});
	const FString Hint = TEXT("Hold Ctrl for more detail.");

	FAcUiRichTooltipContent Content = Window.Tooltip();
	TestEqual(TEXT("without Ctrl no description"), IndexOf(Content, Strength), INDEX_NONE);
	TestEqual(TEXT("nor an enchantment's"), IndexOf(Content, Drinker), INDEX_NONE);
	TestTrue(TEXT("the hint is the last line"), Content.Lines.Last().Text.ToString() == Hint &&
		Content.Lines.Last().Kind == EAcUiRichTooltipLineKind::Note && Content.Lines.Last().Tone == EAcUiTone::Muted);
	// A paper-doll place's warning (a locked sigil slot) goes before it: the hint stays last.
	const FString Locked = TEXT("This sigil slot is locked.");
	Content = Window.Inventory->BuildItemTooltip(ItemIid, false, FText::FromString(Locked));
	TestTrue(TEXT("a place's warning comes just before the hint"), Content.Lines.Num() >= 2 &&
		Content.Lines.Last().Text.ToString() == Hint && Content.Lines.Last(1).Text.ToString() == Locked &&
		Content.Lines.Last(1).Tone == EAcUiTone::Warning);

	Content = Window.Tooltip(ItemIid, true);
	const int32 StrengthRow = IndexOf(Content, TEXT("Major Strength"));
	TestTrue(TEXT("with Ctrl the description is right under its spell"), StrengthRow != INDEX_NONE &&
		IndexOf(Content, Strength) == StrengthRow + 1);
	const int32 StrengthNote = IndexOf(Content, Strength);
	TestTrue(TEXT("as a muted note"), StrengthNote != INDEX_NONE &&
		Content.Lines[StrengthNote].Kind == EAcUiRichTooltipLineKind::Note && Content.Lines[StrengthNote].Tone == EAcUiTone::Muted);
	const int32 DrinkerRow = IndexOf(Content, TEXT("Aura of Blood Drinker VI"));
	TestTrue(TEXT("an enchantment's too"), DrinkerRow != INDEX_NONE && IndexOf(Content, Drinker) == DrinkerRow + 1);
	const int32 FocusRow = IndexOf(Content, TEXT("Minor Focus"));
	TestTrue(TEXT("a spell with no description adds nothing"), FocusRow != INDEX_NONE &&
		Content.Lines.IsValidIndex(FocusRow + 1) && Content.Lines[FocusRow + 1].Kind != EAcUiRichTooltipLineKind::Note);
	TestEqual(TEXT("no hint while Ctrl is held"), IndexOf(Content, Hint), INDEX_NONE);
	TestFalse(TEXT("no id in the words"), Content.ToText().ToString().Contains(TEXT("0x")));

	// The caps stay: eight of the item's spells are listed, so eight descriptions.
	Ring.Spells.Reset();
	for (int32 Index = 0; Index < 11; ++Index)
	{
		Ring.Spells.Add(10);
	}
	Window.Show({Item(ItemIid, TEXT("Ring"))}, {Ring});
	Content = Window.Tooltip(ItemIid, true);
	TestEqual(TEXT("a description per listed spell, no more"), Content.Lines.FilterByPredicate(
		[&Strength](const FAcUiRichTooltipLine& Line) { return Line.Text.ToString() == Strength; }).Num(), 8);

	// Nothing for Ctrl to add: no hint either way.
	Ring.Spells = {11};
	Window.Show({Item(ItemIid, TEXT("Ring"))}, {Ring});
	TestEqual(TEXT("spells with no description: no hint"), IndexOf(Window.Tooltip(), Hint), INDEX_NONE);
	TestTrue(TEXT("and full detail is the same tooltip"), Window.Tooltip() == Window.Tooltip(ItemIid, true));
	Ring.Spells.Reset();
	Window.Show({Item(ItemIid, TEXT("Ring"))}, {Ring});
	TestEqual(TEXT("no spells: no hint"), IndexOf(Window.Tooltip(), Hint), INDEX_NONE);
	TestEqual(TEXT("nor with Ctrl"), IndexOf(Window.Tooltip(ItemIid, true), Hint), INDEX_NONE);
	return true;
}

// v107 (#1915): the rest of retail's examine lines in the panel's places: the Pyreal on Value, Set and
// the Ratings line after the item's make, the missile and magic defense bonuses, a caster's mana
// conversion and spell damage in their enchantment's tone, the imbues, the mana cost, requirements 2-4
// and the item level; the rarer Properties words only with Ctrl (and the Ctrl hint says so).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemTooltipRetailExtrasTest,
	"Mattekar.UI.Inventory.ItemTooltip.RetailExtras",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemTooltipRetailExtrasTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemTooltipTests;
	FTooltipWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.SetSkills();
	FAcUiInventoryDetail Staff = Detail();
	SetExtras(Staff);
	Staff.ResistEnchantBits = 0x1000 | (0x1000 << 16) | 0x2000;
	Window.Show({Item(ItemIid, TEXT("Ivory Frost Baton"))}, {Staff});
	const FAcUiRichTooltipContent Content = Window.Tooltip();
	TestEqual(TEXT("the set by retail's name"), RowValue(Content, TEXT("Set")), FString(TEXT("Tinker's")));
	TestTrue(TEXT("the ratings line"), IndexOf(Content, TEXT("Ratings: Dam 3, Crit 2, Heal Boost 1.")) != INDEX_NONE);
	TestEqual(TEXT("Vitality on its own row"), RowValue(Content, TEXT("Vitality")), FString(TEXT("+5")));
	TestEqual(TEXT("missile defense to a tenth"), RowValue(Content, TEXT("Missile defense")), FString(TEXT("+5.0%")));
	TestEqual(TEXT("magic defense"), RowValue(Content, TEXT("Magic defense")), FString(TEXT("+10.0%")));
	TestEqual(TEXT("mana conversion as retail's 1 + value"), RowValue(Content, TEXT("Mana conversion")),
		FString(TEXT("+6%")));
	TestEqual(TEXT("enchanted for the better: green"), RowTone(Content, TEXT("Mana conversion")), EAcUiTone::Positive);
	TestEqual(TEXT("spell damage with its element"), RowValue(Content, TEXT("Spells vs. monsters")), FString(TEXT("+16.0%, cold")));
	TestEqual(TEXT("enchanted for the worse: red"), RowTone(Content, TEXT("Spells vs. monsters")), EAcUiTone::Negative);
	TestEqual(TEXT("the imbues"), RowValue(Content, TEXT("Imbued")), FString(TEXT("Critical Strike, Armor Rending")));
	TestEqual(TEXT("the rate before the points"), RowValue(Content, TEXT("Mana cost")), FString(TEXT("1 point per 12 seconds")));
	TestEqual(TEXT("the item level"), RowValue(Content, TEXT("Item level")), FString(TEXT("3 / 5")));
	const TArray<FAcUiRichTooltipLine> Wield = Content.Lines.FilterByPredicate([](const FAcUiRichTooltipLine& Line)
	{
		return Line.Kind == EAcUiRichTooltipLineKind::Row && Line.Text.ToString() == TEXT("Wield");
	});
	TestTrue(TEXT("requirements 2-4 in order, each judged"), Wield.Num() == 3 &&
		Wield[0].Value.ToString() == TEXT("Level 100") && Wield[0].Tone == EAcUiTone::Warning &&
		Wield[1].Value.ToString() == TEXT("Specialized Melee Defense") && Wield[1].Tone == EAcUiTone::Normal &&
		Wield[2].Value.ToString() == TEXT("Base Heavy Weapons 250") && Wield[2].Tone == EAcUiTone::Normal);
	const FString Properties = TEXT("Properties: Unenchantable, Bonded, Retained, Dyeable, Rare #7, Cannot be sold.");
	TestEqual(TEXT("no Properties without Ctrl"), IndexOf(Content, Properties), INDEX_NONE);
	TestTrue(TEXT("but the Ctrl hint"), IndexOf(Content, TEXT("Hold Ctrl for more detail.")) != INDEX_NONE);
	const FAcUiRichTooltipContent Full = Window.Tooltip(ItemIid, true);
	TestTrue(TEXT("Properties with Ctrl"), IndexOf(Full, Properties) != INDEX_NONE);
	TestFalse(TEXT("no id reaches a line"), Full.ToText().ToString().Contains(TEXT("0x")));

	// A race requirement (retail's "Wield requires Aluvian race"), judged when the player's heritage is known.
	Staff.Extras.Requirements[0] = {12, 1, 0};
	Window.Show({Item(ItemIid, TEXT("Ivory Frost Baton"))}, {Staff});
	TestTrue(TEXT("a race requirement"), Window.Tooltip().Lines.ContainsByPredicate([](const FAcUiRichTooltipLine& Line)
	{
		return Line.Text.ToString() == TEXT("Wield") && Line.Value.ToString() == TEXT("Aluvian race");
	}));
	Staff.Extras.Requirements[0] = {7, 0, 100};

	// Only the points: retail's "Mana Cost: 100." An unknown set, and an item that did not read the group.
	Staff.ValuePresentMask &= ~(1 << AC_ITEM_DETAIL_VALUE_MANA_RATE_SECONDS);
	Staff.Values[AC_ITEM_DETAIL_VALUE_EQUIPMENT_SET] = 3;
	Staff.Extras.PresentMask = 0;
	Window.Show({Item(ItemIid, TEXT("Ivory Frost Baton"))}, {Staff});
	const FAcUiRichTooltipContent Plain = Window.Tooltip();
	TestEqual(TEXT("the points alone"), RowValue(Plain, TEXT("Mana cost")), FString(TEXT("100")));
	TestTrue(TEXT("an unknown set: no row"), FindRow(Plain, TEXT("Set")) == nullptr);
	TestTrue(TEXT("an unread group shows none of its lines"), FindRow(Plain, TEXT("Imbued")) == nullptr &&
		FindRow(Plain, TEXT("Item level")) == nullptr && IndexOf(Window.Tooltip(ItemIid, true), Properties) == INDEX_NONE);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemTooltipExamineTailTest,
	"Mattekar.UI.Inventory.ItemTooltip.ExamineTail",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemTooltipExamineTailTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemTooltipTests;
	FTooltipWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.SetSkills();
	FAcUiInventoryDetail Staff = Detail();
	SetExtras(Staff);
	Staff.Text = TEXT("A personal inscription.");
	FAcItemExamine& Examine = Staff.Extras.Examine;
	Examine.Present = AC_ITEM_EXAMINE_DESCRIPTION | AC_ITEM_EXAMINE_TINKER | AC_ITEM_EXAMINE_IMBUER |
		AC_ITEM_EXAMINE_SLAYER | AC_ITEM_EXAMINE_CLEAVE | AC_ITEM_EXAMINE_UNIQUE | AC_ITEM_EXAMINE_XP |
		AC_ITEM_EXAMINE_PLAYER_DAMAGE | (AC_ITEM_EXAMINE_REQUIREMENT_1 << 1) | (AC_ITEM_EXAMINE_REQUIREMENT_1 << 2) |
		(AC_ITEM_EXAMINE_REQUIREMENT_1 << 3);
	Examine.Description = TEXT("The history of this wand.");
	Examine.LastTinkeredBy = TEXT("TinkerOne");
	Examine.ImbuedBy = TEXT("ImbuerTwo");
	Examine.Slayer = TEXT("Olthoi slayer");
	Examine.CleaveCount = 3;
	Examine.UniqueCount = 1;
	Examine.Special = AC_ITEM_EXAMINE_MULTI_STRIKE | AC_ITEM_EXAMINE_MAGIC_ABSORBING |
		AC_ITEM_EXAMINE_CRUSHING_BLOW | AC_ITEM_EXAMINE_BITING_STRIKE | AC_ITEM_EXAMINE_ARMOR_CLEAVING |
		AC_ITEM_EXAMINE_RESISTANCE_CLEAVING | AC_ITEM_EXAMINE_CAST_ON_STRIKE | AC_ITEM_EXAMINE_LEFT_TETHER;
	Examine.ResistanceType = 8;
	Examine.PlayerDamage = 1.08f;
	Examine.TotalExperience = 0;
	Examine.NextLevelExperience = 1000;
	Staff.Extras.Requirements[0] = {9, 287, 100};
	Staff.Extras.Requirements[1] = {10, 288, 50};
	Staff.Extras.Requirements[2] = {11, 0, 31};
	Examine.RequirementNames[1] = TEXT("Standing with the Celestial Hand");
	Examine.RequirementNames[2] = TEXT("Standing with the Eldrytch Web");
	Examine.RequirementNames[3] = TEXT("Human");
	Window.Show({Item(ItemIid, TEXT("Ivory Frost Baton"))}, {Staff});
	const FAcUiRichTooltipContent Normal = Window.Tooltip();
	const FString NormalText = Normal.ToText().ToString();
	TestTrue(TEXT("description and inscription are independent"), NormalText.Contains(Staff.Text) && NormalText.Contains(Examine.Description));
	TestTrue(TEXT("tinker and imbuer names"), NormalText.Contains(TEXT("TinkerOne")) && NormalText.Contains(TEXT("ImbuerTwo")));
	TestEqual(TEXT("player damage from the client conversion"), RowValue(Normal, TEXT("Spells vs. players")), FString(TEXT("+8.0%")));
	TestEqual(TEXT("present zero earned XP"), RowValue(Normal, TEXT("Item XP")), FString(TEXT("0 / 1,000")));
	for (const TCHAR* Requirement : {TEXT("Standing with the Celestial Hand 100"), TEXT("Standing with the Eldrytch Web 50"), TEXT("Human type")})
	{
		TestTrue(Requirement, NormalText.Contains(Requirement));
	}
	TestFalse(TEXT("properties wait for Ctrl"), NormalText.Contains(TEXT("Olthoi slayer")));
	const FString Full = Window.Tooltip(ItemIid, true).ToText().ToString();
	for (const TCHAR* Word : {TEXT("Olthoi slayer"), TEXT("Multi-Strike"), TEXT("Magic Absorbing"),
		TEXT("Crushing Blow"), TEXT("Biting Strike"), TEXT("Armor Cleaving"), TEXT("Resistance Cleaving: Cold"),
		TEXT("Cast on Strike"), TEXT("Cleave: 3"), TEXT("only carry 1"), TEXT("cannot be further imbued"), TEXT("tethered")})
	{
		TestTrue(Word, Full.Contains(Word));
	}

	// #3802: float 167 is how long the cooldown lasts, never time left; the time left shows only while the item's
	// shared cooldown group runs.
	Examine.Present |= AC_ITEM_EXAMINE_COOLDOWN | AC_ITEM_EXAMINE_SHARED_COOLDOWN;
	Examine.CooldownSeconds = 30.0;
	Examine.SharedCooldown = 7;
	Window.Show({Item(ItemIid, TEXT("Facility Hub Portal Gem"))}, {Staff});
	const FAcUiRichTooltipContent Idle = Window.Tooltip(ItemIid, true);
	TestEqual(TEXT("the cooldown's length, in retail's words"), RowValue(Idle, TEXT("Cooldown when used")), FString(TEXT("30s")));
	TestFalse(TEXT("it is not time left"), Idle.ToText().ToString().Contains(TEXT("0:30 left")));
	TestNull(TEXT("no time remaining while the group is not running"), FindRow(Idle, TEXT("Cooldown remaining")));
	FAcItemCooldownsState Running;
	Running.bValid = true;
	Running.Cooldowns.Add({7u, 30.0f, 12.5f});
	FAcInventoryDomainTestAccess::SetItemCooldowns(*Window.Domain, Running);
	const FAcUiRichTooltipContent Cooling = Window.Tooltip(ItemIid, true);
	TestEqual(TEXT("while it runs, the time remaining"), RowValue(Cooling, TEXT("Cooldown remaining")), FString(TEXT("12s")));
	TestEqual(TEXT("and still the length"), RowValue(Cooling, TEXT("Cooldown when used")), FString(TEXT("30s")));
	FAcInventoryDomainTestAccess::SetItemCooldowns(*Window.Domain, FAcItemCooldownsState());

	Examine = FAcItemExamine{};
	Window.Show({Item(ItemIid, TEXT("Ivory Frost Baton"))}, {Staff});
	const FAcUiRichTooltipContent Absent = Window.Tooltip();
	TestFalse(TEXT("absent XP does not fabricate zero"), FindRow(Absent, TEXT("Item XP")) != nullptr);
	TestFalse(TEXT("absent creature name does not invent a requirement"), Absent.ToText().ToString().Contains(TEXT("Human type")));
	return true;
}

// #3832: what retail's examine panel says of an item's use, in its order and words (the v157 item-use record).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemTooltipUseLinesTest,
	"Mattekar.UI.Inventory.ItemTooltip.UseLines",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemTooltipUseLinesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcItemTooltipTests;
	FTooltipWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.SetSkills();
	const auto Show = [&Window](const FAcItemUse& Use, const TCHAR* Name)
	{
		FAcUiInventoryDetail Detail = AcItemTooltipTests::Detail();
		Detail.Extras.Use = Use;
		Window.Show({Item(ItemIid, Name)}, {Detail});
		return Window.Tooltip(ItemIid, true);
	};

	// A portal gem: its use text first, its destination, then the requirements to use it.
	FAcItemUse Gem;
	Gem.Present = AC_ITEM_USE_READ | AC_ITEM_USE_TEXT | AC_ITEM_USE_DESTINATION | AC_ITEM_USE_LEVEL | AC_ITEM_USE_UNLIMITED |
		AC_ITEM_USE_MIN_LEVEL | AC_ITEM_USE_MAX_LEVEL | AC_ITEM_USE_SKILL | AC_ITEM_USE_SPECIALIZED | AC_ITEM_USE_CRAFTSMAN;
	Gem.UseText = TEXT("Double Click on this portal gem to transport yourself to the Facility Hub.");
	Gem.Destination = TEXT("Facility Hub");
	Gem.UseLevel = 10;
	Gem.MinLevel = 20;
	Gem.MaxLevel = 20;
	Gem.UseSkill = HeavyWeaponsSkill;
	Gem.UseSkillLevel = 400;
	Gem.UseSkillName = TEXT("Heavy Weapons");
	Gem.SpecializedSkill = HeavyWeaponsSkill;
	Gem.SpecializedSkillName = TEXT("Heavy Weapons");
	Gem.Craftsman = TEXT("Maker");
	const FAcUiRichTooltipContent Portal = Show(Gem, TEXT("Facility Hub Portal Gem"));
	const FString PortalText = Portal.ToText().ToString();
	TestTrue(TEXT("the use text, verbatim"), PortalText.Contains(Gem.UseText));
	TestEqual(TEXT("its destination"), RowValue(Portal, TEXT("Destination")), FString(TEXT("Facility Hub")));
	TestEqual(TEXT("the uses: unlimited"), RowValue(Portal, TEXT("Uses remaining")), FString(TEXT("Unlimited")));
	TestTrue(TEXT("the use text comes before the requirements"),
		PortalText.Find(Gem.UseText) < PortalText.Find(TEXT("Requirements")));
	TestTrue(TEXT("the maker"), PortalText.Contains(TEXT("Created by Maker.")));
	// Retail's order: the use text, then the requirements, then the rest of the use lines, the maker last.
	TestTrue(TEXT("the requirements come before the uses"),
		PortalText.Find(TEXT("Requirements")) < PortalText.Find(TEXT("Uses remaining")));
	TestTrue(TEXT("the maker follows the uses"),
		PortalText.Find(TEXT("Uses remaining")) < PortalText.Find(TEXT("Created by Maker.")));
	const FAcUiRichTooltipLine* Restricted = FindRow(Portal, TEXT("Restricted to"));
	TestTrue(TEXT("one level: retail's words, and a level-80 character is outside it"),
		Restricted != nullptr && Restricted->Value.ToString() == TEXT("Level 20") && Restricted->Tone == EAcUiTone::Warning);
	TestTrue(TEXT("the restriction leads the requirements"),
		PortalText.Find(TEXT("Restricted to")) < PortalText.Find(TEXT("Use: Level 10")));
	TestTrue(TEXT("a use level the character meets"), PortalText.Contains(TEXT("Use: Level 10")));
	const FAcUiRichTooltipLine* SkillRow = Portal.Lines.FindByPredicate([](const FAcUiRichTooltipLine& Line)
	{
		return Line.Text.ToString() == TEXT("Use") && Line.Value.ToString() == TEXT("Heavy Weapons 400");
	});
	TestTrue(TEXT("a skill at a level, short of it"), SkillRow != nullptr && SkillRow->Tone == EAcUiTone::Warning);
	const FAcUiRichTooltipLine* Specialized = Portal.Lines.FindByPredicate([](const FAcUiRichTooltipLine& Line)
	{
		return Line.Value.ToString() == TEXT("Specialized Heavy Weapons");
	});
	TestTrue(TEXT("a specialized skill the character has only trained"), Specialized != nullptr && Specialized->Tone == EAcUiTone::Warning);
	Gem.MaxLevel = 30;
	TestEqual(TEXT("a range"), RowValue(Show(Gem, TEXT("Gem")), TEXT("Restricted to")), FString(TEXT("Levels 20 to 30")));
	Gem.Present &= ~AC_ITEM_USE_MAX_LEVEL;
	TestEqual(TEXT("a floor"), RowValue(Show(Gem, TEXT("Gem")), TEXT("Restricted to")), FString(TEXT("Level 20 or greater")));
	Gem.Present = (Gem.Present & ~AC_ITEM_USE_MIN_LEVEL) | AC_ITEM_USE_MAX_LEVEL;
	TestEqual(TEXT("a ceiling"), RowValue(Show(Gem, TEXT("Gem")), TEXT("Restricted to")), FString(TEXT("Level 30 or below")));

	// Consumables: what they do to a vital, restoring in the positive tone, depleting in the negative.
	FAcItemUse Draught;
	Draught.Present = AC_ITEM_USE_READ | AC_ITEM_USE_BOOST | AC_ITEM_USE_STRUCTURE;
	Draught.BoosterVital = 2;
	Draught.BoostValue = 50;
	Draught.Structure = 3;
	const FAcUiRichTooltipContent Potion = Show(Draught, TEXT("Health Draught"));
	const FAcUiRichTooltipLine* Restores = Potion.Lines.FindByPredicate([](const FAcUiRichTooltipLine& Line)
	{
		return Line.Text.ToString() == TEXT("Restores 50 Health when used.");
	});
	TestTrue(TEXT("restores health"), Restores != nullptr && Restores->Tone == EAcUiTone::Positive);
	TestEqual(TEXT("its uses"), RowValue(Potion, TEXT("Uses remaining")), FString(TEXT("3")));
	Draught.BoosterVital = 4;
	Draught.BoostValue = -20;
	TestTrue(TEXT("stamina is consumed, and a negative boost depletes"),
		Show(Draught, TEXT("Food")).ToText().ToString().Contains(TEXT("Depletes 20 Stamina when consumed.")));

	// A healing kit, a pack, a book.
	FAcItemUse Kit;
	Kit.Present = AC_ITEM_USE_READ | AC_ITEM_USE_HEALING_BONUS | AC_ITEM_USE_RESTORATION | AC_ITEM_USE_UNKNOWN_USES;
	Kit.BoostValue = 25;
	Kit.RestorationPercent = 120;
	const FAcUiRichTooltipContent Healing = Show(Kit, TEXT("Gifted Healing Kit"));
	TestEqual(TEXT("its skill bonus"), RowValue(Healing, TEXT("Healing skill bonus")), FString(TEXT("25")));
	TestEqual(TEXT("its restoration bonus"), RowValue(Healing, TEXT("Restoration bonus")), FString(TEXT("120%")));
	TestEqual(TEXT("uses unknown on a failed appraisal"), RowValue(Healing, TEXT("Uses remaining")), FString(TEXT("Unknown")));
	FAcItemUse Pack;
	Pack.Present = AC_ITEM_USE_READ | AC_ITEM_USE_CAPACITY | AC_ITEM_USE_PAGES;
	Pack.ItemsCapacity = 24;
	Pack.PagesUsed = 3;
	Pack.PagesMax = 10;
	const FAcUiRichTooltipContent Holds = Show(Pack, TEXT("Pack"));
	TestEqual(TEXT("items only"), RowValue(Holds, TEXT("Capacity")), FString(TEXT("24 items")));
	TestEqual(TEXT("pages"), RowValue(Holds, TEXT("Pages")), FString(TEXT("3 of 10 full")));
	Pack.ContainersCapacity = 7;
	TestEqual(TEXT("items and containers"), RowValue(Show(Pack, TEXT("Chest")), TEXT("Capacity")),
		FString(TEXT("24 items and 7 containers")));
	Pack.ItemsCapacity = 1;
	Pack.ContainersCapacity = 1;
	TestEqual(TEXT("one of each, singular"), RowValue(Show(Pack, TEXT("Chest")), TEXT("Capacity")),
		FString(TEXT("1 item and 1 container")));

	// Locks: retail's difficulty words from the lockpick chance; a lockpick's bonus without a lock.
	FAcItemUse Chest;
	Chest.Present = AC_ITEM_USE_READ | AC_ITEM_USE_LOCK | AC_ITEM_USE_LOCK_RESISTANCE | AC_ITEM_USE_LOCKPICK_CHANCE;
	Chest.Locked = 1;
	Chest.LockResistance = 150;
	Chest.LockpickChance = 60;
	const FString Locked = Show(Chest, TEXT("Chest")).ToText().ToString();
	TestTrue(TEXT("locked"), Locked.Contains(TEXT("Lock: Locked")));
	TestTrue(TEXT("how hard it looks"), Locked.Contains(TEXT("The lock looks challenging to pick (Resistance 150).")));
	Chest.Present &= ~(AC_ITEM_USE_LOCK_RESISTANCE | AC_ITEM_USE_LOCKPICK_CHANCE);
	TestTrue(TEXT("no resistance known"), Show(Chest, TEXT("Chest")).ToText().ToString().Contains(TEXT("You can't tell how hard the lock is to pick.")));
	Chest.Locked = 0;
	TestEqual(TEXT("unlocked"), RowValue(Show(Chest, TEXT("Chest")), TEXT("Lock")), FString(TEXT("Unlocked")));
	FAcItemUse Lockpick;
	Lockpick.Present = AC_ITEM_USE_READ | AC_ITEM_USE_LOCK_RESISTANCE;
	Lockpick.LockResistance = 10;
	TestEqual(TEXT("a lockpick's bonus"), RowValue(Show(Lockpick, TEXT("Lockpick")), TEXT("Lockpick skill bonus")), FString(TEXT("+10")));

	// A mana stone and a keyring.
	FAcItemUse Stone;
	Stone.Present = AC_ITEM_USE_READ | AC_ITEM_USE_STORED_MANA | AC_ITEM_USE_EFFICIENCY | AC_ITEM_USE_DESTROY_CHANCE | AC_ITEM_USE_KEYS;
	Stone.StoredMana = 5000;
	Stone.EfficiencyPercent = 50;
	Stone.DestroyPercent = 25;
	Stone.Keys = 2;
	const FAcUiRichTooltipContent Charged = Show(Stone, TEXT("Mana Stone"));
	TestEqual(TEXT("stored mana"), RowValue(Charged, TEXT("Stored mana")), FString(TEXT("5,000")));
	TestEqual(TEXT("efficiency"), RowValue(Charged, TEXT("Efficiency")), FString(TEXT("50%")));
	TestEqual(TEXT("chance of destruction"), RowValue(Charged, TEXT("Chance of destruction")), FString(TEXT("25%")));
	TestEqual(TEXT("keys"), RowValue(Charged, TEXT("Keys")), FString(TEXT("2")));

	// v163: a portal's restrictions after its destination, in retail's order (PK bars, recall, summon).
	FAcItemUse Gate;
	Gate.Present = AC_ITEM_USE_READ | AC_ITEM_USE_DESTINATION | AC_ITEM_USE_PORTAL;
	Gate.Destination = TEXT("Radiant Blood Gauntlet");
	Gate.PortalBitmask = AC_PORTAL_UNRESTRICTED | AC_PORTAL_NO_NPK | AC_PORTAL_NO_SUMMON | AC_PORTAL_NO_RECALL;
	const FString GateText = Show(Gate, TEXT("Radiant Blood Gauntlet")).ToText().ToString();
	const int32 NonPk = GateText.Find(TEXT("Non-Player Killers may not use this portal."));
	const int32 NoRecall = GateText.Find(TEXT("This portal cannot be recalled nor linked to."));
	const int32 NoSummon = GateText.Find(TEXT("This portal cannot be summoned."));
	TestTrue(TEXT("each restriction, after the destination, in retail's order"),
		GateText.Find(TEXT("Destination")) < NonPk && NonPk < NoRecall && NoRecall < NoSummon);
	Gate.PortalBitmask = AC_PORTAL_UNRESTRICTED;
	TestFalse(TEXT("an unrestricted portal says nothing more"),
		Show(Gate, TEXT("Portal")).ToText().ToString().Contains(TEXT("this portal")));
	Gate.PortalBitmask = 0u;
	TestTrue(TEXT("a closed portal"), Show(Gate, TEXT("Portal")).ToText().ToString().Contains(TEXT("No one may use this portal.")));

	// v163: how long an item has left as of its appraisal; past it, it disintegrates.
	FAcItemUse Timed;
	Timed.Present = AC_ITEM_USE_READ | AC_ITEM_USE_LIFESPAN;
	Timed.RemainingLifespan = 3 * 3600 + 120;
	TestEqual(TEXT("time left"), RowValue(Show(Timed, TEXT("Summoned Portal")), TEXT("Expires in")),
		AcItemTooltipText::Duration(static_cast<float>(Timed.RemainingLifespan)).ToString());
	Timed.RemainingLifespan = -5;
	TestTrue(TEXT("disintegrating"), Show(Timed, TEXT("Summoned Portal")).ToText().ToString().Contains(
		TEXT("This item is in the act of disintegrating.")));

	// An item whose record says nothing of use adds no lines.
	FAcItemUse Nothing;
	Nothing.Present = AC_ITEM_USE_READ;
	const FString Plain = Show(Nothing, TEXT("Frost Atlan Axe")).ToText().ToString();
	TestFalse(TEXT("no use lines"), Plain.Contains(TEXT("Uses remaining")) || Plain.Contains(TEXT("Restricted to")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
