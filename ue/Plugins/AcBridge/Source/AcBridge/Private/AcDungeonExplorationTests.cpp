#include "AcDungeonExplorationStore.h"
#include "AcDungeonMap.h"
#include "AcTestScratch.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include <limits>

struct FAcDungeonExplorationTestAccess
{
	static void PointAt(FAcDungeonExplorationStore& Store, const FString& Path, uint32 PlayerIid)
	{
		Store.Reset();
		Store.StorePath = Path;
		Store.PlayerIid = PlayerIid;
		Store.bWritable = true;
		Store.State = EAcDungeonExplorationState::Ready;
	}
};

static constexpr uint32 ExplorationTestIid = 0x50000047;

// ADR 0058 section 4: a cell one portal from where the character stood is glimpsed, never one further.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonMapGlimpsedTest, "Mattekar.DungeonMap.Glimpsed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonMapGlimpsedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcDungeonMapArea Area;
	Area.Cells = { 0x100, 0x101, 0x102 };
	Area.Neighbours.Add(0x100, { 0x101 });
	Area.Neighbours.Add(0x101, { 0x100, 0x102 });
	Area.Neighbours.Add(0x102, { 0x101 });
	const TSet<uint16> First = AcDungeonMap::FindGlimpsed(Area, TSet<uint16>{ 0x100 });
	TestTrue(TEXT("the next room is glimpsed, the one past it is not"), First.Num() == 1 && First.Contains(0x101));
	const TSet<uint16> Second = AcDungeonMap::FindGlimpsed(Area, TSet<uint16>{ 0x100, 0x101 });
	TestTrue(TEXT("a visited room is never glimpsed"), Second.Num() == 1 && Second.Contains(0x102));
	TestEqual(TEXT("nothing visited, nothing glimpsed"), AcDungeonMap::FindGlimpsed(Area, TSet<uint16>()).Num(), 0);
	return true;
}

// The persisted contract: what is written reads back the same, as sorted, merged ranges.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonExplorationRoundTripTest, "Mattekar.DungeonMap.Exploration.RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonExplorationRoundTripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcDungeonExplorationStore::FVisited Visited;
	Visited.Add(0x01E3, { 0x100, 0x101, 0x102, 0x105 });
	Visited.Add(0x0150, { 0x200 });
	const FString Text = FAcDungeonExplorationStore::Encode(ExplorationTestIid, Visited);
	TestTrue(TEXT("neighbouring cells merge into one range"), Text.Contains(TEXT("[256,258],[261,261]")));
	TestTrue(TEXT("the iid is written exactly"), Text.Contains(TEXT("\"0x50000047\"")));
	FAcDungeonExplorationStore::FVisited Read;
	FString Error;
	TestTrue(TEXT("it reads back"), FAcDungeonExplorationStore::Decode(Text, ExplorationTestIid, Read, Error));
	TestTrue(TEXT("with the same cells"), Read.Num() == 2 && Read.FindChecked(0x01E3).Num() == 4 &&
		Read.FindChecked(0x01E3).Contains(0x105) && Read.FindChecked(0x0150).Contains(0x200));
	return true;
}

// A document that breaks the contract is refused whole, so a damaged file is never half applied.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonExplorationRejectsTest, "Mattekar.DungeonMap.Exploration.Rejects",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonExplorationRejectsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto Document = [](const TCHAR* Iid, const TCHAR* Landblocks, int32 Schema = 1)
	{
		return FString::Printf(TEXT("{\"schema\":%d,\"player_iid\":\"%s\",\"landblocks\":[%s]}"), Schema, Iid, Landblocks);
	};
	const TCHAR* Good = TEXT("{\"landblock\":\"0x01E3\",\"visited\":[[256,258]]}");
	FAcDungeonExplorationStore::FVisited Read;
	FString Error;
	TestTrue(TEXT("a valid document reads"),
		FAcDungeonExplorationStore::Decode(Document(TEXT("0x50000047"), Good), ExplorationTestIid, Read, Error));
	TestTrue(TEXT("unknown keys are ignored"), FAcDungeonExplorationStore::Decode(Document(TEXT("0x50000047"),
		TEXT("{\"landblock\":\"0x01E3\",\"visited\":[[256,258]],\"note\":1}")), ExplorationTestIid, Read, Error));
	const TPair<const TCHAR*, FString> Bad[] = {
		{ TEXT("another character's file"), Document(TEXT("0x50000048"), Good) },
		{ TEXT("a lowercase iid"), Document(TEXT("0x5000004a"), Good) },
		{ TEXT("an unknown schema"), Document(TEXT("0x50000047"), Good, 2) },
		{ TEXT("a cell below the EnvCell range"), Document(TEXT("0x50000047"),
			TEXT("{\"landblock\":\"0x01E3\",\"visited\":[[255,258]]}")) },
		{ TEXT("ranges out of order"), Document(TEXT("0x50000047"),
			TEXT("{\"landblock\":\"0x01E3\",\"visited\":[[300,301],[256,258]]}")) },
		{ TEXT("touching ranges"), Document(TEXT("0x50000047"),
			TEXT("{\"landblock\":\"0x01E3\",\"visited\":[[256,258],[259,260]]}")) },
		{ TEXT("a backwards range"), Document(TEXT("0x50000047"),
			TEXT("{\"landblock\":\"0x01E3\",\"visited\":[[258,256]]}")) },
		{ TEXT("a repeated landblock"), Document(TEXT("0x50000047"), *FString::Printf(TEXT("%s,%s"), Good, Good)) },
		{ TEXT("a lowercase landblock"), Document(TEXT("0x50000047"),
			TEXT("{\"landblock\":\"0x01e3\",\"visited\":[[256,258]]}")) },
		{ TEXT("a range that is not a pair"), Document(TEXT("0x50000047"),
			TEXT("{\"landblock\":\"0x01E3\",\"visited\":[[256]]}")) },
	};
	for (const TPair<const TCHAR*, FString>& Case : Bad)
	{
		TestFalse(FString::Printf(TEXT("refuses %s"), Case.Key),
			FAcDungeonExplorationStore::Decode(Case.Value, ExplorationTestIid, Read, Error));
	}
	return true;
}

// ADR 0058 section 6 (amended 2026-11-26): the doors a character has seen are remembered per landblock, written under
// its visited entry, read back, and an older document without them still reads; a door seen again replaces itself.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonExplorationDoorsTest, "Mattekar.DungeonMap.Exploration.Doors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonExplorationDoorsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcDungeonExplorationStore Store;
	FAcDungeonExplorationTestAccess::PointAt(Store, FString(), ExplorationTestIid);
	FAcDungeonDoor Door;
	Door.Cell = 0x21E;
	Door.Position = FVector(29.96, -55.26, 0.0);
	Door.AngleDegrees = 90.0f;
	TestFalse(TEXT("a door is not kept where nothing was visited"), Store.RecordDoor(0x01E3, Door));
	Store.MarkVisited(0x01E3, 0x21E);
	TestTrue(TEXT("a new door is kept"), Store.RecordDoor(0x01E3, Door));
	TestFalse(TEXT("seeing it again changes nothing"), Store.RecordDoor(0x01E3, Door));
	FAcDungeonDoor Nudged = Door;
	Nudged.Position.X += 0.3;
	TestTrue(TEXT("seen a little moved, it is the same door, updated"), Store.RecordDoor(0x01E3, Nudged));
	FAcDungeonDoor Other = Door;
	Other.Position.X += 5.0;
	TestTrue(TEXT("another door is added"), Store.RecordDoor(0x01E3, Other));
	TestEqual(TEXT("two doors"), Store.FindDoors(0x01E3) ? Store.FindDoors(0x01E3)->Num() : 0, 2);

	FAcDungeonExplorationStore::FVisited Visited;
	Visited.Add(0x01E3, { 0x21E });
	FAcDungeonExplorationStore::FDoors Doors;
	Doors.Add(0x01E3, { Door, Other });
	const FString Text = FAcDungeonExplorationStore::Encode(ExplorationTestIid, Visited, &Doors);
	FAcDungeonExplorationStore::FVisited ReadVisited;
	FAcDungeonExplorationStore::FDoors ReadDoors;
	FString Error;
	TestTrue(TEXT("it reads back"), FAcDungeonExplorationStore::Decode(Text, ExplorationTestIid, ReadVisited, Error, &ReadDoors));
	const TArray<FAcDungeonDoor>* Read = ReadDoors.Find(0x01E3);
	TestTrue(TEXT("with its doors"), Read && Read->Num() == 2 && (*Read)[0].Cell == 0x21E &&
		FMath::IsNearlyEqual((*Read)[0].Position.Y, -55.26, 0.01) && FMath::IsNearlyEqual((*Read)[0].AngleDegrees, 90.0f, 0.1f));
	TestTrue(TEXT("a document without doors still reads"), FAcDungeonExplorationStore::Decode(
		FAcDungeonExplorationStore::Encode(ExplorationTestIid, Visited), ExplorationTestIid, ReadVisited, Error, &ReadDoors) &&
		ReadDoors.IsEmpty());

	auto Document = [](const TCHAR* DoorJson)
	{
		return FString::Printf(TEXT("{\"schema\":1,\"player_iid\":\"0x50000047\",\"landblocks\":[{\"landblock\":\"0x01E3\","
			"\"visited\":[[542,542]],\"doors\":[%s]}]}"), DoorJson);
	};
	const TPair<const TCHAR*, const TCHAR*> Bad[] = {
		{ TEXT("a door outside the EnvCell range"), TEXT("{\"cell\":12,\"x\":1,\"y\":2,\"z\":0,\"angle\":90}") },
		{ TEXT("an angle past a turn"), TEXT("{\"cell\":542,\"x\":1,\"y\":2,\"z\":0,\"angle\":361}") },
		{ TEXT("a coordinate that is a string"), TEXT("{\"cell\":542,\"x\":\"1\",\"y\":2,\"z\":0,\"angle\":90}") },
		{ TEXT("a door missing a key"), TEXT("{\"cell\":542,\"x\":1,\"y\":2,\"angle\":90}") },
		{ TEXT("a cell that is a string"), TEXT("{\"cell\":\"542\",\"x\":1,\"y\":2,\"z\":0,\"angle\":90}") },
	};
	for (const TPair<const TCHAR*, const TCHAR*>& Case : Bad)
	{
		TestFalse(FString::Printf(TEXT("refuses %s"), Case.Key),
			FAcDungeonExplorationStore::Decode(Document(Case.Value), ExplorationTestIid, ReadVisited, Error, &ReadDoors));
	}
	TestFalse(TEXT("refuses doors under a landblock with no visited cells (a save would drop them)"),
		FAcDungeonExplorationStore::Decode(TEXT("{\"schema\":1,\"player_iid\":\"0x50000047\",\"landblocks\":[{\"landblock\":\"0x01E3\","
			"\"visited\":[],\"doors\":[{\"cell\":542,\"x\":1,\"y\":2,\"z\":0,\"angle\":90}]}]}"), ExplorationTestIid, ReadVisited, Error,
			&ReadDoors));
	FAcDungeonDoor Broken = Door;
	Broken.Position.X = std::numeric_limits<double>::quiet_NaN();
	TestFalse(TEXT("a door at no finite place is not kept (it would make the file unreadable)"), Store.RecordDoor(0x01E3, Broken));
	return true;
}

// ADR 0058 section 6 (amended 2026-11-26): portals, lifestones and switches are kept as doors are (a visited landblock's, one
// of a kind near a remembered one replacing it), written under its visited entry with their kind, and read back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonExplorationLandmarksTest, "Mattekar.DungeonMap.Exploration.Landmarks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonExplorationLandmarksTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcDungeonExplorationStore Store;
	FAcDungeonExplorationTestAccess::PointAt(Store, FString(), ExplorationTestIid);
	FAcDungeonLandmark Portal;
	Portal.Kind = EAcDungeonLandmarkKind::Portal;
	Portal.Cell = 0x21E;
	Portal.Position = FVector(30.0, -50.0, 0.0);
	TestFalse(TEXT("not kept where nothing was visited"), Store.RecordLandmark(0x01E3, Portal));
	Store.MarkVisited(0x01E3, 0x21E);
	TestTrue(TEXT("a new portal is kept"), Store.RecordLandmark(0x01E3, Portal));
	TestFalse(TEXT("seeing it again changes nothing"), Store.RecordLandmark(0x01E3, Portal));
	FAcDungeonLandmark Lever = Portal;
	Lever.Kind = EAcDungeonLandmarkKind::Switch;
	Lever.Position.X += 0.2;
	TestTrue(TEXT("a switch beside it is its own landmark"), Store.RecordLandmark(0x01E3, Lever));
	FAcDungeonLandmark Stone = Portal;
	Stone.Kind = EAcDungeonLandmarkKind::Lifestone;
	Stone.Position.Y += 8.0;
	TestTrue(TEXT("a lifestone is kept"), Store.RecordLandmark(0x01E3, Stone));
	TestEqual(TEXT("three landmarks"), Store.FindLandmarks(0x01E3) ? Store.FindLandmarks(0x01E3)->Num() : 0, 3);

	FAcDungeonExplorationStore::FVisited Visited;
	Visited.Add(0x01E3, { 0x21E });
	FAcDungeonExplorationStore::FLandmarks Landmarks;
	Landmarks.Add(0x01E3, { Portal, Lever, Stone });
	FAcDungeonExplorationStore::FVisited ReadVisited;
	FAcDungeonExplorationStore::FLandmarks ReadLandmarks;
	FString Error;
	TestTrue(TEXT("it reads back"), FAcDungeonExplorationStore::Decode(FAcDungeonExplorationStore::Encode(ExplorationTestIid, Visited,
		nullptr, &Landmarks), ExplorationTestIid, ReadVisited, Error, nullptr, &ReadLandmarks));
	const TArray<FAcDungeonLandmark>* Read = ReadLandmarks.Find(0x01E3);
	TestTrue(TEXT("with each kind"), Read && Read->Num() == 3 && (*Read)[0].Kind == EAcDungeonLandmarkKind::Portal &&
		(*Read)[1].Kind == EAcDungeonLandmarkKind::Switch && (*Read)[2].Kind == EAcDungeonLandmarkKind::Lifestone &&
		FMath::IsNearlyEqual((*Read)[2].Position.Y, -42.0, 0.01));

	auto Document = [](const TCHAR* LandmarkJson)
	{
		return FString::Printf(TEXT("{\"schema\":1,\"player_iid\":\"0x50000047\",\"landblocks\":[{\"landblock\":\"0x01E3\","
			"\"visited\":[[542,542]],\"landmarks\":[%s]}]}"), LandmarkJson);
	};
	const TPair<const TCHAR*, const TCHAR*> Bad[] = {
		{ TEXT("an unknown kind"), TEXT("{\"kind\":\"altar\",\"cell\":542,\"x\":1,\"y\":2,\"z\":0}") },
		{ TEXT("a kind in another case"), TEXT("{\"kind\":\"Portal\",\"cell\":542,\"x\":1,\"y\":2,\"z\":0}") },
		{ TEXT("a cell outside the EnvCell range"), TEXT("{\"kind\":\"portal\",\"cell\":12,\"x\":1,\"y\":2,\"z\":0}") },
		{ TEXT("a landmark missing a key"), TEXT("{\"kind\":\"portal\",\"cell\":542,\"x\":1,\"y\":2}") },
	};
	for (const TPair<const TCHAR*, const TCHAR*>& Case : Bad)
	{
		TestFalse(FString::Printf(TEXT("refuses %s"), Case.Key), FAcDungeonExplorationStore::Decode(Document(Case.Value),
			ExplorationTestIid, ReadVisited, Error, nullptr, &ReadLandmarks));
	}
	TestTrue(TEXT("a document with doors and no landmarks reads"), FAcDungeonExplorationStore::Decode(TEXT("{\"schema\":1,"
		"\"player_iid\":\"0x50000047\",\"landblocks\":[{\"landblock\":\"0x01E3\",\"visited\":[[542,542]],\"doors\":[]}]}"),
		ExplorationTestIid, ReadVisited, Error, nullptr, &ReadLandmarks) && ReadLandmarks.IsEmpty());

	// A landmark's name and a portal's destination (ADR 0058 section 6): kept, replaced by a new one, kept when not seen.
	FAcDungeonLandmark Named = Portal;
	Named.Name = TEXT("Portal to \"Holtburg\"");
	Named.Destination = TEXT("Holtburg Outpost");
	TestTrue(TEXT("a name seen is kept"), Store.RecordLandmark(0x01E3, Named));
	FAcDungeonLandmark Unnamed = Portal;
	TestFalse(TEXT("a sighting with no name keeps it"), Store.RecordLandmark(0x01E3, Unnamed));
	const FAcDungeonLandmark* Kept = Store.FindLandmarks(0x01E3)->FindByPredicate(
		[](const FAcDungeonLandmark& Landmark) { return Landmark.Kind == EAcDungeonLandmarkKind::Portal; });
	TestTrue(TEXT("both texts stay"), Kept && Kept->Name == Named.Name && Kept->Destination == Named.Destination);
	FAcDungeonLandmark TooLong = Portal;
	TooLong.Name = FString::ChrN(200, TEXT('x'));
	TestFalse(TEXT("a name past its bound is not kept"), Store.RecordLandmark(0x01E3, TooLong));
	FAcDungeonExplorationStore::FLandmarks WithText;
	WithText.Add(0x01E3, { Named });
	TestTrue(TEXT("the texts read back, a quote and all"), FAcDungeonExplorationStore::Decode(FAcDungeonExplorationStore::Encode(
		ExplorationTestIid, Visited, nullptr, &WithText), ExplorationTestIid, ReadVisited, Error, nullptr, &ReadLandmarks) &&
		ReadLandmarks.Find(0x01E3) && (*ReadLandmarks.Find(0x01E3))[0].Name == Named.Name &&
		(*ReadLandmarks.Find(0x01E3))[0].Destination == Named.Destination);
	TestFalse(TEXT("refuses a name that is not a string"), FAcDungeonExplorationStore::Decode(Document(
		TEXT("{\"kind\":\"portal\",\"cell\":542,\"x\":1,\"y\":2,\"z\":0,\"name\":5}")), ExplorationTestIid, ReadVisited, Error,
		nullptr, &ReadLandmarks));
	TestFalse(TEXT("refuses a name of two lines"), FAcDungeonExplorationStore::Decode(Document(
		TEXT("{\"kind\":\"portal\",\"cell\":542,\"x\":1,\"y\":2,\"z\":0,\"name\":\"a\\nb\"}")), ExplorationTestIid,
		ReadVisited, Error, nullptr, &ReadLandmarks));
	return true;
}

// Recording keeps to the EnvCell range and says when a cell is new; a save writes the file and its
// last-known-good copy, and both read back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonExplorationSaveTest, "Mattekar.DungeonMap.Exploration.Save",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonExplorationSaveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Directory = FPaths::Combine(AcTestScratch::Dir(), TEXT("DungeonExploration"),
		FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString Path = FPaths::Combine(Directory, TEXT("50000047.json"));
	FAcDungeonExplorationStore Store;
	FAcDungeonExplorationTestAccess::PointAt(Store, Path, ExplorationTestIid);
	TestTrue(TEXT("a new cell is recorded"), Store.MarkVisited(0x01E3, 0x30A));
	TestFalse(TEXT("a cell already visited is not new"), Store.MarkVisited(0x01E3, 0x30A));
	TestFalse(TEXT("an outdoor cell is refused"), Store.MarkVisited(0x01E3, 0x0040));
	FString Diagnostic;
	TestTrue(TEXT("the store saves"), Store.Save(Diagnostic));
	TestTrue(TEXT("with no warning"), Diagnostic.IsEmpty());
	FAcDungeonExplorationStore::FVisited Read;
	FString Error;
	TestTrue(TEXT("the file reads back"), FAcDungeonExplorationStore::LoadDocument(Path, ExplorationTestIid, Read, Error) &&
		Read.FindChecked(0x01E3).Contains(0x30A));
	TestTrue(TEXT("and so does its recovery copy"),
		FAcDungeonExplorationStore::LoadDocument(Path + TEXT(".lkg"), ExplorationTestIid, Read, Error));
	FFileHelper::SaveStringToFile(TEXT("not json"), *Path);
	TestFalse(TEXT("a damaged file is refused"), FAcDungeonExplorationStore::LoadDocument(Path, ExplorationTestIid, Read, Error));
	return true;
}

// #9438: a write on a worker holds the store as it was when it started; a later save has the rest.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonExplorationBackgroundSaveTest, "Mattekar.DungeonMap.Exploration.BackgroundSave",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonExplorationBackgroundSaveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Directory = FPaths::Combine(AcTestScratch::Dir(), TEXT("DungeonExploration"),
		FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString Path = FPaths::Combine(Directory, TEXT("50000047.json"));
	FAcDungeonExplorationStore Store;
	FAcDungeonExplorationTestAccess::PointAt(Store, Path, ExplorationTestIid);
	Store.MarkVisited(0x01E3, 0x30A);
	Store.SaveInBackground();
	Store.MarkVisited(0x01E3, 0x30B);
	TestTrue(TEXT("the write counts as pending until its result is taken"), Store.IsSavePending());
	const TOptional<FAcBackgroundSave::FResult> Result = Store.TakeBackgroundSave(/*bWait*/ true);
	TestTrue(TEXT("the write on a worker succeeds"), Result.IsSet() && Result->bSaved && Result->Diagnostic.IsEmpty());
	TestFalse(TEXT("its result is taken once"), Store.IsSavePending() || Store.TakeBackgroundSave(true).IsSet());
	FAcDungeonExplorationStore::FVisited Read;
	FString Error;
	for (const FString& File : {Path, Path + TEXT(".lkg")})
	{
		TestTrue(TEXT("both files hold the store as it was when the write started"),
			FAcDungeonExplorationStore::LoadDocument(File, ExplorationTestIid, Read, Error) &&
			Read.FindChecked(0x01E3).Num() == 1);
	}
	Store.SaveInBackground();
	Store.MarkVisited(0x01E3, 0x30C);
	TestTrue(TEXT("a save while one runs waits for it"), Store.Save(Error));
	TestTrue(TEXT("and has the last word"), FAcDungeonExplorationStore::LoadDocument(Path, ExplorationTestIid, Read, Error) &&
		Read.FindChecked(0x01E3).Num() == 3);
	return true;
}

// What is saved always reads back: a landblock never gets more ranges than the file allows, though a
// cell that extends or joins existing ranges is still recorded.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDungeonExplorationRangeBudgetTest, "Mattekar.DungeonMap.Exploration.RangeBudget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDungeonExplorationRangeBudgetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcDungeonExplorationStore Store;
	FAcDungeonExplorationTestAccess::PointAt(Store, FString(), ExplorationTestIid);
	constexpr uint32 Landblock = 0x01E3;
	bool bAllRecorded = true;
	for (int32 Index = 0; Index < FAcDungeonExplorationStore::MaximumRanges; ++Index)
	{
		bAllRecorded &= Store.MarkVisited(Landblock, static_cast<uint16>(FAcDungeonExplorationStore::FirstCell + 2 * Index));
	}
	TestTrue(TEXT("isolated cells up to the range budget are recorded"), bAllRecorded);
	const uint16 PastBudget = static_cast<uint16>(FAcDungeonExplorationStore::FirstCell + 2 * FAcDungeonExplorationStore::MaximumRanges);
	TestFalse(TEXT("one more isolated cell is not"), Store.MarkVisited(Landblock, PastBudget));
	TestTrue(TEXT("a cell joining two ranges still is"), Store.MarkVisited(Landblock, FAcDungeonExplorationStore::FirstCell + 1));
	TestTrue(TEXT("and then an isolated one fits again"), Store.MarkVisited(Landblock, PastBudget));
	FAcDungeonExplorationStore::FVisited Visited;
	Visited.Add(Landblock, *Store.FindVisited(Landblock));
	FAcDungeonExplorationStore::FVisited Read;
	FString Error;
	TestTrue(TEXT("the full store encodes to a document that reads back"), FAcDungeonExplorationStore::Decode(
		FAcDungeonExplorationStore::Encode(ExplorationTestIid, Visited), ExplorationTestIid, Read, Error));
	return true;
}

#endif
