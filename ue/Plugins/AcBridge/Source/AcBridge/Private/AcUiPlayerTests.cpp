#include "AcUiPlayer.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryTestAccess.h"
#include "AcUiModelTestAccess.h"
#include "AcUiPlayerTestProbe.h"
#include "Misc/AutomationTest.h"

// #10576: what a mod reads of the player and asks for (UAcUiModel::GetPlayer), over populated models with no bridge.

namespace AcUiPlayerTests
{
	using Access = FAcUiModelTestAccess;

	constexpr int64 StrengthSelf1 = 2;
	constexpr int64 StrengthSelf6 = 1328;
	constexpr int64 WeaknessOther1 = 3;
	constexpr int64 WandIid = 0x80000101;
	constexpr int64 OrbIid = 0x80000102;
	constexpr int64 PotionIid = 0x80000103;
	constexpr int32 HeldLocation = 1 << 24;

	inline FAcMagicSpellValue MakeSpell(int64 SpellId, const TCHAR* Name, bool bLearned, int32 Level, int32 Power)
	{
		FAcMagicSpellValue Spell;
		Spell.SpellId = SpellId;
		Spell.Name = Name;
		Spell.Description = TEXT("Increases the caster's Strength.");
		Spell.bLearned = bLearned;
		Spell.bHelpful = true;
		Spell.Bitfield = 0x08 | 0x04;
		Spell.Level = Level;
		Spell.School = 4;
		Spell.Category = 1;
		Spell.Power = Power;
		Spell.BaseMana = 10 * Level;
		Spell.DurationSeconds = 1800.0f;
		return Spell;
	}

	inline FAcMagicEffectValue MakeEffect(int64 EnchantmentId, int64 SpellId, int32 Power, float Remaining)
	{
		FAcMagicEffectValue Effect;
		Effect.RawEnchantmentId = EnchantmentId;
		Effect.SpellId = SpellId;
		Effect.SourceObjectId = 0x50000001;
		Effect.Name = FString::Printf(TEXT("Strength Self %d"), Power);
		Effect.Classification = EAcMagicEffectClassification::Beneficial;
		Effect.Lifetime = EAcMagicEffectLifetime::Timed;
		Effect.DurationSeconds = 1800.0f;
		Effect.RemainingSeconds = Remaining;
		Effect.Category = 1;
		Effect.PowerLevel = Power;
		return Effect;
	}

	/** The orb's own spell, on the player while the orb is worn. */
	inline FAcMagicEffectValue MakeSustained()
	{
		FAcMagicEffectValue Effect;
		Effect.RawEnchantmentId = 0x7000;
		Effect.SpellId = 0x7;
		Effect.SourceObjectId = OrbIid;
		Effect.Name = TEXT("Focus Self");
		Effect.Classification = EAcMagicEffectClassification::Beneficial;
		Effect.Lifetime = EAcMagicEffectLifetime::SourceSustained;
		Effect.Category = 7;
		Effect.PowerLevel = 50;
		return Effect;
	}

	inline TArray<FAcMagicSpellValue> Spells(bool bWeaknessLearned = false)
	{
		return {MakeSpell(StrengthSelf1, TEXT("Strength Self I"), true, 1, 1),
			MakeSpell(StrengthSelf6, TEXT("Strength Self VI"), true, 6, 300),
			MakeSpell(WeaknessOther1, TEXT("Weakness Other I"), bWeaknessLearned, 1, 1)};
	}

	inline FAcCharacterStatValue MakeStat(int32 Id, const TCHAR* Name, int32 Base, int32 Effective)
	{
		FAcCharacterStatValue Stat;
		Stat.Id = Id;
		Stat.Name = Name;
		Stat.BaseValue = Base;
		Stat.EffectiveValue = Effective;
		Stat.CurrentValue = Effective / 2;
		return Stat;
	}

	inline FAcCharacterSkillValue MakeSkill(int32 Id, const TCHAR* Name, EAcCharacterAdvancementClass Class, int32 Base,
		int32 Effective, bool bNeedsTraining = false)
	{
		FAcCharacterSkillValue Skill;
		Skill.Id = Id;
		Skill.Name = Name;
		Skill.AdvancementClass = Class;
		Skill.BaseValue = Base;
		Skill.EffectiveValue = Effective;
		Skill.bNeedsTraining = bNeedsTraining;
		return Skill;
	}

	inline void SetCharacter(UAcCharacterModel& Model, int32 LifeMagic)
	{
		using EClass = EAcCharacterAdvancementClass;
		Access::SetCharacter(Model, 20, 1000, 0, 0, {MakeStat(1, TEXT("Strength"), 100, 110)},
			{MakeStat(1, TEXT("Maximum Health"), 50, 60), MakeStat(5, TEXT("Maximum Mana"), 120, 140)},
			{MakeSkill(33, TEXT("Life Magic"), EClass::Trained, LifeMagic, LifeMagic + 20),
				MakeSkill(34, TEXT("War Magic"), EClass::Specialized, 200, 200),
				MakeSkill(31, TEXT("Creature Enchantment"), EClass::Untrained, 10, 10),
				MakeSkill(16, TEXT("Mana Conversion"), EClass::Untrained, 0, 0, /*bNeedsTraining=*/true)},
			{}, {});
	}

	inline TArray<FAcUiInventoryItem> Items(int32 Potions = 3)
	{
		using AcInventoryWidgetTests::MakeItem;
		using AcInventoryWidgetTests::PlayerIid;
		FAcUiInventoryItem Wand = MakeItem(WandIid, TEXT("Wand"), PlayerIid, 0);
		Wand.Wcid = 2366;
		Wand.ItemType = 0x8000;
		Wand.ValidWieldLocations = HeldLocation;
		FAcUiInventoryItem Orb = MakeItem(OrbIid, TEXT("Orb"), PlayerIid, 0);
		Orb.ItemType = 0x8000;
		Orb.ValidWieldLocations = HeldLocation;
		Orb.CurrentWieldLocation = HeldLocation;
		Orb.bWielded = true;
		FAcUiInventoryItem Potion = MakeItem(PotionIid, TEXT("Mana Potion"), PlayerIid, 1, Potions);
		Potion.ItemType = 0x80;
		return {Wand, Orb, Potion};
	}

	/** A Blueprint's handler on each of the player's change events. */
	struct FEars
	{
		UAcUiPlayerTestProbe* Effects = NewObject<UAcUiPlayerTestProbe>();
		UAcUiPlayerTestProbe* Spells = NewObject<UAcUiPlayerTestProbe>();
		UAcUiPlayerTestProbe* Stats = NewObject<UAcUiPlayerTestProbe>();
		UAcUiPlayerTestProbe* Items = NewObject<UAcUiPlayerTestProbe>();
		UAcUiPlayerTestProbe* Activity = NewObject<UAcUiPlayerTestProbe>();
		UAcUiPlayerTestProbe* Casts = NewObject<UAcUiPlayerTestProbe>();

		explicit FEars(UAcUiPlayer& Player)
		{
			Player.OnEffectsChanged.AddDynamic(Effects, &UAcUiPlayerTestProbe::Hear);
			Player.OnKnownSpellsChanged.AddDynamic(Spells, &UAcUiPlayerTestProbe::Hear);
			Player.OnStatsChanged.AddDynamic(Stats, &UAcUiPlayerTestProbe::Hear);
			Player.OnItemsChanged.AddDynamic(Items, &UAcUiPlayerTestProbe::Hear);
			Player.OnActivityChanged.AddDynamic(Activity, &UAcUiPlayerTestProbe::Hear);
			Player.OnCastEnded.AddDynamic(Casts, &UAcUiPlayerTestProbe::HearCast);
		}
	};

	/** The player over a fresh set of models; its inventory's requests go to Sent. */
	struct FFixture
	{
		UAcMagicModel* Magic = Access::MakeMagicDomain()->GetModel();
		UAcCharacterModel* Character = Access::MakeCharacterDomain()->GetModel();
		UAcInventoryDomain* InventoryDomain = NewObject<UAcInventoryDomain>();
		UAcUiInventoryModel* Inventory = &FAcInventoryDomainTestAccess::EnsureModel(*InventoryDomain);
		UAcUiPlayer* Player = Access::MakeUiPlayer(Magic, Character, Inventory);
		TArray<FAcInventoryOperationRequest> Sent;

		FFixture() { FAcInventoryDomainTestAccess::ConnectSink(*InventoryDomain, Sent); }
		~FFixture() { FAcInventoryDomainTestAccess::Disconnect(*InventoryDomain); }

		void Frame(bool bInWorld = true) { Access::TickUiPlayer(*Player, bInWorld); }

		TArray<FAcUiEffect> Effects() const
		{
			TArray<FAcUiEffect> Out;
			Player->GetActiveEffects(Out);
			return Out;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPlayerUnloadedTest, "Mattekar.UI.Player.NotLoadedIsNotNone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPlayerUnloadedTest::RunTest(const FString&)
{
	using namespace AcUiPlayerTests;
	FFixture Fixture;
	FEars Ears(*Fixture.Player);
	UAcUiPlayer& Player = *Fixture.Player;
	TArray<FAcUiEffect> Effects;
	TArray<FAcUiSpell> Known;
	TArray<FAcUiStat> Stats;
	TArray<FAcUiSkill> Skills;
	TArray<FAcUiItem> Owned;
	FAcUiPlayerActivity Activity;
	const auto NothingLoaded = [&](const TCHAR* What)
	{
		TestFalse(FString::Printf(TEXT("%s: no effects"), What), Player.GetActiveEffects(Effects));
		TestFalse(FString::Printf(TEXT("%s: no spells"), What), Player.GetKnownSpells(Known));
		TestFalse(FString::Printf(TEXT("%s: no attributes"), What), Player.GetAttributes(Stats));
		TestFalse(FString::Printf(TEXT("%s: no vitals"), What), Player.GetMaximumVitals(Stats));
		TestFalse(FString::Printf(TEXT("%s: no skills"), What), Player.GetSkills(Skills));
		TestFalse(FString::Printf(TEXT("%s: no items"), What), Player.GetItems(Owned));
		TestFalse(FString::Printf(TEXT("%s: no activity"), What), Player.GetActivity(Activity));
	};
	NothingLoaded(TEXT("before the world"));
	Fixture.Frame();
	NothingLoaded(TEXT("in the world before any snapshot"));
	TestEqual(TEXT("and nothing is said to have changed"), Ears.Effects->Take() + Ears.Spells->Take() + Ears.Stats->Take() +
		Ears.Items->Take(), 0);

	Access::SetMagicAged(*Fixture.Magic, {}, {}, 0.0, /*bEffectsAvailable=*/false);
	Fixture.Frame();
	TestTrue(TEXT("the spells can be loaded before the effects"), Player.GetKnownSpells(Known));
	TestFalse(TEXT("whose list is then still unknown, not empty"), Player.GetActiveEffects(Effects));
	TestEqual(TEXT("the spells' load is told"), Ears.Spells->Take(), 1);
	TestEqual(TEXT("the effects' is not yet"), Ears.Effects->Take(), 0);

	Access::SetMagic(*Fixture.Magic, {}, {});
	Access::SetCharacter(*Fixture.Character, 1, 0, 0, 0, {}, {}, {}, {}, {});
	AcInventoryWidgetTests::Publish(*Fixture.Inventory, {});
	Fixture.Frame();
	TestTrue(TEXT("no buffs is a loaded, empty list"), Player.GetActiveEffects(Effects) && Effects.IsEmpty());
	TestTrue(TEXT("no spells too"), Player.GetKnownSpells(Known) && Known.IsEmpty());
	TestTrue(TEXT("no skills too"), Player.GetSkills(Skills) && Skills.IsEmpty());
	TestTrue(TEXT("no items too"), Player.GetItems(Owned) && Owned.IsEmpty());
	TestEqual(TEXT("the effects' load is told"), Ears.Effects->Take(), 1);
	TestEqual(TEXT("the stats' load is told"), Ears.Stats->Take(), 1);
	TestEqual(TEXT("the items' load is told"), Ears.Items->Take(), 1);
	TestEqual(TEXT("no spells again is no change"), Ears.Spells->Take(), 0);
	Fixture.Frame();
	TestEqual(TEXT("a quiet frame tells nothing"), Ears.Effects->Take() + Ears.Stats->Take() + Ears.Items->Take(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPlayerEffectsTest, "Mattekar.UI.Player.EffectsAndTimeLeft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPlayerEffectsTest::RunTest(const FString&)
{
	using namespace AcUiPlayerTests;
	FFixture Fixture;
	FEars Ears(*Fixture.Player);
	const auto Publish = [&Fixture](TArray<FAcMagicEffectValue> Effects, double AgeSeconds = 0.0)
	{
		Access::SetMagicAged(*Fixture.Magic, Spells(), MoveTemp(Effects), AgeSeconds);
		Fixture.Frame();
	};
	const auto Find = [](const TArray<FAcUiEffect>& Effects, int64 EffectId)
	{
		const FAcUiEffect* Found = Effects.FindByPredicate([EffectId](const FAcUiEffect& Effect) { return Effect.EffectId == EffectId; });
		return Found ? *Found : FAcUiEffect{};
	};

	// Two layers of one line: the weaker cast later is listed beside the stronger one in force.
	Publish({MakeEffect(0x20530, StrengthSelf6, 300, 1000.0f), MakeEffect(0x10002, StrengthSelf1, 1, 1700.0f),
		MakeSustained()});
	TArray<FAcUiEffect> Effects = Fixture.Effects();
	TestEqual(TEXT("every layer is an entry"), Effects.Num(), 3);
	TestEqual(TEXT("the load is told"), Ears.Effects->Take(), 1);
	const FAcUiEffect Strong = Find(Effects, 0x20530);
	const FAcUiEffect Weak = Find(Effects, 0x10002);
	TestTrue(TEXT("both layers share the category"), Strong.Category == 1 && Weak.Category == 1);
	TestTrue(TEXT("the higher power is the one in force"), Strong.Power == 300 && Weak.Power == 1);
	TestTrue(TEXT("a timed effect says so, with its duration"), Strong.bTimed && !Strong.bSustained &&
		Strong.DurationSeconds == 1800.0f);
	TestTrue(TEXT("its time left is as of the call"), Strong.RemainingSeconds > 998.0f && Strong.RemainingSeconds <= 1000.0f);
	TestTrue(TEXT("it is helpful"), Strong.bHelpful && !Strong.bHarmful);
	TestEqual(TEXT("its spell"), Strong.SpellId, StrengthSelf6);
	const FAcUiEffect Sustained = Find(Effects, 0x7000);
	TestTrue(TEXT("a worn item's spell lasts while the item is worn"), Sustained.bSustained && !Sustained.bTimed &&
		Sustained.RemainingSeconds == 0.0f && Sustained.SourceIid == OrbIid);

	// The same countdowns again (the server's next snapshot), and the countdown basis moving on its own.
	Publish({MakeEffect(0x20530, StrengthSelf6, 300, 1000.0f), MakeEffect(0x10002, StrengthSelf1, 1, 1700.0f),
		MakeSustained()});
	TestEqual(TEXT("a countdown running down is no change"), Ears.Effects->Take(), 0);
	Access::RebaseMagicCountdowns(*Fixture.Magic, 1.0);
	Fixture.Frame();
	TestEqual(TEXT("nor is its basis moving"), Ears.Effects->Take(), 0);
	const FAcUiEffect Rebased = Find(Fixture.Effects(), 0x20530);
	TestTrue(TEXT("but the time left follows it"), Rebased.RemainingSeconds > 997.0f && Rebased.RemainingSeconds <= 999.0f);

	Publish({MakeEffect(0x20530, StrengthSelf6, 300, 1800.0f), MakeEffect(0x10002, StrengthSelf1, 1, 1700.0f),
		MakeSustained()});
	TestEqual(TEXT("a renewal is a change"), Ears.Effects->Take(), 1);
	TestTrue(TEXT("with the new time left"), Find(Fixture.Effects(), 0x20530).RemainingSeconds > 1798.0f);

	// One ran out before the server took it off: still listed, with no time left.
	Publish({MakeEffect(0x20530, StrengthSelf6, 300, 1800.0f), MakeEffect(0x10002, StrengthSelf1, 1, 3.0f)}, 5.0);
	Effects = Fixture.Effects();
	TestEqual(TEXT("the item's spell went with the item"), Effects.Num(), 2);
	TestEqual(TEXT("which is told"), Ears.Effects->Take(), 1);
	TestEqual(TEXT("an expired effect has no time left, never less"), Find(Effects, 0x10002).RemainingSeconds, 0.0f);
	Publish({MakeEffect(0x20530, StrengthSelf6, 300, 1795.0f)}, 0.0);
	TestEqual(TEXT("the server taking it off is told"), Ears.Effects->Take(), 1);
	TestEqual(TEXT("and it is gone"), Fixture.Effects().Num(), 1);

	Fixture.Frame(/*bInWorld=*/false);
	TArray<FAcUiEffect> Out;
	TestFalse(TEXT("out of the world the effects are not known"), Fixture.Player->GetActiveEffects(Out));
	TestEqual(TEXT("which is told once"), Ears.Effects->Take(), 1);
	Fixture.Frame(/*bInWorld=*/false);
	TestEqual(TEXT("not again on the next frame"), Ears.Effects->Take(), 0);
	Fixture.Frame();
	TestTrue(TEXT("back in the world they load again"), Fixture.Player->GetActiveEffects(Out) && Out.Num() == 1);
	TestEqual(TEXT("which is told"), Ears.Effects->Take(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPlayerSpellsStatsTest, "Mattekar.UI.Player.SpellsAndStats",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPlayerSpellsStatsTest::RunTest(const FString&)
{
	using namespace AcUiPlayerTests;
	FFixture Fixture;
	FEars Ears(*Fixture.Player);
	UAcUiPlayer& Player = *Fixture.Player;
	Access::SetMagic(*Fixture.Magic, Spells());
	SetCharacter(*Fixture.Character, 150);
	Fixture.Frame();

	TArray<FAcUiSpell> Known;
	TestTrue(TEXT("the learned spells are known"), Player.GetKnownSpells(Known));
	TestEqual(TEXT("only the learned ones"), Known.Num(), 2);
	FAcUiSpell Spell;
	TestTrue(TEXT("a learned spell is found"), Player.FindSpell(StrengthSelf6, Spell));
	TestTrue(TEXT("with what a caster picks by"), Spell.bKnown && Spell.bHelpful && Spell.bSelfTargeted &&
		Spell.Level == 6 && Spell.School == 4 && Spell.Category == 1 && Spell.Power == 300 && Spell.BaseMana == 60 &&
		Spell.DurationSeconds == 1800.0f && Spell.Name == TEXT("Strength Self VI"));
	TestTrue(TEXT("one not learned is found too"), Player.FindSpell(WeaknessOther1, Spell) && !Spell.bKnown);
	TestFalse(TEXT("one the client does not know is not"), Player.FindSpell(999999, Spell));
	TestEqual(TEXT("and comes back empty"), Spell.SpellId, int64(0));
	Ears.Spells->Take();
	Access::SetMagic(*Fixture.Magic, Spells());
	Fixture.Frame();
	TestEqual(TEXT("the same spells again are no change"), Ears.Spells->Take(), 0);
	Access::SetMagic(*Fixture.Magic, Spells(/*bWeaknessLearned=*/true));
	Fixture.Frame();
	TestEqual(TEXT("a spell learned is"), Ears.Spells->Take(), 1);
	TestTrue(TEXT("and listed"), Player.GetKnownSpells(Known) && Known.Num() == 3);

	TArray<FAcUiStat> Attributes;
	TArray<FAcUiStat> Vitals;
	TArray<FAcUiSkill> Skills;
	TestTrue(TEXT("the attributes are known"), Player.GetAttributes(Attributes) && Attributes.Num() == 1);
	TestTrue(TEXT("base and with buffs"), Attributes.Num() == 1 && Attributes[0].Id == 1 && Attributes[0].BaseValue == 100 &&
		Attributes[0].EffectiveValue == 110);
	TestTrue(TEXT("the vitals' maximums"), Player.GetMaximumVitals(Vitals) && Vitals.Num() == 2 && Vitals[1].Id == 5 &&
		Vitals[1].EffectiveValue == 140);
	TestTrue(TEXT("the skills"), Player.GetSkills(Skills) && Skills.Num() == 4);
	const auto Training = [&Skills](int32 Id)
	{
		const FAcUiSkill* Skill = Skills.FindByPredicate([Id](const FAcUiSkill& Entry) { return Entry.Id == Id; });
		return Skill ? Skill->Training : EAcUiSkillTraining::Unusable;
	};
	TestTrue(TEXT("with their training"), Training(33) == EAcUiSkillTraining::Trained &&
		Training(34) == EAcUiSkillTraining::Specialized && Training(31) == EAcUiSkillTraining::Untrained &&
		Training(16) == EAcUiSkillTraining::Unusable);
	TestTrue(TEXT("and levels"), Skills.Num() == 4 && Skills[0].BaseValue == 150 && Skills[0].EffectiveValue == 170);
	Ears.Stats->Take();
	SetCharacter(*Fixture.Character, 150);
	Fixture.Frame();
	TestEqual(TEXT("the same character again is no change"), Ears.Stats->Take(), 0);
	SetCharacter(*Fixture.Character, 151);
	Fixture.Frame();
	TestEqual(TEXT("a skill raised is"), Ears.Stats->Take(), 1);
	Fixture.Frame(/*bInWorld=*/false);
	TestFalse(TEXT("out of the world the skills are not known"), Player.GetSkills(Skills));
	TestFalse(TEXT("nor the spells"), Player.GetKnownSpells(Known) || Player.FindSpell(StrengthSelf1, Spell));
	TestEqual(TEXT("which is told"), Ears.Stats->Take() + Ears.Spells->Take(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPlayerItemsTest, "Mattekar.UI.Player.ItemsAndRequests",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPlayerItemsTest::RunTest(const FString&)
{
	using namespace AcUiPlayerTests;
	FFixture Fixture;
	FEars Ears(*Fixture.Player);
	UAcUiPlayer& Player = *Fixture.Player;
	AcInventoryWidgetTests::Publish(*Fixture.Inventory, Items());
	TestFalse(TEXT("nothing is asked for before the world"), Player.EquipItem(WandIid));
	Fixture.Frame();

	TArray<FAcUiItem> Owned;
	TestTrue(TEXT("the items are known"), Player.GetItems(Owned) && Owned.Num() == 3);
	TestEqual(TEXT("which is told"), Ears.Items->Take(), 1);
	FAcUiItem Wand;
	TestTrue(TEXT("the wand is found"), Player.FindItem(WandIid, Wand));
	TestTrue(TEXT("a caster, not worn, wielded in the hand"), Wand.ItemType == 0x8000 && !Wand.bEquipped &&
		Wand.EquippedLocation == 0 && Wand.EquipLocations == HeldLocation && Wand.Wcid == 2366 &&
		Wand.ContainerIid == AcInventoryWidgetTests::PlayerIid);
	FAcUiItem Orb;
	TestTrue(TEXT("the orb is worn"), Player.FindItem(OrbIid, Orb) && Orb.bEquipped && Orb.EquippedLocation == HeldLocation);
	FAcUiItem Unknown;
	TestFalse(TEXT("an item the player does not own is not found"), Player.FindItem(0x8000FFFF, Unknown));
	TestEqual(TEXT("and comes back empty"), Unknown.Iid, int64(0));

	TestFalse(TEXT("one not owned is not equipped"), Player.EquipItem(0x8000FFFF));
	TestFalse(TEXT("nor used"), Player.UseItem(0x8000FFFF));
	TestFalse(TEXT("one already worn is not equipped again"), Player.EquipItem(OrbIid));
	TestFalse(TEXT("one not worn is not taken off"), Player.UnequipItem(WandIid));
	TestEqual(TEXT("none of these is sent"), Fixture.Sent.Num(), 0);
	TestTrue(TEXT("the wand is asked for"), Player.EquipItem(WandIid));
	TestTrue(TEXT("as our window asks"), Fixture.Sent.Num() == 1 &&
		Fixture.Sent[0].Action == AC_INVENTORY_ACTION_EQUIP_AUTOMATIC && Fixture.Sent[0].SourceIid == WandIid);
	TestFalse(TEXT("nothing else while it is pending"), Player.UnequipItem(OrbIid) || Player.UseItem(PotionIid));
	TestEqual(TEXT("so nothing else is sent"), Fixture.Sent.Num(), 1);

	FFixture Other;
	AcInventoryWidgetTests::Publish(*Other.Inventory, Items());
	Other.Frame();
	TestTrue(TEXT("a worn item is taken off"), Other.Player->UnequipItem(OrbIid));
	TestTrue(TEXT("by the stow request"), Other.Sent.Num() == 1 && Other.Sent[0].Action == AC_INVENTORY_ACTION_STOW);
	FFixture Third;
	AcInventoryWidgetTests::Publish(*Third.Inventory, Items());
	Third.Frame();
	TestTrue(TEXT("a potion is used"), Third.Player->UseItem(PotionIid));
	TestTrue(TEXT("by the use request"), Third.Sent.Num() == 1 && Third.Sent[0].Action == AC_INVENTORY_ACTION_USE);

	AcInventoryWidgetTests::Publish(*Fixture.Inventory, Items());
	Fixture.Frame();
	TestEqual(TEXT("the same items again are no change"), Ears.Items->Take(), 0);
	AcInventoryWidgetTests::Publish(*Fixture.Inventory, Items(/*Potions=*/2));
	Fixture.Frame();
	TestEqual(TEXT("one potion fewer is"), Ears.Items->Take(), 1);
	TestTrue(TEXT("and shows"), Player.FindItem(PotionIid, Unknown) && Unknown.StackSize == 2);

	Fixture.Frame(/*bInWorld=*/false);
	TestFalse(TEXT("out of the world the items are not known"), Player.GetItems(Owned));
	TestEqual(TEXT("which is told"), Ears.Items->Take(), 1);
	FFixture Left;
	AcInventoryWidgetTests::Publish(*Left.Inventory, Items());
	Left.Frame();
	Left.Frame(/*bInWorld=*/false);
	TestFalse(TEXT("once out of the world nothing is asked for"), Left.Player->EquipItem(WandIid) ||
		Left.Player->UnequipItem(OrbIid) || Left.Player->UseItem(PotionIid));
	TestEqual(TEXT("so nothing is sent"), Left.Sent.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPlayerCastsTest, "Mattekar.UI.Player.ActivityAndCastEnds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPlayerCastsTest::RunTest(const FString&)
{
	using namespace AcUiPlayerTests;
	FFixture Fixture;
	FEars Ears(*Fixture.Player);
	UAcUiPlayer& Player = *Fixture.Player;
	Fixture.Frame();
	const auto Result = [](uint32 Sequence, uint32 SpellId, EAcNativeCastEnd End, const TCHAR* Reason = TEXT(""))
	{
		return FAcNativeCastResult{Sequence, SpellId, End, Reason};
	};
	FAcUiPlayerActivity Idle;
	Idle.CombatMode = EAcUiCombatMode::Magic;
	Idle.bCastingKnown = true;
	FAcNativeCastSnapshot Casts;
	Casts.LastSequence = 3;
	Casts.Results = {Result(3, StrengthSelf1, EAcNativeCastEnd::Succeeded)};

	Access::ApplyUiPlayerActivity(Player, Idle, &Casts);
	TestEqual(TEXT("the first activity is told"), Ears.Activity->Take(), 1);
	TestEqual(TEXT("casts that ended before the first look are not"), Ears.Casts->Casts.Num(), 0);
	Access::ApplyUiPlayerActivity(Player, Idle, &Casts);
	TestEqual(TEXT("the same activity again is not"), Ears.Activity->Take(), 0);

	FAcUiPlayerActivity Casting = Idle;
	Casting.bCasting = true;
	Casting.CastingSpellId = StrengthSelf6;
	Access::ApplyUiPlayerActivity(Player, Casting, &Casts);
	TestEqual(TEXT("a cast under way is told"), Ears.Activity->Take(), 1);

	Casts.LastSequence = 7;
	Casts.Results.Append({Result(4, StrengthSelf6, EAcNativeCastEnd::Succeeded),
		Result(5, StrengthSelf6, EAcNativeCastEnd::Fizzled),
		Result(6, StrengthSelf6, EAcNativeCastEnd::Refused, TEXT("You're too busy!")),
		Result(7, StrengthSelf1, EAcNativeCastEnd::Unanswered)});
	Access::ApplyUiPlayerActivity(Player, Idle, &Casts);
	TestEqual(TEXT("its end changes the activity"), Ears.Activity->Take(), 1);
	const TArray<FAcUiCastResult>& Heard = Ears.Casts->Casts;
	if (TestEqual(TEXT("each new end is told once, in order"), Heard.Num(), 4))
	{
		TestTrue(TEXT("a success"), Heard[0].SpellId == StrengthSelf6 && Heard[0].Outcome == EAcUiCastOutcome::Succeeded);
		TestTrue(TEXT("a fizzle"), Heard[1].Outcome == EAcUiCastOutcome::Fizzled);
		TestTrue(TEXT("a refusal, with its words"), Heard[2].Outcome == EAcUiCastOutcome::Refused &&
			Heard[2].Message == TEXT("You're too busy!"));
		TestTrue(TEXT("and one the server never answered"), Heard[3].SpellId == StrengthSelf1 &&
			Heard[3].Outcome == EAcUiCastOutcome::Unknown);
	}
	Access::ApplyUiPlayerActivity(Player, Idle, &Casts);
	TestEqual(TEXT("none is told twice"), Heard.Num(), 4);

	FAcUiPlayerActivity Retail;
	Retail.CombatMode = EAcUiCombatMode::Peace;
	Access::ApplyUiPlayerActivity(Player, Retail, nullptr);
	TestEqual(TEXT("a client that tells no casts tells no ends"), Heard.Num(), 4);
	TestEqual(TEXT("its activity is told"), Ears.Activity->Take(), 1);

	Fixture.Frame(/*bInWorld=*/false);
	TestEqual(TEXT("leaving the world is told"), Ears.Activity->Take(), 1);
	FAcUiPlayerActivity Out;
	TestFalse(TEXT("and there is no activity"), Player.GetActivity(Out));
	TestTrue(TEXT("nor any request"), !Player.RequestCombatMode(EAcUiCombatMode::Magic));
	return true;
}

#endif
