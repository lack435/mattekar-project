#include "AcFloatingCombatTextModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiModel.h"
#include "AcUiTheme.h"
#include "MattekarPlayerSettings.h"

#include "Misc/AutomationTest.h"

// #2341 S1: the floating combat text's pure rules -- which record shows what, where it rides, and how the live
// numbers stack, cap and expire. No viewport: the domain only projects what these decide.

namespace AcFloatingCombatTextTests
{
	using AcFloatingCombatText::ETone;
	using AcFloatingCombatText::FNumber;

	FAcUiCombatHit Hit(bool bOutgoing, int32 Amount, bool bCritical = false, const TCHAR* Name = TEXT("Drudge Skulker"))
	{
		FAcUiCombatHit Result;
		Result.bOutgoing = bOutgoing;
		Result.Amount = Amount;
		Result.bCritical = bCritical;
		Result.DamageType = 1;
		Result.Name = Name;
		return Result;
	}

	FAcUiRadarContact Contact(int64 Iid, const TCHAR* Name, double Meters)
	{
		FAcUiRadarContact Result;
		Result.ObjectIid = Iid;
		Result.Name = Name;
		Result.Relative = FVector(0.0, Meters, 0.0);
		return Result;
	}

	FNumber Number(bool bOutgoing, const TCHAR* Text, bool bCritical = false, const TCHAR* Name = TEXT("Drudge Skulker"))
	{
		FNumber Result;
		Result.bOutgoing = bOutgoing;
		Result.bCritical = bCritical;
		Result.Text = Text;
		Result.Name = Name;
		return Result;
	}

	AcFloatingCombatText::FFilters Filters(EAcFloatingCombatText Direction, bool bShowMisses)
	{
		AcFloatingCombatText::FFilters Result;
		Result.Direction = Direction;
		Result.bShowMisses = bShowMisses;
		return Result;
	}

	int32 CountOn(const FAcFloatingCombatTextModel& Model, int64 Iid)
	{
		int32 Count = 0;
		for (const FAcFloatingCombatTextEntry& Entry : Model.GetEntries())
		{
			Count += Entry.AnchorIid == Iid ? 1 : 0;
		}
		return Count;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFloatingCombatTextNumberTest,
	"Mattekar.UI.FloatingCombatText.RecordToNumber",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFloatingCombatTextNumberTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFloatingCombatTextTests;
	FNumber Out;

	TestTrue(TEXT("your hit shows"), AcFloatingCombatText::MakeNumber(Hit(true, 45), Out));
	TestEqual(TEXT("as its amount"), Out.Text, FString(TEXT("45")));
	TestTrue(TEXT("in the outgoing tone, from you"), Out.Tone == ETone::Outgoing && Out.bOutgoing && !Out.bCritical);
	TestEqual(TEXT("naming its target"), Out.Name, FString(TEXT("Drudge Skulker")));

	TestTrue(TEXT("your crit shows"), AcFloatingCombatText::MakeNumber(Hit(true, 45, true), Out));
	TestTrue(TEXT("marked, in the crit tone"), Out.Text == TEXT("45!") && Out.Tone == ETone::Critical && Out.bCritical);

	TestTrue(TEXT("a hit on you shows"), AcFloatingCombatText::MakeNumber(Hit(false, 45), Out));
	TestTrue(TEXT("as a loss, in the incoming tone"), Out.Text == TEXT("-45") && Out.Tone == ETone::Incoming && !Out.bOutgoing);
	TestTrue(TEXT("a crit on you, in the crit tone"), AcFloatingCombatText::MakeNumber(Hit(false, 7, true), Out) &&
		Out.Text == TEXT("-7!") && Out.Tone == ETone::Critical && Out.bCritical && !Out.bOutgoing);
	TestTrue(TEXT("a hit on you for nothing is no loss"), AcFloatingCombatText::MakeNumber(Hit(false, 0), Out) && Out.Text == TEXT("0"));

	FAcUiCombatHit TheyEvaded = Hit(true, 0);
	TheyEvaded.bEvasion = true;
	TestTrue(TEXT("their evasion shows"), AcFloatingCombatText::MakeNumber(TheyEvaded, Out));
	TestTrue(TEXT("as Evaded over them, muted"), Out.Text == TEXT("Evaded") && Out.bOutgoing && Out.Tone == ETone::Miss &&
		Out.Name == TEXT("Drudge Skulker"));
	FAcUiCombatHit YouEvaded = Hit(false, 0);
	YouEvaded.bEvasion = true;
	TestTrue(TEXT("your evasion shows as Evaded over you"), AcFloatingCombatText::MakeNumber(YouEvaded, Out) &&
		Out.Text == TEXT("Evaded") && !Out.bOutgoing && Out.Tone == ETone::Miss);

	// A resist is the evasion record that carries retail's line, with no name (v114).
	FAcUiCombatHit Resisted;
	Resisted.bEvasion = true;
	Resisted.bText = true;
	Resisted.Text = TEXT("You resist the spell cast by Mosswart Shaman");
	TestTrue(TEXT("a resist shows"), AcFloatingCombatText::MakeNumber(Resisted, Out));
	TestTrue(TEXT("as Resisted over you, muted"), Out.Text == TEXT("Resisted") && !Out.bOutgoing && Out.Tone == ETone::Miss);

	FAcUiCombatHit Prose = Hit(true, 0);
	Prose.bText = true;
	Prose.Text = TEXT("You flatten Drudge Skulker's body with the force of your assault!");
	TestFalse(TEXT("prose shows nothing (no number on the killing blow)"), AcFloatingCombatText::MakeNumber(Prose, Out));
	TestFalse(TEXT("nor does a negative amount"), AcFloatingCombatText::MakeNumber(Hit(true, -3), Out));

	// #2376 (v126): a magic drain out of stamina or mana is not health (the user's 3(a)): no number.
	FAcUiCombatHit StaminaDrain = Hit(true, 12);
	StaminaDrain.Vital = EAcUiVital::Stamina;
	TestFalse(TEXT("a stamina drain shows nothing"), AcFloatingCombatText::MakeNumber(StaminaDrain, Out));
	FAcUiCombatHit ManaDrain = Hit(false, 8);
	ManaDrain.Vital = EAcUiVital::Mana;
	TestFalse(TEXT("nor does a mana drain on you"), AcFloatingCombatText::MakeNumber(ManaDrain, Out));
	return true;
}

// #2341 S3 (v126): heals and periodic ticks, the model's vital changes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFloatingCombatTextVitalChangeTest,
	"Mattekar.UI.FloatingCombatText.VitalChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFloatingCombatTextVitalChangeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFloatingCombatTextTests;
	using FModel = FAcFloatingCombatTextModel;
	constexpr int64 Player = 0x50000001;
	const FVector Head(0.0, 0.0, 180.0);
	FAcUiSelection Selection;
	Selection.bValid = true;
	Selection.bHasTarget = true;
	Selection.SelectedIid = 0x80000010;
	Selection.Name = TEXT("+Retwo");
	FNumber Out;

	auto Change = [](int32 Amount, bool bRestore, bool bOutgoing = false, const TCHAR* Name = TEXT(""))
	{
		FAcUiVitalChange Result;
		Result.Amount = Amount;
		Result.bRestore = bRestore;
		Result.bOutgoing = bOutgoing;
		Result.Name = Name;
		return Result;
	};

	// Being healed: "+N" in the heal tone, over you.
	TestTrue(TEXT("your heal shows"), AcFloatingCombatText::MakeNumber(Change(124, true), Out));
	TestTrue(TEXT("as +N in the heal tone, on you"), Out.Text == TEXT("+124") && Out.Tone == ETone::Heal &&
		!Out.bOutgoing && !Out.bCritical && !Out.bPeriodic);
	TestEqual(TEXT("riding you"), AcFloatingCombatText::ResolveAnchor(Out, Player, false, Selection, FAcUiRadarState()), Player);
	TestEqual(TEXT("not in first person (7(b))"),
		AcFloatingCombatText::ResolveAnchor(Out, Player, true, Selection, FAcUiRadarState()), int64(0));
	TestFalse(TEXT("Outgoing Only hides being healed"), AcFloatingCombatText::IsShown(Out, Filters(EAcFloatingCombatText::OutgoingOnly, true)));
	TestTrue(TEXT("Incoming Only shows it"), AcFloatingCombatText::IsShown(Out, Filters(EAcFloatingCombatText::IncomingOnly, false)));

	// Healing another: over them, by name, outgoing.
	TestTrue(TEXT("your heal on another shows"), AcFloatingCombatText::MakeNumber(Change(40, true, true, TEXT("+Retwo")), Out));
	TestTrue(TEXT("as +N, from you"), Out.Text == TEXT("+40") && Out.Tone == ETone::Heal && Out.bOutgoing);
	TestEqual(TEXT("riding the selection it names"),
		AcFloatingCombatText::ResolveAnchor(Out, Player, false, Selection, FAcUiRadarState()), Selection.SelectedIid);
	TestFalse(TEXT("Incoming Only hides it"), AcFloatingCombatText::IsShown(Out, Filters(EAcFloatingCombatText::IncomingOnly, true)));

	// A kit's critical heal is marked and pops.
	FAcUiVitalChange Expert = Change(88, true);
	Expert.bCritical = true;
	TestTrue(TEXT("an expert heal shows marked"), AcFloatingCombatText::MakeNumber(Expert, Out) && Out.Text == TEXT("+88!") &&
		Out.bCritical && Out.Tone == ETone::Heal);

	// A loss reads as a hit does.
	TestTrue(TEXT("a loss on you shows -N in the incoming tone"), AcFloatingCombatText::MakeNumber(Change(9, false), Out) &&
		Out.Text == TEXT("-9") && Out.Tone == ETone::Incoming);
	TestTrue(TEXT("a loss you deal shows N in the outgoing tone"),
		AcFloatingCombatText::MakeNumber(Change(8, false, true, TEXT("Drudge Skulker")), Out) && Out.Text == TEXT("8") &&
		Out.Tone == ETone::Outgoing && Out.Name == TEXT("Drudge Skulker"));

	// Health only (3(a)), and nothing for nothing.
	FAcUiVitalChange Stamina = Change(40, true);
	Stamina.Vital = EAcUiVital::Stamina;
	TestFalse(TEXT("a stamina restore shows nothing"), AcFloatingCombatText::MakeNumber(Stamina, Out));
	FAcUiVitalChange Mana = Change(22, false);
	Mana.Vital = EAcUiVital::Mana;
	TestFalse(TEXT("a mana loss shows nothing"), AcFloatingCombatText::MakeNumber(Mana, Out));
	TestFalse(TEXT("a heal of 0 (a full target) shows nothing"), AcFloatingCombatText::MakeNumber(Change(0, true), Out));

	// A periodic tick: marked periodic, never critical, so it never pops (6(a)); the domain draws it smaller.
	FAcUiVitalChange Tick = Change(8, false, true, TEXT("Drudge Skulker"));
	Tick.bPeriodic = true;
	Tick.bCritical = true;
	TestTrue(TEXT("a tick shows"), AcFloatingCombatText::MakeNumber(Tick, Out));
	TestTrue(TEXT("periodic, not critical"), Out.bPeriodic && !Out.bCritical && Out.Text == TEXT("8"));
	FModel Model;
	Model.Spawn(Selection.SelectedIid, Head, Out);
	TestTrue(TEXT("the live number keeps it periodic"), Model.GetEntries()[0].bPeriodic);
	TestEqual(TEXT("with no pop at spawn"), FModel::PoseFor(Model.GetEntries()[0]).Scale, 1.0f);
	FAcUiVitalChange HealTick = Change(15, true);
	HealTick.bPeriodic = true;
	TestTrue(TEXT("a healing tick on you"), AcFloatingCombatText::MakeNumber(HealTick, Out) && Out.Text == TEXT("+15") &&
		Out.bPeriodic && Out.Tone == ETone::Heal);
	FAcFloatingCombatTextEntry Forced = Model.GetEntries()[0];
	Forced.bCritical = true;
	TestEqual(TEXT("a periodic entry never pops, even marked critical"), FModel::PoseFor(Forced).Scale, 1.0f);
	return true;
}

// #2341 S2: the two Settings > Interface rows -- the direction filter and the misses filter.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFloatingCombatTextSettingsFilterTest,
	"Mattekar.UI.FloatingCombatText.SettingsFilter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFloatingCombatTextSettingsFilterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFloatingCombatTextTests;
	using AcFloatingCombatText::IsShown;
	FNumber Dealt;
	FNumber Taken;
	FNumber TheyEvaded;
	FNumber YouResisted;
	AcFloatingCombatText::MakeNumber(Hit(true, 45), Dealt);
	AcFloatingCombatText::MakeNumber(Hit(false, 12, true), Taken);
	FAcUiCombatHit Evasion = Hit(true, 0);
	Evasion.bEvasion = true;
	AcFloatingCombatText::MakeNumber(Evasion, TheyEvaded);
	FAcUiCombatHit Resist;
	Resist.bEvasion = true;
	Resist.bText = true;
	Resist.Text = TEXT("You resist the spell cast by Mosswart Shaman");
	AcFloatingCombatText::MakeNumber(Resist, YouResisted);

	TestTrue(TEXT("Both shows a hit you deal"), IsShown(Dealt, Filters(EAcFloatingCombatText::Both, true)));
	TestTrue(TEXT("Both shows a hit you take"), IsShown(Taken, Filters(EAcFloatingCombatText::Both, true)));
	TestTrue(TEXT("Outgoing Only shows a hit you deal"), IsShown(Dealt, Filters(EAcFloatingCombatText::OutgoingOnly, true)));
	TestFalse(TEXT("Outgoing Only hides a hit you take, crit or not"), IsShown(Taken, Filters(EAcFloatingCombatText::OutgoingOnly, true)));
	TestTrue(TEXT("Outgoing Only shows their evasion"), IsShown(TheyEvaded, Filters(EAcFloatingCombatText::OutgoingOnly, true)));
	TestFalse(TEXT("Outgoing Only hides your resist"), IsShown(YouResisted, Filters(EAcFloatingCombatText::OutgoingOnly, true)));
	TestFalse(TEXT("Incoming Only hides a hit you deal"), IsShown(Dealt, Filters(EAcFloatingCombatText::IncomingOnly, true)));
	TestTrue(TEXT("Incoming Only shows a hit you take"), IsShown(Taken, Filters(EAcFloatingCombatText::IncomingOnly, true)));
	TestTrue(TEXT("Incoming Only shows your resist"), IsShown(YouResisted, Filters(EAcFloatingCombatText::IncomingOnly, true)));
	for (const FNumber* Each : {&Dealt, &Taken, &TheyEvaded, &YouResisted})
	{
		TestFalse(TEXT("Off shows nothing"), IsShown(*Each, Filters(EAcFloatingCombatText::Off, true)));
	}

	TestFalse(TEXT("misses off hides an evasion"), IsShown(TheyEvaded, Filters(EAcFloatingCombatText::Both, false)));
	TestFalse(TEXT("misses off hides a resist"), IsShown(YouResisted, Filters(EAcFloatingCombatText::Both, false)));
	TestTrue(TEXT("misses off keeps a hit you deal"), IsShown(Dealt, Filters(EAcFloatingCombatText::Both, false)));
	TestTrue(TEXT("misses off keeps a hit you take"), IsShown(Taken, Filters(EAcFloatingCombatText::Both, false)));
	TestFalse(TEXT("misses on never overrides the direction"), IsShown(TheyEvaded, Filters(EAcFloatingCombatText::IncomingOnly, true)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFloatingCombatTextResolveTest,
	"Mattekar.UI.FloatingCombatText.Resolve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFloatingCombatTextResolveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFloatingCombatTextTests;
	constexpr int64 Player = 0x50000001;
	FAcUiSelection Selection;
	Selection.bValid = true;
	Selection.bHasTarget = true;
	Selection.SelectedIid = 0x80000010;
	Selection.Name = TEXT("Drudge Skulker");
	FAcUiRadarState Radar;
	Radar.bValid = true;
	Radar.Contacts = {Contact(0x80000020, TEXT("Drudge Prowler"), 12.0), Contact(0x80000021, TEXT("Drudge Prowler"), 4.0),
		Contact(0x80000022, TEXT("Drudge Prowler Chief"), 1.0), Contact(Player, TEXT("Drudge Prowler"), 0.0)};

	TestEqual(TEXT("a hit on you rides you"),
		AcFloatingCombatText::ResolveAnchor(Number(false, TEXT("-4")), Player, false, Selection, Radar), Player);
	TestEqual(TEXT("not in first person"),
		AcFloatingCombatText::ResolveAnchor(Number(false, TEXT("-4")), Player, true, Selection, Radar), int64(0));
	TestEqual(TEXT("a resist (no name) rides you too"),
		AcFloatingCombatText::ResolveAnchor(Number(false, TEXT("Resisted"), false, TEXT("")), Player, false, Selection, Radar), Player);
	TestEqual(TEXT("your hit rides the selection it names"),
		AcFloatingCombatText::ResolveAnchor(Number(true, TEXT("45")), Player, false, Selection, Radar), Selection.SelectedIid);
	TestEqual(TEXT("first person keeps your own numbers"),
		AcFloatingCombatText::ResolveAnchor(Number(true, TEXT("45")), Player, true, Selection, Radar), Selection.SelectedIid);
	TestEqual(TEXT("else the nearest radar contact of exactly that name (never you)"),
		AcFloatingCombatText::ResolveAnchor(Number(true, TEXT("9"), false, TEXT("Drudge Prowler")), Player, false, Selection, Radar),
		int64(0x80000021));
	TestEqual(TEXT("a name nothing nearby has is dropped"),
		AcFloatingCombatText::ResolveAnchor(Number(true, TEXT("9"), false, TEXT("Olthoi Queen")), Player, false, Selection, Radar),
		int64(0));
	TestEqual(TEXT("names match exactly (case too)"),
		AcFloatingCombatText::ResolveAnchor(Number(true, TEXT("9"), false, TEXT("drudge skulker")), Player, false, Selection, Radar),
		int64(0));
	FAcUiSelection Nothing;
	TestEqual(TEXT("no selection and no radar drops it"),
		AcFloatingCombatText::ResolveAnchor(Number(true, TEXT("45")), Player, false, Nothing, FAcUiRadarState()), int64(0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFloatingCombatTextLifeTest,
	"Mattekar.UI.FloatingCombatText.StackAndExpire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFloatingCombatTextLifeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFloatingCombatTextTests;
	using FModel = FAcFloatingCombatTextModel;
	const FVector Head(0.0, 0.0, 180.0);

	// Expiry: a number lives 1.1 s, a crit 1.4 s.
	{
		FModel Model;
		Model.Spawn(1, Head, Number(true, TEXT("45")));
		Model.Spawn(2, Head, Number(true, TEXT("45!"), true));
		TestTrue(TEXT("a lone number starts at the bottom slot"), Model.GetEntries()[0].Slot == 0);
		TestTrue(TEXT("its anchor offset is kept"), Model.GetEntries()[0].AnchorOffset.Equals(Head));
		TestTrue(TEXT("and its direction"), Model.GetEntries()[0].bOutgoing);
		Model.Advance(1.0f);
		TestEqual(TEXT("both live at 1.0 s"), Model.GetEntries().Num(), 2);
		Model.Advance(0.15f);
		TestTrue(TEXT("the plain one is gone at 1.15 s, the crit lives on"),
			Model.GetEntries().Num() == 1 && Model.GetEntries()[0].bCritical);
		Model.Advance(0.3f);
		TestTrue(TEXT("the crit is gone at 1.45 s"), Model.IsEmpty());
		Model.Spawn(0, Head, Number(true, TEXT("1")));
		TestTrue(TEXT("no anchor, no number"), Model.IsEmpty());
	}

	// #2485: the diagnostic time scale. Over a throttled background editor's frames (a third of a second each), a
	// held number (0) stays on screen at its spawn pose, a slowed one (0.1) outlives its second, and the recent
	// targets keep the real clock either way.
	{
		FModel Model;
		Model.NoteTarget(TEXT("Drudge Skulker"), 7);
		Model.Spawn(1, Head, Number(true, TEXT("45")));
		for (int32 Frame = 0; Frame < 100; ++Frame)
		{
			Model.Advance(0.33f, 0.0f);
		}
		TestEqual(TEXT("a held number outlives 33 s of frames"), Model.GetEntries().Num(), 1);
		TestTrue(TEXT("still at its spawn pose, opaque"), FModel::PoseFor(Model.GetEntries()[0]).Opacity == 1.0f &&
			FModel::PoseFor(Model.GetEntries()[0]).Offset.Y == 0.0f);
		TestTrue(TEXT("the recent targets still expired on the real clock"), Model.GetRecentTargets().IsEmpty());
		Model.Clear();
		Model.Spawn(1, Head, Number(true, TEXT("45")));
		for (int32 Frame = 0; Frame < 30; ++Frame)
		{
			Model.Advance(0.33f, 0.1f);
		}
		TestEqual(TEXT("a slowed number outlives 9.9 s of frames"), Model.GetEntries().Num(), 1);
		Model.Advance(1.0f, -1.0f);
		TestEqual(TEXT("a negative scale holds it"), Model.GetEntries().Num(), 1);
		Model.Advance(1.0f, 0.1f);
		Model.Advance(0.5f, 1.0f);
		TestTrue(TEXT("back at the player's pace it expires"), Model.IsEmpty());
	}

	// Pose: rises with ease-out, fades over the last 30%, jitters alternately, a crit pops.
	{
		FModel Model;
		Model.Spawn(1, Head, Number(true, TEXT("1")));
		Model.Spawn(1, Head, Number(true, TEXT("2")));
		const FAcFloatingCombatTextEntry First = Model.GetEntries()[0];
		const FAcFloatingCombatTextEntry Second = Model.GetEntries()[1];
		TestTrue(TEXT("jitter alternates"), First.JitterX == FModel::JitterUnits && Second.JitterX == -FModel::JitterUnits);
		TestEqual(TEXT("a number from you rises over the target"), FModel::PoseFor(First).Offset.X, First.JitterX);
		TestFalse(TEXT("standing on its anchor"), FModel::PoseFor(First).bBelowAnchor);
		FAcFloatingCombatTextEntry Probe = First;
		Probe.Age = 0.0f;
		TestTrue(TEXT("at spawn it sits on its slot, opaque"), FModel::PoseFor(Probe).Offset.Y == 0.0f &&
			FModel::PoseFor(Probe).Opacity == 1.0f && FModel::PoseFor(Probe).Scale == 1.0f);
		Probe.Age = Probe.Life * 0.5f;
		const float HalfRise = -FModel::PoseFor(Probe).Offset.Y;
		TestTrue(TEXT("ease-out: past half the rise at half its life"), HalfRise > FModel::RiseUnits * 0.5f &&
			HalfRise < FModel::RiseUnits);
		TestEqual(TEXT("still opaque"), FModel::PoseFor(Probe).Opacity, 1.0f);
		Probe.Age = Probe.Life * 0.85f;
		TestTrue(TEXT("half faded halfway through the fade"), FMath::IsNearlyEqual(FModel::PoseFor(Probe).Opacity, 0.5f, 0.01f));
		Probe.Age = Probe.Life;
		TestTrue(TEXT("risen all the way, gone"), FMath::IsNearlyEqual(-FModel::PoseFor(Probe).Offset.Y, FModel::RiseUnits) &&
			FModel::PoseFor(Probe).Opacity == 0.0f);
		FAcFloatingCombatTextEntry Crit = First;
		Crit.bCritical = true;
		Crit.Age = 0.0f;
		TestEqual(TEXT("a crit pops"), FModel::PoseFor(Crit).Scale, FModel::CriticalPopScale);
		Crit.Age = FModel::CriticalPopSeconds;
		TestEqual(TEXT("and settles"), FModel::PoseFor(Crit).Scale, 1.0f);
	}

	// Stacking: within 0.25 s of a younger number on the anchor, the next slot up; later, the bottom again.
	{
		FModel Model;
		Model.Spawn(1, Head, Number(true, TEXT("1")));
		Model.Advance(0.1f);
		Model.Spawn(1, Head, Number(true, TEXT("2")));
		Model.Spawn(2, Head, Number(true, TEXT("3")));
		TestEqual(TEXT("the second on its anchor takes slot 1"), Model.GetEntries()[1].Slot, 1);
		TestEqual(TEXT("another anchor starts its own stack"), Model.GetEntries()[2].Slot, 0);
		Model.Advance(0.2f);
		Model.Spawn(1, Head, Number(true, TEXT("4")));
		TestEqual(TEXT("still within 0.25 s of the second: slot 2"), Model.GetEntries().Last().Slot, 2);
		Model.Advance(0.3f);
		Model.Spawn(1, Head, Number(true, TEXT("5")));
		TestEqual(TEXT("past the window it starts at the bottom again"), Model.GetEntries().Last().Slot, 0);
		const FAcFloatingCombatTextEntry& Stacked = Model.GetEntries()[1];
		TestTrue(TEXT("a higher slot sits higher"), FModel::PoseFor(Stacked).Offset.Y < FModel::PoseFor(Model.GetEntries()[0]).Offset.Y);
	}

	// Caps: 5 per anchor, 40 in all; the oldest goes.
	{
		FModel Model;
		for (int32 Index = 0; Index < 7; ++Index)
		{
			Model.Spawn(1, Head, Number(true, *FString::FromInt(Index)));
		}
		TestEqual(TEXT("5 on one anchor"), CountOn(Model, 1), FModel::MaxPerAnchor);
		TestEqual(TEXT("the oldest went first"), Model.GetEntries()[0].Text, FString(TEXT("2")));
		TestTrue(TEXT("a burst never climbs past the cap's rows"), Model.GetEntries().Last().Slot < FModel::MaxPerAnchor);
		for (int64 Anchor = 2; Anchor < 20; ++Anchor)
		{
			for (int32 Index = 0; Index < 3; ++Index)
			{
				Model.Spawn(Anchor, Head, Number(true, TEXT("1")));
			}
		}
		TestEqual(TEXT("40 in all"), Model.GetEntries().Num(), FModel::MaxTotal);
		TestEqual(TEXT("the overall oldest went"), CountOn(Model, 1), 0);
		Model.Clear();
		TestTrue(TEXT("Clear empties it"), Model.IsEmpty());
	}
	return true;
}

// #2409 (review 25): the three filters for numbers on you -- your evades, hits on you for nothing, your resists.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFloatingCombatTextSelfFiltersTest,
	"Mattekar.UI.FloatingCombatText.SelfFilters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFloatingCombatTextSelfFiltersTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFloatingCombatTextTests;
	using AcFloatingCombatText::IsShown;
	FNumber YouEvaded;
	FAcUiCombatHit Evade = Hit(false, 0);
	Evade.bEvasion = true;
	AcFloatingCombatText::MakeNumber(Evade, YouEvaded);
	FNumber TheyEvaded;
	FAcUiCombatHit TheirEvade = Hit(true, 0);
	TheirEvade.bEvasion = true;
	AcFloatingCombatText::MakeNumber(TheirEvade, TheyEvaded);
	FNumber YouResisted;
	FAcUiCombatHit Resist;
	Resist.bEvasion = true;
	Resist.bText = true;
	Resist.Text = TEXT("You resist the spell cast by Mosswart Shaman");
	AcFloatingCombatText::MakeNumber(Resist, YouResisted);
	FNumber NothingTaken;
	AcFloatingCombatText::MakeNumber(Hit(false, 0), NothingTaken);
	FNumber NothingDealt;
	AcFloatingCombatText::MakeNumber(Hit(true, 0), NothingDealt);
	FNumber Taken;
	AcFloatingCombatText::MakeNumber(Hit(false, 12), Taken);
	const FNumber* const All[] = {&YouEvaded, &TheyEvaded, &YouResisted, &NothingTaken, &NothingDealt, &Taken};

	const AcFloatingCombatText::FFilters Defaults;
	for (const FNumber* Each : All)
	{
		TestTrue(FString::Printf(TEXT("the defaults show %s"), *Each->Text), IsShown(*Each, Defaults));
	}

	AcFloatingCombatText::FFilters HideEvades;
	HideEvades.bHideEvadesOnYou = true;
	TestFalse(TEXT("hide your evades hides Evaded on you"), IsShown(YouEvaded, HideEvades));
	TestTrue(TEXT("not their evasion of your attack"), IsShown(TheyEvaded, HideEvades));
	TestTrue(TEXT("nor your resist"), IsShown(YouResisted, HideEvades));
	TestTrue(TEXT("nor a hit on you for nothing"), IsShown(NothingTaken, HideEvades));

	AcFloatingCombatText::FFilters HideNoDamage;
	HideNoDamage.bHideNoDamageOnYou = true;
	TestFalse(TEXT("hide 0 damage taken hides 0 on you"), IsShown(NothingTaken, HideNoDamage));
	TestTrue(TEXT("not your hit for nothing on them"), IsShown(NothingDealt, HideNoDamage));
	TestTrue(TEXT("nor a hit on you that hurt"), IsShown(Taken, HideNoDamage));
	TestTrue(TEXT("nor your evade"), IsShown(YouEvaded, HideNoDamage));

	AcFloatingCombatText::FFilters HideResists;
	HideResists.bHideResistsOnYou = true;
	TestFalse(TEXT("hide your resists hides Resisted"), IsShown(YouResisted, HideResists));
	TestTrue(TEXT("not your evade"), IsShown(YouEvaded, HideResists));
	TestTrue(TEXT("nor their evasion"), IsShown(TheyEvaded, HideResists));
	return true;
}

// #7374: your target's resist (the server's Magic line) shows over it, and three filters hide the target's evades,
// your hits on it for nothing and its resists, each leaving the side on you alone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFloatingCombatTextTargetFiltersTest,
	"Mattekar.UI.FloatingCombatText.TargetFilters",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFloatingCombatTextTargetFiltersTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFloatingCombatTextTests;
	using AcFloatingCombatText::IsShown;
	FAcUiSystemMessage Line;
	Line.ChatType = 0x07;
	Line.Text = TEXT("Drudge Skulker resists your spell");
	FNumber TheyResisted;
	TestTrue(TEXT("the target's resist line makes a number"), AcFloatingCombatText::MakeNumber(Line, TheyResisted));
	TestTrue(TEXT("Resisted over the target it names, muted"), TheyResisted.Text == TEXT("Resisted") &&
		TheyResisted.bOutgoing && TheyResisted.bResist && TheyResisted.Tone == ETone::Miss &&
		TheyResisted.Name == TEXT("Drudge Skulker"));
	FNumber Unused;
	Line.Text = TEXT("Drudge Skulker resists your spell.");
	TestTrue(TEXT("a closing period is fine"), AcFloatingCombatText::MakeNumber(Line, Unused) && Unused.Name == TEXT("Drudge Skulker"));
	Line.ChatType = 0x00;
	TestFalse(TEXT("only a Magic line"), AcFloatingCombatText::MakeNumber(Line, Unused));
	Line.ChatType = 0x07;
	Line.Text = TEXT("You cast Fire Vulnerability Other I on Drudge Skulker");
	TestFalse(TEXT("not a landed cast"), AcFloatingCombatText::MakeNumber(Line, Unused));
	Line.Text = TEXT(" resists your spell");
	TestFalse(TEXT("nor a line naming no one"), AcFloatingCombatText::MakeNumber(Line, Unused));

	FNumber TheyEvaded;
	FAcUiCombatHit TheirEvade = Hit(true, 0);
	TheirEvade.bEvasion = true;
	AcFloatingCombatText::MakeNumber(TheirEvade, TheyEvaded);
	FNumber NothingDealt;
	AcFloatingCombatText::MakeNumber(Hit(true, 0), NothingDealt);
	TestTrue(TEXT("your hit for nothing reads 0 over them"), NothingDealt.Text == TEXT("0") && NothingDealt.bNoDamage);
	FNumber Dealt;
	AcFloatingCombatText::MakeNumber(Hit(true, 12), Dealt);
	FNumber YouEvaded;
	FAcUiCombatHit Evade = Hit(false, 0);
	Evade.bEvasion = true;
	AcFloatingCombatText::MakeNumber(Evade, YouEvaded);
	FNumber NothingTaken;
	AcFloatingCombatText::MakeNumber(Hit(false, 0), NothingTaken);
	FNumber YouResisted;
	FAcUiCombatHit Resist;
	Resist.bEvasion = true;
	Resist.bText = true;
	Resist.Text = TEXT("You resist the spell cast by Mosswart Shaman");
	AcFloatingCombatText::MakeNumber(Resist, YouResisted);

	const AcFloatingCombatText::FFilters Defaults;
	for (const FNumber* Each : {&TheyResisted, &TheyEvaded, &NothingDealt})
	{
		TestTrue(FString::Printf(TEXT("the defaults show %s over the target"), *Each->Text), IsShown(*Each, Defaults));
	}
	TestFalse(TEXT("Show Misses off hides their resist"),
		IsShown(TheyResisted, Filters(EAcFloatingCombatText::Both, false)));
	TestFalse(TEXT("Incoming Only hides their resist"),
		IsShown(TheyResisted, Filters(EAcFloatingCombatText::IncomingOnly, true)));

	AcFloatingCombatText::FFilters HideEvades;
	HideEvades.bHideEvadesOnTarget = true;
	TestFalse(TEXT("hide target's evades hides Evaded over them"), IsShown(TheyEvaded, HideEvades));
	TestTrue(TEXT("not your evade"), IsShown(YouEvaded, HideEvades));
	TestTrue(TEXT("nor their resist"), IsShown(TheyResisted, HideEvades));

	AcFloatingCombatText::FFilters HideNoDamage;
	HideNoDamage.bHideNoDamageOnTarget = true;
	TestFalse(TEXT("hide 0 damage dealt hides 0 over them"), IsShown(NothingDealt, HideNoDamage));
	TestTrue(TEXT("not a hit on you for nothing"), IsShown(NothingTaken, HideNoDamage));
	TestTrue(TEXT("nor your hit that hurt"), IsShown(Dealt, HideNoDamage));

	AcFloatingCombatText::FFilters HideResists;
	HideResists.bHideResistsOnTarget = true;
	TestFalse(TEXT("hide target's resists hides Resisted over them"), IsShown(TheyResisted, HideResists));
	TestTrue(TEXT("not your resist"), IsShown(YouResisted, HideResists));
	TestTrue(TEXT("nor their evasion"), IsShown(TheyEvaded, HideResists));
	return true;
}

// #2409 (review 25, the user's 1): a hit you deal in its damage type's colour, the rest unchanged.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFloatingCombatTextDamageColorTest,
	"Mattekar.UI.FloatingCombatText.DamageTypeColor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFloatingCombatTextDamageColorTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFloatingCombatTextTests;
	using AcFloatingCombatText::ColorToken;
	const TPair<int32, const TCHAR*> Types[] = {{0x01, TEXT("damage.slashing")}, {0x02, TEXT("damage.piercing")},
		{0x04, TEXT("damage.bludgeoning")}, {0x08, TEXT("damage.cold")}, {0x10, TEXT("damage.fire")},
		{0x20, TEXT("damage.acid")}, {0x40, TEXT("damage.lightning")}, {0x400, TEXT("damage.nether")}};
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::LoadFromDisk();
	TSet<FLinearColor> Distinct;
	for (const TPair<int32, const TCHAR*>& Type : Types)
	{
		FAcUiCombatHit Dealt = Hit(true, 30);
		Dealt.DamageType = Type.Key;
		FNumber Out;
		AcFloatingCombatText::MakeNumber(Dealt, Out);
		TestEqual(FString::Printf(TEXT("a 0x%X hit carries its type"), Type.Key), Out.DamageType, Type.Key);
		TestEqual(FString::Printf(TEXT("and takes %s"), Type.Value), ColorToken(Out.Tone, Out.DamageType), FName(Type.Value));
		TestNotNull(TEXT("which the shipped theme defines"), Theme->Find(Type.Value, false));
		Distinct.Add(Theme->Get(Type.Value, false));
	}
	TestEqual(TEXT("eight types, eight colours"), Distinct.Num(), 8);
	TestEqual(TEXT("no type (a spell hit today) is the neutral fallback"), ColorToken(ETone::Outgoing, 0),
		FName(TEXT("damage.unknown")));
	TestEqual(TEXT("a mixed mask too"), ColorToken(ETone::Outgoing, 0x03), FName(TEXT("damage.unknown")));
	TestEqual(TEXT("and a vital's type"), ColorToken(ETone::Outgoing, 0x80), FName(TEXT("damage.unknown")));
	TestEqual(TEXT("the fallback reads as plain text"), Theme->Get(TEXT("damage.unknown"), false),
		Theme->Get(TEXT("color.text"), false));
	TestEqual(TEXT("a crit keeps the crit colour whatever its type"), ColorToken(ETone::Critical, 0x10),
		FName(TEXT("color.accentStrong")));
	TestEqual(TEXT("a hit on you keeps the incoming colour"), ColorToken(ETone::Incoming, 0x10),
		FName(TEXT("chat.combatIncoming")));
	TestEqual(TEXT("a miss stays muted"), ColorToken(ETone::Miss, 0x10), FName(TEXT("color.textMuted")));
	TestEqual(TEXT("a heal stays positive"), ColorToken(ETone::Heal, 0), FName(TEXT("color.positive")));
	FAcFloatingCombatTextModel Model;
	FNumber Fire;
	FAcUiCombatHit Burn = Hit(true, 30);
	Burn.DamageType = 0x10;
	AcFloatingCombatText::MakeNumber(Burn, Fire);
	Model.Spawn(1, FVector::ZeroVector, Fire);
	TestEqual(TEXT("the live number keeps its type"), Model.GetEntries()[0].DamageType, 0x10);
	return true;
}

// #2409 (review 25: "try having the player's text float downward from their legs/feet area").
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFloatingCombatTextFallFromLegsTest,
	"Mattekar.UI.FloatingCombatText.FallFromLegs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFloatingCombatTextFallFromLegsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFloatingCombatTextTests;
	using FModel = FAcFloatingCombatTextModel;
	const FVector Legs(0.0, 0.0, 45.0);
	FModel Model;
	Model.Spawn(7, Legs, Number(false, TEXT("-4")));
	Model.Spawn(7, Legs, Number(false, TEXT("-5")));
	Model.Spawn(9, FVector(0.0, 0.0, 180.0), Number(true, TEXT("45")));
	FAcFloatingCombatTextEntry OnYou = Model.GetEntries()[0];
	const FAcFloatingCombatTextEntry Stacked = Model.GetEntries()[1];
	FAcFloatingCombatTextEntry FromYou = Model.GetEntries()[2];
	TestTrue(TEXT("a number on you starts where it was spawned (the legs)"), OnYou.AnchorOffset.Equals(Legs));
	TestTrue(TEXT("and hangs below that point"), FModel::PoseFor(OnYou).bBelowAnchor);
	TestEqual(TEXT("centred under you, but for its jitter"), FModel::PoseFor(OnYou).Offset.X, OnYou.JitterX);
	OnYou.Age = OnYou.Life * 0.5f;
	FromYou.Age = FromYou.Life * 0.5f;
	TestTrue(TEXT("it falls (down the screen) as it ages"), FModel::PoseFor(OnYou).Offset.Y > 0.0f);
	OnYou.Age = OnYou.Life;
	TestTrue(TEXT("all the way down by the end"), FMath::IsNearlyEqual(FModel::PoseFor(OnYou).Offset.Y, FModel::RiseUnits));
	TestTrue(TEXT("a number from you still rises"), FModel::PoseFor(FromYou).Offset.Y < 0.0f &&
		!FModel::PoseFor(FromYou).bBelowAnchor);
	TestTrue(TEXT("a stacked number on you sits lower, not higher"),
		FModel::PoseFor(Stacked).Offset.Y > FModel::PoseFor(Model.GetEntries()[0]).Offset.Y);
	return true;
}

// #2409 (review 25, the user's 3): a skull over the creature the killer's line names.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFloatingCombatTextKillingBlowTest,
	"Mattekar.UI.FloatingCombatText.KillingBlow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFloatingCombatTextKillingBlowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFloatingCombatTextTests;
	using FModel = FAcFloatingCombatTextModel;
	constexpr int64 Player = 0x50000001;
	FAcUiCombatHit Killer;
	Killer.bText = true;
	Killer.bOutgoing = true;
	Killer.Text = TEXT("Drudge Skulker's last strength withers before you!");
	const TArray<FString> Candidates = {TEXT("Drudge"), TEXT("Drudge Skulker"), TEXT("Mosswart"), FString()};
	FNumber Skull;
	TestTrue(TEXT("the killer's line makes a skull"), AcFloatingCombatText::MakeKill(Killer, Candidates, Skull));
	TestTrue(TEXT("over the longest name it holds, from you, with no text"), Skull.bKill && Skull.bOutgoing &&
		Skull.Name == TEXT("Drudge Skulker") && Skull.Text.IsEmpty());
	FNumber Unused;
	TestFalse(TEXT("the line is never a number"), AcFloatingCombatText::MakeNumber(Killer, Unused));
	FAcUiCombatHit Victim = Killer;
	Victim.bOutgoing = false;
	Victim.Text = TEXT("The force of Drudge Skulker's assault flattens you!");
	TestFalse(TEXT("the victim's line (yours) makes none"), AcFloatingCombatText::MakeKill(Victim, Candidates, Unused));
	FAcUiCombatHit Resisted = Killer;
	Resisted.bEvasion = true;
	TestFalse(TEXT("nor does a resist"), AcFloatingCombatText::MakeKill(Resisted, Candidates, Unused));
	FAcUiCombatHit Stranger = Killer;
	Stranger.Text = TEXT("Olthoi Queen's last strength withers before you!");
	TestFalse(TEXT("nor a line naming no candidate"), AcFloatingCombatText::MakeKill(Stranger, Candidates, Unused));
	FAcUiCombatHit Plain = Hit(true, 9);
	TestFalse(TEXT("nor a plain hit"), AcFloatingCombatText::MakeKill(Plain, Candidates, Unused));

	// The creatures you hit lately: newest first, one per object, capped, and forgotten after their time.
	FModel Model;
	Model.NoteTarget(TEXT("Drudge Skulker"), 0x80000010);
	Model.Advance(1.0f);
	Model.NoteTarget(TEXT("Mosswart"), 0x80000020);
	Model.NoteTarget(TEXT("Drudge Skulker"), 0x80000011);
	TestEqual(TEXT("three remembered"), Model.GetRecentTargets().Num(), 3);
	TestEqual(TEXT("newest first"), Model.GetRecentTargets()[0].Iid, int64(0x80000011));
	Model.NoteTarget(TEXT("Mosswart"), 0x80000020);
	TestEqual(TEXT("one entry per object"), Model.GetRecentTargets().Num(), 3);
	FAcUiSelection Selection;
	Selection.bValid = true;
	Selection.bHasTarget = true;
	Selection.SelectedIid = 0x80000099;
	Selection.Name = TEXT("Drudge Skulker");
	TestEqual(TEXT("the skull rides the creature of that name you hit last, not the selection"),
		AcFloatingCombatText::ResolveKillAnchor(Skull, Model.GetRecentTargets(), nullptr, Player, Selection, FAcUiRadarState()),
		int64(0x80000011));
	// The selection is noted every frame; another creature of the same name selected never outranks the one you hit.
	Model.NoteSelection(TEXT("Drudge Skulker"), 0x80000077, FVector(1.0, 2.0, 3.0));
	TestEqual(TEXT("a selected namesake never outranks the creature you hit"),
		AcFloatingCombatText::ResolveKillAnchor(Skull, Model.GetRecentTargets(), Model.GetLastSelection(), Player, Selection,
			FAcUiRadarState()), int64(0x80000011));
	TestEqual(TEXT("with nothing of that name hit, the last selection (a one-shot kill)"),
		AcFloatingCombatText::ResolveKillAnchor(Skull, TArrayView<const AcFloatingCombatText::FRecentTarget>(),
			Model.GetLastSelection(), Player, Selection, FAcUiRadarState()), int64(0x80000077));
	TestTrue(TEXT("and it keeps where it was seen"), Model.GetLastSelection()->bHasWorldHead &&
		Model.GetLastSelection()->WorldHead.Equals(FVector(1.0, 2.0, 3.0)));
	TestEqual(TEXT("with none remembered, the selection it names"),
		AcFloatingCombatText::ResolveKillAnchor(Skull, TArrayView<const AcFloatingCombatText::FRecentTarget>(), nullptr, Player,
			Selection, FAcUiRadarState()), Selection.SelectedIid);
	// #10461: Early Auto Target has selected a namesake before the line lands, and the body may be gone.
	Model.NoteSelection(TEXT("Drudge Skulker"), 0x80000078, FVector(9.0, 9.0, 9.0));
	FNumber Known = Skull;
	Known.OtherIid = 0x80000077;
	const int64 KnownAnchor = AcFloatingCombatText::ResolveKillAnchor(Known, Model.GetRecentTargets(), Model.GetLastSelection(),
		Player, Selection, FAcUiRadarState());
	TestEqual(TEXT("the skull goes to the creature that died, not to the new target"), KnownAnchor, int64(0x80000077));
	const AcFloatingCombatText::FRecentTarget* Fallen = Model.FindKnownTarget(KnownAnchor);
	TestTrue(TEXT("and stands where it was last seen"), Fallen && Fallen->WorldHead.Equals(FVector(1.0, 2.0, 3.0)));
	for (int32 Index = 0; Index < AcFloatingCombatText::MaxRecentTargets + 3; ++Index)
	{
		Model.NoteTarget(TEXT("Rat"), 0x80000100 + Index);
	}
	TestEqual(TEXT("capped"), Model.GetRecentTargets().Num(), AcFloatingCombatText::MaxRecentTargets);
	Model.Advance(static_cast<float>(AcFloatingCombatText::RecentTargetSeconds) + 1.0f);
	TestEqual(TEXT("forgotten after their time"), Model.GetRecentTargets().Num(), 0);
	TestNull(TEXT("the last selection too"), Model.GetLastSelection());

	// It shows with the outgoing numbers, lives a little longer, pops and drifts up only a little.
	TestTrue(TEXT("Outgoing Only shows it"), AcFloatingCombatText::IsShown(Skull, Filters(EAcFloatingCombatText::OutgoingOnly, false)));
	TestFalse(TEXT("Incoming Only hides it"), AcFloatingCombatText::IsShown(Skull, Filters(EAcFloatingCombatText::IncomingOnly, true)));
	Model.Spawn(0x80000011, FVector(0.0, 0.0, 120.0), Skull);
	FAcFloatingCombatTextEntry Entry = Model.GetEntries()[0];
	TestTrue(TEXT("a live skull"), Entry.bKill && Entry.Life == FModel::KillLife);
	TestEqual(TEXT("it pops at spawn"), FModel::PoseFor(Entry).Scale, FModel::CriticalPopScale);
	TestEqual(TEXT("centred, no jitter"), FModel::PoseFor(Entry).Offset.X, 0.0f);
	Entry.Age = Entry.Life;
	TestTrue(TEXT("and drifts up only a little, from over the nameplate"),
		FMath::IsNearlyEqual(-FModel::PoseFor(Entry).Offset.Y, FModel::KillLiftUnits + FModel::KillRiseUnits));
	// Seen live: the creature's object is gone when its killer line lands, so the skull stands where it fell.
	Model.NoteTarget(TEXT("Drudge Skulker"), 0x80000200);
	TestFalse(TEXT("a new target has no place yet"), Model.FindRecentTarget(0x80000200)->bHasWorldHead);
	const FVector Fell(100.0, 200.0, 150.0);
	Model.SetTargetHead(0x80000200, Fell);
	Model.NoteTarget(TEXT("Drudge Skulker"), 0x80000200);
	TestTrue(TEXT("hit again, it keeps where it was seen"), Model.FindRecentTarget(0x80000200)->bHasWorldHead &&
		Model.FindRecentTarget(0x80000200)->WorldHead.Equals(Fell));
	TestNull(TEXT("an object never hit is not remembered"), Model.FindRecentTarget(0x80000999));
	Model.SpawnAtWorld(0x80000200, Fell, Skull);
	TestTrue(TEXT("a skull at that point needs no actor"), Model.GetEntries().Last().bWorldFixed &&
		Model.GetEntries().Last().AnchorOffset.Equals(Fell));
	Model.Clear();
	TestTrue(TEXT("Clear forgets the targets too"), Model.GetRecentTargets().IsEmpty() && !Model.GetLastSelection());
	return true;
}

// #2409 slice B (protocol v129): an area spell's hits each name the creature they struck (the bridge pairs the
// line with its projectile), so three namesakes under one volley get three numbers, not three on the selection.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFloatingCombatTextSpellObjectTest,
	"Mattekar.UI.FloatingCombatText.SpellObject",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFloatingCombatTextSpellObjectTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFloatingCombatTextTests;
	constexpr int64 Player = 0x50000001;
	FAcUiSelection Selection;
	Selection.bValid = true;
	Selection.bHasTarget = true;
	Selection.SelectedIid = 0x80003D1A;
	Selection.Name = TEXT("Mud Golem");
	FAcUiRadarState Radar;
	Radar.bValid = true;
	Radar.Contacts = {Contact(0x80003D1A, TEXT("Mud Golem"), 5.0), Contact(0x80003D1C, TEXT("Mud Golem"), 3.7),
		Contact(0x8000224D, TEXT("Mud Golem"), 6.5)};

	FAcUiCombatHit Volley = Hit(true, 28, false, TEXT("Mud Golem"));
	Volley.DamageType = 0x10;
	Volley.OtherIid = 0x8000224D;
	FNumber Out;
	TestTrue(TEXT("a spell hit is a number"), AcFloatingCombatText::MakeNumber(Volley, Out));
	TestEqual(TEXT("that names its creature"), Out.OtherIid, int64(0x8000224D));
	TestEqual(TEXT("it rides that creature, not the selected namesake"),
		AcFloatingCombatText::ResolveAnchor(Out, Player, false, Selection, Radar), int64(0x8000224D));
	TestEqual(TEXT("in its damage type's colour"), AcFloatingCombatText::ColorToken(Out.Tone, Out.DamageType),
		FName(TEXT("damage.fire")));
	Volley.OtherIid = 0;
	TestTrue(TEXT("a hit naming no object"), AcFloatingCombatText::MakeNumber(Volley, Out));
	TestEqual(TEXT("still rides the selection of its name"),
		AcFloatingCombatText::ResolveAnchor(Out, Player, false, Selection, Radar), Selection.SelectedIid);

	// The killer's line: the object decides, even when no candidate name is in the line.
	FAcUiCombatHit Killer;
	Killer.bText = true;
	Killer.bOutgoing = true;
	Killer.Text = TEXT("Your assault sends Mud Golem to an icy death!");
	Killer.OtherIid = 0x80003D1C;
	FNumber Skull;
	TestTrue(TEXT("a skull with no candidate names"), AcFloatingCombatText::MakeKill(Killer, TArray<FString>(), Skull));
	TestEqual(TEXT("over the creature the spell struck"),
		AcFloatingCombatText::ResolveKillAnchor(Skull, TArrayView<const AcFloatingCombatText::FRecentTarget>(), nullptr,
			Player, Selection, Radar), int64(0x80003D1C));
	FAcFloatingCombatTextModel Model;
	Model.NoteTarget(TEXT("Mud Golem"), 0x80003D1A);
	TestEqual(TEXT("not the namesake you hit last"),
		AcFloatingCombatText::ResolveKillAnchor(Skull, Model.GetRecentTargets(), nullptr, Player, Selection, Radar),
		int64(0x80003D1C));
	Killer.OtherIid = 0;
	TestFalse(TEXT("with neither, no skull"), AcFloatingCombatText::MakeKill(Killer, TArray<FString>(), Skull));
	return true;
}

#endif
