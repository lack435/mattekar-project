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

static void BuildDarkChamberFixture(FAcEnvCell (&Parts)[18], bool bTall, bool bDropped = false)
{
	const FVector Half(5., 5., 0.);
	const FVector Height(0., 0., 6.);
	for (int32 Index = 0; Index < 18; ++Index)
	{
		FAcEnvCell& Part = Parts[Index];
		Part = FAcEnvCell{};
		const bool bRoof = Index >= 9;
		const FVector Grid(Index % 3 - 1, (Index % 9) / 3 - 1, 0.);
		const bool bDiagonal = bTall && Grid.X != 0. && Grid.Y != 0.;
		const bool bUpperRing = bDropped && bRoof && !Grid.IsZero();
		const FVector Rise = bRoof ? FVector(0., 0., 4.) : Height;
		Part.AcPos = Grid * 10. + (bRoof ? Height : FVector::ZeroVector);
		Part.AcRot = FQuat::Identity;
		Part.Surfaces.Add(bDropped ? (bRoof ? 0x08000251u : 0x08000246u) : (bRoof ? 0x0800017Cu : 0x0800017Au));
		FAcEnvCellPatch& Plane = Part.Patches.AddDefaulted_GetRef();
		Plane.Normal = bRoof ? -FVector::UpVector : FVector::UpVector;
		Plane.Distance = bRoof && (bTall || bUpperRing) ? -4. : 0.;
		Plane.Outline = {{-5., -5.}, {5., -5.}, {5., 5.}, {-5., 5.}};
		const auto Link = [&](int32 To, const FVector& Min, const FVector& Max)
		{
			FAcEnvCellPortal& Portal = Part.Portals.AddDefaulted_GetRef();
			Portal.OtherCell = 0x100 + To;
			Portal.bHasBounds = true;
			Portal.Min = Min;
			Portal.Max = Max;
		};
		if (bRoof)
		{
			Link(Index - 9, -Half, Half);
			if (!bTall && !bUpperRing) { continue; }
		}
		else { Link(Index + 9, Height - Half, Height + Half); }
		const uint32 Finish = bDropped ? (bRoof ? 0x0800024Au : 0x08000249u) : (bRoof ? 0x0800018Au : 0x0800017Bu);
		if (bDiagonal)
		{
			Plane.Outline.Remove(FVector2D(Grid.X * 5., Grid.Y * (bRoof ? -5. : 5.)));
			FAcEnvCellPatch& Cut = Part.Patches.AddDefaulted_GetRef();
			Cut.Slot = Part.Surfaces.Add(Finish);
			Cut.Normal = -Grid.GetSafeNormal();
			Cut.Distance = 0.;
			const double End = 5. * Grid.Size();
			Cut.Outline = {{-End, 0.}, {End, 0.}, {End, Rise.Z}, {-End, Rise.Z}};
		}
		for (const FVector& Axis : {FVector::XAxisVector, -FVector::XAxisVector, FVector::YAxisVector, -FVector::YAxisVector})
		{
			if (FVector::DotProduct(Grid, Axis) > .5 || (bUpperRing && (Grid + Axis).IsZero()))
			{
				if (bDiagonal) { continue; }
				FAcEnvCellPatch& Wall = Part.Patches.AddDefaulted_GetRef();
				Wall.Slot = Part.Surfaces.Add(Finish);
				Wall.Normal = -Axis;
				Wall.Distance = -5.;
				Wall.Outline = {{-5., 0.}, {5., 0.}, {5., Rise.Z}, {-5., Rise.Z}};
				continue;
			}
			const FVector Side = Axis * 5.;
			const FVector Span = Half - Side.GetAbs();
			Link(Index + FMath::RoundToInt(Axis.X + 3. * Axis.Y), Side - Span, Side + Span + Rise);
		}
	}
}

static void OpenDarkChamberWall(FAcEnvCell& Part, int32 WallIndex)
{
	FAcEnvCellPatch& Wall = Part.Patches[WallIndex];
	const FVector Side = -Wall.Normal * 5.;
	const FVector Span = (FVector(5., 5., 0.) - Side.GetAbs()) / 3.;
	constexpr double Edge = 5. / 3.;
	Wall.Outline = {{-5., 0.}, {-Edge, 0.}, {-Edge, 3.}, {Edge, 3.}, {Edge, 0.}, {5., 0.}, {5., 6.}, {-5., 6.}};
	FAcEnvCellPortal& Door = Part.Portals.InsertDefaulted_GetRef(0);
	Door.OtherCell = 0x200 + WallIndex;
	Door.bHasBounds = true;
	Door.Min = Side - Span;
	Door.Max = Side + Span + FVector(0., 0., 3.);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDarkChamberLightTest, "AcBridge.Dungeons.LightRules.DarkChamber",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDarkChamberLightTest::RunTest(const FString&)
{
	AcDungeonLightRules::FRuleSet Set;
	Set.Name = TEXT("EarthTunnel");
	FString Error;
	if (!AcDungeonLightRules::Parse(TEXT(R"({
		"schema":"mattekar.dungeon-light-rules.v1","retail_lights_first":true,"rules":[{
		"selector":"dark_earth_chamber","id":"dark-chamber","visible_lights_only":false,
		"minimum":1,"slots":[{"id":"rib-pocket","kind":"quartz_pocket","location":[0,0,0],"yaw":0,
		"covers_cm":810,"clearance":{"min":[-105,-20,-55],"max":[120,140,52]}}]}]})"), Set, Error))
	{
		AddError(Error);
		return false;
	}
	FAcEnvCell Parts[18];
	BuildDarkChamberFixture(Parts, false);
	const auto Find = [&](uint16 Id) -> const FAcEnvCell* { return Id >= 0x100 && Id < 0x112 ? &Parts[Id - 0x100] : nullptr; };
	TArray<AcDungeonLightRules::FRuleRoom> Rooms;
	for (const FAcEnvCell& Part : Parts)
	{
		const int32 Before = Rooms.Num();
		AcDungeonLightRules::Generate(Set, Part, Find, [](const FAcEnvCell&) { return false; }, Rooms);
		if (&Part == &Parts[13])
		{
			if (!TestEqual(TEXT("The lid over the centre gets its own light"), Rooms.Num(), Before + 1)) { return false; }
			const FAcLightSlot& Central = Rooms.Last().Room.Slots[0];
			TestTrue(TEXT("The central seam is offset within the ceiling tile"),
				Central.bCeilingQuartz && Central.Mount.GetLocation().Size2D() > 0. &&
				Central.Mount.GetLocation().Size2D() < 500.);
		}
	}
	if (!TestEqual(TEXT("Four sides, four corners and the centre light the empty room"), Rooms.Num(), 9)) { return false; }
	int32 CeilingCount = 0;
	for (const AcDungeonLightRules::FRuleRoom& Rule : Rooms)
	{
		TestTrue(TEXT("All floors and caps count, including bare lights"), Rule.LightReach.Num() == 18 && !Rule.bVisibleLightsOnly);
		const FAcLightSlot& Slot = Rule.Room.Slots[0];
		TestTrue(TEXT("All seams are recessed"), Slot.bRecessedQuartz);
		if (Slot.bCeilingQuartz)
		{
			++CeilingCount;
			TestTrue(TEXT("The ceiling light sits below the seam"), Slot.LightLocation().Z < Slot.Mount.GetLocation().Z);
		}
		else
		{
			TestTrue(TEXT("The light is inside the wall plane"), Slot.LightLocation().Size2D() < Slot.Mount.GetLocation().Size2D());
		}
		const TArray<FVector> Retail{FVector(1500., 500., 3.)};
		const TArray<bool> Held{true};
		TestTrue(TEXT("Even a late distant marker replaces the seam"),
			AcPrefabLightSlots::Resolve(Rule.Room, Retail, {}, false, Held).States[0] == EAcLightSlotState::Suppressed);
	}
	TestEqual(TEXT("The ceiling keeps its corner vein alongside the central seam"), CeilingCount, 2);
	const AcDungeonLightRules::FRuleRoom* WithReturn = Rooms.FindByPredicate([](const AcDungeonLightRules::FRuleRoom& Rule)
	{
		return !Rule.Room.Slots[0].bCeilingQuartz && Rule.Room.Slots.Num() > 1;
	});
	if (!TestNotNull(TEXT("An uninterrupted bank has another valid seat"), WithReturn)) { return false; }
	const FAcLightRoom& Bank = WithReturn->Room;
	const FVector Center = Bank.Slots[0].PrefabClearance().GetCenter();
	const FVector HalfSize(20., 20., 100.);
	const TArray<FBox> Stack{FBox(Center - HalfSize, Center + HalfSize)};
	const FAcLightSlotResolution Shifted = AcPrefabLightSlots::Resolve(Bank, {}, Stack);
	TestTrue(TEXT("Move a blocked vein along its bank without adding a second source"),
		Shifted.States[0] == EAcLightSlotState::Blocked && Shifted.LightCount == 1 &&
		Shifted.States.Contains(EAcLightSlotState::Lit));
	const TArray<FVector> Torch{Center};
	TestFalse(TEXT("A retained torch suppresses the alternate too"),
		AcPrefabLightSlots::Resolve(Bank, Torch, Stack).States.Contains(EAcLightSlotState::Lit));

	// Open both walls of the same corner, one at a time. The passages
	// are outside the room even when their links precede the interior ones.
	const auto OpenWall = [&](int32 WallIndex)
	{
		OpenDarkChamberWall(Parts[0], WallIndex);
		Rooms.Reset();
		AcDungeonLightRules::Generate(Set, Parts[9], Find, [](const FAcEnvCell&) { return false; }, Rooms);
	};
	OpenWall(1);
	TestTrue(TEXT("A single exit leaves the ceiling clear"), Rooms.IsEmpty());
	AcDungeonLightRules::Generate(Set, Parts[0], Find, [](const FAcEnvCell&) { return false; }, Rooms);
	if (!TestEqual(TEXT("The solid return beside one door carries a vein"), Rooms.Num(), 1)) { return false; }
	const FAcLightSlot& Return = Rooms[0].Room.Slots[0];
	TestTrue(TEXT("The vein sits on the uncut wall facing into the room"),
		!Return.bCeilingQuartz && FMath::IsNearlyEqual(Return.Mount.GetLocation().Y, 500., .01) &&
		Return.LightLocation().Y < 500.);
	OpenWall(2);
	AcDungeonLightRules::Generate(Set, Parts[0], Find, [](const FAcEnvCell&) { return false; }, Rooms);
	if (!TestEqual(TEXT("One ceiling vein serves both exits"), Rooms.Num(), 1)) { return false; }
	const FAcLightSlot& Vein = Rooms[0].Room.Slots[0];
	const FVector Glow = Vein.LightLocation();
	TestTrue(TEXT("The glow sits below the roof towards the open floor"),
		Vein.bCeilingQuartz && Glow.Z < 0. && Glow.X > 0. && Glow.Y < 0.);
	const TArray<FVector> RetainedLights{FVector::ZeroVector};
	TestTrue(TEXT("Only the chamber stands down the exit vein"),
		Rooms[0].LightReach.Num() == 18 && !Rooms[0].LightReach.Contains(0x201) &&
		AcPrefabLightSlots::Resolve(Rooms[0].Room, RetainedLights, {}).States[0] == EAcLightSlotState::Suppressed);

	BuildDarkChamberFixture(Parts, true);
	OpenDarkChamberWall(Parts[7], 1);
	Rooms.Reset();
	AcDungeonLightRules::Generate(Set, Parts[7], Find, [](const FAcEnvCell&) { return false; }, Rooms);
	if (!TestEqual(TEXT("One vein lights the tall approach"), Rooms.Num(), 1)) { return false; }
	const FAcLightSlot& Floor = Rooms[0].Room.Slots[0];
	const FVector Seat = Floor.Mount.GetLocation();
	TestTrue(TEXT("The floor vein grows upward outside the lane"), Floor.bRecessedQuartz && !Floor.bCeilingQuartz &&
		FMath::IsNearlyZero(Seat.Z) && FMath::Abs(Seat.X) > 500. / 3. && Floor.LightLocation().Z > 0.);
	TestTrue(TEXT("The floor vein yields to a retained light"),
		AcPrefabLightSlots::Resolve(Rooms[0].Room, RetainedLights, {}).States[0] == EAcLightSlotState::Suppressed);
	Rooms.Reset();
	for (const int32 Index : {0, 2})
	{
		AcDungeonLightRules::Generate(Set, Parts[Index], Find, [](const FAcEnvCell&) { return false; }, Rooms);
	}
	if (!TestEqual(TEXT("Both chamfers get veins"), Rooms.Num(), 2)) { return false; }
	const FAcLightSlot& Cut = Rooms[0].Room.Slots[0];
	const FVector Inward = FVector(1., -1., 0.).GetSafeNormal();
	TestTrue(TEXT("The seam follows the cut and lights its inside"),
		FMath::IsNearlyZero(FVector::DotProduct(Inward, Cut.Mount.GetLocation())) &&
		FVector::DotProduct(Inward, Cut.LightLocation()) > 0.);
	TestTrue(TEXT("Adjacent cuts have staggered veins"),
		Cut.Mount.GetLocation().Z != Rooms[1].Room.Slots[0].Mount.GetLocation().Z);
	BuildDarkChamberFixture(Parts, false, true);
	for (const int32 Index : {0, 1, 3, 5, 7}) { OpenDarkChamberWall(Parts[Index], 1); }
	Rooms.Reset();
	AcDungeonLightRules::Generate(Set, Parts[13], Find, [](const FAcEnvCell&) { return false; }, Rooms);
	if (!TestEqual(TEXT("The low lid owns the central pocket"), Rooms.Num(), 1)) { return false; }
	TestTrue(TEXT("The lowered rock checks the floor below, clear of the doorway lamps"),
		Rooms[0].Room.Slots[0].Mount.GetLocation().Z < 0. && Rooms[0].LightReach.Num() == 2 &&
		Rooms[0].LightReach.Contains(0x104) && Rooms[0].LightReach.Contains(0x10D));
	for (const int32 Index : {10, 12, 14, 16})
	{
		AcDungeonLightRules::Generate(Set, Parts[Index], Find, [](const FAcEnvCell&) { return false; }, Rooms);
	}
	TestEqual(TEXT("Opposite faces of the upper ring carry the other two seams"), Rooms.Num(), 3);
	Rooms.Reset();
	for (const int32 Index : {9, 11, 15, 17})
	{
		AcDungeonLightRules::Generate(Set, Parts[Index], Find, [](const FAcEnvCell&) { return false; }, Rooms);
	}
	if (!TestEqual(TEXT("Two corners light the high roof around the drop"), Rooms.Num(), 2)) { return false; }
	for (const AcDungeonLightRules::FRuleRoom& Corner : Rooms)
	{
		const FAcLightSlot& Pocket = Corner.Room.Slots[0];
		TestTrue(TEXT("The outer light hangs beneath a vein in the high roof"),
			Pocket.bCeilingQuartz && Pocket.Mount.GetLocation().Z > 300. &&
			Pocket.LightLocation().Z < Pocket.Mount.GetLocation().Z);
		TestTrue(TEXT("A retained lamp in the same bay takes precedence"),
			Corner.LightReach.Num() == 2 &&
			AcPrefabLightSlots::Resolve(Corner.Room, RetainedLights, {}).States[0] == EAcLightSlotState::Suppressed);
	}
	TestTrue(TEXT("The outer seams cover opposite bays clear of the adjacent doorway lamps"),
		Rooms[0].LightReach.Contains(0x109) && Rooms[0].LightReach.Contains(0x100) &&
		Rooms[1].LightReach.Contains(0x111) && Rooms[1].LightReach.Contains(0x108));
	Rooms.Reset();
	AcDungeonLightRules::Generate(Set, Parts[2], Find, [](const FAcEnvCell&) { return false; }, Rooms);
	TestTrue(TEXT("A return counts the nearest doorway along its wall, never the opposite wall"),
		Rooms.Num() == 1 && Rooms[0].LightReach.Num() == 4 && Rooms[0].LightReach.Contains(0x102) &&
		(Rooms[0].LightReach.Contains(0x101) || Rooms[0].LightReach.Contains(0x105)) &&
		!Rooms[0].LightReach.Contains(0x108) && !Rooms[0].LightReach.Contains(0x100));
	Parts[10].Patches.Pop();
	Rooms.Reset();
	AcDungeonLightRules::Generate(Set, Parts[13], Find, [](const FAcEnvCell&) { return false; }, Rooms);
	TestTrue(TEXT("A missing upper wall rejects the whole room"), Rooms.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSmallChamberLightTest, "AcBridge.Dungeons.LightRules.SmallChamber",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSmallChamberLightTest::RunTest(const FString&)
{
	AcDungeonLightRules::FRuleSet Set;
	Set.Name = TEXT("EarthTunnel");
	FString Error;
	if (!TestTrue(TEXT("reads the chamber pocket"), AcDungeonLightRules::Parse(TEXT(R"({
		"schema":"mattekar.dungeon-light-rules.v1","retail_lights_first":true,"rules":[{
		"selector":"small_earth_chamber","id":"warm-small-chamber","visible_lights_only":false,
		"minimum":1,"slots":[{"id":"honey-pocket","kind":"quartz_pocket","location":[-355,-523,414],"yaw":0,
		"covers_cm":620,"clearance":{"min":[-40,0,-30],"max":[40,65,24]}}]}]})"), Set, Error)))
	{
		AddError(Error);
		return false;
	}

	// Four corners, four caps, three lower cheeks and an outside passage.
	FAcEnvCell Parts[13];
	Parts[12].AcPos = FVector::ZeroVector;
	Parts[12].AcRot = FQuat::Identity;
	const FVector Origins[] = {{0., 0., 0.}, {10., 0., 0.}, {10., -10., 0.}, {0., -10., 0.}};
	for (int32 Index = 0; Index < 12; ++Index)
	{
		if (Index == 8) { continue; }
		FAcEnvCell& Part = Parts[Index];
		const int32 Corner = Index % 4;
		const bool bRoof = Index >= 4 && Index < 8;
		Part.AcPos = Origins[Corner] + FVector(0., 0., bRoof ? 6. : 0.);
		Part.AcRot = FQuat(FVector::UpVector, -Corner * UE_HALF_PI);
		Part.ShapeKey = bRoof ? (Corner ? 0x02860000 : 0x02990000) :
			Index >= 8 ? 0x01EC0001 : Corner ? 0x01EC0000 : 0x02970000;
		Part.Surfaces = {0x08000246, 0x08000249, 0, 0x08000248, 0x08000246, 0x08000247};
		if (!Corner) { Part.Surfaces.Swap(0, 1); }
		if (bRoof) { Part.Surfaces[0] = 0x08000251; }
		for (int32 Slot = Index >= 8 ? 3 : 0; Slot < (Index >= 8 ? 6 : bRoof ? 1 : 2); ++Slot)
		{
			Part.Patches.AddDefaulted_GetRef().Slot = Slot;
		}
	}
	const auto Link = [&](int32 From, int32 To, const FVector& World)
	{
		FAcEnvCell& Part = Parts[From];
		FAcEnvCellPortal& Portal = Part.Portals.AddDefaulted_GetRef();
		Portal.OtherCell = 0x100 + To;
		Portal.bHasBounds = true;
		Portal.Min = Portal.Max = Part.AcRot.UnrotateVector(World - Part.AcPos);
	};
	const auto Join = [&](int32 A, int32 B, const FVector& World)
	{
		Link(A, B, World);
		Link(B, A, World);
	};
	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		const int32 Next = (Corner + 1) % 4;
		const FVector Middle = (Origins[Corner] + Origins[Next]) * .5;
		Join(Corner, Next, Middle);
		Join(Corner + 4, Next + 4, Middle + FVector(0., 0., 6.));
		Join(Corner, Corner + 4, Parts[Corner + 4].AcPos);
		if (Corner)
		{
			Join(Corner, Corner + 8, Origins[Corner]);
			const FVector End = Origins[Corner] + Parts[Corner].AcRot.RotateVector(FVector(0., 5., 0.));
			// Each link back from the passage uses the same broad opening.
			// The upper and lower polygons in the chamber have different spans.
			const FVector HalfWidth = Parts[Corner].AcRot.RotateVector(FVector(2.667, 0., 0.)).GetAbs();
			for (const int32 Slice : {Corner, Corner + 8})
			{
				Join(Slice, 12, End);
				FAcEnvCellPortal& Door = Parts[Slice].Portals.Last();
				const bool bUpper = Slice == Corner;
				const double Width = bUpper ? 2.339 : 2.667;
				Door.Min = FVector(-Width, 5., bUpper ? 3. : 0.);
				Door.Max = FVector(Width, 5., bUpper ? 3.75 : 3.);
				FAcEnvCellPortal& Back = Parts[12].Portals.Last();
				Back.Min = End - HalfWidth;
				Back.Max = End + HalfWidth + FVector(0., 0., 3.75);
			}
		}
	}
	const auto Find = [&](uint16 Id) -> const FAcEnvCell* { return Id >= 0x100 && Id <= 0x10C ? &Parts[Id - 0x100] : nullptr; };
	TArray<AcDungeonLightRules::FRuleRoom> Rooms;
	for (const FAcEnvCell& Part : Parts)
	{
		AcDungeonLightRules::Generate(Set, Part, Find, [](const FAcEnvCell&) { return false; }, Rooms);
	}
	if (!TestEqual(TEXT("Two banks and a cap across three openings"), Rooms.Num(), 3)) { return false; }
	const TArray<FVector> Lamps{FVector(950., 950., 220.)};
	const TArray<bool> Held{true};
	for (const AcDungeonLightRules::FRuleRoom& Rule : Rooms)
	{
		TestTrue(TEXT("All other chamber cells count, outside passage excluded"), Rule.LightReach.Num() == 10 &&
			Rule.LightReach.Contains(0x100) && Rule.LightReach.Contains(0x107) && !Rule.LightReach.Contains(0x10C));
		TestFalse(TEXT("Retained markers also count"), Rule.bVisibleLightsOnly);
		const FAcLightSlot& Slot = Rule.Room.Slots[0];
		TestEqual(TEXT("Each clear host lights"), AcPrefabLightSlots::Resolve(Rule.Room, {}, {}).LightCount, 1);
		const FAcLightSlotResolution Occupied = AcPrefabLightSlots::Resolve(Rule.Room, Lamps, {}, false, Held);
		TestTrue(TEXT("A distant lamp displaces every settled pocket"), Occupied.States[0] == EAcLightSlotState::Suppressed);
		const TArray<FBox> Props{Slot.Clearance.TransformBy(Slot.Mount)};
		TestEqual(TEXT("An obstructed host stays dark"), AcPrefabLightSlots::Resolve(Rule.Room, {}, Props).LightCount, 0);
	}
	const FAcLightSlot& Entry = Rooms[0].Room.Slots[0];
	const FAcLightSlot& Opposite = Rooms[1].Room.Slots[0];
	const FAcLightSlot& Crown = Rooms[2].Room.Slots[0];
	TestTrue(TEXT("First opening keeps the projecting pocket"), !Entry.bRecessedQuartz && !Entry.bCeilingQuartz);
	TestTrue(TEXT("Opposite bank points inward"), Opposite.bRecessedQuartz && !Opposite.bCeilingQuartz &&
		Opposite.Mount.GetUnitAxis(EAxis::Y).X > .99 && Opposite.Mount.GetLocation().X < -490.);
	TestTrue(TEXT("The cap lights downward from the sculpted roof"), Crown.bRecessedQuartz && Crown.bCeilingQuartz &&
		Crown.Mount.GetUnitAxis(EAxis::Y).Z < -.99 && Crown.Mount.GetLocation().Z > 100.);
	// With two adjacent openings the opposite seat moves to a closed bank.
	FAcEnvCell ThreeDoorCorner = Parts[3];
	Parts[3].ShapeKey = 0x02970000;
	Parts[3].Surfaces.Swap(0, 1);
	Parts[3].Portals.RemoveAll([](const FAcEnvCellPortal& Portal)
	{
		return Portal.OtherCell == 0x10B || Portal.OtherCell == 0x10C;
	});
	Parts[7].ShapeKey = 0x02990000;
	Rooms.Reset();
	AcDungeonLightRules::Generate(Set, Parts[3], Find, [](const FAcEnvCell&) { return false; }, Rooms);
	TestTrue(TEXT("Closed corner still has a side wall"), Rooms.Num() == 1 && Rooms[0].Room.Slots[0].bRecessedQuartz &&
		Rooms[0].LightReach.Num() == 9);
	Parts[3] = MoveTemp(ThreeDoorCorner);
	Parts[7].ShapeKey = 0x02860000;
	const auto HasPocket = [&]()
	{
		Rooms.Reset();
		AcDungeonLightRules::Generate(Set, Parts[1], Find, [](const FAcEnvCell&) { return false; }, Rooms);
		return !Rooms.IsEmpty();
	};
	FAcEnvCellPortal& UpperReturn = Parts[12].Portals[0];
	UpperReturn.bHasBounds = false;
	TestFalse(TEXT("An unbounded return cannot seat a pocket"), HasPocket());
	UpperReturn.bHasBounds = true;
	UpperReturn.Max.Z = 3.;
	TestFalse(TEXT("The opening must cover the lintel as well as the cheek"), HasPocket());
	UpperReturn.Max.Z = 3.75;
	Parts[12].AcPos.X = .25;
	TestFalse(TEXT("A return on a different plane rejects the chamber"), HasPocket());
	Parts[12].AcPos.X = 0.;
	TestTrue(TEXT("Restoring the full opening admits the chamber"), HasPocket());
	Parts[7].Surfaces[0] = 0;
	TestFalse(TEXT("foreign roof keeps its own lighting"), HasPocket());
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
	TestTrue(TEXT("and the warning names both rooms"), Error.Contains(TEXT("StoneAndTimber/straight")) &&
		Error.Contains(TEXT("dungeon-0107/straight")));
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

	// Reuse the two-cell reach to isolate streaming from the passage fitter.
	// The anchor stays unchanged while the west mouth gains and loses its roof.
	Service->Reset();
	Rules->Name = TEXT("EarthTunnel");
	Rules->Rules[0].Id = TEXT("gray-elbow");
	Next.ShapeKey = 0x01250001;
	Service->OnEnvCellRealized(HallCell, Hall, {}, HallShell, 20.0);
	Service->OnEnvCellRealized(NextCell, Next, {}, NextShell, 20.0);
	auto IsSettled = [&](double Now)
	{
		Service->Tick(Empty, Now);
		FAcCellLightingView View;
		return Service->DescribeCellLighting(HallCell, View) && !View.Rooms.IsEmpty() && View.bSettled;
	};
	TestTrue(TEXT("The bend settles before the west roof arrives"), IsSettled(21.0));
	UStaticMeshComponent* Roof = NewObject<UStaticMeshComponent>(NextShell);
	Roof->SetupAttachment(NextShell->GetRootComponent());
	Roof->ComponentTags.Add(TEXT("gray_elbow"));
	Roof->RegisterComponent();
	TestFalse(TEXT("A late west roof reopens placement"), IsSettled(22.0));
	TestTrue(TEXT("The same roof allows placement to settle"), IsSettled(23.0));
	Roof->SetVisibility(false);
	TestFalse(TEXT("Losing the west roof also reopens placement"), IsSettled(24.0));
	TestTrue(TEXT("A hidden roof does not keep the bend dirty"), IsSettled(25.0));
	World->DestroyWorld(false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHallChandelierSpacingTest, "AcBridge.Dungeons.LightRules.ChandelierSpacing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Rule chandeliers in one connected hall keep minimum spacing from each other and from retail chandeliers (#10372).
bool FAcHallChandelierSpacingTest::RunTest(const FString&)
{
	// Build a 2x4 single-storey hall (X = 0, 10; Y = 0, 10, 20, 30) that produces three 4-cell meetings
	// 10 m apart at (5, 5), (5, 15), and (5, 25).
	constexpr uint32 HallCeiling = 0x0800011F;
	constexpr uint32 UpperHallWall = 0x0800018E;
	constexpr uint32 ChandelierSetup = 0x02000081;

	auto BuildHall = [](int32 LengthY) -> TArray<FAcEnvCell>
	{
		TArray<FAcEnvCell> Hall;
		Hall.SetNum(2 * LengthY);
		auto Idx = [](int32 X, int32 Y) { return static_cast<uint16>(0x100 + Y * 2 + X); };
		for (int32 Y = 0; Y < LengthY; ++Y)
		{
			for (int32 X = 0; X < 2; ++X)
			{
				FAcEnvCell& C = Hall[Y * 2 + X];
				C.ShapeKey = 0x01230005;
				C.AcPos = FVector(X * 10.0, Y * 10.0, 6.0);
				C.Surfaces = {HallCeiling, UpperHallWall};
				FAcEnvCellPatch Ceil;
				Ceil.Slot = 0;
				Ceil.Normal = FVector(0.0, 0.0, -1.0);
				Ceil.Distance = -4.0f;
				Ceil.Outline = {{-5, -5}, {5, -5}, {5, 5}, {-5, 5}};
				C.Patches.Add(Ceil);
				auto Link = [&](int32 NX, int32 NY, const FVector& MinP, const FVector& MaxP)
				{
					if (NX < 0 || NX >= 2 || NY < 0 || NY >= LengthY) { return; }
					FAcEnvCellPortal P;
					P.OtherCell = Idx(NX, NY);
					P.bHasBounds = true;
					P.Min = MinP;
					P.Max = MaxP;
					C.Portals.Add(P);
				};
				Link(X + 1, Y, FVector(5.0, -5.0, 0.0), FVector(5.0, 5.0, 4.0));
				Link(X - 1, Y, FVector(-5.0, -5.0, 0.0), FVector(-5.0, 5.0, 4.0));
				Link(X, Y + 1, FVector(-5.0, 5.0, 0.0), FVector(5.0, 5.0, 4.0));
				Link(X, Y - 1, FVector(-5.0, -5.0, 0.0), FVector(5.0, -5.0, 4.0));
			}
		}
		return Hall;
	};

	auto CollectSorted = [](const AcDungeonLightRules::FRuleSet& InRules, const TArray<FAcEnvCell>& Hall, bool bReverse) -> TArray<FVector>
	{
		auto FindIn = [&Hall](uint16 Id) -> const FAcEnvCell*
		{
			const int32 Offset = static_cast<int32>(Id) - 0x100;
			return Hall.IsValidIndex(Offset) ? &Hall[Offset] : nullptr;
		};
		auto Unlit = [](const FAcEnvCell&) { return false; };
		TArray<FVector> Positions;
		for (int32 Step = 0; Step < Hall.Num(); ++Step)
		{
			const int32 I = bReverse ? (Hall.Num() - 1 - Step) : Step;
			TArray<AcDungeonLightRules::FRuleRoom> Rooms;
			AcDungeonLightRules::Generate(InRules, Hall[I], FindIn, Unlit, Rooms);
			for (const AcDungeonLightRules::FRuleRoom& Room : Rooms)
			{
				for (const FAcLightSlot& Slot : Room.Room.Slots)
				{
					const FVector Mount = Slot.Mount.GetLocation();
					Positions.Add(Hall[I].AcPos + FVector(Mount.X, -Mount.Y, Mount.Z) / 100.0);
				}
			}
		}
		Positions.Sort([](const FVector& A, const FVector& B)
		{
			if (!FMath::IsNearlyEqual(A.X, B.X, 0.01)) { return A.X < B.X; }
			if (!FMath::IsNearlyEqual(A.Y, B.Y, 0.01)) { return A.Y < B.Y; }
			return A.Z < B.Z;
		});
		return Positions;
	};

	auto PositionsMatch = [](const TArray<FVector>& A, const TArray<FVector>& B) -> bool
	{
		if (A.Num() != B.Num()) { return false; }
		for (int32 I = 0; I < A.Num(); ++I)
		{
			if (!A[I].Equals(B[I], 0.01)) { return false; }
		}
		return true;
	};

	AcDungeonLightRules::FRuleSet Rules;
	FString Error;
	const FString Json = TEXT(R"({"schema": "mattekar.dungeon-light-rules.v1", "rules": [
		{"id": "hall", "selector": "stone_timber_hall", "visible_lights_only": true,
		 "fixture": {"slot": {"id": "hall-chandelier", "kind": "fixture", "setup": "0x02000081", "chain": "long", "covers_cm": 0},
		  "clear_radius_m": 2.0, "standing_m": 2.75, "travel_m": 3.0, "meetings": true, "open_bays": false, "min_spacing_m": 12.0}}]})");
	if (!TestTrue(TEXT("hall spacing rule parses"), AcDungeonLightRules::Parse(Json, Rules, Error)))
	{
		return false;
	}
	TestEqual(TEXT("min_spacing_m reads"), Rules.Rules[0].Hanging.MinSpacing, 12.0);

	AcDungeonLightRules::FRuleSet DefaultRules;
	const FString DefaultJson = TEXT(R"({"schema": "mattekar.dungeon-light-rules.v1", "rules": [
		{"id": "hall", "selector": "stone_timber_hall", "visible_lights_only": true,
		 "fixture": {"slot": {"id": "hall-chandelier", "kind": "fixture", "setup": "0x02000081", "chain": "long", "covers_cm": 0},
		  "clear_radius_m": 2.0, "standing_m": 2.75, "travel_m": 3.0, "meetings": true, "open_bays": false}}]})");
	if (!TestTrue(TEXT("hall spacing default parses"), AcDungeonLightRules::Parse(DefaultJson, DefaultRules, Error)))
	{
		return false;
	}
	TestEqual(TEXT("default min_spacing_m is 8 m"), DefaultRules.Rules[0].Hanging.MinSpacing, 8.0);

	// 1) Three 10 m-spaced meetings thin to two evenly spaced 20 m apart, with identical positions regardless of order.
	TArray<FAcEnvCell> Cells = BuildHall(4);
	const TArray<FVector> ForwardPositions = CollectSorted(Rules, Cells, false);
	const TArray<FVector> ReversePositions = CollectSorted(Rules, Cells, true);
	TestEqual(TEXT("three 10 m meetings thin to two"), ForwardPositions.Num(), 2);
	if (ForwardPositions.Num() == 2)
	{
		TestTrue(TEXT("kept chandeliers are at least 12 m apart"),
			FVector::Dist2D(ForwardPositions[0], ForwardPositions[1]) >= 12.0);
	}
	TestTrue(TEXT("kept positions are identical regardless of cell order"), PositionsMatch(ForwardPositions, ReversePositions));

	// 2) True 3D ceiling-plate match (retail hung from the same 10 m ceiling -> plate at Z=10.0 m, within 0.5 m of
	// the long-chain rule plate at Z=9.97 m): kept as AcDungeonChandelierFit's replacement, still thinning (5, 15).
	FAcScenePlacement Retail;
	Retail.PlacementId = 0x40000010;
	Retail.ModelId = ChandelierSetup;
	Retail.AcPos = FVector(5.0, 5.0, 10.0 - AcChandelierChain::PlateAboveMountCm / 100.0);
	Cells[0].Statics.Add(Retail);

	const TArray<FVector> WithCoincident = CollectSorted(Rules, Cells, false);
	TestEqual(TEXT("coincident 3D ceiling-plate retail chandelier keeps its replacement and far meeting"), WithCoincident.Num(), 2);
	TestTrue(TEXT("replacement at (5, 5) is kept"), WithCoincident.ContainsByPredicate([&](const FVector& P)
	{
		return FVector::Dist2D(P, Retail.AcPos) <= 0.5;
	}));

	// 3) Same XY (5, 5) on a lower storey (Z=2.0 -> plate at Z=3.77 m, >6 m below the 10 m ceiling): NOT coincident,
	// so it stands down the crowded upper meeting at (5, 5) instead of falsely bypassing spacing.
	Cells[0].Statics[0].AcPos = FVector(5.0, 5.0, 2.0);
	const TArray<FVector> WithLowerStorey = CollectSorted(Rules, Cells, false);
	TestFalse(TEXT("lower-storey retail chandelier at same XY is not treated as coincident"),
		WithLowerStorey.ContainsByPredicate([&](const FVector& P) { return FVector::Dist2D(P, FVector(5.0, 5.0, 0.0)) <= 0.5; }));

	// 4) Horizontally offset retail chandelier at (5, 8) on the same ceiling suppresses both (5, 5) and (5, 15).
	Cells[0].Statics[0].AcPos = FVector(5.0, 8.0, 10.0 - AcChandelierChain::PlateAboveMountCm / 100.0);
	const TArray<FVector> WithOffset = CollectSorted(Rules, Cells, false);
	TestEqual(TEXT("offset retail chandelier stands down crowded rule chandeliers while leaving far one"), WithOffset.Num(), 1);
	if (WithOffset.Num() == 1)
	{
		TestTrue(TEXT("remaining rule chandelier is at least 12 m from offset retail chandelier"),
			FVector::Dist2D(WithOffset[0], Cells[0].Statics[0].AcPos) >= 12.0);
	}

	// 5) Open hall larger than 128 cells (2x70 = 140 cells): kept positions are identical from either end.
	const TArray<FAcEnvCell> LargeHall = BuildHall(70);
	const TArray<FVector> LargeForward = CollectSorted(Rules, LargeHall, false);
	const TArray<FVector> LargeReverse = CollectSorted(Rules, LargeHall, true);
	TestEqual(TEXT("140-cell hall thins 69 meetings to 35"), LargeForward.Num(), 35);
	TestTrue(TEXT("140-cell hall kept positions are identical regardless of start cell"), PositionsMatch(LargeForward, LargeReverse));

	// 6) Portals with unknown bounds (bHasBounds=false) are not treated as open hall links: severing the
	// bounds between Y=1 and Y=2 prevents a retail chandelier at (5, 25) from suppressing (5, 5) even at 25 m spacing.
	AcDungeonLightRules::FRuleSet WideRules;
	const FString WideJson = TEXT(R"({"schema": "mattekar.dungeon-light-rules.v1", "rules": [
		{"id": "hall", "selector": "stone_timber_hall", "visible_lights_only": true,
		 "fixture": {"slot": {"id": "hall-chandelier", "kind": "fixture", "setup": "0x02000081", "chain": "long", "covers_cm": 0},
		  "clear_radius_m": 2.0, "standing_m": 2.75, "travel_m": 3.0, "meetings": true, "open_bays": false, "min_spacing_m": 25.0}}]})");
	if (!TestTrue(TEXT("wide spacing rule parses"), AcDungeonLightRules::Parse(WideJson, WideRules, Error)))
	{
		return false;
	}
	TArray<FAcEnvCell> SplitHall = BuildHall(4);
	FAcScenePlacement FarRetail;
	FarRetail.PlacementId = 0x40000020;
	FarRetail.ModelId = ChandelierSetup;
	FarRetail.AcPos = FVector(5.0, 22.0, 10.0 - AcChandelierChain::PlateAboveMountCm / 100.0);
	SplitHall[4].Statics.Add(FarRetail);
	const TArray<FVector> ConnectedPositions = CollectSorted(WideRules, SplitHall, false);
	TestFalse(TEXT("connected bounded hall lets retail chandelier at (5, 22) suppress (5, 5) at 25 m spacing"),
		ConnectedPositions.ContainsByPredicate([](const FVector& P) { return FVector::Dist2D(P, FVector(5.0, 5.0, 0.0)) <= 0.5; }));
	// Clear bounds on ONE side only (Y=1 -> Y=2, leaving Y=2 -> Y=1 bounded) to verify asymmetric portal metadata
	// still refuses to bridge and keeps identical results from either end.
	for (FAcEnvCell& C : SplitHall)
	{
		for (FAcEnvCellPortal& P : C.Portals)
		{
			const int32 OwnY = FMath::RoundToInt(C.AcPos.Y / 10.0);
			const int32 OtherY = (static_cast<int32>(P.OtherCell) - 0x100) / 2;
			if (OwnY == 1 && OtherY == 2)
			{
				P.bHasBounds = false;
			}
		}
	}
	const TArray<FVector> SplitForward = CollectSorted(WideRules, SplitHall, false);
	const TArray<FVector> SplitReverse = CollectSorted(WideRules, SplitHall, true);
	TestTrue(TEXT("one-sided unbounded portals do not bridge separate halls"),
		SplitForward.ContainsByPredicate([](const FVector& P) { return FVector::Dist2D(P, FVector(5.0, 5.0, 0.0)) <= 0.5; }));
	TestTrue(TEXT("one-sided unbounded portals keep identical results from either end"),
		PositionsMatch(SplitForward, SplitReverse));
	return !HasAnyErrors();
}
#endif
