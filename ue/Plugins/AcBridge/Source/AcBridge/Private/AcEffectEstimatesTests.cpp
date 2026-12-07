#include "AcEffectEstimates.h"
#include "AcNameplateModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

// #2345 S1: the estimated effects' pure rules -- the Magic line parser, the book's stacking, expiry and roster rules,
// the target binding, the spell table loader and the plate's icon row.

namespace AcEffectEstimatesTests
{
	using namespace AcEffectEstimates;

	static constexpr uint32 VulnIii = 1001u;
	static constexpr uint32 VulnV = 1002u;
	static constexpr uint32 VulnVi = 1003u;
	static constexpr uint32 Imperil = 1004u;
	static constexpr uint32 Strength = 1005u;
	static constexpr uint32 Nullify = 1006u;
	static constexpr uint32 Bolt = 1007u;

	/** A tiny spell_effects.json: a family at three levels, another harmful one, a helpful one, a dispel, a bolt. */
	static const TCHAR* FixtureJson = TEXT(R"json({
		"schema": "mattekar.datpipe.spell-effects.v1",
		"generator": "datpipe",
		"spell_count": 7,
		"spells": [
			{"id": 1001, "name": "Fire Vulnerability Other III", "category": 40, "power": 150, "duration": 600.0,
				"target_effect": 44, "bitfield": 1, "icon": 100676023},
			{"id": 1002, "name": "Fire Vulnerability Other V", "category": 40, "power": 250, "duration": 900.0,
				"target_effect": 44, "bitfield": 1, "icon": 100676023},
			{"id": 1003, "name": "Fire Vulnerability Other VI", "category": 40, "power": 300, "duration": 1200.0,
				"target_effect": 44, "bitfield": 1, "icon": 100676023},
			{"id": 1004, "name": "Imperil Other I", "category": 41, "power": 1, "duration": 60.0,
				"target_effect": 56, "bitfield": 1, "icon": 100676024},
			{"id": 1005, "name": "Strength Other I", "category": 1, "power": 1, "duration": 1800.0,
				"target_effect": 6, "bitfield": 5, "icon": 100676025},
			{"id": 1006, "name": "Nullify Life Magic Other", "category": 0, "power": 400, "duration": -1.0,
				"target_effect": 146, "bitfield": 1, "icon": 100676026},
			{"id": 1007, "name": "Flame Bolt I", "category": 7, "power": 1, "duration": 0.0,
				"target_effect": 0, "bitfield": 1, "icon": 100676027}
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
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectEstimatesLoaderTest,
	"Mattekar.UI.Nameplates.Estimates.LoadsSpellTable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectEstimatesLoaderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectEstimatesTests;
	const FSpellTable Table = Fixture(*this);
	TestEqual(TEXT("every spell"), Table.Num(), 7);
	const FSpell* Vuln = Table.FindByName(TEXT("Fire Vulnerability Other VI"));
	if (TestNotNull(TEXT("found by name"), Vuln))
	{
		TestEqual(TEXT("id"), Vuln->SpellId, VulnVi);
		TestEqual(TEXT("category"), Vuln->Category, 40u);
		TestEqual(TEXT("power"), Vuln->Power, 300);
		TestEqual(TEXT("duration"), Vuln->DurationSeconds, 1200.0);
		TestEqual(TEXT("icon"), Vuln->IconId, 100676023u);
		TestTrue(TEXT("harmful (no beneficial bit)"), Vuln->IsHarmful());
	}
	const FSpell* Buff = Table.Find(Strength);
	TestTrue(TEXT("Strength Other is helpful"), Buff && !Buff->IsHarmful());

	FSpellTable Bad;
	FString Error;
	TestFalse(TEXT("another schema is refused"),
		Bad.LoadFromJson(TEXT(R"({"schema": "mattekar.datpipe.spell-table.v1", "spells": []})"), Error));
	TestFalse(TEXT("a spell with no name is refused"), Bad.LoadFromJson(
		TEXT(R"({"schema": "mattekar.datpipe.spell-effects.v1", "spells": [{"id": 5}]})"), Error));
	TestTrue(TEXT("and leaves the table empty"), Bad.IsEmpty());
	TestFalse(TEXT("not JSON is refused"), Bad.LoadFromJson(TEXT("spells"), Error));

	// The file path: a missing file is no table (the feature then shows nothing); the fixture on disk loads.
	const FString Missing = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"), TEXT("no_spell_effects.json"));
	IFileManager::Get().Delete(*Missing, false, true, true);
	TestFalse(TEXT("a missing file is no table"), Bad.LoadFromFile(Missing, Error));
	const FString OnDisk = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"),
		FString::Printf(TEXT("spell_effects_%s.json"), *FGuid::NewGuid().ToString()));
	if (TestTrue(TEXT("the fixture is written"), FFileHelper::SaveStringToFile(FixtureJson, *OnDisk)))
	{
		FSpellTable FromFile;
		TestTrue(TEXT("the file loads"), FromFile.LoadFromFile(OnDisk, Error));
		TestEqual(TEXT("from the file, every spell"), FromFile.Num(), 7);
		IFileManager::Get().Delete(*OnDisk, false, true, true);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectEstimatesParseTest,
	"Mattekar.UI.Nameplates.Estimates.ParsesMagicLines",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectEstimatesParseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectEstimatesTests;
	const FSpellTable Table = Fixture(*this);

	FParsedLine Line = Parse(Table, TEXT("You cast Fire Vulnerability Other VI on Drudge Skulker"));
	TestTrue(TEXT("cast: kind"), Line.Kind == ELineKind::Cast);
	TestEqual(TEXT("cast: spell"), Line.SpellName, FString(TEXT("Fire Vulnerability Other VI")));
	TestEqual(TEXT("cast: target"), Line.TargetName, FString(TEXT("Drudge Skulker")));
	TestTrue(TEXT("cast: landed"), Line.Outcome == ECastOutcome::Landed);

	Line = Parse(Table, TEXT("You cast Fire Vulnerability Other VI on Drudge Skulker, surpassing Fire Vulnerability Other V."));
	TestTrue(TEXT("surpassing: outcome"), Line.Outcome == ECastOutcome::Surpassing);
	TestEqual(TEXT("surpassing: the other spell"), Line.OtherSpellName, FString(TEXT("Fire Vulnerability Other V")));
	TestEqual(TEXT("surpassing: target"), Line.TargetName, FString(TEXT("Drudge Skulker")));

	Line = Parse(Table, TEXT("You cast Fire Vulnerability Other V on Drudge Skulker, refreshing Fire Vulnerability Other V"));
	TestTrue(TEXT("refreshing: outcome"), Line.Outcome == ECastOutcome::Refreshing);

	Line = Parse(Table,
		TEXT("You cast Fire Vulnerability Other III on Drudge Skulker, but it is surpassed by Fire Vulnerability Other V"));
	TestTrue(TEXT("surpassed by: outcome"), Line.Outcome == ECastOutcome::SurpassedBy);
	TestEqual(TEXT("surpassed by: the stronger spell"), Line.OtherSpellName, FString(TEXT("Fire Vulnerability Other V")));
	TestEqual(TEXT("surpassed by: target"), Line.TargetName, FString(TEXT("Drudge Skulker")));

	Line = Parse(Table, TEXT("You cast Nullify Life Magic Other on Drudge Skulker and dispel: Fire Vulnerability Other V, ")
		TEXT("Fire Vulnerability Other III, and Imperil Other I."));
	TestTrue(TEXT("dispel: kind"), Line.Kind == ELineKind::Cast);
	TestEqual(TEXT("dispel: target"), Line.TargetName, FString(TEXT("Drudge Skulker")));
	TestEqual(TEXT("dispel: three spells"), Line.Dispelled.Num(), 3);
	TestTrue(TEXT("dispel: the last one, its 'and' gone"), Line.Dispelled.Contains(TEXT("Imperil Other I")));

	Line = Parse(Table, TEXT("Drudge Skulker resists your spell"));
	TestTrue(TEXT("resist: kind"), Line.Kind == ELineKind::Resist);
	TestEqual(TEXT("resist: who"), Line.TargetName, FString(TEXT("Drudge Skulker")));
	TestTrue(TEXT("fizzle"), Parse(Table, TEXT("Your spell fizzled.")).Kind == ELineKind::Fizzle);

	TestTrue(TEXT("a cast on yourself is not estimated"), Parse(Table, TEXT("You cast Strength Other I on yourself")).Kind == ELineKind::None);
	TestTrue(TEXT("an unknown spell is not read"), Parse(Table, TEXT("You cast Whirling Dervish on Drudge Skulker")).Kind == ELineKind::None);
	TestTrue(TEXT("someone else's line is not read"), Parse(Table, TEXT("Ann casts Fire Vulnerability Other VI on you")).Kind == ELineKind::None);
	// A target whose name holds " on " still splits at the spell's end.
	Line = Parse(Table, TEXT("You cast Imperil Other I on Spirit on the Hill"));
	TestEqual(TEXT("a target with ' on ' in its name"), Line.TargetName, FString(TEXT("Spirit on the Hill")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectEstimatesStackingTest,
	"Mattekar.UI.Nameplates.Estimates.StackingAndExpiry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectEstimatesStackingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectEstimatesTests;
	const FSpellTable Table = Fixture(*this);
	constexpr uint32 Drudge = 0x80001234u;
	FBook Book;
	const auto ApplyTo = [&](uint32 Target, const TCHAR* Text, double Now)
	{
		Book.Apply(Target, Parse(Table, Text), Table, Now);
	};
	const auto Apply = [&](const TCHAR* Text, double Now)
	{
		ApplyTo(Drudge, Text, Now);
	};
	const auto Only = [&]() -> FEstimate
	{
		const TArray<FEstimate> All = Book.GetSorted(Drudge);
		return All.Num() == 1 ? All[0] : FEstimate();
	};

	Apply(TEXT("You cast Fire Vulnerability Other V on Drudge Skulker"), 100.0);
	TestEqual(TEXT("a landed cast: its spell"), Only().SpellId, VulnV);
	TestEqual(TEXT("a landed cast: its DAT duration from the line"), Only().ExpirySeconds, 1000.0);

	// Surpassed by: the weaker cast changes nothing.
	Apply(TEXT("You cast Fire Vulnerability Other III on Drudge Skulker, but it is surpassed by Fire Vulnerability Other V"),
		200.0);
	TestEqual(TEXT("surpassed by: the stronger stays"), Only().SpellId, VulnV);
	TestEqual(TEXT("surpassed by: its clock too"), Only().StartSeconds, 100.0);

	// Refreshing: the same spell restarts the clock.
	Apply(TEXT("You cast Fire Vulnerability Other V on Drudge Skulker, refreshing Fire Vulnerability Other V"), 300.0);
	TestEqual(TEXT("refreshing: restarted"), Only().StartSeconds, 300.0);
	TestEqual(TEXT("refreshing: a new expiry"), Only().ExpirySeconds, 1200.0);

	// Surpassing: the stronger spell replaces the family's estimate (one per category).
	Apply(TEXT("You cast Fire Vulnerability Other VI on Drudge Skulker, surpassing Fire Vulnerability Other V"), 400.0);
	TestEqual(TEXT("surpassing: replaced"), Only().SpellId, VulnVi);
	TestEqual(TEXT("surpassing: still one estimate"), Book.GetSorted(Drudge).Num(), 1);

	// A resist and a fizzle land nothing; an untimed spell is not estimated; an unbound cast is dropped.
	Apply(TEXT("Drudge Skulker resists your spell"), 410.0);
	Apply(TEXT("Your spell fizzled."), 411.0);
	Apply(TEXT("You cast Flame Bolt I on Drudge Skulker"), 412.0);
	ApplyTo(0u, TEXT("You cast Imperil Other I on Drudge Skulker"), 413.0);
	TestEqual(TEXT("resist, fizzle, a bolt and an unbound cast add nothing"), Book.GetSorted(Drudge).Num(), 1);

	// Helpful and harmful: harmful first, each soonest-ending first.
	Apply(TEXT("You cast Strength Other I on Drudge Skulker"), 420.0);
	Apply(TEXT("You cast Imperil Other I on Drudge Skulker"), 430.0);
	TArray<FEstimate> Sorted = Book.GetSorted(Drudge);
	if (TestEqual(TEXT("three families"), Sorted.Num(), 3))
	{
		TestEqual(TEXT("first: the harmful one ending soonest"), Sorted[0].SpellId, Imperil);
		TestEqual(TEXT("then the other harmful one"), Sorted[1].SpellId, VulnVi);
		TestEqual(TEXT("helpful last"), Sorted[2].SpellId, Strength);
	}

	// A dispel removes the spells it names.
	Apply(TEXT("You cast Nullify Life Magic Other on Drudge Skulker and dispel: Fire Vulnerability Other VI and Imperil Other I."),
		440.0);
	Sorted = Book.GetSorted(Drudge);
	TestEqual(TEXT("dispel: both named spells gone"), Sorted.Num(), 1);
	TestTrue(TEXT("dispel: the rest stays"), Sorted.Num() == 1 && Sorted[0].SpellId == Strength);

	// Expiry: an estimate ends at its expiry; the drain is time left over the duration.
	Apply(TEXT("You cast Imperil Other I on Drudge Skulker"), 1000.0);
	const FEstimate Imperiled = Book.GetSorted(Drudge)[0];
	TestEqual(TEXT("fill at the cast"), Imperiled.Fill(1000.0), 1.0f);
	TestEqual(TEXT("fill halfway"), Imperiled.Fill(1030.0), 0.5f);
	Book.Expire(1059.0);
	TestTrue(TEXT("a second before its end it stays"), Book.GetSorted(Drudge).ContainsByPredicate(
		[](const FEstimate& Estimate) { return Estimate.SpellId == Imperil; }));
	Book.Expire(1060.0);
	TestFalse(TEXT("at its end it goes"), Book.GetSorted(Drudge).ContainsByPredicate(
		[](const FEstimate& Estimate) { return Estimate.SpellId == Imperil; }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectEstimatesRosterTest,
	"Mattekar.UI.Nameplates.Estimates.RosterLeaveAndBinding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectEstimatesRosterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectEstimatesTests;
	const FSpellTable Table = Fixture(*this);
	FBook Book;
	const FParsedLine Line = Parse(Table, TEXT("You cast Imperil Other I on Drudge Skulker"));
	Book.Apply(1u, Line, Table, 0.0);
	Book.Apply(2u, Line, Table, 0.0);
	Book.RetainTargets(TSet<int64>{2});
	TestFalse(TEXT("a creature that left the roster loses its estimates"), Book.HasAny(1u));
	TestTrue(TEXT("one still on it keeps them"), Book.HasAny(2u));
	Book.Clear();
	TestEqual(TEXT("bridge loss clears every target"), Book.NumTargets(), 0);

	// Binding: the cast was on the selection; the line names it only by display name.
	const TArray<TPair<uint32, FString>> Roster = {
		{10u, TEXT("Drudge Skulker")}, {11u, TEXT("Drudge Skulker")}, {12u, TEXT("Mosswart")}};
	TestEqual(TEXT("the selection, its name matching"), BindTarget(TEXT("Drudge Skulker"), {11u}, Roster), 11u);
	TestEqual(TEXT("the selection moved on: the earlier one of that name"),
		BindTarget(TEXT("Drudge Skulker"), {12u, 10u}, Roster), 10u);
	TestEqual(TEXT("switched between two of that name mid-cast: dropped, never a guess"),
		BindTarget(TEXT("Drudge Skulker"), {11u, 10u}, Roster), 0u);
	TestEqual(TEXT("no selection: the one roster creature of that name"), BindTarget(TEXT("Mosswart"), {}, Roster), 12u);
	TestEqual(TEXT("two of that name and neither selected: dropped"), BindTarget(TEXT("Drudge Skulker"), {12u}, Roster), 0u);
	TestEqual(TEXT("a name on no one: dropped"), BindTarget(TEXT("Banderling"), {10u}, Roster), 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEffectEstimatesIconRowTest,
	"Mattekar.UI.Nameplates.Estimates.IconRow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEffectEstimatesIconRowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcEffectEstimates;
	TArray<FEstimate> Six;
	for (uint32 Index = 0; Index < 6u; ++Index)
	{
		FEstimate& Estimate = Six.AddDefaulted_GetRef();
		Estimate.SpellId = 100u + Index;
	}
	const FIconRow Capped = MakeIconRow(Six);
	TestEqual(TEXT("at most four icons"), Capped.Shown.Num(), 4);
	TestEqual(TEXT("then '+2'"), Capped.More, 2);
	TestEqual(TEXT("the first four, in order"), Capped.Shown[3].SpellId, 103u);
	const FIconRow Three = MakeIconRow(TArray<FEstimate>(Six.GetData(), 3));
	TestEqual(TEXT("three: all shown, no '+N'"), Three.Shown.Num() * 10 + Three.More, 30);

	// The row on the plate: under the bar, centred, the plate as tall as the row; a wide row widens the plate.
	AcNameplates::FPlateShape Narrow = AcNameplates::ShapePlate(30.0f, 14.0f, true, false, 1.0f);
	const float BarBottom = Narrow.Keyline.Top + Narrow.Keyline.Height;
	const float NameLeft = Narrow.Text.Left;
	AcNameplates::AddIconRow(Narrow, 4, 12.0f, 10.0f);
	TestEqual(TEXT("four icons"), Narrow.Icons.Num(), 4);
	TestTrue(TEXT("the row under the bar"), Narrow.Icons[0].Top >= BarBottom + AcNameplates::IconRowGap);
	TestEqual(TEXT("the plate holds the row"), Narrow.Height, Narrow.Icons[0].Top + AcNameplates::IconSize);
	TestTrue(TEXT("the '+N' after the icons"), Narrow.bMore && Narrow.More.Left > Narrow.Icons[3].Left + AcNameplates::IconSize);
	TestTrue(TEXT("a wider row widens the plate"), Narrow.Width >= 4 * AcNameplates::IconSize + 3 * AcNameplates::IconGap + 12.0f);
	TestTrue(TEXT("the name moves over to stay centred"), Narrow.Text.Left > NameLeft);
	AcNameplates::FPlateShape None = AcNameplates::ShapePlate(30.0f, 14.0f, true, false, 1.0f);
	const AcNameplates::FPlateShape Before = None;
	AcNameplates::AddIconRow(None, 0);
	TestEqual(TEXT("no icons: the plate is unchanged"), None.Height, Before.Height);

	// The tooltip's words.
	TestEqual(TEXT("minutes"), FormatRemaining(130.0), FString(TEXT("~2:10")));
	TestEqual(TEXT("rounded up"), FormatRemaining(129.2), FString(TEXT("~2:10")));
	TestEqual(TEXT("hours"), FormatRemaining(3900.0), FString(TEXT("~1:05:00")));
	TestEqual(TEXT("the line"), TooltipLine(TEXT("Fire Vulnerability Other VI"), 130.0, ESource::Own),
		FString(TEXT("Fire Vulnerability Other VI -- estimated, ~2:10 left (from your cast)")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
