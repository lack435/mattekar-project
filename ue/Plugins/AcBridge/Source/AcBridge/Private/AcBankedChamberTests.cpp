#include "AcDarkChamber.h"

#include "AcDungeonLightRules.h"
#include "AcEnvCellPatch.h"
#include "AcMineRock.h"
#include "AcMineShoring.h"
#include "AcMineSpoil.h"
#include "AcWorldStreamerTypes.h"
#include "Misc/AutomationTest.h"
#include "ProceduralMeshComponent.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBankOutcropTest, "Mattekar.WorldStream.EarthTunnel.BankOutcrop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBankOutcropTest::RunTest(const FString&)
{
	using namespace AcDarkChamber;
	FAcEnvCell Cells[4];
	const auto FindCell = [&](uint16 Id) -> const FAcEnvCell* { return &Cells[Id]; };
	TMap<uint16, FTile> Tiles;
	const TArray<uint16> Members{0, 1, 2, 3};
	for (const uint16 Id : Members)
	{
		FTile& Tile = Tiles.Add(Id);
		Tile.Gallery = EGallery::BankedRoom;
		const FRotator Turn(0., 90. * Id, 0.);
		Tile.Frame = FTransform(Turn, Turn.RotateVector(FVector(-500., -500., 0.)));
		Cells[Id].Surfaces = {FloorSurface};
		FAcEnvCellPatch& Face = Cells[Id].Patches.AddDefaulted_GetRef();
		Face.Slot = 0;
		Face.Normal = FVector(-.6, .6, 1.).GetSafeNormal();
		Face.Distance = -3. * Face.Normal.Z;
		const FVector Along = AcEnvCellPatch::Along(Face.Normal);
		const FVector Up = FVector::CrossProduct(Face.Normal, Along);
		for (const FVector& Point : {FVector(0., -5., 0.), FVector(5., -5., 3.), FVector(5., 0., 0.)})
		{
			Face.Outline.Emplace(Point | Along, Point | Up);
		}
	}
	FindBankOutcrops(MakeArrayView(Members).Left(3), FindCell, Tiles);
	TestTrue(TEXT("An open fan keeps the original slopes"), Tiles[0].Outcrops.IsEmpty());
	FindBankOutcrops(Members, FindCell, Tiles);
	TMap<FIntVector, FVector> Normals;
	int32 Matches = 0;
	double Lowest = 0.;
	double Highest = 0.;
	bool bFlatFoot = true;
	bool bSharedRim = true;
	for (const uint16 Id : Members)
	{
		const FTile& Tile = Tiles[Id];
		if (!TestEqual(TEXT("One face per quarter"), Tile.Outcrops.Num(), 1)) { return false; }
		const TArray<FProcMeshSection> Levels = BuildBankedRoom(Cells[Id], Tile, {});
		for (const FProcMeshVertex& Vertex : Levels[Id % 3].ProcVertexBuffer)
		{
			const FVector P = Tile.Frame.TransformPosition(Vertex.Position);
			const double Retail = 300. - .6 * (FMath::Abs(P.X) + FMath::Abs(P.Y));
			Lowest = FMath::Min(Lowest, P.Z - Retail);
			Highest = FMath::Max(Highest, P.Z - Retail);
			if (Retail < .01)
			{
				bFlatFoot &= FMath::Abs(P.Z) < .01;
			}
			if (FMath::Min(FMath::Abs(P.X), FMath::Abs(P.Y)) < .01)
			{
				const FIntVector Key(P.GridSnap(.01) * 100.);
				const FVector Normal = Tile.Frame.TransformVectorNoScale(Vertex.Normal);
				if (const FVector* Previous = Normals.Find(Key))
				{
					++Matches;
					bSharedRim &= Previous->Equals(Normal, .001);
				}
				Normals.Add(Key, Normal);
			}
		}
	}
	TestTrue(TEXT("The foot stays on the floor"), bFlatFoot);
	TestTrue(TEXT("Turned faces share ridge normals across detail levels"), Matches > 60 && bSharedRim);
	TestTrue(TEXT("Ridges soften within the walking tolerance"), Lowest < -3. && Lowest >= -7.01);
	TestTrue(TEXT("Stone relief stays close to collision"), Highest > 4. && Highest <= 11.01);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMineDoorRailsTest, "Mattekar.WorldStream.EarthTunnel.BankedRoomRails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMineDoorRailsTest::RunTest(const FString&)
{
	FAcEnvCell Lining;
	Lining.AcPos = FVector(20., 10., 0.);
	Lining.AcRot = FRotator(0., 90., 0.).Quaternion();
	Lining.Surfaces = {0x08000135u, 0x08000136u};
	FAcEnvCellPatch& Sill = Lining.Patches.AddDefaulted_GetRef();
	Sill.Slot = 0;
	Sill.Normal = FVector::UpVector;
	Sill.Distance = 0.;
	Sill.Outline = {{-5., -2.3}, {0., -2.3}, {0., 2.3}, {-5., 2.3}};
	for (const double Side : {-1., 1.})
	{
		FAcEnvCellPatch& Face = Lining.Patches.AddDefaulted_GetRef();
		Face.Slot = 1;
		Face.Normal = FVector(0., -Side, (8. / 3. - 2.3) / 2.1).GetSafeNormal();
		Face.Distance = Face.Normal.Y * Side * 2.3;
		const FVector Along = AcEnvCellPatch::Along(Face.Normal);
		const FVector Rise = Face.Normal.Cross(Along);
		for (const FVector& Point : {FVector(-5., Side * 2.3, 0.), FVector(0., Side * 2.3, 0.),
			FVector(-3.5, Side * 8. / 3., 2.1), FVector(-5., Side * 8. / 3., 2.1)})
		{
			Face.Outline.Emplace(Point.Dot(Along), Point.Dot(Rise));
		}
	}
	Lining.Portals.AddDefaulted_GetRef().OtherCell = 0x102;
	AcDungeonGeneration::FBlockSnapshot Block;
	AcDarkChamber::FTile Tile;
	Tile.Gallery = AcDarkChamber::EGallery::MineRock;
	TMap<uint32, AcMineShoring::FRun> Runs;
	AcDungeonGeneration::FKeyWriter Clear, Occupied;
	constexpr uint32 Id = 0x01110101;
	AcMineShoring::Fit(Block, Lining, Id, &Tile, Clear, Runs);
	if (!TestTrue(TEXT("Both sides fit"), Runs.Contains(Id) && Runs[Id].RailSides == 3)) { return false; }
	FAcEnvCell Bank;
	Bank.Statics.AddDefaulted_GetRef().AcPos = Lining.AcPos + Lining.AcRot.RotateVector(FVector(-3., -2.5, 1.));
	Block.Cells.Emplace(0x01110102u, MoveTemp(Bank));
	Block.Index();
	Runs.Reset();
	AcMineShoring::Fit(Block, Lining, Id, &Tile, Occupied, Runs);
	TestTrue(TEXT("A fixture in the adjoining bank clears only its own side"),
		Runs.Contains(Id) && Runs[Id].RailSides == 2 && Clear.Finish() != Occupied.Finish());
	TArray<TSharedPtr<FJsonValue>> Pieces;
	AcMineShoring::Append(Runs.Find(Id), Pieces);
	TestFalse(TEXT("The opposite side still has timber"), Pieces.IsEmpty());
	for (const TSharedPtr<FJsonValue>& Piece : Pieces)
	{
		const auto& Position = Piece->AsObject()->GetArrayField(TEXT("translation"));
		TestTrue(TEXT("Timber begins outside the door and clear of the walk"),
			Position[0]->AsNumber() > -435. && Position[1]->AsNumber() < -220.);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBankedRoomTest, "Mattekar.WorldStream.EarthTunnel.BankedRoom",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static void CheckMineTreads(FAutomationTestBase& Test)
{
	const FVector A(-290., -380., 0.);
	const FVector B(300., -450., 0.);
	const FVector C(-230., 500., -600.);
	const FVector D(230., 500., -600.);
	const FVector Normal = (B - A).Cross(C - A).GetSafeNormal();
	const TArray<FVector> Landing{B, A, FVector(-500., -500., 0.)};
	const TArray<FVector> Grade{A, C, B};
	const FVector Middle = (A + B) * .5;
	FProcMeshVertex Flat;
	Flat.Position = Middle;
	Flat.Normal = FVector::UpVector;
	Flat.UV1 = FVector2D::ZeroVector;
	FProcMeshVertex Down = Flat;
	Down.Normal = Normal;
	AcMineSpoil::FindCrest(0x01E70002, Landing).Ease(Middle, Flat);
	AcMineSpoil::FindCrest(0x01E70001, Grade).Ease(Middle, Down);
	Test.TestTrue(TEXT("Both cells meet on the same shallow roll"), Flat.Position.Z < -2. && Flat.Position.Z > -5. &&
		Flat.Position.Equals(Down.Position, .001) && Flat.Normal.Equals(Down.Normal, .001));

	FAcEnvCell Ramp;
	const FVector Mirror(1., -1., 1.);
	for (const FVector& Corner : {A, D})
	{
		FAcEnvCellPatch& Face = Ramp.Patches.AddDefaulted_GetRef();
		Face.Normal = (B - Corner).Cross(C - Corner).GetSafeNormal();
		Face.Normal *= Mirror * FMath::Sign(Face.Normal.Z);
		Face.Distance = Face.Normal.Dot(Corner * Mirror) * .01;
		const FVector Along = AcEnvCellPatch::Along(Face.Normal);
		const FVector Up = Face.Normal.Cross(Along);
		for (const FVector& Point : {Corner, B, C})
		{
			const FVector Local = Point * Mirror * .01;
			Face.Outline.Emplace(Local.Dot(Along), Local.Dot(Up));
		}
	}
	AcMineShoring::FRun Open;
	AcMineShoring::FitCleats(Ramp, {}, Open);
	if (!Test.TestTrue(TEXT("Both pitches carry timber"), !Open.Cleats.IsEmpty() &&
		!Open.Cleats[0].Normal.Equals(Open.Cleats.Last().Normal, .01))) { return; }
	for (const AcMineShoring::FCleat& Board : Open.Cleats)
	{
		Test.TestTrue(TEXT("Both ends bed into the same face"), FMath::IsNearlyEqual((B - Board.Seat).Dot(Board.Normal), 8.1, .01) &&
			FMath::IsNearlyEqual((B - Board.Tip).Dot(Board.Normal), 9.3, .01));
	}
	const TArray<FVector> Fixtures{Open.Cleats[0].Seat};
	AcMineShoring::FRun Reserved;
	AcMineShoring::FitCleats(Ramp, Fixtures, Reserved);
	Test.TestTrue(TEXT("A fixture removes only nearby boards"), !Reserved.Cleats.IsEmpty() && Reserved.Cleats.Num() < Open.Cleats.Num());
}

static void CheckDescentLight(FAutomationTestBase& Test, FAcEnvCell& Cut, TFunctionRef<const FAcEnvCell*(uint16)> Find)
{
	FAcEnvCellPatch& Return = Cut.Patches.AddDefaulted_GetRef();
	Return.Normal = FVector(.93, .17, -.34).GetSafeNormal();
	Return.Slot = 1;
	const FVector Seat(-2.6, -2., -2.25);
	Return.Distance = Return.Normal.Dot(Seat);
	const FVector Along = AcEnvCellPatch::Along(Return.Normal);
	const FVector Up = Return.Normal.Cross(Along);
	const FVector2D Center(Seat.Dot(Along), Seat.Dot(Up));
	Return.Outline = {Center + FVector2D(-1., -.5), Center + FVector2D(1., -.5), Center + FVector2D(0., 1.)};

	AcDungeonLightRules::FRuleSet Rules;
	Rules.Name = TEXT("Mines");
	Rules.bRetailLightsFirst = true;
	AcDungeonLightRules::FRule& Rule = Rules.Rules.AddDefaulted_GetRef();
	Rule.Selector = AcDungeonLightRules::ESelector::FinishRoom;
	FAcLightSlot& Bracket = Rule.Room.Slots.AddDefaulted_GetRef();
	Bracket.Kind = EAcLightSlotKind::MineBracketLantern;
	Bracket.Clearance = FBox(FVector(-24., -63., -60.), FVector(24., 24., 22.));
	TArray<AcDungeonLightRules::FRuleRoom> Rooms;
	AcDungeonLightRules::Generate(Rules, Cut, Find, [](const FAcEnvCell&) { return false; }, Rooms);
	if (!Test.TestEqual(TEXT("The descent gets its own light survey"), Rooms.Num(), 1)) { return; }
	const FAcLightRoom& Room = Rooms[0].Room;
	if (!Test.TestEqual(TEXT("One bracket below the rim"), Room.Slots.Num(), 1)) { return; }
	const FAcLightSlot& Lamp = Room.Slots[0];
	const FVector Wick = Lamp.LightLocation();
	Test.TestTrue(TEXT("Lamp stays below the rim and outside the walking lane"),
		Wick.Z < -240. && Wick.X < -200. && Lamp.Kind == EAcLightSlotKind::MineBracketLantern);
	const TArray<FBox> Props{Lamp.PrefabClearance()};
	const TArray<FVector> Lights{Wick};
	Test.TestTrue(TEXT("An empty descent gets a light"), AcPrefabLightSlots::Resolve(Room, {}, {}).States[0] == EAcLightSlotState::Lit);
	Test.TestTrue(TEXT("The bracket yields to a prop"), AcPrefabLightSlots::Resolve(Room, {}, Props).States[0] == EAcLightSlotState::Blocked);
	Test.TestTrue(TEXT("Retail lighting takes priority"), AcPrefabLightSlots::Resolve(Room, Lights, {}).States[0] == EAcLightSlotState::Suppressed);
}

static void CheckMineDescent(FAutomationTestBase& Test, TArray<FAcEnvCell> Cells)
{
	using namespace AcDarkChamber;
	const auto Find = [&](uint16 Id) -> const FAcEnvCell* { return Cells.IsValidIndex(Id) ? &Cells[Id] : nullptr; };
	Cells[1].ShapeKey = 0x01E70002;
	FAcEnvCell& Cut = Cells.AddDefaulted_GetRef();
	Cut.ShapeKey = 0x01E70001;
	Cut.AcPos = Cells[1].AcPos;
	Cut.AcRot = Cells[1].AcRot;
	Cut.Surfaces = {0x08000135u, 0x08000137u};
	Cut.Patches = Cells[1].Patches;
	FAcEnvCellPatch& Side = Cut.Patches.AddDefaulted_GetRef();
	Side.Normal = FVector::XAxisVector;
	Side.Slot = 1;
	Side.Distance = -2.;
	Side.Outline = {{-4., -3.}, {4., 0.}, {-2., 0.}};
	FAcEnvCellPortal& Hole = Cells[1].Portals.AddDefaulted_GetRef();
	Hole.bHasBounds = true;
	Hole.Min = FVector(-2., -4., 0.);
	Hole.Max = FVector(2., 4., 0.);
	Hole.OtherCell = 8;
	Cut.Portals.Add_GetRef(Hole).OtherCell = 1;
	CheckDescentLight(Test, Cut, Find);
	FTile Tile;
	Test.TestTrue(TEXT("A descending cut shares its landing's roof"),
		FChamberSurvey().MeasureBankedRoom(Cut, Find, Tile) && Tile.Gallery == EGallery::MineRock);
	const TArray<AcMineShoring::FCutSide> Sides = AcMineShoring::CutSides(Cells[1], Find);
	if (Test.TestEqual(TEXT("One sloped cheek meets the upper walk"), Sides.Num(), 1))
	{
		const FVector Wick = Sides[0].FallenLantern().TransformPosition(AcMineWickOffset);
		Test.TestTrue(TEXT("Lantern lies at the edge"), FMath::IsNearlyEqual(Wick.Z, 10., .01));
		Cut.Statics.AddDefaulted_GetRef().AcPos = Cut.AcPos + Cut.AcRot.RotateVector(Wick * FVector(.01, -.01, .01));
		Test.TestTrue(TEXT("A fixture below reserves the rim above"), AcMineShoring::CutSides(Cells[1], Find).IsEmpty());
	}
	Cut.Surfaces[1] = FloorSurface;
	Test.TestFalse(TEXT("An unrelated lining cannot enter through the floor"),
		FChamberSurvey().MeasureBankedRoom(Cells[4], Find, Tile));
}

static void CheckMineRoof(FAutomationTestBase& Test, FAcEnvCell Cap)
{
	FAcEnvCellPatch& Pitch = Cap.Patches.AddDefaulted_GetRef();
	Pitch.Normal = FVector(.6, 0., -1.).GetSafeNormal();
	Pitch.Distance = -5. * Pitch.Normal.X;
	const FVector Along = AcEnvCellPatch::Along(Pitch.Normal);
	const FVector Up = Pitch.Normal.Cross(Along);
	for (const FVector& Point : {FVector(-5., -5., 0.), FVector(-5., 0., 0.), FVector(0., 0., 3.)})
	{
		Pitch.Outline.Emplace(Point.Dot(Along), Point.Dot(Up));
	}
	AcMineShoring::FRun Hip;
	AcDungeonGeneration::FBlockSnapshot Room;
	AcMineShoring::FitRoof(Room, Cap, 5, Hip);
	Test.TestTrue(TEXT("A triangular hip cannot carry the roof"), Hip.Roof.IsEmpty());
	const FVector End(0., -5., 3.);
	Pitch.Outline.Emplace(End.Dot(Along), End.Dot(Up));
	AcMineShoring::FRun Open;
	AcMineShoring::FitRoof(Room, Cap, 5, Open);
	Test.TestEqual(TEXT("A complete pitched bay takes one rafter"), Open.Roof.Num(), 1);
	FAcEnvCell Below;
	Below.Statics.AddDefaulted_GetRef().AcPos = Cap.AcPos + Cap.AcRot.RotateVector(FVector(-4.8, -2.5, -.5));
	Room.Cells.Emplace(1, MoveTemp(Below));
	Room.Index();
	AcMineShoring::FRun Blocked;
	AcMineShoring::FitRoof(Room, Cap, 5, Blocked);
	Test.TestTrue(TEXT("An adjoining fixture reserves the rotated seat"), Blocked.Roof.IsEmpty());
}

bool FAcBankedRoomTest::RunTest(const FString&)
{
	using namespace AcDarkChamber;
	FAcEnvCell Cells[8];
	const auto FindCell = [&](uint16 Id) -> const FAcEnvCell* { return Id < 8 ? &Cells[Id] : nullptr; };
	const auto Link = [](FAcEnvCell& Cell, uint16 Other, const FVector& Center, const FVector& Extent)
	{
		FAcEnvCellPortal& Portal = Cell.Portals.AddDefaulted_GetRef();
		Portal.OtherCell = Other;
		Portal.Min = Center - Extent;
		Portal.Max = Center + Extent;
		Portal.bHasBounds = true;
	};
	// Each quarter is turned into the next. One wall of the lower
	// course meets a double-height ramp opening at the bottom.
	const FVector Positions[] = {{0., 0., 0.}, {10., 0., 0.}, {10., -10., 0.}, {0., -10., 0.}};
	for (uint16 Corner = 0; Corner < 4; ++Corner)
	{
		FAcEnvCell& Body = Cells[Corner];
		FAcEnvCell& Cap = Cells[Corner + 4];
		Body.ShapeKey = 0x02970000;
		Cap.ShapeKey = 0x02990000;
		Body.AcPos = Positions[Corner];
		Cap.AcPos = Body.AcPos + FVector(0., 0., 6.);
		Cap.AcRot = Body.AcRot = FRotator(0., -90. * Corner, 0.).Quaternion();
		Body.Surfaces = {FloorSurface};
		Cap.Surfaces = {0x0800017Cu};
		Link(Body, Corner + 4, FVector(0., 0., 6.), FVector(5., 5., 0.));
		Link(Cap, Corner, FVector::ZeroVector, FVector(5., 5., 0.));
		Link(Body, (Corner + 1) % 4, FVector(5., 0., 3.), FVector(0., 5., 3.));
		Link(Body, (Corner + 3) % 4, FVector(0., -5., 3.), FVector(5., 0., 3.));
		for (FAcEnvCell* Part : {&Body, &Cap})
		{
			FAcEnvCellPatch& Face = Part->Patches.AddDefaulted_GetRef();
			Face.Slot = 0;
			Face.Normal = Part == &Body ? FVector::UpVector : -FVector::UpVector;
			Face.Distance = Part == &Body ? 0. : -3.;
			Face.Outline = {{-5., -5.}, {5., -5.}, {5., 5.}, {-5., 5.}};
		}
	}
	FChamberSurvey Survey;
	FTile Tile;
	int32 Pockets = 0;
	for (const FAcEnvCell& Cell : Cells)
	{
		if (!TestTrue(TEXT("Turned quarters fit"), Survey.MeasureBankedRoom(Cell, FindCell, Tile))) { return false; }
		bool bCeiling = false;
		FTransform Seat = FTransform::Identity;
		TArray<uint16> Reach;
		if (FindPocket(Cell, FindCell, Seat, bCeiling, Reach, &Survey))
		{
			++Pockets;
			TestTrue(TEXT("The lid supplies the light"), bCeiling);
			TestEqual(TEXT("Count the retail lights below"), Reach.Num(), 1);
			TestTrue(TEXT("Seat follows the deformed lid"), Seat.GetTranslation().Z > 200.);
		}
	}
	TestEqual(TEXT("One pocket per column"), Pockets, 4);
	{
		TArray<FAcEnvCell> Mine(Cells, UE_ARRAY_COUNT(Cells));
		const auto FindMine = [&](uint16 Id) -> const FAcEnvCell* { return Mine.IsValidIndex(Id) ? &Mine[Id] : nullptr; };
		for (FAcEnvCell& Part : Mine) { Part.Surfaces = {0x0800013Bu}; }
		FChamberSurvey Plain;
		TestFalse(TEXT("Shared earth alone does not identify a mine"), Plain.MeasureBankedRoom(Mine[4], FindMine, Tile));
		Mine[0].Surfaces.Add(0x0800013Au);
		FAcEnvCellPatch Wall = Mine[0].Patches[0];
		Wall.Slot = 1;
		Wall.Normal = FVector::XAxisVector;
		Wall.Distance = -5.;
		Wall.Outline = {{-5., 0.}, {5., 0.}, {5., 6.}, {-5., 6.}};
		Mine[0].Patches.Add(Wall);
		Wall.Normal = FVector::YAxisVector;
		Mine[0].Patches.Add(Wall);
		FChamberSurvey Rock;
		TestTrue(TEXT("The crown finds its mineral bank"), Rock.MeasureBankedRoom(Mine[4], FindMine, Tile));
		TestTrue(TEXT("Mine finish reaches the separate crown"), Tile.Gallery == EGallery::MineRock);
		CheckMineRoof(*this, Mine[5]);
		CheckMineDescent(*this, Mine);
		CheckMineTreads(*this);
		Rock.MeasureBankedRoom(Mine[0], FindMine, Tile);
		// A rotated bank can take shoring, unless a retail fixture is in its way.
		FAcEnvCell Bank;
		Bank.AcPos = FVector(20., 10., 0.);
		Bank.AcRot = FRotator(0., 90., 0.).Quaternion();
		Wall.Outline = {{-5., 3.}, {5., 3.}, {5., 6.}, {-5., 6.}};
		Bank.Patches.Add(Wall);
		TestTrue(TEXT("A straight wall has no return"), AcMineShoring::FindRun(Bank).Corner.IsZero());
		Wall.Normal = FVector::XAxisVector;
		Bank.Patches.Add(Wall);
		const AcMineShoring::FRun Joined = AcMineShoring::FindRun(Bank);
		TestTrue(TEXT("The post follows the shared shoulder"), Joined.Corner.Equals(FVector(-500., 500., 300.), .1));
		TestFalse(TEXT("Intact corners keep their existing lighting"), Joined.CanHangCornerLantern());
		Bank.AcPos.X += 20.;
		const AcMineShoring::FRun Collapsed = AcMineShoring::FindRun(Bank);
		TestTrue(TEXT("A collapsed corner has a surviving lamp mount"), Collapsed.CanHangCornerLantern());
		const FTransform HeaderLamp = Collapsed.CornerLantern();
		TestTrue(TEXT("The cage clears the walkable shoulder by two metres"),
			HeaderLamp.TransformPosition(FVector(0., 0., -56.)).Z > Collapsed.Wall.Z + 200.);
		TestTrue(TEXT("The bracket projects into the room"), HeaderLamp.GetUnitAxis(EAxis::Y).Equals(Collapsed.Inward, .001));
		Bank.Statics.AddDefaulted_GetRef().AcPos = Bank.AcPos + Bank.AcRot.RotateVector(FVector(-4.6, -4.8, 4.));
		const AcMineShoring::FRun Obstructed = AcMineShoring::FindRun(Bank);
		TestFalse(TEXT("A missing return never leaves a floating hook"), Obstructed.CanHangCornerLantern());
		Bank.AcPos.X -= 20.;
		TestTrue(TEXT("A corner fixture only removes the return"),
			Obstructed.Corner.IsZero() && !Obstructed.Inward.IsZero());
		Bank.Statics.Reset();
		Bank.Patches.Reset();
		FAcEnvCellPatch& Slope = Bank.Patches.AddDefaulted_GetRef();
		Slope.Normal = FVector(0., -.6, 1.).GetSafeNormal();
		Slope.Distance = 0.;
		const FVector Axis = AcEnvCellPatch::Along(Slope.Normal);
		const FVector Rise = Slope.Normal.Cross(Axis);
		for (const FVector& Point : {FVector(-2.5, 0., 0.), FVector(2.5, 0., 0.), FVector(2.5, 5., 3.), FVector(-2.5, 5., 3.)})
		{
			Slope.Outline.Add(FVector2D(Point.Dot(Axis), Point.Dot(Rise)));
		}
		TMap<uint32, AcMineShoring::FRun> Runs;
		AcDungeonGeneration::FKeyWriter Clear, Occupied;
		AcDungeonGeneration::FBlockSnapshot Block;
		AcMineShoring::Fit(Block, Bank, 0x102, &Tile, Clear, Runs);
		TestEqual(TEXT("The broad toe takes one run"), Runs.Num(), 1);
		const auto CheckLantern = [this](const AcMineShoring::FRun& Run)
		{
			TestTrue(TEXT("The uphill end stays embedded above the cage"),
				Run.FallenTip.Z > 210. && (Run.FallenTip - Run.Toe).Dot(Run.Normal) < -10.);
			const FTransform Lamp = Run.Lantern();
			const auto Height = [&](const FVector& Point)
			{
				return (Lamp.TransformPosition(Point) - Run.Toe).Dot(Run.Normal);
			};
			const FBox Cage(FVector(-16., -19., -56.), FVector(16., 19., 5.));
			const FTransform ToBank(Run.BankFrame(), Run.Toe);
			const FBox Bounds = Cage.TransformBy(Lamp.GetRelativeTransform(ToBank));
			TestTrue(TEXT("The cage sits partly in the dirt"), Bounds.Min.X < 0. && Height(AcMineWickOffset) > 0.);
			TestTrue(TEXT("The ring and cage stay low on the walkable slope"), Bounds.Max.X < 21.);
		};
		if (const AcMineShoring::FRun* Run = Runs.Find(0x102))
		{
			CheckLantern(*Run);
			Bank.Statics.AddDefaulted_GetRef().AcPos = Bank.AcPos + Bank.AcRot.RotateVector(FVector(0., 4., 2.5));
			const AcMineShoring::FRun Short = AcMineShoring::FindRun(Bank);
			TestTrue(TEXT("An uphill fixture shortens the post without moving the light"),
				Short.FallenTip.IsZero() && Short.Lantern().Equals(Run->Lantern()));
			Bank.Statics.Reset();
		}
		Runs.Reset();
		Bank.Statics.AddDefaulted_GetRef().AcPos = Bank.AcPos + Bank.AcRot.RotateVector(FVector(0., 1., 1.));
		AcMineShoring::Fit(Block, Bank, 0x102, &Tile, Occupied, Runs);
		TestTrue(TEXT("A fixture keeps its space"), Runs.IsEmpty());
		TestTrue(TEXT("The clear fit cannot mask the fixture"), Clear.Finish() != Occupied.Finish());
		Bank.Statics.Reset();
		Slope.Outline.Pop();
		const AcMineShoring::FRun Taper = AcMineShoring::FindRun(Bank);
		TestTrue(TEXT("A deep tapered return takes a fallen timber"), Taper.bTaper);
		if (Taper.bTaper) { CheckLantern(Taper); }
		// A turned bank can meet a separately drawn lining. Both meshes
		// must agree on the eroded crest and leave the sill fixed.
		const FRotator QuarterTurn(0., 90., 0.);
		for (const double Side : {-1., 1.})
		{
			const FVector Knee(-350., Side * 800. / 3., 210.);
			FVector BankNormal = FVector(0., .6, 1.).GetSafeNormal();
			FVector JambNormal = FVector(0., -Side, .175).GetSafeNormal();
			const FVector Cut = AcMineRock::RollDoorEdge(FVector::XAxisVector, Knee, Knee, JambNormal);
			const FVector Turned = AcMineRock::RollDoorEdge(FVector::YAxisVector,
				QuarterTurn.RotateVector(Knee), Knee, BankNormal);
			TestTrue(TEXT("The two sides of the roll meet"), QuarterTurn.RotateVector(Cut).Equals(Turned, .01)
				&& QuarterTurn.RotateVector(JambNormal).Equals(BankNormal, .001));
			TestTrue(TEXT("The roll widens the opening with little loss of height"),
				Side * Cut.Y > 0. && FMath::Abs(Cut.Z + .6 * Cut.X) < 6.);
			TestTrue(TEXT("The floor stays put"), AcMineRock::RollDoorEdge(FVector::XAxisVector,
				FVector(0., Side * 230., 0.), Knee, JambNormal).IsZero());
			TestTrue(TEXT("The frame stays put"), AcMineRock::RollDoorEdge(FVector::XAxisVector,
				FVector(-500., Side * 234., 300.), Knee, JambNormal).IsZero());
		}
		TArray<TSharedPtr<FJsonValue>> Pieces;
		AcMineShoring::Append(&Taper, Pieces);
		TestEqual(TEXT("No board crosses the tapered edge"), Pieces.Num(), 1);
		// The high bank owns the lintel even when its lower half is
		// streamed separately. Its fallen lamp stays on the slope.
		FAcEnvCellPatch& Crown = Bank.Patches.AddDefaulted_GetRef();
		Crown.Normal = FVector::XAxisVector;
		Crown.Distance = -5.;
		const FVector Across = AcEnvCellPatch::Along(Crown.Normal);
		const FVector Vertical = Crown.Normal.Cross(Across);
		for (const FVector& Point : {FVector(-5., -1.45, 3.75), FVector(-5., 1.45, 3.75),
			FVector(-5., 5., 6.), FVector(-5., -5., 6.)})
		{
			Crown.Outline.Add(FVector2D(Point.Dot(Across), Point.Dot(Vertical)));
		}
		const AcMineShoring::FRun Door = AcMineShoring::FindRun(Bank);
		TestTrue(TEXT("Splayed mouth retains the separate bank dressing"),
			Door.Opening.Equals(FVector(-500., 0., 0.), .1) && Door.bTaper);
		if (!Door.Opening.IsZero())
		{
			const FTransform Lamp = Door.DoorLantern();
			TestTrue(TEXT("Cage hangs room-side above the leaf swing"),
				Lamp.TransformPosition(FVector(0., 0., -56.)).Z > 320. && Lamp.GetLocation().X > -450.);
			Bank.Statics.AddDefaulted_GetRef().AcPos = Bank.AcPos + Bank.AcRot.RotateVector(FVector(-5., 0., 4.));
			TestTrue(TEXT("An occupied header keeps its retail fixture"), AcMineShoring::FindRun(Bank).Opening.IsZero());
		}
		const TArray<FProcMeshSection> MineMesh = Build(Mine[0], Tile);
		if (TestFalse(TEXT("Mine walls generated"), MineMesh.IsEmpty()))
		{
			const TArray<FProcMeshVertex>& Vertices = MineMesh[0].ProcVertexBuffer;
			TestTrue(TEXT("A recessed mine corner receives shade"), Vertices.ContainsByPredicate([](const FProcMeshVertex& V)
			{
				return V.Position.Z > 150. && V.UV1.Y > .9;
			}));
			TestTrue(TEXT("The open wall stays exposed"), Vertices.ContainsByPredicate([](const FProcMeshVertex& V)
			{
				return V.Position.Z > 150. && V.UV1.Y < .01;
			}));
		}
		Mine[5].Surfaces[0] = 0x0800017Cu;
		FChamberSurvey Mixed;
		TestFalse(TEXT("A foreign roof stops the fit"), Mixed.MeasureBankedRoom(Mine[0], FindMine, Tile));
	}
	Survey.MeasureBankedRoom(Cells[0], FindCell, Tile);
	for (const FProcMeshSection& Section : Build(Cells[0], Tile))
	{
		TestTrue(TEXT("Tread stays on the collision plane"), Section.SectionLocalBox.IsValid &&
			FMath::IsNearlyZero(Section.SectionLocalBox.Min.Z) && FMath::IsNearlyZero(Section.SectionLocalBox.Max.Z));
	}
	Cells[3].Surfaces[0] = OchreFloor;
	TestFalse(TEXT("Different material across the room"), FChamberSurvey().MeasureBankedRoom(Cells[4], FindCell, Tile));
	Cells[3].Surfaces[0] = FloorSurface;
	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		FAcEnvCell& Body = Cells[Corner];
		FAcEnvCellPatch& Bank = Body.Patches.AddDefaulted_GetRef();
		Bank.Slot = Body.Surfaces.Add(0x0800024Bu);
		Bank.Normal = FVector::XAxisVector;
		Bank.Distance = -5.;
		Bank.Outline = {{-5., 3.}, {5., 3.}, {5., 6.}, {-5., 6.}};
	}
	FChamberSurvey Iron;
	TestTrue(TEXT("A complete iron band keeps the charcoal walk"),
		Iron.MeasureBankedRoom(Cells[2], FindCell, Tile) && Tile.bIronBank && !Tile.IsOchre());
	TestTrue(TEXT("The cap carries the blue-grey slate above the iron band"),
		Iron.MeasureBankedRoom(Cells[6], FindCell, Tile) && Tile.bIronBank);
	TestTrue(TEXT("The same cap in the plain charcoal room keeps its finish"),
		Survey.MeasureBankedRoom(Cells[6], FindCell, Tile) && !Tile.bIronBank);
	Cells[0].ShapeKey = 0x041E0000;
	FAcEnvCellPatch& Triangle = Cells[0].Patches.AddDefaulted_GetRef();
	Triangle.Slot = Cells[0].Surfaces.Add(0x080003B8u);
	Triangle.Normal = FVector::XAxisVector;
	Triangle.Distance = -5.;
	Triangle.Outline = {{-5., 0.}, {5., 6.}, {-5., 6.}};
	TestTrue(TEXT("A triangular return on a ramp continues the mineral bank"),
		FChamberSurvey().MeasureBankedRoom(Cells[0], FindCell, Tile) && Tile.bIronBank);
	Cells[0].ShapeKey = 0x02970000;
	TestFalse(TEXT("An unrelated lining cannot borrow the ramp fit"),
		FChamberSurvey().MeasureBankedRoom(Cells[0], FindCell, Tile));
	Cells[0].Patches.Pop();
	Cells[0].Surfaces.Pop();
	Cells[3].Surfaces[1] = 0x0800017Bu;
	TestFalse(TEXT("A mixed bank waits for its own fit"), FChamberSurvey().MeasureBankedRoom(Cells[0], FindCell, Tile));
	FChamberSurvey Mixed;
	TestTrue(TEXT("A mineral bank can join a plain room through a measured return"),
		Mixed.MeasureConnectedRoom(Cells[0], FindCell, Tile) && Tile.bIronBank);
	TestTrue(TEXT("A mixed room retains a continuous charcoal ceiling"),
		Mixed.MeasureConnectedRoom(Cells[4], FindCell, Tile) && !Tile.bIronBank);
	// At a surface entrance the preferred bank cannot own a dungeon light.
	const TArray<FVector2D> FullRoof = Cells[4].Patches[0].Outline;
	Cells[4].Patches[0].Outline = {{-1., -5.}, {1., -5.}, {1., 5.}, {-1., 5.}};
	bool bAboveEntry = false;
	FTransform EntryMount = FTransform::Identity;
	TArray<uint16> EntryMembers;
	TestTrue(TEXT("The wide bank normally wins over a narrow roof"),
		FindPocket(Cells[0], FindCell, EntryMount, bAboveEntry, EntryMembers, &Mixed) && !bAboveEntry);
	EntryMembers.Reset();
	Cells[0].bSeenOutsideKnown = true;
	Cells[0].bSeenOutside = true;
	TestTrue(TEXT("An enclosed roof lights the entrance and still checks its fixtures"),
		FindPocket(Cells[4], FindCell, EntryMount, bAboveEntry, EntryMembers, &Mixed) &&
		bAboveEntry && EntryMembers.Contains(0) && EntryMount.GetScale3D().X > 2.5);
	Cells[0].bSeenOutside = false;
	Cells[0].bSeenOutsideKnown = false;
	Cells[4].Patches[0].Outline = FullRoof;
	Cells[0].ShapeKey = 0x01E70002;
	Cells[0].Patches.Pop();
	Cells[3].Surfaces[1] = 0x0800024Bu;
	FChamberSurvey Split;
	TestTrue(TEXT("A split walk permits the slate ceiling over the mineral room"),
		Split.MeasureConnectedRoom(Cells[6], FindCell, Tile) && Tile.bIronBank);
	Cells[6].Surfaces[0] = 0x08000369u;
	TestFalse(TEXT("A mineral bank cannot borrow a slate roof across a side portal"),
		FChamberSurvey().MeasureConnectedRoom(Cells[2], FindCell, Tile));
	Cells[2].ShapeKey = 0x028B0001;
	TestFalse(TEXT("A foreign ceiling alone cannot support a mineral doorway"),
		FChamberSurvey().MeasureConnectedRoom(Cells[2], FindCell, Tile));
	const FAcEnvCell OriginalCap = Cells[6];
	Cells[6].ShapeKey = 0x02930000;
	Cells[6].Surfaces[0] = 0x0800018Au;
	Cells[6].Patches[0] = Cells[2].Patches[1];
	Cells[6].Patches[0].Slot = 0;
	FChamberSurvey Tall;
	TestTrue(TEXT("A stone course above the arch supports a mineral doorway"),
		Tall.MeasureConnectedRoom(Cells[2], FindCell, Tile) && Tile.bIronBank);
	TestEqual(TEXT("The iron neighbours leave only the upper join"), Tile.CharcoalJoins.Num(), 1);
	TestTrue(TEXT("The upper wall keeps its own finish"),
		Tall.MeasureConnectedRoom(Cells[6], FindCell, Tile) && !Tile.bIronBank);
	Cells[1].Surfaces[1] = 0x0800017Bu;
	FAcEnvCellPatch& Slope = Cells[2].Patches.AddDefaulted_GetRef();
	Slope.Slot = 0;
	Slope.Normal = FVector(3., 0., 5.).GetSafeNormal();
	Slope.Distance = 0.;
	const double Rise = FMath::Sqrt(34.);
	Slope.Outline = {{-5., 0.}, {5., 0.}, {5., Rise}, {-5., Rise}};
	if (TestTrue(TEXT("A charcoal side joins the turned doorway"),
		FChamberSurvey().MeasureConnectedRoom(Cells[2], FindCell, Tile)))
	{
		bool bTop = false;
		bool bSide = false;
		bool bOre = false;
		bool bSlopeJoin = false;
		bool bWallJoin = false;
		for (const FProcMeshSection& Section : Build(Cells[2], Tile))
		{
			for (const FProcMeshVertex& Vertex : Section.ProcVertexBuffer)
			{
				bTop |= Vertex.Position.Z > 599. && Vertex.Color.B == 0;
				bSide |= Vertex.Position.Z < 400. && Vertex.Position.Y > 499. && Vertex.Color.B == 0;
				bOre |= Vertex.Position.Z > 290. && Vertex.Color.B == 255;
				if (Vertex.Color.G == 18 && Vertex.Normal.Z > .3 && Vertex.Normal.Z < .7)
				{
					bSlopeJoin |= Vertex.Color.R == 0;
					bWallJoin |= Vertex.Color.R == 255;
				}
			}
		}
		TestTrue(TEXT("Ore fades at both joins and stays inside the arch"), bTop && bSide && bOre);
		TestTrue(TEXT("Slope and wall share a shaded crest across distinct projections"), bSlopeJoin && bWallJoin);
	}
	Cells[2].Patches.Pop();
	Cells[1].Surfaces[1] = 0x0800024Bu;
	Cells[2].ShapeKey = 0x02970000;
	TestFalse(TEXT("A charcoal wall alone cannot finish a regular bank"),
		FChamberSurvey().MeasureConnectedRoom(Cells[2], FindCell, Tile));
	Cells[6].ShapeKey = 0x02840000;
	Cells[6].Surfaces[0] = 0x080003CEu;
	FChamberSurvey Ice;
	TestTrue(TEXT("A mineral bank can stop at a vertical ice wall"),
		Ice.MeasureConnectedRoom(Cells[2], FindCell, Tile) && Tile.bIronBank && Tile.bPinnedPortals);
	TestFalse(TEXT("The ice course stays outside the Earthen fit"),
		Ice.MeasureConnectedRoom(Cells[6], FindCell, Tile));
	Cells[6].Patches[0].Normal = -FVector::UpVector;
	TestFalse(TEXT("An ice lid is not a vertical return"),
		FChamberSurvey().MeasureConnectedRoom(Cells[2], FindCell, Tile));
	Cells[6].Patches[0].Normal = FVector::XAxisVector;
	Cells[6].Portals.Reset();
	TestFalse(TEXT("The ice wall must connect back to this bank"),
		FChamberSurvey().MeasureConnectedRoom(Cells[2], FindCell, Tile));
	Cells[6] = OriginalCap;
	Cells[6].Surfaces[0] = 0x0800017Cu;
	Cells[0].ShapeKey = 0x02970000;
	Cells[0].Patches.Add(Cells[1].Patches[1]);
	Cells[3].Surfaces[1] = 0x0800017Bu;
	const FAcEnvCellPatch LastWall = Cells[3].Patches.Pop();
	FChamberSurvey OpenBank;
	TestTrue(TEXT("A plain interior walk shares the bank fit but keeps its own material"),
		OpenBank.MeasureBankedRoom(Cells[3], FindCell, Tile) && !Tile.bIronBank);
	TestTrue(TEXT("The slate continues above the interior walk"),
		OpenBank.MeasureBankedRoom(Cells[7], FindCell, Tile) && Tile.bIronBank);
	Cells[3].Patches.Add(LastWall);
	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		Cells[Corner].Patches.Pop();
		Cells[Corner].Surfaces.Pop();
	}
	Cells[0].Portals[1].Max.Z = 12.;
	TestFalse(TEXT("A mismatched wall is not a ramp"), FChamberSurvey().MeasureBankedRoom(Cells[0], FindCell, Tile));
	Cells[0].ShapeKey = 0x041E0000;
	TestTrue(TEXT("Lower return meets a tall ramp"), FChamberSurvey().MeasureBankedRoom(Cells[0], FindCell, Tile));
	Cells[1].Portals[2].OtherCell = 99;
	TestFalse(TEXT("Missing return refuses both halves"), FChamberSurvey().MeasureBankedRoom(Cells[0], FindCell, Tile));
	return true;
}

#endif
