#include "AcBridgeReader.h"
#include "AcEffectEstimates.h"
#include "AcNameplateRoster.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// #2345 S2: estimated effects from what is seen -- the script's family and level, players' debuffs only, the
// ambiguous effect, the observed stacking and dispel rules, the own cast's pairing with its script, the v134 ring copy.

namespace AcEffectEstimatesObservedTests
{
	using namespace AcEffectEstimates;

	static constexpr uint32 VulnI = 2001u;
	static constexpr uint32 VulnV = 2002u;
	static constexpr uint32 VulnVi = 2003u;
	static constexpr uint32 VulnVii = 2004u;
	static constexpr uint32 VulnViii = 2005u;
	static constexpr uint32 Imperil = 2006u;
	static constexpr uint32 Bludgeon = 2007u;
	static constexpr uint32 StrengthOther = 2008u;
	static constexpr uint32 WeaknessOther = 2009u;
	static constexpr uint32 StrengthSelf = 2010u;
	static constexpr uint32 Nullify = 2011u;
	static constexpr uint32 ArmorOther = 2012u;
	static constexpr uint32 BloodLoather = 2013u;

	/**
	 * Fire Vulnerability I, V and VI-VIII (Life, speed by level), Imperil and Bludgeoning Vulnerability sharing one
	 * effect, Strength Other (helpful) and Weakness Other (harmful) sharing another, a self-only Strength, a helpful-only
	 * effect (Armor Other), a dispel, and an item spell (Blood Loather, #2661).
	 */
	static const TCHAR* FixtureJson = TEXT(R"json({
		"schema": "mattekar.datpipe.spell-effects.v1",
		"spells": [
			{"id": 2001, "name": "Fire Vulnerability Other I", "category": 40, "power": 1, "duration": 300.0,
				"target_effect": 44, "bitfield": 1, "icon": 1, "speed": 0.05, "school": 2},
			{"id": 2002, "name": "Fire Vulnerability Other V", "category": 40, "power": 250, "duration": 900.0,
				"target_effect": 44, "bitfield": 1, "icon": 1, "speed": 0.6, "school": 2},
			{"id": 2003, "name": "Fire Vulnerability Other VI", "category": 40, "power": 300, "duration": 1200.0,
				"target_effect": 44, "bitfield": 1, "icon": 1, "speed": 1.0, "school": 2},
			{"id": 2004, "name": "Fire Vulnerability Other VII", "category": 40, "power": 350, "duration": 1500.0,
				"target_effect": 44, "bitfield": 1, "icon": 1, "speed": 1.0, "school": 2},
			{"id": 2005, "name": "Incantation of Fire Vulnerability Other", "category": 40, "power": 400, "duration": 1800.0,
				"target_effect": 44, "bitfield": 1, "icon": 1, "speed": 1.0, "school": 2},
			{"id": 2006, "name": "Imperil Other I", "category": 41, "power": 1, "duration": 60.0,
				"target_effect": 56, "bitfield": 1, "icon": 2, "speed": 0.05, "school": 2},
			{"id": 2007, "name": "Bludgeoning Vulnerability Other I", "category": 42, "power": 1, "duration": 45.0,
				"target_effect": 56, "bitfield": 1, "icon": 3, "speed": 0.05, "school": 2},
			{"id": 2008, "name": "Strength Other I", "category": 1, "power": 1, "duration": 1800.0,
				"target_effect": 6, "bitfield": 5, "icon": 4, "speed": 0.05, "school": 4},
			{"id": 2009, "name": "Weakness Other I", "category": 2, "power": 1, "duration": 120.0,
				"target_effect": 6, "bitfield": 1, "icon": 5, "speed": 0.05, "school": 4},
			{"id": 2010, "name": "Strength Self I", "category": 1, "power": 1, "duration": 1800.0,
				"target_effect": 6, "bitfield": 12, "icon": 4, "speed": 0.05, "school": 4},
			{"id": 2011, "name": "Nullify Life Magic Other", "category": 0, "power": 400, "duration": -1.0,
				"target_effect": 146, "bitfield": 1, "icon": 6, "speed": 1.0, "school": 2},
			{"id": 2012, "name": "Armor Other I", "category": 3, "power": 1, "duration": 1800.0,
				"target_effect": 7, "bitfield": 5, "icon": 7, "speed": 0.05, "school": 2},
			{"id": 2013, "name": "Blood Loather I", "category": 155, "power": 25, "duration": 60.0,
				"target_effect": 58, "bitfield": 17, "icon": 8, "speed": 0.05, "school": 3}
		]
	})json");

	static FSpellTable Fixture(FAutomationTestBase& Test)
	{
		FSpellTable Table;
		FString Error;
		Test.TestTrue(TEXT("the fixture loads"), Table.LoadFromJson(FixtureJson, Error));
		return Table;
	}

	static FParsedLine Parse(const FSpellTable& Table, const TCHAR* Line)
	{
		return ParseLine(Line, [&Table](const FString& Name) { return Table.FindByName(Name) != nullptr; });
	}

	static const FEstimate* Find(const TArray<FEstimate>& Sorted, uint32 SpellId)
	{
		return Sorted.FindByPredicate([SpellId](const FEstimate& Estimate) { return Estimate.SpellId == SpellId; });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectEstimatesObservedMappingTest,
	"Mattekar.UI.Nameplates.Estimates.ObservedMapping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** A script maps to its family and level; VI-VIII collapse to the shortest; players see harmful spells only. */
bool FAcEffectEstimatesObservedMappingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectEstimatesObservedTests;
	const FSpellTable Table = Fixture(*this);

	// The speeds S0 read live, one level each; VI-VIII all 1.0; anything else no level.
	const float Speeds[] = {0.05f, 0.2f, 0.4f, 0.5f, 0.6f, 1.0f};
	for (int32 Index = 0; Index < 6; ++Index)
	{
		TestEqual(FString::Printf(TEXT("speed %.2f"), Speeds[Index]), LevelFromSpeed(Speeds[Index]), Index + 1);
	}
	TestEqual(TEXT("an odd speed: no level"), LevelFromSpeed(0.75f), 0);

	const FObservation One = ResolveObserved(Table, 44u, 0.05f, false);
	TestEqual(TEXT("Fire Vulnerability at 0.05: its level I"), One.SpellId, VulnI);
	TestEqual(TEXT("level I"), One.Level, 1);
	TestEqual(TEXT("one family: certain"), One.OtherFamilies, 0);
	TestEqual(TEXT("one family: its category's key, as an own cast's"), One.Key, uint64{40});
	TestEqual(TEXT("level V"), ResolveObserved(Table, 44u, 0.6f, false).SpellId, VulnV);
	const FObservation High = ResolveObserved(Table, 44u, 1.0f, false);
	TestEqual(TEXT(">= VI: the shortest of VI-VIII"), High.SpellId, VulnVi);
	TestEqual(TEXT(">= VI"), High.Level, SixOrHigherLevel);
	TestFalse(TEXT("a fizzle (81) is no spell's effect"), ResolveObserved(Table, 81u, 0.5f, false).IsValid());
	TestFalse(TEXT("a dispel is untimed: no estimate"), ResolveObserved(Table, 146u, 1.0f, false).IsValid());
	const TArray<uint32>* Strengths = Table.FindByTargetEffect(6u);
	TestTrue(TEXT("a self-only spell is never seen on another"), Strengths && !Strengths->Contains(StrengthSelf));

	// Players: debuffs only. Weakness and Strength share an effect: on a player it may be another's Strength, so it is
	// no guess (#2345 S3); an effect only debuffs play still shows.
	TestFalse(TEXT("on a player: a script a buff also plays is no guess"), ResolveObserved(Table, 6u, 0.05f, true).IsValid());
	const FObservation OnPlayer = ResolveObserved(Table, 44u, 0.05f, true);
	TestEqual(TEXT("on a player: a debuff's own effect"), OnPlayer.SpellId, VulnI);
	TestEqual(TEXT("on a player: certain"), OnPlayer.OtherFamilies, 0);
	TestFalse(TEXT("a buff on a player shows nothing"), ResolveObserved(Table, 7u, 0.05f, true).IsValid());
	TestEqual(TEXT("the same buff on a creature shows"), ResolveObserved(Table, 7u, 0.05f, false).SpellId, ArmorOther);

	// Several families on one effect: the shortest of them, keyed by the effect, the others counted.
	const FObservation Shared = ResolveObserved(Table, 56u, 0.05f, false);
	TestEqual(TEXT("ambiguous: the shortest candidate"), Shared.SpellId, Bludgeon);
	TestEqual(TEXT("ambiguous: one other line"), Shared.OtherFamilies, 1);
	TestEqual(TEXT("ambiguous: the effect's key"), Shared.Key, (uint64{2} << 32) | 56u);
	const FObservation Mixed = ResolveObserved(Table, 6u, 0.05f, false);
	TestEqual(TEXT("on a creature both lines count; the shorter shows"), Mixed.SpellId, WeaknessOther);
	TestEqual(TEXT("on a creature: one other line"), Mixed.OtherFamilies, 1);

	// An export without speeds cannot rule a level out: every level is a candidate, the shortest shows.
	FSpellTable Old;
	FSpell Low;
	Low.SpellId = 1u;
	Low.Name = TEXT("Fire Vulnerability Other I");
	Low.Category = 40u;
	Low.DurationSeconds = 300.0;
	Low.TargetEffect = 44u;
	Low.Bitfield = 1u;
	FSpell Higher = Low;
	Higher.SpellId = 2u;
	Higher.Name = TEXT("Fire Vulnerability Other VI");
	Higher.DurationSeconds = 1200.0;
	Old.Add(Low);
	Old.Add(Higher);
	TestEqual(TEXT("no speeds: the shortest of every level"), ResolveObserved(Old, 44u, 1.0f, false).SpellId, 1u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectEstimatesObservedBookTest,
	"Mattekar.UI.Nameplates.Estimates.ObservedStackingAndDispel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** Observed estimates stack as the server does seen from outside; an own one stays exact; dispel scripts clear a school. */
bool FAcEffectEstimatesObservedBookTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectEstimatesObservedTests;
	const FSpellTable Table = Fixture(*this);
	constexpr uint32 Drudge = 0x80000206u;
	FBook Book;
	Book.ApplyObserved(Drudge, ResolveObserved(Table, 44u, 0.05f, false), Table, 0.0);
	const TArray<FEstimate> First = Book.GetSorted(Drudge);
	const FEstimate* Seen = Find(First, VulnI);
	if (!TestNotNull(TEXT("an observed level I"), Seen))
	{
		return false;
	}
	TestTrue(TEXT("observed"), Seen->Source == ESource::Observed);
	TestEqual(TEXT("its DAT duration"), Seen->ExpirySeconds, 300.0);
	Book.ApplyObserved(Drudge, ResolveObserved(Table, 44u, 1.0f, false), Table, 10.0);
	TestNotNull(TEXT("a stronger one replaces it"), Find(Book.GetSorted(Drudge), VulnVi));
	TestEqual(TEXT("one per family"), Book.GetSorted(Drudge).Num(), 1);
	Book.ApplyObserved(Drudge, ResolveObserved(Table, 44u, 0.05f, false), Table, 20.0);
	TestNotNull(TEXT("a weaker one (surpassed, still played) changes nothing"), Find(Book.GetSorted(Drudge), VulnVi));

	// Own and observed meet under one family key: the player's exact VI, seen again, stays own and restarts.
	FBook Mixed;
	Mixed.Apply(Drudge, Parse(Table, TEXT("You cast Fire Vulnerability Other VI on Drudge Skulker")), Table, 0.0);
	Mixed.ApplyObserved(Drudge, ResolveObserved(Table, 44u, 1.0f, false), Table, 100.0);
	const TArray<FEstimate> MixedSorted = Mixed.GetSorted(Drudge);
	const FEstimate* Own = Find(MixedSorted, VulnVi);
	TestTrue(TEXT("the same spell seen again: still the player's"), Own && Own->Source == ESource::Own);
	TestTrue(TEXT("its clock restarted"), Own && Own->ExpirySeconds == 1300.0);

	// The tooltip says how sure the guess is.
	TestTrue(TEXT("observed wording"), TooltipLine(TEXT("Fire Vulnerability Other I"), 130.0, *Seen).Contains(
		TEXT("estimated from a spell effect; level and time uncertain")));
	FEstimate HighGuess;
	HighGuess.Source = ESource::Observed;
	HighGuess.ObservedLevel = SixOrHigherLevel;
	HighGuess.OtherFamilies = 2;
	TestEqual(TEXT(">= VI and two other lines"), TooltipLine(TEXT("Fire Vulnerability Other VI"), 130.0, HighGuess),
		FString(TEXT("Fire Vulnerability Other VI or higher or 2 other spell lines -- estimated from a spell effect; level and time uncertain, ~2:10 left")));
	TestEqual(TEXT("own wording unchanged"), TooltipLine(TEXT("Imperil Other I"), 130.0, ESource::Own),
		FString(TEXT("Imperil Other I -- estimated, ~2:10 left (from your cast)")));

	// A dispel script clears its school: Life takes Fire Vulnerability, leaves Weakness (Creature); All takes the rest.
	FBook Dispel;
	Dispel.ApplyObserved(Drudge, ResolveObserved(Table, 44u, 0.6f, false), Table, 0.0);
	Dispel.ApplyObserved(Drudge, ResolveObserved(Table, 6u, 0.05f, false), Table, 0.0);
	Dispel.ApplyDispelScript(Drudge, DispelLifeScript, Table);
	TestNull(TEXT("Life dispel: the Life spell goes"), Find(Dispel.GetSorted(Drudge), VulnV));
	TestNotNull(TEXT("Life dispel: the Creature spell stays"), Find(Dispel.GetSorted(Drudge), WeaknessOther));
	Dispel.ApplyDispelScript(Drudge, 81u, Table);
	TestTrue(TEXT("another script dispels nothing"), Dispel.HasAny(Drudge));
	Dispel.ApplyDispelScript(Drudge, DispelAllScript, Table);
	TestFalse(TEXT("dispel all: none left"), Dispel.HasAny(Drudge));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectEstimatesPairingTest,
	"Mattekar.UI.Nameplates.Estimates.OwnCastPairing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** An own line binds to the object its script played on; no script: S1's binding; an unclaimed script is observed. */
bool FAcEffectEstimatesPairingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectEstimatesObservedTests;
	const FSpellTable Table = Fixture(*this);
	constexpr uint32 First = 0x80000206u;
	constexpr uint32 Second = 0x80000207u;
	constexpr uint32 Other = 0x80000300u;
	const FString Drudge = TEXT("Drudge Skulker");
	const FString Mosswart = TEXT("Mosswart");
	const auto NameOf = [&](uint32 Iid) -> const FString*
	{
		return Iid == First || Iid == Second ? &Drudge : Iid == Other ? &Mosswart : nullptr;
	};
	const auto Cast = [&Table](const TCHAR* Text, uint32 Fallback, double At)
	{
		FPendingCast Pending;
		Pending.Line = Parse(Table, Text);
		const FSpell* Spell = Table.FindByName(Pending.Line.SpellName);
		Pending.TargetEffect = Spell ? Spell->TargetEffect : 0u;
		Pending.FallbackIid = Fallback;
		Pending.ArrivedSeconds = At;
		return Pending;
	};
	const auto Script = [](uint32 Object, uint32 Type, float Speed, double At)
	{
		FScriptSighting Sighting;
		Sighting.ObjectId = Object;
		Sighting.ScriptType = Type;
		Sighting.Speed = Speed;
		Sighting.ArrivedSeconds = At;
		return Sighting;
	};

	// Two same-named drudges; the selection (S1's fallback) is the first, but the spell landed on the second.
	FCastPairing Pairing;
	TArray<TPair<uint32, FPendingCast>> Casts;
	TArray<FScriptSighting> Observed;
	Pairing.AddCast(Cast(TEXT("You cast Fire Vulnerability Other I on Drudge Skulker"), First, 0.0));
	Pairing.AddScript(Script(Second, 44u, 0.05f, 0.016));
	Pairing.Resolve(0.016, NameOf, Casts, Observed);
	TestEqual(TEXT("paired at once"), Casts.Num(), 1);
	TestEqual(TEXT("the object the script played on"), Casts.Num() == 1 ? Casts[0].Key : 0u, Second);
	TestEqual(TEXT("the claimed script is not observed"), Observed.Num() + Pairing.NumScripts(), 0);

	// The script can reach the reader a tick before its line: it waits, and the line still takes it.
	Casts.Reset();
	Pairing.AddScript(Script(First, 56u, 0.05f, 1.0));
	Pairing.Resolve(1.0, NameOf, Casts, Observed);
	TestEqual(TEXT("a script waits for its line"), Pairing.NumScripts(), 1);
	Pairing.AddCast(Cast(TEXT("You cast Imperil Other I on Drudge Skulker"), Second, 1.02));
	Pairing.Resolve(1.02, NameOf, Casts, Observed);
	TestEqual(TEXT("the earlier script is the line's"), Casts.Num() == 1 ? Casts[0].Key : 0u, First);

	// A script on a creature of another name, or of another effect, is not the line's.
	Casts.Reset();
	Pairing.AddCast(Cast(TEXT("You cast Fire Vulnerability Other I on Drudge Skulker"), First, 2.0));
	Pairing.AddScript(Script(Other, 44u, 0.05f, 2.0));
	Pairing.AddScript(Script(Second, 56u, 0.05f, 2.0));
	Pairing.Resolve(2.1, NameOf, Casts, Observed);
	TestEqual(TEXT("not yet: the line waits within the window"), Casts.Num(), 0);
	Pairing.Resolve(2.0 + FCastPairing::WindowSeconds, NameOf, Casts, Observed);
	TestEqual(TEXT("no script of its own: S1's binding"), Casts.Num() == 1 ? Casts[0].Key : 0u, First);
	TestEqual(TEXT("the scripts no line took are observed"), Observed.Num(), 2);
	TestEqual(TEXT("nothing held"), Pairing.NumCasts() + Pairing.NumScripts(), 0);

	// A sighting older than the window (held across a stalled tick) is not the line's, though the name and effect match:
	// the line keeps waiting for its own, and the stale one goes on as observed.
	Casts.Reset();
	Observed.Reset();
	Pairing.AddScript(Script(First, 44u, 0.05f, 4.0));
	Pairing.AddCast(Cast(TEXT("You cast Fire Vulnerability Other I on Drudge Skulker"), 0u, 4.0 + FCastPairing::WindowSeconds + 0.1));
	Pairing.Resolve(4.0 + FCastPairing::WindowSeconds + 0.1, NameOf, Casts, Observed);
	TestEqual(TEXT("a stale sighting binds no cast"), Casts.Num(), 0);
	TestEqual(TEXT("it goes on as observed"), Observed.Num(), 1);
	Pairing.AddScript(Script(Second, 44u, 0.05f, 4.0 + FCastPairing::WindowSeconds + 0.12));
	Pairing.Resolve(4.0 + FCastPairing::WindowSeconds + 0.12, NameOf, Casts, Observed);
	TestEqual(TEXT("its own script, within the window, binds it"), Casts.Num() == 1 ? Casts[0].Key : 0u, Second);

	// A line with no script and no fallback (two of that name, neither selected) binds nothing.
	Casts.Reset();
	Pairing.AddCast(Cast(TEXT("You cast Imperil Other I on Drudge Skulker"), 0u, 3.0));
	Pairing.Resolve(3.0 + FCastPairing::WindowSeconds, NameOf, Casts, Observed);
	TestEqual(TEXT("dropped, never a guess"), Casts.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectEstimatesItemSpellTest,
	"Mattekar.UI.Nameplates.Estimates.ItemSpellOnWielder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * #2661: an item spell cast on a creature lands on its wielded weapon: the line names the item ("You cast Blood Loather
 * I on Knife", live 2026-10-05) and the script plays on it, so both bind to the wielder, the creature cast on.
 */
bool FAcEffectEstimatesItemSpellTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectEstimatesObservedTests;
	const FSpellTable Table = Fixture(*this);
	constexpr uint32 Drudge = 0x80002E8Du;
	constexpr uint32 Knife = 0x80003412u;
	constexpr uint32 OtherDrudge = 0x80002E90u;
	constexpr uint32 OtherKnife = 0x80003415u;
	const FString DrudgeName = TEXT("Drudge Skulker");
	const auto NameOf = [&](uint32 Iid) -> const FString*
	{
		return Iid == Drudge || Iid == OtherDrudge ? &DrudgeName : nullptr;
	};
	const auto Cast = [&Table](const TCHAR* Text, uint32 Fallback, const TArray<uint32>& Selections, double At)
	{
		FPendingCast Pending;
		Pending.Line = Parse(Table, Text);
		Pending.bNamesCreature = Pending.Line.TargetName != TEXT("Knife");
		const FSpell* Spell = Table.FindByName(Pending.Line.SpellName);
		Pending.TargetEffect = Spell ? Spell->TargetEffect : 0u;
		Pending.FallbackIid = Fallback;
		Pending.RecentSelections = Selections;
		Pending.ArrivedSeconds = At;
		return Pending;
	};
	const auto Script = [](uint32 Object, uint32 Wielder, uint32 Type, double At)
	{
		FScriptSighting Sighting;
		Sighting.ObjectId = Object;
		Sighting.WielderId = Wielder;
		Sighting.ScriptType = Type;
		Sighting.Speed = 0.05f;
		Sighting.ArrivedSeconds = At;
		return Sighting;
	};

	TestEqual(TEXT("the item line names the item"), Parse(Table, TEXT("You cast Blood Loather I on Knife")).TargetName,
		FString(TEXT("Knife")));

	// Two drudges wielding knives; the cast was on the selected one, and its knife played the script.
	FCastPairing Pairing;
	FBook Book;
	TArray<TPair<uint32, FPendingCast>> Casts;
	TArray<FScriptSighting> Observed;
	Pairing.AddCast(Cast(TEXT("You cast Blood Loather I on Knife"), 0u, {Drudge}, 0.0));
	Pairing.AddScript(Script(OtherKnife, OtherDrudge, 58u, 0.004));
	Pairing.AddScript(Script(Knife, Drudge, 58u, 0.006));
	Pairing.Resolve(0.006, NameOf, Casts, Observed);
	TestEqual(TEXT("paired with the selected wielder's item"), Casts.Num() == 1 ? Casts[0].Key : 0u, Drudge);
	for (const TPair<uint32, FPendingCast>& Each : Casts)
	{
		Book.Apply(Each.Key, Each.Value.Line, Table, Each.Value.ArrivedSeconds);
	}
	const TArray<FEstimate> OnDrudge = Book.GetSorted(Drudge);
	TestTrue(TEXT("the estimate is on the wielder's plate"), Find(OnDrudge, BloodLoather) != nullptr);
	TestFalse(TEXT("never on the item"), Book.HasAny(Knife));

	// The other wielder's script, unclaimed, goes on as observed about that wielder.
	Pairing.Resolve(FCastPairing::WindowSeconds + 0.01, NameOf, Casts, Observed);
	TestEqual(TEXT("the other knife's script is observed"), Observed.Num(), 1);
	TestEqual(TEXT("about its wielder"), Observed.Num() == 1 ? Observed[0].GetTargetId() : 0u, OtherDrudge);

	// A line that names a creature never takes an item's script, even when the name is ambiguous (two drudges, no
	// fallback), and an item line whose wielder was not cast on (not among the selections) takes none: dropped.
	Casts.Reset();
	Observed.Reset();
	Pairing.AddCast(Cast(TEXT("You cast Blood Loather I on Drudge Skulker"), 0u, {Drudge}, 2.0));
	Pairing.AddCast(Cast(TEXT("You cast Blood Loather I on Drudge Skulker"), Drudge, {Drudge}, 2.0));
	Pairing.AddCast(Cast(TEXT("You cast Blood Loather I on Knife"), 0u, {OtherDrudge}, 2.0));
	Pairing.AddScript(Script(Knife, Drudge, 58u, 2.002));
	Pairing.Resolve(2.002 + FCastPairing::WindowSeconds, NameOf, Casts, Observed);
	TestEqual(TEXT("only the named creature's fallback binds"), Casts.Num(), 1);
	TestEqual(TEXT("by its fallback"), Casts.Num() == 1 ? Casts[0].Key : 0u, Drudge);
	TestEqual(TEXT("the item script goes on as observed"), Observed.Num(), 1);

	// The player switched targets mid-cast and both recent targets' knives played the effect: the line cannot tell
	// which was its own, so it takes neither and both go on as observed.
	Casts.Reset();
	Observed.Reset();
	Pairing.AddCast(Cast(TEXT("You cast Blood Loather I on Knife"), 0u, {OtherDrudge, Drudge}, 4.0));
	Pairing.AddScript(Script(Knife, Drudge, 58u, 4.002));
	Pairing.AddScript(Script(OtherKnife, OtherDrudge, 58u, 4.004));
	Pairing.Resolve(4.004 + FCastPairing::WindowSeconds, NameOf, Casts, Observed);
	TestEqual(TEXT("two candidate wielders: no binding"), Casts.Num(), 0);
	TestEqual(TEXT("both scripts observed"), Observed.Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectEstimatesCalibrationTest,
	"Mattekar.UI.Nameplates.Estimates.OwnDurationCalibration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** #2345 S3: the player's own self-cast effect gives the augmentation factor; it lengthens own casts only. */
bool FAcEffectEstimatesCalibrationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectEstimatesObservedTests;
	const FSpellTable Table = Fixture(*this);

	// Strength Self I's DAT duration is 1800 s.
	TestEqual(TEXT("unaugmented: 1"), DurationFactorFromEffect(Table, StrengthSelf, 1800.0), 1.0);
	TestEqual(TEXT("one augmentation: 1.2"), DurationFactorFromEffect(Table, StrengthSelf, 2160.0), 1.2, 1e-9);
	TestEqual(TEXT("between steps: the nearest"), DurationFactorFromEffect(Table, StrengthSelf, 2200.0), 1.2, 1e-9);
	TestEqual(TEXT("five: 2"), DurationFactorFromEffect(Table, StrengthSelf, 3600.0), 2.0, 1e-9);
	TestEqual(TEXT("past five: clamped to 2"), DurationFactorFromEffect(Table, StrengthSelf, 9000.0), 2.0, 1e-9);
	TestEqual(TEXT("shorter than the DAT: clamped to 1"), DurationFactorFromEffect(Table, StrengthSelf, 900.0), 1.0, 1e-9);
	TestEqual(TEXT("an unknown spell says nothing"), DurationFactorFromEffect(Table, 9999u, 1800.0), 0.0);
	TestEqual(TEXT("an untimed spell says nothing"), DurationFactorFromEffect(Table, Nullify, 1800.0), 0.0);
	TestEqual(TEXT("no duration says nothing"), DurationFactorFromEffect(Table, StrengthSelf, 0.0), 0.0);

	// Applied: an own cast lasts the DAT duration times the factor; an observed one (another's cast) does not.
	constexpr uint32 Drudge = 0x80000206u;
	FBook Book;
	Book.SetOwnDurationFactor(1.4);
	Book.Apply(Drudge, Parse(Table, TEXT("You cast Weakness Other I on Drudge Skulker")), Table, 0.0);
	Book.ApplyObserved(Drudge, ResolveObserved(Table, 44u, 0.05f, false), Table, 0.0);
	const TArray<FEstimate> Sorted = Book.GetSorted(Drudge);
	const FEstimate* Own = Find(Sorted, WeaknessOther);
	const FEstimate* Seen = Find(Sorted, VulnI);
	TestTrue(TEXT("own: 120 s x 1.4"), Own && FMath::IsNearlyEqual(Own->ExpirySeconds, 168.0));
	TestTrue(TEXT("observed: the DAT duration"), Seen && Seen->ExpirySeconds == 300.0);
	Book.Clear();
	TestEqual(TEXT("the factor is the character's: Clear keeps it"), Book.GetOwnDurationFactor(), 1.4, 1e-9);
	Book.SetOwnDurationFactor(5.0);
	TestEqual(TEXT("never past 2"), Book.GetOwnDurationFactor(), MaxDurationFactor);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectEstimatesPolicyAndClearingTest,
	"Mattekar.UI.Nameplates.Estimates.PlayerBuffsAndClearing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** #2345 S3: own buffs on players show, others' stay hidden; death, despawn and a stronger cast end estimates. */
bool FAcEffectEstimatesPolicyAndClearingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectEstimatesObservedTests;
	const FSpellTable Table = Fixture(*this);
	constexpr uint32 Fellow = 0x50000002u;
	constexpr uint32 Stranger = 0x50000003u;
	constexpr uint32 Drudge = 0x80000206u;
	constexpr uint32 Mosswart = 0x80000207u;

	// The player's own Strength Other on a fellow: exact, shown (a buffer's whole use for it).
	FBook Book;
	Book.Apply(Fellow, Parse(Table, TEXT("You cast Strength Other I on +Re")), Table, 0.0);
	const TArray<FEstimate> OnFellow = Book.GetSorted(Fellow);
	const FEstimate* Buff = Find(OnFellow, StrengthOther);
	TestTrue(TEXT("an own buff on a player shows, as the player's"), Buff && Buff->Source == ESource::Own && !Buff->bHarmful);
	// Another's buff on a player is hidden (players: harmful only), and does not disturb the player's own.
	Book.ApplyObserved(Stranger, ResolveObserved(Table, 7u, 0.05f, true), Table, 10.0);
	TestFalse(TEXT("another's buff on a player: nothing"), Book.HasAny(Stranger));
	Book.ApplyObserved(Fellow, ResolveObserved(Table, 6u, 0.05f, true), Table, 10.0);
	const TArray<FEstimate> StillOwn = Book.GetSorted(Fellow);
	TestTrue(TEXT("the own buff keeps its clock"), StillOwn.Num() == 1 && StillOwn[0].Source == ESource::Own &&
		StillOwn[0].ExpirySeconds == 1800.0);

	// Death (health read at 0) and despawn (gone from the roster) end a target's estimates; others stay.
	Book.Apply(Drudge, Parse(Table, TEXT("You cast Imperil Other I on Drudge Skulker")), Table, 0.0);
	Book.Apply(Mosswart, Parse(Table, TEXT("You cast Imperil Other I on Mosswart")), Table, 0.0);
	Book.RemoveTarget(Drudge);
	TestFalse(TEXT("dead: cleared"), Book.HasAny(Drudge));
	TestTrue(TEXT("another target untouched"), Book.HasAny(Mosswart));
	Book.RetainTargets(TSet<int64>{static_cast<int64>(Fellow)});
	TestFalse(TEXT("despawned: cleared"), Book.HasAny(Mosswart));
	TestTrue(TEXT("still on the roster: kept"), Book.HasAny(Fellow));

	// My Casts: another's stronger cast of the family, seen, ends the player's weaker estimate; a weaker or equal does not.
	FBook Surpass;
	Surpass.Apply(Drudge, Parse(Table, TEXT("You cast Fire Vulnerability Other I on Drudge Skulker")), Table, 0.0);
	Surpass.ApplySurpassingSighting(Drudge, ResolveObserved(Table, 44u, 0.05f, false), Table);
	TestTrue(TEXT("the same level seen: kept"), Surpass.HasAny(Drudge));
	Surpass.ApplySurpassingSighting(Drudge, ResolveObserved(Table, 44u, 1.0f, false), Table);
	TestFalse(TEXT("a stronger one seen: the player's goes"), Surpass.HasAny(Drudge));
	Surpass.Apply(Drudge, Parse(Table, TEXT("You cast Fire Vulnerability Other VI on Drudge Skulker")), Table, 0.0);
	Surpass.ApplySurpassingSighting(Drudge, ResolveObserved(Table, 44u, 1.0f, false), Table);
	TestTrue(TEXT(">= VI over an own VI: cannot tell, kept"), Surpass.HasAny(Drudge));
	Surpass.ApplySurpassingSighting(Drudge, ResolveObserved(Table, 44u, 0.6f, false), Table);
	TestTrue(TEXT("a weaker one seen: kept"), Surpass.HasAny(Drudge));
	FBook Observed;
	Observed.ApplyObserved(Drudge, ResolveObserved(Table, 44u, 0.05f, false), Table, 0.0);
	Observed.ApplySurpassingSighting(Drudge, ResolveObserved(Table, 44u, 1.0f, false), Table);
	TestNotNull(TEXT("only the player's own estimates are dropped this way"), Find(Observed.GetSorted(Drudge), VulnI));

	// "but it is surpassed by" a stronger spell: a weaker estimate of the family is stale; the stronger one itself stays.
	FBook Line;
	Line.Apply(Drudge, Parse(Table, TEXT("You cast Fire Vulnerability Other I on Drudge Skulker")), Table, 0.0);
	Line.Apply(Drudge, Parse(Table,
		TEXT("You cast Fire Vulnerability Other I on Drudge Skulker, but it is surpassed by Fire Vulnerability Other VI")),
		Table, 5.0);
	TestFalse(TEXT("surpassed by a stronger one: the weaker estimate goes"), Line.HasAny(Drudge));
	Line.Apply(Drudge, Parse(Table, TEXT("You cast Fire Vulnerability Other VI on Drudge Skulker")), Table, 10.0);
	Line.Apply(Drudge, Parse(Table,
		TEXT("You cast Fire Vulnerability Other I on Drudge Skulker, but it is surpassed by Fire Vulnerability Other VI")),
		Table, 20.0);
	const TArray<FEstimate> Kept = Line.GetSorted(Drudge);
	TestTrue(TEXT("the stronger one named: kept, its clock untouched"), Kept.Num() == 1 && Kept[0].SpellId == VulnVi &&
		Kept[0].ExpirySeconds == 1210.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcScriptTypeRingCopyTest,
	"Mattekar.UI.Nameplates.Estimates.ScriptTypeRingCopy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** The v134 ring: the first read baselines, then [last, seq) in order; a lap or a reload resynchronizes. */
bool FAcScriptTypeRingCopyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TUniquePtr<AcScriptTypeEvents> Ring = MakeUnique<AcScriptTypeEvents>();
	FMemory::Memzero(*Ring);
	const auto Push = [&Ring](uint32 Object, uint32 Type, float Speed)
	{
		AcScriptTypeEvent& Slot = Ring->events[Ring->seq % AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS];
		Slot.object_id = Object;
		Slot.script_type = Type;
		Slot.speed = Speed;
		Slot.client_ms = Ring->seq;
		++Ring->seq;
	};
	Push(1u, 44u, 0.05f);
	uint32 LastSeq = ~0u;
	uint32 Dropped = 0;
	TArray<AcScriptTypeEvent> Out;
	TestEqual(TEXT("the first read baselines"), FAcBridgeReader::CopyScriptTypeEvents(*Ring, LastSeq, Out, Dropped), 0u);
	TestEqual(TEXT("at the seq"), LastSeq, 1u);
	Push(2u, 44u, 1.0f);
	Push(3u, 146u, 1.0f);
	TestEqual(TEXT("two new"), FAcBridgeReader::CopyScriptTypeEvents(*Ring, LastSeq, Out, Dropped), 2u);
	TestTrue(TEXT("oldest first"), Out.Num() == 2 && Out[0].object_id == 2u && Out[1].script_type == 146u);
	TestEqual(TEXT("the speed carried"), Out.Num() == 2 ? Out[0].speed : 0.0f, 1.0f);
	Out.Reset();
	for (uint32 Index = 0; Index < AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS + 5u; ++Index)
	{
		Push(10u + Index, 44u, 0.05f);
	}
	TestEqual(TEXT("lapped: nothing torn delivered"), FAcBridgeReader::CopyScriptTypeEvents(*Ring, LastSeq, Out, Dropped), 0u);
	TestEqual(TEXT("the loss counted"), Dropped, AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS + 5u);
	TestEqual(TEXT("resynchronized"), LastSeq, Ring->seq);
	Ring->seq = 0u;
	TestEqual(TEXT("a reload (seq back): resynchronized"), FAcBridgeReader::CopyScriptTypeEvents(*Ring, LastSeq, Out, Dropped), 0u);
	TestEqual(TEXT("at the new seq"), LastSeq, 0u);

	// The roster carries the player bit (players: debuffs only).
	TUniquePtr<AcNameplateFrame> Frame = MakeUnique<AcNameplateFrame>();
	FMemory::Memzero(*Frame);
	Frame->flags = AC_NAMEPLATE_FRAME_VALID;
	Frame->count = 2u;
	Frame->entries[0].object_id = 0x50000002u;
	Frame->entries[0].flags = AC_NAMEPLATE_RELATION_VALID | AC_NAMEPLATE_ATTACKABLE | AC_NAMEPLATE_PLAYER;
	Frame->entries[1].object_id = 0x80000206u;
	Frame->entries[1].flags = AC_NAMEPLATE_RELATION_VALID | AC_NAMEPLATE_ATTACKABLE;
	FAcNameplateRoster Roster;
	AcNameplateRoster::CopyFrame(*Frame, Roster);
	TestTrue(TEXT("a PK player is still a player"), Roster.Entries.Num() == 2 && Roster.Entries[0].bPlayer);
	TestTrue(TEXT("a creature is not"), Roster.Entries.Num() == 2 && !Roster.Entries[1].bPlayer);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
