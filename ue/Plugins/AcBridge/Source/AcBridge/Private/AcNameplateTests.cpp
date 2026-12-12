#include "AcNameplateModel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNameplateDomain.h"
#include "MattekarPlayerSettings.h"

#include "Misc/AutomationTest.h"

// #2340: the nameplates' pure rules -- what health is known, whose plate is wanted and when it shows,
// the smoothed sight line and its trace budget, and which plates are laid out with what fade. No
// viewport: the domain only traces, projects and paints what these decide.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNameplateHealthCacheTest,
	"Mattekar.UI.Nameplates.HealthCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNameplateHealthCacheTest::RunTest(const FString&)
{
	using namespace AcNameplates;
	const int64 Drudge = 0x80001001;
	const int64 Other = 0x80001002;
	const TSet<int64> Roster = {Drudge, Other};
	FHealthCache Cache;

	// Live while it is the selection.
	Cache.ReportLive(Drudge, 0.6f, 10.0);
	Cache.EndFrame(10.0, Roster);
	const FHealth* Known = Cache.Find(Drudge);
	if (!TestNotNull(TEXT("the selection's health is known"), Known))
	{
		return false;
	}
	TestTrue(TEXT("and live"), Known->bLive);
	TestEqual(TEXT("at its fraction"), Known->Fraction, 0.6f);
	TestNull(TEXT("nothing is known of a creature never selected"), Cache.Find(Other));

	// A new reading moves it.
	Cache.ReportLive(Drudge, 0.4f, 11.0);
	Cache.EndFrame(11.0, Roster);
	TestEqual(TEXT("the live bar follows the selection's health"), Cache.Find(Drudge)->Fraction, 0.4f);

	// Deselected: remembered, stale, at the last value.
	Cache.ReportLive(Other, 1.0f, 12.0);
	Cache.EndFrame(12.0, Roster);
	Known = Cache.Find(Drudge);
	if (!TestNotNull(TEXT("a deselected creature's health is remembered"), Known))
	{
		return false;
	}
	TestFalse(TEXT("as stale"), Known->bLive);
	TestEqual(TEXT("at its last value"), Known->Fraction, 0.4f);
	TestTrue(TEXT("the new selection is live"), Cache.Find(Other)->bLive);

	// Expiry: 30 s after it was last live.
	Cache.EndFrame(11.0 + FHealthCache::StaleSeconds - 0.5, Roster);
	TestNotNull(TEXT("still remembered just under 30 s"), Cache.Find(Drudge));
	Cache.EndFrame(11.0 + FHealthCache::StaleSeconds + 0.5, Roster);
	TestNull(TEXT("forgotten after 30 s"), Cache.Find(Drudge));

	// Leaving the roster forgets a remembered value at once; a live one stays.
	Cache.ReportLive(Drudge, 0.5f, 50.0);
	Cache.EndFrame(50.0, Roster);
	Cache.ReportLive(Other, 0.7f, 51.0);
	Cache.EndFrame(51.0, TSet<int64>{Other});
	TestNull(TEXT("a remembered creature that left the roster is forgotten"), Cache.Find(Drudge));
	Cache.ReportLive(Other, 0.7f, 52.0);
	Cache.EndFrame(52.0, TSet<int64>());
	TestNotNull(TEXT("a live reading (a fellow out of range) stays off the roster"), Cache.Find(Other));

	// A gap in the roster (no valid roster) proves no one left: only the age forgets.
	Cache.ReportLive(Drudge, 0.5f, 60.0);
	Cache.EndFrame(60.0, Roster);
	Cache.EndFrame(61.0, TSet<int64>(), /*bRosterValid*/ false);
	TestNotNull(TEXT("a roster gap keeps remembered health"), Cache.Find(Drudge));
	Cache.EndFrame(60.0 + FHealthCache::StaleSeconds + 0.5, TSet<int64>(), false);
	TestNull(TEXT("the age still forgets it during a gap"), Cache.Find(Drudge));

	// Bridge lost.
	Cache.Clear();
	TestEqual(TEXT("cleared on bridge loss"), Cache.Num(), 0);
	Cache.ReportLive(0, 0.5f, 60.0);
	Cache.EndFrame(60.0, Roster);
	TestEqual(TEXT("no entry for iid 0"), Cache.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNameplatePolicyTest,
	"Mattekar.UI.Nameplates.Policy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNameplatePolicyTest::RunTest(const FString&)
{
	using namespace AcNameplates;
	TestTrue(TEXT("attackable is Hostile"), ClassifyGroup(EAcNameplateRelation::Hostile, false) == EGroup::Hostile);
	TestTrue(TEXT("a player is Player"), ClassifyGroup(EAcNameplateRelation::Player, false) == EGroup::Player);
	TestTrue(TEXT("neither is NPC"), ClassifyGroup(EAcNameplateRelation::Npc, false) == EGroup::Npc);
	TestTrue(TEXT("an unread relation answers no toggle"), ClassifyGroup(EAcNameplateRelation::Unknown, false) == EGroup::None);
	TestTrue(TEXT("a fellow counts as a Player"), ClassifyGroup(EAcNameplateRelation::Player, true) == EGroup::Player);
	TestTrue(TEXT("an attackable fellow (PK) still counts as a Player"),
		ClassifyGroup(EAcNameplateRelation::Hostile, true) == EGroup::Player);

	struct FRow
	{
		bool bHostiles;
		bool bPlayers;
		bool bNpcs;
	};
	const FRow Rows[] = {
		{true, false, false}, {false, true, false}, {false, false, true}, {true, true, true}, {false, false, false},
	};
	for (const FRow& Row : Rows)
	{
		FToggles Toggles;
		Toggles.bHostiles = Row.bHostiles;
		Toggles.bPlayers = Row.bPlayers;
		Toggles.bNpcs = Row.bNpcs;
		const FString Case = FString::Printf(TEXT("H%d P%d N%d"), Row.bHostiles, Row.bPlayers, Row.bNpcs);
		TestEqual(Case + TEXT(": hostile"), IsWanted(EGroup::Hostile, Toggles, false), Row.bHostiles);
		TestEqual(Case + TEXT(": player"), IsWanted(EGroup::Player, Toggles, false), Row.bPlayers);
		TestEqual(Case + TEXT(": NPC"), IsWanted(EGroup::Npc, Toggles, false), Row.bNpcs);
		TestFalse(Case + TEXT(": unknown relation"), IsWanted(EGroup::None, Toggles, false));
		// The user's 8: the selection always has a plate while plates are on, whatever it is.
		const bool bOn = Row.bHostiles || Row.bPlayers || Row.bNpcs;
		for (const EGroup Group : {EGroup::Hostile, EGroup::Player, EGroup::Npc, EGroup::None})
		{
			TestEqual(Case + TEXT(": the selection"), IsWanted(Group, Toggles, true), bOn);
		}
	}
	const FToggles Defaults;
	TestTrue(TEXT("by default hostiles only"), Defaults.bHostiles && !Defaults.bPlayers && !Defaults.bNpcs);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNameplateVisibilityTest,
	"Mattekar.UI.Nameplates.Visibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNameplateVisibilityTest::RunTest(const FString&)
{
	using namespace AcNameplates;
	using EMode = EAcNameplateVisibility;
	// Always: through walls, hurt or not, health known or not.
	TestTrue(TEXT("Always: blocked, unknown health"), PassesVisibility(EMode::Always, false, false, 0.0f));
	// Line of Sight.
	TestTrue(TEXT("Line of Sight: clear"), PassesVisibility(EMode::LineOfSight, true, false, 0.0f));
	TestFalse(TEXT("Line of Sight: blocked"), PassesVisibility(EMode::LineOfSight, false, true, 0.5f));
	// When Hurt: known health under full; unknown health is not hurt.
	TestTrue(TEXT("When Hurt: hurt, behind a wall"), PassesVisibility(EMode::WhenHurt, false, true, 0.5f));
	TestFalse(TEXT("When Hurt: full"), PassesVisibility(EMode::WhenHurt, true, true, 1.0f));
	TestFalse(TEXT("When Hurt: unknown"), PassesVisibility(EMode::WhenHurt, true, false, 0.0f));
	TestTrue(TEXT("When Hurt: one point off a thousand"), PassesVisibility(EMode::WhenHurt, true, true, 999.0f / 1000.0f));
	// Line of Sight and Hurt (the default): both.
	TestTrue(TEXT("both: clear and hurt"), PassesVisibility(EMode::LineOfSightAndHurt, true, true, 0.3f));
	TestFalse(TEXT("both: clear, unhurt"), PassesVisibility(EMode::LineOfSightAndHurt, true, true, 1.0f));
	TestFalse(TEXT("both: clear, unknown"), PassesVisibility(EMode::LineOfSightAndHurt, true, false, 0.0f));
	TestFalse(TEXT("both: hurt, blocked"), PassesVisibility(EMode::LineOfSightAndHurt, false, true, 0.3f));
	TestTrue(TEXT("traces only for the sight modes"), NeedsSight(EMode::LineOfSight) &&
		NeedsSight(EMode::LineOfSightAndHurt) && !NeedsSight(EMode::Always) && !NeedsSight(EMode::WhenHurt));

	// The sight line's hysteresis: the first trace decides; one opposite answer does not flip it.
	FSight Sight;
	Sight.Observe(true);
	TestTrue(TEXT("a first clear trace shows at once"), Sight.bKnown && Sight.bInSight);
	Sight.Observe(false);
	TestTrue(TEXT("one blocked trace does not hide it"), Sight.bInSight);
	Sight.Observe(true);
	Sight.Observe(false);
	TestTrue(TEXT("an interrupted run starts over"), Sight.bInSight);
	Sight.Observe(false);
	TestFalse(TEXT("two blocked in a row hide it"), Sight.bInSight);
	Sight.Observe(true);
	TestFalse(TEXT("one clear trace does not bring it back"), Sight.bInSight);
	Sight.Observe(true);
	TestTrue(TEXT("two clear in a row do"), Sight.bInSight);
	FSight Blocked;
	Blocked.Observe(false);
	TestTrue(TEXT("a first blocked trace hides at once"), Blocked.bKnown && !Blocked.bInSight);

	// The budget: least recently traced first, never-traced first of all, ties nearest first.
	TArray<uint64> Frames = {0, 0, 0, 0, 0};
	TArray<int32> Picks = PickTraces(Frames, 2);
	TestEqual(TEXT("the budget caps the traces"), Picks.Num(), 2);
	TestTrue(TEXT("ties go nearest first"), Picks.Num() == 2 && Picks[0] == 0 && Picks[1] == 1);
	int32 Frame = 1;
	TSet<int32> Seen;
	for (int32 Round = 0; Round < 3; ++Round, ++Frame)
	{
		for (const int32 Pick : PickTraces(Frames, 2))
		{
			Frames[Pick] = static_cast<uint64>(Frame);
			Seen.Add(Pick);
		}
	}
	TestEqual(TEXT("three frames of two reach all five"), Seen.Num(), 5);
	TestEqual(TEXT("a budget past the count traces each once"), PickTraces(Frames, 8).Num(), 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNameplateLayoutTest,
	"Mattekar.UI.Nameplates.Layout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNameplateLayoutTest::RunTest(const FString&)
{
	using namespace AcNameplates;
	// Fade endpoints: at 40 m the band is 10 m (30 m full, 40 m gone); at 100 m still 10 m; at 10 m a quarter.
	TestEqual(TEXT("40 m: full at 30 m"), DistanceOpacity(30.0f, 40.0f), 1.0f);
	TestEqual(TEXT("40 m: half at 35 m"), DistanceOpacity(35.0f, 40.0f), 0.5f);
	TestEqual(TEXT("40 m: gone at 40 m"), DistanceOpacity(40.0f, 40.0f), 0.0f);
	TestEqual(TEXT("100 m: full at 90 m"), DistanceOpacity(90.0f, 100.0f), 1.0f);
	TestEqual(TEXT("10 m: full at 7.5 m"), DistanceOpacity(7.5f, 10.0f), 1.0f);
	TestEqual(TEXT("10 m: gone past it"), DistanceOpacity(12.0f, 10.0f), 0.0f);

	// Distance cap and the nearest-N cap.
	TArray<FCandidate> Candidates;
	for (int32 Index = 0; Index < 30; ++Index)
	{
		Candidates.Add({0x80002000 + Index, 1.0f + Index, false});
	}
	TArray<FPlacedPlate> Placed = Layout(Candidates, 40.0f, 20);
	TestEqual(TEXT("the nearest 20 of 30 in range"), Placed.Num(), 20);
	TestTrue(TEXT("nearest first"), Placed.Num() == 20 && Placed[0].CandidateIndex == 0 &&
		Placed.Last().CandidateIndex == 19);
	Placed = Layout(Candidates, 10.0f, 20);
	TestEqual(TEXT("only those inside 10 m (1-9 m)"), Placed.Num(), 9);

	// The selection: past the cap and past the distance, at full opacity, not counted against the cap.
	Candidates.Add({0x80003000, 120.0f, true});
	Placed = Layout(Candidates, 40.0f, 20);
	TestEqual(TEXT("the selection is extra"), Placed.Num(), 21);
	const FPlacedPlate* Selected = Placed.FindByPredicate([&Candidates](const FPlacedPlate& Plate)
	{
		return Candidates[Plate.CandidateIndex].bSelected;
	});
	TestTrue(TEXT("the selection has a plate at full opacity"), Selected && Selected->Opacity == 1.0f);
	Placed = Layout(TArray<FCandidate>(), 40.0f, 20);
	TestEqual(TEXT("nothing to lay out"), Placed.Num(), 0);
	return true;
}

// #2394: the screen-space declutter. Plates are 80 x 20 layout units; the boxes come nearest first.

static AcNameplates::FPlateBox AcDeclutterBox(int64 Iid, float Left, float Top, bool bSelected = false)
{
	return AcNameplates::FPlateBox{Iid, Left, Top, 80.0f, 20.0f, bSelected};
}

/** Whether any two shown plates, at their slots, overlap on screen. */
static bool AcDeclutterAnyOverlap(const TArray<AcNameplates::FPlateBox>& Boxes,
	const TArray<AcNameplates::FDeclutterSlot>& Slots)
{
	for (int32 First = 0; First < Boxes.Num(); ++First)
	{
		for (int32 Second = First + 1; Second < Boxes.Num(); ++Second)
		{
			if (Slots[First].bDropped || Slots[Second].bDropped)
			{
				continue;
			}
			const AcNameplates::FPlateBox& A = Boxes[First];
			const AcNameplates::FPlateBox& B = Boxes[Second];
			const float ATop = A.Top - AcNameplates::FDeclutter::LiftFor(A.Height, Slots[First].Step);
			const float BTop = B.Top - AcNameplates::FDeclutter::LiftFor(B.Height, Slots[Second].Step);
			if (A.Left < B.Left + B.Width && B.Left < A.Left + A.Width && ATop < BTop + B.Height &&
				BTop < ATop + A.Height)
			{
				return true;
			}
		}
	}
	return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNameplateDeclutterSeparatesTest,
	"Mattekar.UI.Nameplates.Declutter.SeparatesOverlapping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNameplateDeclutterSeparatesTest::RunTest(const FString&)
{
	using namespace AcNameplates;
	FDeclutter Declutter;
	// Three creatures in a huddle: their plates' true places overlap.
	const TArray<FPlateBox> Boxes = {AcDeclutterBox(1, 0.0f, 100.0f), AcDeclutterBox(2, 30.0f, 100.0f),
		AcDeclutterBox(3, -20.0f, 100.0f)};
	const TArray<FDeclutterSlot> Slots = Declutter.Place(Boxes);
	if (!TestEqual(TEXT("a slot per plate"), Slots.Num(), 3))
	{
		return false;
	}
	TestTrue(TEXT("all three show"), !Slots[0].bDropped && !Slots[1].bDropped && !Slots[2].bDropped);
	TestEqual(TEXT("the nearest keeps its true place"), Slots[0].Step, 0);
	TestEqual(TEXT("the next lifts one step"), Slots[1].Step, 1);
	TestEqual(TEXT("the farthest lifts two"), Slots[2].Step, 2);
	TestFalse(TEXT("no two plates overlap"), AcDeclutterAnyOverlap(Boxes, Slots));
	TestEqual(TEXT("a step is the plate's height plus the gap"), FDeclutter::LiftFor(20.0f, 2), 44.0f);

	// Plates apart stay where they are.
	FDeclutter Apart;
	const TArray<FDeclutterSlot> ApartSlots = Apart.Place({AcDeclutterBox(1, 0.0f, 100.0f),
		AcDeclutterBox(2, 200.0f, 100.0f)});
	TestTrue(TEXT("plates that don't touch stay at their true places"),
		ApartSlots[0].Step == 0 && ApartSlots[1].Step == 0 && !ApartSlots[1].bDropped);
	TestEqual(TEXT("nothing to place"), Apart.Place(TArray<FPlateBox>()).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNameplateDeclutterSelectionTest,
	"Mattekar.UI.Nameplates.Declutter.SelectionKeepsPlace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNameplateDeclutterSelectionTest::RunTest(const FString&)
{
	using namespace AcNameplates;
	FDeclutter Declutter;
	// The selection is the farthest of three in one spot: it still keeps its true place, the nearer two lift.
	TArray<FPlateBox> Boxes = {AcDeclutterBox(1, 0.0f, 100.0f), AcDeclutterBox(2, 0.0f, 100.0f),
		AcDeclutterBox(3, 0.0f, 100.0f, /*bSelected*/ true)};
	TArray<FDeclutterSlot> Slots = Declutter.Place(Boxes);
	TestTrue(TEXT("the selection keeps its true place"), Slots[2].Step == 0 && !Slots[2].bDropped);
	TestEqual(TEXT("the nearest other lifts one step"), Slots[0].Step, 1);
	TestEqual(TEXT("the next lifts two"), Slots[1].Step, 2);
	TestFalse(TEXT("no two plates overlap"), AcDeclutterAnyOverlap(Boxes, Slots));

	// In a crowd too big to fit, the selection still shows at its place.
	Boxes.Reset();
	for (int32 Index = 0; Index < 8; ++Index)
	{
		Boxes.Add(AcDeclutterBox(10 + Index, 0.0f, 100.0f, Index == 7));
	}
	Slots = Declutter.Place(Boxes);
	TestTrue(TEXT("the selection wins in a crowd"), Slots[7].Step == 0 && !Slots[7].bDropped);

	// Selecting a lifted plate's creature puts its plate back at its true place at once.
	Boxes = {AcDeclutterBox(1, 0.0f, 100.0f), AcDeclutterBox(2, 0.0f, 100.0f)};
	FDeclutter Reselect;
	Slots = Reselect.Place(Boxes);
	TestEqual(TEXT("before: the farther plate is lifted"), Slots[1].Step, 1);
	Boxes[1].bSelected = true;
	Slots = Reselect.Place(Boxes);
	TestEqual(TEXT("selected: it drops to its true place"), Slots[1].Step, 0);
	TestEqual(TEXT("and the other lifts"), Slots[0].Step, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNameplateDeclutterDropTest,
	"Mattekar.UI.Nameplates.Declutter.DropsWhatCannotFit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNameplateDeclutterDropTest::RunTest(const FString&)
{
	using namespace AcNameplates;
	FDeclutter Declutter;
	// One spot, more plates than its steps: the nearest MaxSteps + 1 show, the farther are dropped.
	TArray<FPlateBox> Boxes;
	for (int32 Index = 0; Index < FDeclutter::MaxSteps + 3; ++Index)
	{
		Boxes.Add(AcDeclutterBox(1 + Index, 0.0f, 100.0f));
	}
	const TArray<FDeclutterSlot> Slots = Declutter.Place(Boxes);
	for (int32 Index = 0; Index <= FDeclutter::MaxSteps; ++Index)
	{
		TestTrue(*FString::Printf(TEXT("plate %d shows at step %d"), Index, Index),
			!Slots[Index].bDropped && Slots[Index].Step == Index);
	}
	for (int32 Index = FDeclutter::MaxSteps + 1; Index < Slots.Num(); ++Index)
	{
		TestTrue(*FString::Printf(TEXT("the farther plate %d is dropped"), Index), Slots[Index].bDropped);
	}
	TestFalse(TEXT("what shows doesn't overlap"), AcDeclutterAnyOverlap(Boxes, Slots));

	// At the top of the screen a plate never lifts off it: it drops, and so holds no slot that would push a
	// farther plate (D, partly above the top at its true place) out of the way.
	FDeclutter AtTop;
	const TArray<FPlateBox> TopBoxes = {AcDeclutterBox(1, 0.0f, 15.0f), AcDeclutterBox(2, 30.0f, 15.0f),
		AcDeclutterBox(3, 100.0f, -5.0f)};
	const TArray<FDeclutterSlot> TopSlots = AtTop.Place(TopBoxes, /*ScreenTop*/ 0.0f);
	TestTrue(TEXT("the nearest stays at its place"), !TopSlots[0].bDropped && TopSlots[0].Step == 0);
	TestTrue(TEXT("one that would lift off the top is dropped"), TopSlots[1].bDropped);
	TestTrue(TEXT("and doesn't displace a farther plate"), !TopSlots[2].bDropped && TopSlots[2].Step == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNameplateDeclutterStableTest,
	"Mattekar.UI.Nameplates.Declutter.StableUnderSmallMoves",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNameplateDeclutterStableTest::RunTest(const FString&)
{
	using namespace AcNameplates;
	// A at 0..80; B's step 0 is free once B is 2 (the gap) past A's right edge, at 82, and settles back
	// down only once it is clear by the hysteresis too, at 86.
	FDeclutter Declutter;
	TArray<FPlateBox> Boxes = {AcDeclutterBox(1, 0.0f, 100.0f), AcDeclutterBox(2, 40.0f, 100.0f)};
	TestEqual(TEXT("overlapping: B lifts"), Declutter.Place(Boxes)[1].Step, 1);
	Boxes[1].Left = 83.0f;
	TestEqual(TEXT("B barely clear: it stays lifted"), Declutter.Place(Boxes)[1].Step, 1);
	Boxes[1].Left = 81.0f;
	TestEqual(TEXT("back a little: still lifted"), Declutter.Place(Boxes)[1].Step, 1);
	Boxes[1].Left = 90.0f;
	TestEqual(TEXT("clear by the hysteresis: B settles"), Declutter.Place(Boxes)[1].Step, 0);
	Boxes[1].Left = 83.0f;
	TestEqual(TEXT("barely clear again: it stays down"), Declutter.Place(Boxes)[1].Step, 0);

	// Two creatures at about the same distance trading places in the near-to-far order keep their slots.
	FDeclutter Swap;
	const FPlateBox Ann = AcDeclutterBox(1, 0.0f, 100.0f);
	const FPlateBox Bob = AcDeclutterBox(2, 10.0f, 98.0f);
	TArray<FDeclutterSlot> Slots = Swap.Place({Ann, Bob});
	TestTrue(TEXT("first frame: Ann at her place, Bob lifted"), Slots[0].Step == 0 && Slots[1].Step == 1);
	Slots = Swap.Place({Bob, Ann});
	TestTrue(TEXT("Bob now a hair nearer: no swap"), Slots[0].Step == 1 && Slots[1].Step == 0);
	Slots = Swap.Place({Ann, Bob});
	TestTrue(TEXT("and back: still no swap"), Slots[0].Step == 0 && Slots[1].Step == 1);

	// A dropped plate comes back only once a step is clear by the hysteresis.
	FDeclutter Crowd;
	Boxes.Reset();
	for (int32 Index = 0; Index <= FDeclutter::MaxSteps; ++Index)
	{
		Boxes.Add(AcDeclutterBox(1 + Index, 0.0f, 100.0f));
	}
	Boxes.Add(AcDeclutterBox(99, 0.0f, 100.0f));
	const int32 Last = Boxes.Num() - 1;
	TestTrue(TEXT("the fifth is dropped"), Crowd.Place(Boxes)[Last].bDropped);
	Boxes[Last].Left = 83.0f;
	TestTrue(TEXT("barely clear: it stays dropped"), Crowd.Place(Boxes)[Last].bDropped);
	Boxes[Last].Left = 90.0f;
	Slots = Crowd.Place(Boxes);
	TestTrue(TEXT("clear by the hysteresis: it shows at its true place"),
		!Slots[Last].bDropped && Slots[Last].Step == 0);
	Boxes[Last].Left = 83.0f;
	TestFalse(TEXT("barely clear again: it keeps showing"), Crowd.Place(Boxes)[Last].bDropped);

	// Forgetting (bridge loss): the crowd is placed afresh, the fifth dropped again.
	Crowd.Clear();
	Boxes[Last].Left = 0.0f;
	TestTrue(TEXT("after Clear the crowd is placed afresh"), Crowd.Place(Boxes)[Last].bDropped);
	return true;
}

static bool AcRectInside(const AcNameplates::FPlateRect& Inner, const AcNameplates::FPlateRect& Outer)
{
	return Inner.Left >= Outer.Left && Inner.Top >= Outer.Top && Inner.Left + Inner.Width <= Outer.Left + Outer.Width &&
		Inner.Top + Inner.Height <= Outer.Top + Outer.Height;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNameplateShapeNoPlateTest,
	"Mattekar.UI.Nameplates.Shape.TextAndKeylinedBarNoPlate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNameplateShapeNoPlateTest::RunTest(const FString&)
{
	using namespace AcNameplates;
	// #2411 (review 25): by default no plate, just the name over a keylined bar; the box is what shows.
	const FPlateShape Shape = ShapePlate(80.0f, 16.0f, /*bHealthKnown*/ true, /*bBackground*/ false);
	TestFalse(TEXT("no plate behind the name and the bar"), Shape.bBackground);
	TestTrue(TEXT("the bar shows with known health"), Shape.bBar);
	TestEqual(TEXT("the name spans the box: no padding around it"), Shape.Width, 82.0f);
	TestTrue(TEXT("the name is at the top, centred"), Shape.Text.Top == 0.0f && Shape.Text.Left == 1.0f);
	TestTrue(TEXT("the keyline rings the track by a unit on every side"),
		Shape.Keyline.Left == Shape.Bar.Left - 1.0f && Shape.Keyline.Top == Shape.Bar.Top - 1.0f &&
		Shape.Keyline.Width == Shape.Bar.Width + 2.0f && Shape.Keyline.Height == Shape.Bar.Height + 2.0f);
	TestEqual(TEXT("the track is as wide as the name"), Shape.Bar.Width, 80.0f);
	TestTrue(TEXT("the keyline sits below the name"), Shape.Keyline.Top >= Shape.Text.Top + Shape.Text.Height);
	const FPlateRect Box{0.0f, 0.0f, Shape.Width, Shape.Height};
	TestTrue(TEXT("the name is inside the box"), AcRectInside(Shape.Text, Box));
	TestTrue(TEXT("the keyline is inside the box"), AcRectInside(Shape.Keyline, Box));
	TestEqual(TEXT("the box ends at the keyline's bottom"), Shape.Height, Shape.Keyline.Top + Shape.Keyline.Height);

	// A short name keeps a readable bar: the box widens to the keyline, the name centred over it.
	const FPlateShape Short = ShapePlate(20.0f, 16.0f, true, false);
	TestEqual(TEXT("a short name's box is the keylined bar's width"), Short.Width, 50.0f);
	TestEqual(TEXT("the name centred over it"), Short.Text.Left, 15.0f);
	TestEqual(TEXT("its keyline starts at the box's edge"), Short.Keyline.Left, 0.0f);

	// An outlined name draws its outline outside its measured extent: the box covers it, and the bar sits clear below.
	const FPlateShape Outlined = ShapePlate(80.0f, 16.0f, true, false, /*TextOutline*/ 1.0f);
	const FPlateRect OutlinedBox{0.0f, 0.0f, Outlined.Width, Outlined.Height};
	const FPlateRect TextWithOutline{Outlined.Text.Left - 1.0f, Outlined.Text.Top - 1.0f, Outlined.Text.Width + 2.0f,
		Outlined.Text.Height + 2.0f};
	TestTrue(TEXT("the name's outline is inside the box"), AcRectInside(TextWithOutline, OutlinedBox));
	TestTrue(TEXT("the keyline starts below the outline"),
		Outlined.Keyline.Top >= TextWithOutline.Top + TextWithOutline.Height);
	TestTrue(TEXT("and the box still fits the content exactly"), Outlined.Width == 82.0f && Outlined.Height == 25.0f);

	// Slate snaps the outline to whole pixels: at a 0.625 layout scale a 1-unit outline covers 1.6 units, and the box
	// grows to match.
	const float Snapped = OutlineExtent(1, 0.625f);
	TestTrue(FString::Printf(TEXT("a snapped outline at 0.625 is 1.6 units (%.3f)"), Snapped),
		FMath::IsNearlyEqual(Snapped, 1.6f));
	TestTrue(TEXT("at 1.0 it is 1 unit, and none without an outline"),
		OutlineExtent(1, 1.0f) == 1.0f && OutlineExtent(0, 0.625f) == 0.0f);
	const FPlateShape Scaled = ShapePlate(80.0f, 16.0f, true, false, Snapped);
	constexpr float Tolerance = 0.001f;
	TestTrue(TEXT("the snapped outline is inside the box"), Scaled.Text.Left + Tolerance >= Snapped &&
		Scaled.Text.Top + Tolerance >= Snapped && Scaled.Text.Left + Scaled.Text.Width + Snapped <= Scaled.Width + Tolerance &&
		Scaled.Keyline.Top + Tolerance >= Scaled.Text.Top + Scaled.Text.Height + Snapped);

	// No known health: the name alone, and the box is the name's.
	const FPlateShape NameOnly = ShapePlate(60.0f, 16.0f, false, false);
	TestFalse(TEXT("no bar without known health"), NameOnly.bBar);
	TestTrue(TEXT("the box is the name alone"), NameOnly.Width == 60.0f && NameOnly.Height == 16.0f);
	TestEqual(TEXT("and no keyline"), NameOnly.Keyline.Width, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNameplateShapeBackgroundTest,
	"Mattekar.UI.Nameplates.Shape.DiagnosticBackgroundIsTheOldPlate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNameplateShapeBackgroundTest::RunTest(const FString&)
{
	using namespace AcNameplates;
	// ac.NameplateBackground 1: #2340's plate, padded 6 x 2 around the name and an unkeylined bar.
	const FPlateShape Shape = ShapePlate(80.0f, 16.0f, true, /*bBackground*/ true);
	TestTrue(TEXT("the plate is drawn"), Shape.bBackground);
	TestTrue(TEXT("its size is #2340's"), Shape.Width == 92.0f && Shape.Height == 25.0f);
	TestTrue(TEXT("the name inside its padding"), Shape.Text.Left == 6.0f && Shape.Text.Top == 2.0f);
	TestTrue(TEXT("the bar where it was"), Shape.Bar.Left == 6.0f && Shape.Bar.Top == 20.0f && Shape.Bar.Width == 80.0f);
	TestEqual(TEXT("no keyline on the plate"), Shape.Keyline.Width, 0.0f);
	TestTrue(TEXT("the plate is larger than the content alone"),
		Shape.Width > ShapePlate(80.0f, 16.0f, true, false).Width &&
		Shape.Height > ShapePlate(80.0f, 16.0f, true, false).Height);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNameplateShapeDeclutterTest,
	"Mattekar.UI.Nameplates.Shape.StacksWithoutPlate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNameplateShapeDeclutterTest::RunTest(const FString&)
{
	using namespace AcNameplates;
	// Three plate-less plates over one huddle stack as before: each step is the visible content's height plus the gap.
	const FPlateShape Shape = ShapePlate(70.0f, 16.0f, true, false);
	TArray<FPlateBox> Boxes;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Boxes.Add({1 + Index, Index * 10.0f, 100.0f, Shape.Width, Shape.Height, false});
	}
	FDeclutter Declutter;
	const TArray<FDeclutterSlot> Slots = Declutter.Place(Boxes);
	TestTrue(TEXT("all three show, stacked"), Slots[0].Step == 0 && Slots[1].Step == 1 && Slots[2].Step == 2 &&
		!Slots[2].bDropped);
	TestFalse(TEXT("none overlap"), AcDeclutterAnyOverlap(Boxes, Slots));
	TestEqual(TEXT("a step is the content's height plus the gap"), FDeclutter::LiftFor(Shape.Height, 1),
		Shape.Height + FDeclutter::Gap);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNameplateNameFontTest,
	"Mattekar.UI.Nameplates.NameFontOutlined",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNameplateNameFontTest::RunTest(const FString&)
{
	// With no plate the name carries a dark outline (as the floating combat text does), fading with the plate.
	const FSlateFontInfo Outlined = UAcNameplateDomain::NameFont(/*bOutlined*/ true, 1.0f);
	TestTrue(TEXT("the name is outlined"), Outlined.OutlineSettings.OutlineSize > 0);
	const FLinearColor Edge = Outlined.OutlineSettings.OutlineColor;
	TestTrue(TEXT("in a dark, nearly opaque edge"), Edge.R == 0.0f && Edge.G == 0.0f && Edge.B == 0.0f && Edge.A >= 0.8f);
	TestTrue(TEXT("the outline fades with the plate"),
		FMath::IsNearlyEqual(UAcNameplateDomain::NameFont(true, 0.5f).OutlineSettings.OutlineColor.A, Edge.A * 0.5f));
	const FSlateFontInfo Plain = UAcNameplateDomain::NameFont(false, 1.0f);
	TestEqual(TEXT("on the diagnostic plate it is plain, as before"), Plain.OutlineSettings.OutlineSize, 0);
	TestEqual(TEXT("the same face and size either way"), Plain.Size, Outlined.Size);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNameplateEffectIconSizeTest,
	"Mattekar.UI.Nameplates.EffectIconSize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNameplateEffectIconSizeTest::RunTest(const FString&)
{
	// #7818: the player's Effect Icon Size scales the estimated effects' icons; the plate makes room for the row, so
	// at every size it stays clear of the name and the health bar.
	using namespace AcNameplates;
	TestEqual(TEXT("100% is the icons' own size"), EffectIconSize(100.0f), IconSize);
	TestEqual(TEXT("200% doubles it"), EffectIconSize(200.0f), IconSize * 2.0f);
	TestEqual(TEXT("75% rounds to whole units"), EffectIconSize(75.0f), FMath::RoundToFloat(IconSize * 0.75f));
	TestEqual(TEXT("past the range: clamped to 200%"), EffectIconSize(500.0f), IconSize * 2.0f);
	TestEqual(TEXT("below it: clamped to 75%"), EffectIconSize(10.0f), FMath::RoundToFloat(IconSize * 0.75f));
	TestEqual(TEXT("not a number: 100%"), EffectIconSize(std::numeric_limits<float>::quiet_NaN()), IconSize);

	const auto Overlaps = [](const FPlateRect& A, const FPlateRect& B)
	{
		return A.Left < B.Left + B.Width && B.Left < A.Left + A.Width && A.Top < B.Top + B.Height &&
			B.Top < A.Top + A.Height;
	};
	for (const float Percent : {75.0f, 100.0f, 150.0f, 200.0f})
	{
		const float Size = EffectIconSize(Percent);
		FPlateShape Shape = ShapePlate(60.0f, 14.0f, /*bHealthKnown*/ true, /*bBackground*/ false, 1.0f);
		AddIconRow(Shape, 4, 12.0f, 10.0f, Size);
		const FString At = FString::Printf(TEXT("%.0f%%"), Percent);
		if (!TestEqual(*FString::Printf(TEXT("%s: four icons"), *At), Shape.Icons.Num(), 4))
		{
			return false;
		}
		const float BarBottom = Shape.Keyline.Top + Shape.Keyline.Height;
		float RowLeft = Shape.Icons[0].Left;
		float RowRight = Shape.More.Left + Shape.More.Width;
		for (int32 Index = 0; Index < Shape.Icons.Num(); ++Index)
		{
			const FPlateRect& Icon = Shape.Icons[Index];
			TestEqual(*FString::Printf(TEXT("%s: icon %d is %.0f units square"), *At, Index, Size), Icon.Width, Size);
			TestEqual(*FString::Printf(TEXT("%s: icon %d is square"), *At, Index), Icon.Height, Size);
			TestFalse(*FString::Printf(TEXT("%s: icon %d clears the name"), *At, Index), Overlaps(Icon, Shape.Text));
			TestFalse(*FString::Printf(TEXT("%s: icon %d clears the bar"), *At, Index), Overlaps(Icon, Shape.Keyline));
			TestTrue(*FString::Printf(TEXT("%s: icon %d is under the bar"), *At, Index),
				Icon.Top >= BarBottom + IconRowGap);
			TestTrue(*FString::Printf(TEXT("%s: icon %d is inside the plate"), *At, Index),
				Icon.Left >= 0.0f && Icon.Left + Icon.Width <= Shape.Width && Icon.Top + Icon.Height <= Shape.Height);
			if (Index > 0)
			{
				const FPlateRect& Previous = Shape.Icons[Index - 1];
				TestEqual(*FString::Printf(TEXT("%s: icon %d keeps its gap"), *At, Index), Icon.Left,
					Previous.Left + Previous.Width + IconGap);
			}
		}
		TestTrue(*FString::Printf(TEXT("%s: the '+N' after the last icon"), *At),
			Shape.bMore && Shape.More.Left >= Shape.Icons[3].Left + Size);
		TestTrue(*FString::Printf(TEXT("%s: the plate holds the row"), *At),
			Shape.Height >= Shape.Icons[0].Top + Size && RowRight <= Shape.Width);
		TestTrue(*FString::Printf(TEXT("%s: the row is centred"), *At),
			FMath::Abs(RowLeft - (Shape.Width - RowRight)) <= 1.0f);
		TestTrue(*FString::Printf(TEXT("%s: the name stays centred over it"), *At),
			FMath::Abs(Shape.Text.Left - (Shape.Width - Shape.Text.Left - Shape.Text.Width)) <= 1.0f);
	}
	return true;
}

#endif
