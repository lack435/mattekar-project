#include "AcFindTargetNearby.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

static AcFindTarget::FNearbyObject MakeNearby(int64 Iid, const TCHAR* Name, double Meters, uint32 ItemType = 0,
	uint32 DescriptionFlags = 0, bool bAttackable = false)
{
	AcFindTarget::FNearbyObject Object;
	Object.ObjectIid = Iid;
	Object.Name = Name;
	Object.Relative = FVector(0.0, Meters, 0.0);
	Object.DistanceMeters = Meters;
	Object.ItemType = ItemType;
	Object.DescriptionFlags = DescriptionFlags;
	Object.bAttackable = bAttackable;
	return Object;
}

static AcFindTarget::FOptions ShowAll()
{
	AcFindTarget::FOptions Options;
	Options.bShowPlayers = true;
	Options.bShowMonsters = true;
	Options.bShowOther = true;
	return Options;
}

static FString Labels(const TArray<AcFindTarget::FNearbyRow>& Rows)
{
	TArray<FString> Parts;
	for (const AcFindTarget::FNearbyRow& Row : Rows)
	{
		Parts.Add(Row.Type == AcFindTarget::ENearbyRowType::Member ? TEXT("  ") + Row.Label : Row.Label);
	}
	return FString::Join(Parts, TEXT(" | "));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFindTargetNearbyKindsTest,
	"Mattekar.UI.FindTarget.Nearby.Kinds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFindTargetNearbyKindsTest::RunTest(const FString& Parameters)
{
	using namespace AcFindTarget;
	// find_target.md "Kinds", in the order the tests run.
	FNearbyObject Fellow = MakeNearby(1, TEXT("Ann"), 5.0, 0x10, 0x8);
	Fellow.bFellow = true;
	TestTrue(TEXT("a fellow before a player"), ClassifyNearby(Fellow) == ENearbyKind::Fellow);
	TestTrue(TEXT("a player"), ClassifyNearby(MakeNearby(2, TEXT("Bob"), 5.0, 0x10, 0x8, true)) == ENearbyKind::Player);
	TestTrue(TEXT("a corpse before a creature"),
		ClassifyNearby(MakeNearby(3, TEXT("Corpse of Drudge"), 5.0, 0x10, 0x2000)) == ENearbyKind::Corpse);
	TestTrue(TEXT("a portal by item type"),
		ClassifyNearby(MakeNearby(4, TEXT("Portal"), 5.0, 0x10000)) == ENearbyKind::Portal);
	TestTrue(TEXT("a portal by its flag"),
		ClassifyNearby(MakeNearby(5, TEXT("Gateway"), 5.0, 0, 0x40000)) == ENearbyKind::Portal);
	TestTrue(TEXT("a lifestone by item type and flag"),
		ClassifyNearby(MakeNearby(6, TEXT("Life Stone"), 5.0, 0x10000000, 0x4000)) == ENearbyKind::Lifestone);
	TestTrue(TEXT("a vendor before an NPC"),
		ClassifyNearby(MakeNearby(7, TEXT("Grocer"), 5.0, 0x10, 0x200)) == ENearbyKind::Vendor);
	TestTrue(TEXT("an attackable creature is a monster"),
		ClassifyNearby(MakeNearby(8, TEXT("Drudge"), 5.0, 0x10, 0x10, true)) == ENearbyKind::Monster);
	TestTrue(TEXT("one that is not is an NPC"),
		ClassifyNearby(MakeNearby(9, TEXT("Town Crier"), 5.0, 0x10)) == ENearbyKind::Npc);
	TestTrue(TEXT("a door"), ClassifyNearby(MakeNearby(10, TEXT("Door"), 5.0, 0x80, 0x1000)) == ENearbyKind::Door);
	FNearbyObject Sign = MakeNearby(11, TEXT("Holtburg"), 5.0, 0x80);
	Sign.IconId = 0x060012D3;
	TestTrue(TEXT("a sign by its icon"), ClassifyNearby(Sign) == ENearbyKind::Sign);
	TestTrue(TEXT("anything else"), ClassifyNearby(MakeNearby(12, TEXT("Chest"), 5.0, 0x200)) == ENearbyKind::Other);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFindTargetNearbyGroupsTest,
	"Mattekar.UI.FindTarget.Nearby.Groups",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFindTargetNearbyGroupsTest::RunTest(const FString& Parameters)
{
	using namespace AcFindTarget;
	FNearbyObject Fellow = MakeNearby(1, TEXT("Ann"), 4.0, 0x10, 0x8);
	Fellow.bFellow = true;
	const TArray<FNearbyObject> Objects = {
		MakeNearby(10, TEXT("Drudge Skulker"), 12.0, 0x10, 0x10, true),
		MakeNearby(11, TEXT("drudge skulker"), 8.0, 0x10, 0x10, true),
		MakeNearby(12, TEXT("Mite"), 20.0, 0x10, 0x10, true),
		MakeNearby(20, TEXT("Portal to Holtburg"), 30.0, 0x10000),
		MakeNearby(21, TEXT("Portal to Arwic"), 40.0, 0x10000),
		MakeNearby(30, TEXT("Bob"), 6.0, 0x10, 0x8),
		Fellow,
		MakeNearby(40, TEXT("Door"), 50.0, 0x80, 0x1000),
		MakeNearby(41, TEXT("   "), 2.0, 0x80),
		MakeNearby(42, TEXT("Far Chest"), 200.0, 0x200),
	};
	FNearbyList List;
	List.Build(0.0, Objects);
	FOptions Options = ShowAll();
	Options.NearbyOrder = ENearbyOrder::Distance;

	TArray<FNearbyRow> Rows = List.MakeRows(0.0, Options, FString(), {});
	TestEqual(TEXT("grouped by kind and by name, each group in its first member's place; a group of one is a row"),
		Labels(Rows), FString(TEXT("Fellow: Ann | Bob | drudge skulker (2) | Mite | Portals (2) | Door | Far Chest")));
	const FNearbyRow* Drudges = Rows.FindByPredicate([](const FNearbyRow& Row) { return Row.Count == 2; });
	if (TestNotNull(TEXT("the drudge group"), Drudges))
	{
		TestTrue(TEXT("a group shows and selects its nearest member"), Drudges->Type == ENearbyRowType::Group &&
			Drudges->ObjectIid == 11 && Drudges->DistanceMeters == 8.0 && !Drudges->bOpen);
	}

	TSet<FString> Open;
	Open.Add(Drudges ? Drudges->GroupKey : FString());
	Rows = List.MakeRows(0.0, Options, FString(), Open);
	TestEqual(TEXT("an open group lists its members after it"), Labels(Rows),
		FString(TEXT("Fellow: Ann | Bob | drudge skulker (2) |   drudge skulker |   Drudge Skulker | Mite | ")
			TEXT("Portals (2) | Door | Far Chest")));

	Options.bExpandAll = true;
	TestEqual(TEXT("Expand All: one row per object"), List.MakeRows(0.0, Options, FString(), {}).Num(), 9);
	Options.bExpandAll = false;

	TestEqual(TEXT("the filter holds the text, trimmed, case ignored, before grouping"),
		Labels(List.MakeRows(0.0, Options, TEXT("  PORTAL to h "), {})), FString(TEXT("Portal to Holtburg")));

	FOptions Boxes;
	Boxes.NearbyOrder = ENearbyOrder::Distance;
	TestEqual(TEXT("at first only Other is shown"), Labels(List.MakeRows(0.0, Boxes, FString(), {})),
		FString(TEXT("Portals (2) | Door | Far Chest")));
	Boxes.DetectionRange = 100;
	TestEqual(TEXT("Detection Range cuts the list"), Labels(List.MakeRows(0.0, Boxes, FString(), {})),
		FString(TEXT("Portals (2) | Door")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFindTargetNearbyOrdersTest,
	"Mattekar.UI.FindTarget.Nearby.Orders",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFindTargetNearbyOrdersTest::RunTest(const FString& Parameters)
{
	using namespace AcFindTarget;
	const TArray<FNearbyObject> Objects = {
		MakeNearby(1, TEXT("Zed"), 30.0, 0x10, 0x8),
		MakeNearby(2, TEXT("Mite"), 10.0, 0x10, 0x10, true),
		MakeNearby(3, TEXT("Life Stone"), 5.0, 0, 0x4000),
		MakeNearby(4, TEXT("Apple"), 10.0, 0x80),
	};
	FNearbyList List;
	List.Build(0.0, Objects);
	FOptions Options = ShowAll();
	Options.bExpandAll = true;
	Options.NearbyOrder = ENearbyOrder::Default;
	TestEqual(TEXT("Default: players, monsters, ..., lifestones, the rest"),
		Labels(List.MakeRows(0.0, Options, FString(), {})), FString(TEXT("Zed | Mite | Life Stone | Apple")));
	Options.NearbyOrder = ENearbyOrder::Distance;
	TestEqual(TEXT("Distance, then name"), Labels(List.MakeRows(0.0, Options, FString(), {})),
		FString(TEXT("Life Stone | Apple | Mite | Zed")));
	Options.NearbyOrder = ENearbyOrder::Name;
	TestEqual(TEXT("Name without case"), Labels(List.MakeRows(0.0, Options, FString(), {})),
		FString(TEXT("Apple | Life Stone | Mite | Zed")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFindTargetNearbyRelevanceTest,
	"Mattekar.UI.FindTarget.Nearby.Relevance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFindTargetNearbyRelevanceTest::RunTest(const FString& Parameters)
{
	using namespace AcFindTarget;
	// The score table, at 0 m (+400 nearness).
	const FNearbyObject Lever = MakeNearby(1, TEXT("Rusty Lever"), 0.0, 0x80);
	TestEqual(TEXT("a new unique lever: 1000 + 500 + 300 + 900 + 400"),
		NearbyRelevance(Lever, ENearbyKind::Other, 2.0, true), 3100.0);
	TestEqual(TEXT("seen 90 s: 500 + 300 + 900 - 60 + 400"), NearbyRelevance(Lever, ENearbyKind::Other, 90.0, true),
		2040.0);
	TestEqual(TEXT("there before the first build: the full -500"),
		NearbyRelevance(Lever, ENearbyKind::Other, -1.0, true), 1600.0);
	const FNearbyObject Player = MakeNearby(2, TEXT("Bob"), 20.0, 0x10, 0x8);
	TestEqual(TEXT("a player: -200, nearness 200, no uniqueness"),
		NearbyRelevance(Player, ENearbyKind::Player, -1.0, true), 0.0);
	FNearbyObject Pet = MakeNearby(3, TEXT("Phyntos Wasp"), 0.0, 0x10, 0x10, true);
	Pet.bPet = true;
	TestEqual(TEXT("a pet: 350 + 300 - 2500 + 400"), NearbyRelevance(Pet, ENearbyKind::Monster, 40.0, true),
		-1450.0);
	TestEqual(TEXT("a corpse sharing its name: -600 + 400"),
		NearbyRelevance(MakeNearby(4, TEXT("Corpse of Mite"), 0.0, 0, 0x2000), ENearbyKind::Corpse, 40.0, false),
		-200.0);

	// First-seen times: none at the first build, then from the build that first lists it.
	FNearbyList List;
	List.Build(0.0, {MakeNearby(10, TEXT("Old Chest"), 10.0, 0x200)});
	List.Build(1.0, {MakeNearby(10, TEXT("Old Chest"), 10.0, 0x200), MakeNearby(11, TEXT("New Chest"), 10.0, 0x200)});
	FOptions Options = ShowAll();
	Options.bExpandAll = true;
	TestEqual(TEXT("Relevance: the newly seen first"), Labels(List.MakeRows(2.0, Options, FString(), {})),
		FString(TEXT("New Chest | Old Chest")));
	// Gone for three builds it is forgotten; back after that, it is new again.
	List.Build(2.0, {MakeNearby(11, TEXT("New Chest"), 10.0, 0x200)});
	List.Build(3.0, {MakeNearby(11, TEXT("New Chest"), 10.0, 0x200)});
	List.Build(4.0, {MakeNearby(11, TEXT("New Chest"), 10.0, 0x200)});
	List.Build(50.0, {MakeNearby(10, TEXT("Old Chest"), 10.0, 0x200), MakeNearby(11, TEXT("New Chest"), 10.0, 0x200)});
	TestEqual(TEXT("forgotten after three missed builds, it comes back new"),
		Labels(List.MakeRows(51.0, Options, FString(), {})), FString(TEXT("Old Chest | New Chest")));
	List.Build(80.0, {MakeNearby(10, TEXT("Old Chest"), 10.0, 0x200), MakeNearby(11, TEXT("Renamed Chest"), 10.0, 0x200)});
	TestEqual(TEXT("a new name is a new object"), Labels(List.MakeRows(81.0, Options, FString(), {})),
		FString(TEXT("Renamed Chest | Old Chest")));
	TestNotNull(TEXT("Find looks in the last build"), List.Find(11));
	List.Reset();
	TestFalse(TEXT("Reset forgets the list"), List.HasBuilt() || List.Find(11));
	return true;
}

#endif
