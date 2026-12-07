#include "AcDungeonLightRules.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcPrefabLightService.h"
#include "AcPresentationFrame.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

// A hall rule with a torch only, in a recipe's Lighting text; Extra is spliced into the torch object.
static FString AcHallTorchRules(const TCHAR* Extra = TEXT(""))
{
	return FString::Printf(TEXT(R"({"schema": "mattekar.dungeon-light-rules.v1", "rules": [{"id": "hall", "selector": "stone_timber_hall",
		"torch": {"slot": {"id": "hall-torch", "kind": "wall_torch", "covers_cm": 500,
		"clearance": {"min": [-60, 0, -130], "max": [60, 60, 80]}}%s}}]})"), Extra);
}

/** A ten-metre lower hall cell at AC (10, 0, 0) -- an odd place on the grid -- with one whole wall at AC y = 3 m facing -y. */
static FAcEnvCell AcWalledHallCell()
{
	FAcEnvCell Cell;
	Cell.ShapeKey = 0x01230004;
	Cell.Surfaces = {0x08000114, 0x08000115};
	Cell.AcPos = FVector(10, 0, 0);
	FAcEnvCellPatch Floor;
	Floor.Slot = 0;
	Floor.Outline = {FVector2D(0, -3), FVector2D(10, -3), FVector2D(10, 3), FVector2D(0, 3)};
	FAcEnvCellPatch Wall;
	Wall.Slot = 1;
	Wall.Normal = FVector(0, -1, 0);
	Wall.Distance = -3.0f;
	Wall.Outline = {FVector2D(0, 0), FVector2D(10, 0), FVector2D(10, 6), FVector2D(0, 6)};
	Cell.Patches = {Floor, Wall};
	return Cell;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonLightRulesParseTest, "AcBridge.Dungeons.LightRules.Parse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFallbackCrystalTest, "AcBridge.Dungeons.LightRules.FallbackCrystal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFallbackCrystalTest::RunTest(const FString&)
{
	AcDungeonLightRules::FRuleSet Set;
	FString Error;
	if (!TestTrue(TEXT("reads a retail-first recipe"), AcDungeonLightRules::Parse(TEXT(R"({
		"schema":"mattekar.dungeon-light-rules.v1","retail_lights_first":true,"rules":[{
		"selector":"finish_room","id":"bend","finish_cells":[{"shape":"0x00010001","surfaces":["0x08000001"]}],
		"minimum":2,"slots":[{"id":"wall","kind":"quartz_pocket","location":[0,-250,250],"covers_cm":1000},
		{"id":"vault","kind":"ceiling_quartz","location":[60,125,410],"yaw":32,"covers_cm":1000}]}]})"), Set, Error)))
	{
		AddError(Error);
		return false;
	}
	const FAcLightRoom Room = AcDungeonLightRules::FinishRooms(Set)[0];
	TestTrue(TEXT("only visible fixtures are counted"), Room.bVisibleLightsOnly);
	TestTrue(TEXT("the vault emitter sits below the rock even after turning the pocket"),
		FMath::IsNearlyEqual(Room.Slots[1].LightLocation().Z, 376.0, .01));
	const TArray<FVector> Torch{FVector(0., 490., 160.)};
	const TArray<bool> Held{true, true};
	TestEqual(TEXT("both wall and vault light an empty junction"), AcPrefabLightSlots::Resolve(Room, {}, {}).LightCount, 2);
	TestEqual(TEXT("one torch in a mouth supplies the room"), AcPrefabLightSlots::Resolve(Room, Torch, {}).LightCount, 1);
	TestEqual(TEXT("a late torch displaces both settled crystals"), AcPrefabLightSlots::Resolve(Room, Torch, {}, false, Held).LightCount, 1);
	return true;
}

bool FAcDungeonLightRulesParseTest::RunTest(const FString&)
{
	AcDungeonLightRules::FRuleSet Rules;
	FString Error;
	TestTrue(TEXT("no text lights nothing"), AcDungeonLightRules::Parse(TEXT(""), Rules, Error) && Rules.Rules.IsEmpty());

	const FString Full = TEXT(R"({"schema": "mattekar.dungeon-light-rules.v1", "rules": [
		{"id": "hall", "selector": "stone_timber_hall", "visible_lights_only": true,
		 "fixture": {"slot": {"id": "hall-chandelier", "kind": "fixture", "setup": "0x02000081", "chain": "long", "covers_cm": 0},
		  "clear_radius_m": 1.5, "travel_m": 2,
		  "tall_bays": {"slot": {"id": "bay", "kind": "fixture", "setup": "0x02000081", "chain": "extra-long"}, "min_height_m": 12, "spacing": 2}},
		 "torch": {"slot": {"id": "hall-torch", "kind": "wall_torch"}, "height_m": 2.0, "spacing": 1, "hand_off": false}},
		{"id": "corner", "selector": "stone_timber_corner_passage", "visible_lights_only": false, "minimum": 1,
		 "slots": [{"id": "a", "kind": "wall_torch", "location": [1, 2, 3], "yaw": 90}, {"id": "b", "kind": "wall_torch", "location": [4, 5, 6]}],
		 "inner_corner": {"slot": "a", "offset": [0, 333, 0]}},
		 {"id": "room", "selector": "stone_timber_room", "minimum": 1,
		  "slots": [{"id": "corner", "kind": "fixture", "setup": "0x020001E5", "location": [-433, 433, 150], "yaw": -135}]}]})");
	if (TestTrue(TEXT("a whole set parses"), AcDungeonLightRules::Parse(Full, Rules, Error)) && TestEqual(TEXT("three rules"), Rules.Rules.Num(), 3))
	{
		const AcDungeonLightRules::FRule& Hall = Rules.Rules[0];
		TestTrue(TEXT("the hall has both halves"), Hall.Fixture.IsSet() && Hall.Torch.IsSet());
		TestTrue(TEXT("and its tall bays hang their own fixture on its own chain"), Hall.TallBay.IsSet() &&
			Hall.TallBayRule.Chain == EAcChandelierChain::ExtraLong && Hall.TallBayRule.MinHeight == 12.0 && Hall.TallBayRule.Spacing == 2);
		TestEqual(TEXT("the fixture hangs on its slot's chain"), Hall.Hanging.Chain, EAcChandelierChain::Long);
		TestEqual(TEXT("its own clearance radius"), Hall.Hanging.ClearRadius, 1.5);
		TestEqual(TEXT("an unnamed number keeps the reviewed default"), Hall.Hanging.Standing, 2.75);
		TestTrue(TEXT("the torch's numbers"), Hall.TorchRule.Height == 2.0 && Hall.TorchRule.Spacing == 1 && !Hall.TorchRule.bHandOff);
		const AcDungeonLightRules::FRule& Corner = Rules.Rules[1];
		TestTrue(TEXT("the passage keeps its slots, minimum and inner-corner move"), Corner.Slots.Num() == 2 && Corner.Minimum == 1 &&
			Corner.InnerCornerSlot == TEXT("a") && Corner.InnerCornerOffset.Equals(FVector(0, 333, 0)) && !Corner.bVisibleLightsOnly);
		const AcDungeonLightRules::FRule& Room = Rules.Rules[2];
		TestTrue(TEXT("the room keeps its fixture slot and counts only visible lights"), Room.Selector == AcDungeonLightRules::ESelector::StoneTimberRoom &&
			Room.Slots.Num() == 1 && Room.Slots[0].FixtureSetup == 0x020001E5 && Room.Minimum == 1 && Room.bVisibleLightsOnly);
		TArray<AcDungeonLightRules::FRuleRoom> Placed;
		AcDungeonLightRules::Generate(Rules, AcWalledHallCell(), [](uint16) { return static_cast<const FAcEnvCell*>(nullptr); },
			[](const FAcEnvCell&) { return true; }, Placed);
		TestFalse(TEXT("a hall cell is no room"), Placed.ContainsByPredicate([](const AcDungeonLightRules::FRuleRoom& Out)
		{
			return Out.Key.EndsWith(TEXT("/room"));
		}));
	}

	auto Rejects = [&](const FString& Json, const TCHAR* Expected)
	{
		AcDungeonLightRules::FRuleSet Bad;
		FString Why;
		return !AcDungeonLightRules::Parse(Json, Bad, Why) && Why.Contains(Expected);
	};
	TestTrue(TEXT("a misspelt field is an error, not a default"), Rejects(AcHallTorchRules(TEXT(R"(, "heigth_m": 2)")), TEXT("heigth_m")));
	TestTrue(TEXT("so is a misspelt slot field"), Rejects(FString(AcHallTorchRules()).Replace(TEXT("covers_cm"), TEXT("cover_cm")),
		TEXT("cover_cm")));
	TestTrue(TEXT("a clearance that is no box is an error, not the default box"),
		Rejects(FString(AcHallTorchRules()).Replace(TEXT(R"("clearance": {"min": [-60, 0, -130], "max": [60, 60, 80]})"),
			TEXT(R"("clearance": 42)")), TEXT("clearance must be an object")));
	TestTrue(TEXT("and a misspelt clearance bound"), Rejects(FString(AcHallTorchRules()).Replace(TEXT(R"("max")"), TEXT(R"("maximum")")),
		TEXT("maximum")));
	TestTrue(TEXT("a half of the rule that is no object is an error"),
		Rejects(FString(AcHallTorchRules()).Replace(TEXT(R"("torch":)"), TEXT(R"("fixture": 1, "torch":)")), TEXT("fixture must be an object")));
	TestTrue(TEXT("spacing is every cell or every other"), Rejects(AcHallTorchRules(TEXT(R"(, "spacing": 3)")), TEXT("spacing")));
	TestTrue(TEXT("a number is a number"), Rejects(AcHallTorchRules(TEXT(R"(, "height_m": "2")")), TEXT("height_m")));
	TestTrue(TEXT("a rule places its own slot"), Rejects(FString(AcHallTorchRules()).Replace(TEXT(R"("covers_cm")"),
		TEXT(R"("location": [0, 0, 0], "covers_cm")")), TEXT("location")));
	TestTrue(TEXT("a torch is a wall torch"), Rejects(FString(AcHallTorchRules()).Replace(TEXT(R"("kind": "wall_torch")"),
		TEXT(R"("kind": "fixture", "setup": "0x02000081")")), TEXT("wall_torch")));
	TestTrue(TEXT("an unknown selector"), Rejects(FString(AcHallTorchRules()).Replace(TEXT("stone_timber_hall"), TEXT("stone_hall")),
		TEXT("unknown selector")));
	{
		AcDungeonLightRules::FRuleSet Doorways;
		const FString Flanks = TEXT(R"({"schema": "mattekar.dungeon-light-rules.v1", "rules": [{"id": "doorways", "selector": "stone_timber_room_doorways",
			"slots": [{"id": "left", "kind": "wall_torch", "location": [260, 4.5, 250], "covers_cm": 400},
			{"id": "right", "kind": "wall_torch", "location": [-260, 4.5, 250]}]}]})");
		if (TestTrue(TEXT("a doorway rule parses"), AcDungeonLightRules::Parse(Flanks, Doorways, Error)))
		{
			TestTrue(TEXT("with its slots in the doorway's frame and only visible lights standing them down"),
				Doorways.Rules[0].Selector == AcDungeonLightRules::ESelector::StoneTimberRoomDoorways && Doorways.Rules[0].Slots.Num() == 2 &&
				Doorways.Rules[0].Slots[0].Mount.GetLocation().Equals(FVector(260, 4.5, 250)) && Doorways.Rules[0].bVisibleLightsOnly);
			TArray<AcDungeonLightRules::FRuleRoom> Placed;
			AcDungeonLightRules::Generate(Doorways, AcWalledHallCell(), [](uint16) { return static_cast<const FAcEnvCell*>(nullptr); },
				[](const FAcEnvCell&) { return false; }, Placed);
			TestEqual(TEXT("a hall cell no room opens onto takes none"), Placed.Num(), 0);
		}
		TestTrue(TEXT("a doorway slot looks out of the face"), Rejects(FString(Flanks).Replace(TEXT(R"("covers_cm": 400)"), TEXT(R"("yaw": 90)")),
			TEXT("yaw")));
		TestTrue(TEXT("and stands where the rule puts it"), Rejects(FString(Flanks).Replace(TEXT(R"("location": [260, 4.5, 250], )"), TEXT("")),
			TEXT("location")));
	}
	TestTrue(TEXT("a tall bay's spacing is every cell or every other"), Rejects(FString(Full).Replace(TEXT(R"("spacing": 2})"),
		TEXT(R"("spacing": 3})")), TEXT("tall_bays")));
	TestTrue(TEXT("a room moves no slot onto an inner corner"), Rejects(TEXT(R"({"schema": "mattekar.dungeon-light-rules.v1", "rules": [
		{"id": "room", "selector": "stone_timber_room", "slots": [{"id": "a", "kind": "wall_torch", "location": [0, 0, 0]}],
		 "inner_corner": {"slot": "a", "offset": [0, 1, 0]}}]})"), TEXT("inner_corner")));
	TestTrue(TEXT("another schema"), Rejects(FString(AcHallTorchRules()).Replace(TEXT(".v1"), TEXT(".v2")), TEXT("light rules")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonLightRulesFinishRoomTest, "AcBridge.Dungeons.LightRules.FinishRoom",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A finish room is the slot table's kind of room carried by a recipe: it joins the table after the table's own rooms,
// so a table room of the same cells keeps them.
bool FAcDungeonLightRulesFinishRoomTest::RunTest(const FString&)
{
	auto Room = [](const TCHAR* Extra)
	{
		return FString::Printf(TEXT(R"({"schema": "mattekar.dungeon-light-rules.v1", "rules": [{"id": "straight", "selector": "finish_room",
			"finish_cells": [{"shape": "0x01070000", "surfaces": ["0x08000167"]}], "minimum": 1,
			"slots": [{"id": "torch", "kind": "wall_torch", "location": [-163, 0, 135], "yaw": -90, "rock": true}]%s}]})"), Extra);
	};
	AcDungeonLightRules::FRuleSet Rules;
	Rules.Name = TEXT("StoneAndTimber");
	FString Error;
	if (!TestTrue(TEXT("a finish room parses"), AcDungeonLightRules::Parse(Room(TEXT("")), Rules, Error))) { return false; }
	const TArray<FAcLightRoom> Rooms = AcDungeonLightRules::FinishRooms(Rules);
	if (!TestEqual(TEXT("one room for the table"), Rooms.Num(), 1)) { return false; }
	TestTrue(TEXT("named by the set and the rule"), Rooms[0].Prefab == TEXT("StoneAndTimber") && Rooms[0].Name == TEXT("straight"));
	TestTrue(TEXT("with its cells, minimum and slot"), Rooms[0].FinishCells.Num() == 1 && Rooms[0].Minimum == 1 &&
		Rooms[0].Slots.Num() == 1 && Rooms[0].Slots[0].bRock && Rooms[0].Slots[0].Mount.GetLocation().Equals(FVector(-163, 0, 135)));
	// A bare light marker does not meet a dungeon room's minimum (#4618) unless the rule says it does.
	TestTrue(TEXT("a finish room counts only visible lights"), Rooms[0].bVisibleLightsOnly);
	AcDungeonLightRules::FRuleSet Every;
	Every.Name = TEXT("StoneAndTimber");
	TestTrue(TEXT("unless it counts every light"), AcDungeonLightRules::Parse(Room(TEXT(R"(, "visible_lights_only": false)")), Every, Error) &&
		!AcDungeonLightRules::FinishRooms(Every)[0].bVisibleLightsOnly);
	FAcLightRoom HandPlaced;
	TestFalse(TEXT("a hand-placed table room counts every light"), HandPlaced.bVisibleLightsOnly);
	TArray<AcDungeonLightRules::FRuleRoom> Placed;
	AcDungeonLightRules::Generate(Rules, FAcEnvCell(), [](uint16) { return static_cast<const FAcEnvCell*>(nullptr); },
		[](const FAcEnvCell&) { return false; }, Placed);
	TestEqual(TEXT("the rule rooms leave it to the table"), Placed.Num(), 0);

	AcDungeonLightRules::FRuleSet Bad;
	TestFalse(TEXT("a finish room needs its cells"), AcDungeonLightRules::Parse(FString(Room(TEXT(""))).Replace(TEXT("finish_cells"),
		TEXT("cells")), Bad, Error));
	TestFalse(TEXT("its slots' fields are checked too"), AcDungeonLightRules::Parse(FString(Room(TEXT(""))).Replace(TEXT("\"rock\""),
		TEXT("\"rocky\"")), Bad, Error) || !Error.Contains(TEXT("rocky")));
	TestFalse(TEXT("a light rule's own fields are not a room's"), AcDungeonLightRules::Parse(Room(TEXT(R"(, "inner_corner": {})")),
		Bad, Error));

	// The table's own room of the same cells was added first and keeps them.
	FAcPrefabLightTable Table;
	FAcLightRoom Own = Rooms[0];
	Own.Prefab = TEXT("dungeon-0107");
	TestTrue(TEXT("the table's room goes in"), Table.AddRoom(Own, Error));
	TestFalse(TEXT("the recipe's room of the same anchor is left out"), Table.AddRoom(Rooms[0], Error));
	TestEqual(TEXT("so the table's room lights those cells"), Table.FindFinishAnchor(0x01070000, {0x08000167})->Prefab,
		FString(TEXT("dungeon-0107")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonLightRulesHallTorchTest, "AcBridge.Dungeons.LightRules.HallTorch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonLightRulesHallTorchTest::RunTest(const FString&)
{
	AcDungeonLightRules::FRuleSet Rules;
	FString Error;
	Rules.Name = TEXT("StoneAndTimber");
	if (!TestTrue(TEXT("the rule parses"), AcDungeonLightRules::Parse(AcHallTorchRules(), Rules, Error))) { return false; }
	const FAcEnvCell Cell = AcWalledHallCell();
	auto Alone = [](uint16) { return static_cast<const FAcEnvCell*>(nullptr); };
	auto Unlit = [](const FAcEnvCell&) { return false; };
	TArray<AcDungeonLightRules::FRuleRoom> Rooms;
	AcDungeonLightRules::Generate(Rules, Cell, Alone, Unlit, Rooms);
	if (!TestEqual(TEXT("the odd cell's whole wall takes one torch room"), Rooms.Num(), 1) ||
		!TestEqual(TEXT("with one slot"), Rooms[0].Room.Slots.Num(), 1))
	{
		return false;
	}
	const FAcLightRoom& Room = Rooms[0].Room;
	TestEqual(TEXT("keyed by set and rule"), Rooms[0].Key, FString(TEXT("StoneAndTimber/hall")));
	TestTrue(TEXT("on the wall's middle, 2.5 m up, just off it"), Room.Slots[0].Mount.GetLocation().Equals(FVector(500.0, -295.5, 250.0), .1));

	auto StateWith = [&Room](TConstArrayView<FVector> Lights, TConstArrayView<FBox> Props)
	{
		return AcPrefabLightSlots::Resolve(Room, Lights, Props).States[0];
	};
	TestEqual(TEXT("a bare wall lights its torch"), StateWith({}, {}), EAcLightSlotState::Lit);
	// The wall is at UE y = -300, the room towards +y. A stack of crates 1.5 m tall against the wall under the torch
	// reaches into its clearance; a 1 m one does not.
	const FBox Stack(FVector(450, -300, 0), FVector(550, -240, 150));
	const FBox Low(FVector(450, -300, 0), FVector(550, -240, 100));
	TestEqual(TEXT("crates stacked high under the torch block it"), StateWith({}, {Stack}), EAcLightSlotState::Blocked);
	TestEqual(TEXT("a low crate does not"), StateWith({}, {Low}), EAcLightSlotState::Lit);
	// The flame stands 28 cm out and 58 cm up from the mount: a light within 5 m of it already lights the spot.
	const FVector Flame = Room.Slots[0].LightLocation();
	const FVector Near = Flame + FVector(400, 0, 0);
	const FVector Far = Flame + FVector(600, 0, 0);
	TestEqual(TEXT("a light 4 m away stands the torch down"), StateWith({Near}, {}), EAcLightSlotState::Suppressed);
	TestEqual(TEXT("one 6 m away does not"), StateWith({Far}, {}), EAcLightSlotState::Lit);

	// Retail lights the upper half of the bay over the cell: the rule leaves the torch below dark.
	FAcEnvCell Lit = Cell;
	FAcEnvCellPortal& Up = Lit.Portals.AddDefaulted_GetRef();
	Up.OtherCell = 0x0120;
	FAcEnvCell Above = Cell;
	Above.AcPos += FVector(0, 0, 6);
	auto FindAbove = [&Above](uint16 Index) { return Index == 0x0120 ? &Above : nullptr; };
	TArray<AcDungeonLightRules::FRuleRoom> Under;
	AcDungeonLightRules::Generate(Rules, Lit, FindAbove, [](const FAcEnvCell&) { return true; }, Under);
	TestEqual(TEXT("no torch under a lit upper bay"), Under.Num(), 0);
	Under.Reset();
	AcDungeonLightRules::Generate(Rules, Lit, FindAbove, Unlit, Under);
	TestTrue(TEXT("its reach is every cell it opens onto"), Under.Num() == 1 && Under[0].Reach == TArray<uint16>{0x0120});

	// The same cell on an even place of the grid, with a second whole wall across from the first. The spacing leaves an even
	// cell to its neighbours; with none on its level (a landing over open bays) it lights its own, one torch per whole wall.
	FAcEnvCell Lone = Cell;
	Lone.AcPos = FVector(20, 0, 0);
	FAcEnvCellPatch Across;
	Across.Slot = 1;
	Across.Normal = FVector(0, 1, 0);
	Across.Distance = -3.0f;
	Across.Outline = {FVector2D(-10, 0), FVector2D(0, 0), FVector2D(0, 6), FVector2D(-10, 6)};
	Lone.Patches.Add(Across);
	TArray<AcDungeonLightRules::FRuleRoom> LoneRooms;
	AcDungeonLightRules::Generate(Rules, Lone, [](uint16) { return static_cast<const FAcEnvCell*>(nullptr); }, Unlit, LoneRooms);
	if (TestEqual(TEXT("an even cell alone on its level lights"), LoneRooms.Num(), 1) &&
		TestEqual(TEXT("a torch on each of its whole walls"), LoneRooms[0].Room.Slots.Num(), 2))
	{
		TestTrue(TEXT("on opposite walls"), FMath::IsNearlyEqual(LoneRooms[0].Room.Slots[0].Mount.GetLocation().Y,
			-LoneRooms[0].Room.Slots[1].Mount.GetLocation().Y, 1.0));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonLightRulesServiceTest, "AcBridge.Dungeons.LightRules.ServiceReach",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The prefab light service lights a rule room on its anchor's shell. A lamp standing in the next cell within the torch's
// cover stands it down (the whole cell no longer does), and the rule room waits for that cell before it resolves.
bool FAcDungeonLightRulesServiceTest::RunTest(const FString&)
{
	constexpr uint32 Lamp = 0x020001BD;
	constexpr uint32 HallCell = 0x12340100;
	constexpr uint32 NextCell = 0x12340101;
	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	auto MakeShell = [World]()
	{
		AActor* Shell = World->SpawnActor<AActor>();
		UStaticMeshComponent* Mesh = NewObject<UStaticMeshComponent>(Shell);
		Shell->SetRootComponent(Mesh);
		Mesh->RegisterComponent();
		return Shell;
	};
	AActor* HallShell = MakeShell();
	AActor* NextShell = MakeShell();
	UAcAssetLibrary* Assets = NewObject<UAcAssetLibrary>();
	Assets->SetupLightDefs.Add(Lamp, {FAcLight{}});
	UAcPrefabLightService* Service = NewObject<UAcPrefabLightService>();
	Service->Initialize(Assets, nullptr);

	FAcEnvCell Hall = AcWalledHallCell();
	Hall.Portals.AddDefaulted_GetRef().OtherCell = NextCell & 0xFFFF;
	// The next cell: an empty bay beside it, with a lamp on a stand 4 m along the wall from the torch's flame.
	FAcEnvCell Next;
	Next.ShapeKey = 0x01230009;
	Next.AcPos = FVector(20, 0, 0);
	FAcScenePlacement Stand;
	Stand.PlacementId = 0x40000001;
	Stand.ModelId = Lamp;
	TMap<uint32, FAcEnvCell*> Data{{HallCell, &Hall}, {NextCell, &Next}};
	TSharedRef<AcDungeonLightRules::FRuleSet> Rules = MakeShared<AcDungeonLightRules::FRuleSet>();
	Rules->Name = TEXT("StoneAndTimber");
	FString Error;
	if (!TestTrue(TEXT("the rule parses"), AcDungeonLightRules::Parse(AcHallTorchRules(), *Rules, Error)))
	{
		World->DestroyWorld(false);
		return false;
	}
	Service->SetDungeonSourceForTesting([&Data](uint32 Id) -> const FAcEnvCell* { FAcEnvCell* const* Cell = Data.Find(Id); return Cell ? *Cell : nullptr; },
		{Rules});
	auto TorchState = [&Service]()
	{
		const FString Text = Service->Describe();
		return Text.Contains(TEXT("hall-torch=lit")) ? TEXT("lit") : Text.Contains(TEXT("hall-torch=suppressed")) ? TEXT("suppressed") :
			Text.Contains(TEXT("rule StoneAndTimber/hall")) ? TEXT("unresolved") : TEXT("none");
	};
	const FAcCoherentPresentationFrameV1 Empty;

	// The flame stands at the wall's middle, AC (15, 2.72, 3.08); the lamp 4 m east of it, in the next cell.
	Stand.AcPos = FVector(19, 2.7, 3.0);
	Next.Statics = {Stand};
	Service->OnEnvCellRealized(HallCell, Hall, {}, HallShell, 0.0);
	Service->Tick(Empty, 1.0);
	TestEqual(TEXT("the rule room waits for the cell it reaches"), FString(TorchState()), FString(TEXT("unresolved")));
	Service->OnEnvCellRealized(NextCell, Next, {}, NextShell, 1.0);
	Service->Tick(Empty, 2.0);
	TestEqual(TEXT("a lamp in the next cell within 5 m stands the torch down"), FString(TorchState()), FString(TEXT("suppressed")));

	// The same lamp 8 m off: it lights its own end of the hall, and the torch lights this one.
	Service->Reset();
	Service->SetDungeonSourceForTesting([&Data](uint32 Id) -> const FAcEnvCell* { FAcEnvCell* const* Cell = Data.Find(Id); return Cell ? *Cell : nullptr; },
		{Rules});
	Stand.AcPos = FVector(23, 2.7, 3.0);
	Next.Statics = {Stand};
	Service->OnEnvCellRealized(HallCell, Hall, {}, HallShell, 10.0);
	Service->OnEnvCellRealized(NextCell, Next, {}, NextShell, 10.0);
	Service->Tick(Empty, 11.0);
	TestEqual(TEXT("a lamp 8 m away leaves the torch lit"), FString(TorchState()), FString(TEXT("lit")));
	World->DestroyWorld(false);
	return !HasAnyErrors();
}
#endif
