#if WITH_DEV_AUTOMATION_TESTS
#include "AcPrefabLightSlotComponent.h"
#include "AcPrefabLightSlots.h"
#include "AcPrefabLightSlotsDocument.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

static FString AcWrapRoomInTable(const TSharedPtr<FJsonObject>& Room)
{
	TSharedPtr<FJsonObject> Prefab = MakeShared<FJsonObject>();
	Prefab->SetStringField(TEXT("name"), TEXT("case"));
	Prefab->SetArrayField(TEXT("rooms"), {MakeShared<FJsonValueObject>(Room)});
	TSharedPtr<FJsonObject> Table = MakeShared<FJsonObject>();
	Table->SetStringField(TEXT("schema"), TEXT("mattekar.prefab-light-slots.v1"));
	Table->SetArrayField(TEXT("prefabs"), {MakeShared<FJsonValueObject>(Prefab)});
	FString Text;
	FJsonSerializer::Serialize(Table.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
	return Text;
}

static FVector AcCaseVector(const TSharedPtr<FJsonValue>& Value)
{
	const TArray<TSharedPtr<FJsonValue>>& Axes = Value->AsArray();
	return FVector(Axes[0]->AsNumber(), Axes[1]->AsNumber(), Axes[2]->AsNumber());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrefabLightSlotCasesTest,
	"Mattekar.Lighting.PrefabLightSlots.ResolverCases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrefabLightSlotCasesTest::RunTest(const FString&)
{
	// The offline inventory runs the same cases (tools/harness/test_prefab_light_inventory.py).
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("lighting"), TEXT("prefab_light_slot_cases.json")));
	FString Json;
	TSharedPtr<FJsonObject> Root;
	if (!TestTrue(TEXT("case file reads"), FFileHelper::LoadFileToString(Json, *Path)) ||
		!TestTrue(TEXT("case file parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) && Root.IsValid()))
	{
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>& Cases = Root->GetArrayField(TEXT("cases"));
	TestTrue(TEXT("cases present"), Cases.Num() > 0);
	for (const TSharedPtr<FJsonValue>& CaseValue : Cases)
	{
		const TSharedPtr<FJsonObject> Case = CaseValue->AsObject();
		const FString Name = Case->GetStringField(TEXT("name"));
		FAcPrefabLightTable Table;
		FString Error;
		const bool bLoaded = Table.LoadFromString(AcWrapRoomInTable(Case->GetObjectField(TEXT("room"))), Error);
		if (!TestTrue(FString::Printf(TEXT("%s: room loads (%s)"), *Name, *Error), bLoaded)) { continue; }
		const FAcLightRoom& Room = *Table.GetRoom(0);
		TArray<FVector> Lights;
		for (const TSharedPtr<FJsonValue>& Light : Case->GetArrayField(TEXT("lights"))) { Lights.Add(AcCaseVector(Light)); }
		TArray<FBox> Props;
		for (const TSharedPtr<FJsonValue>& Prop : Case->GetArrayField(TEXT("props")))
		{
			const TSharedPtr<FJsonObject> Box = Prop->AsObject();
			Props.Add(FBox(AcCaseVector(Box->GetField<EJson::Array>(TEXT("min"))),
				AcCaseVector(Box->GetField<EJson::Array>(TEXT("max")))));
		}
		bool bGloomy = false;
		Case->TryGetBoolField(TEXT("gloomy"), bGloomy);
		const FAcLightSlotResolution Result = AcPrefabLightSlots::Resolve(Room, Lights, Props, bGloomy);
		const TSharedPtr<FJsonObject> Expected = Case->GetObjectField(TEXT("expected"));
		for (int32 Index = 0; Index < Room.Slots.Num(); ++Index)
		{
			TestEqual(FString::Printf(TEXT("%s: slot %s"), *Name, *Room.Slots[Index].Id),
				FString(AcPrefabLightSlots::StateName(Result.States[Index])),
				Expected->GetStringField(Room.Slots[Index].Id));
		}
		TestEqual(FString::Printf(TEXT("%s: light count"), *Name), Result.LightCount,
			static_cast<int32>(Case->GetNumberField(TEXT("light_count"))));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrefabLightSlotTableTest,
	"Mattekar.Lighting.PrefabLightSlots.Table",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrefabLightSlotTableTest::RunTest(const FString&)
{
	FAcPrefabLightTable Shipped;
	FString Error;
	const bool bShipped = Shipped.LoadShipped(Error);
	TestTrue(FString::Printf(TEXT("shipped table loads (%s)"), *Error), bShipped);
	const FAcLightRoom* Hall = Shipped.FindRoom(0x034E0004);
	if (TestNotNull(TEXT("the tavern's bar cell belongs to a room"), Hall))
	{
		TestEqual(TEXT("its room is the tavern hall"), Hall->Prefab + TEXT("/") + Hall->Name, FString(TEXT("tavern/hall")));
	}
	TestNull(TEXT("a shape no room claims has no room"), Shipped.FindRoom(0xFFFE0000));

	const FString Header = TEXT("{\"schema\": \"mattekar.prefab-light-slots.v1\", \"prefabs\": [{\"name\": \"p\", \"rooms\": [");
	const TCHAR* Bad[] = {
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"slots\": [{\"id\": \"a\", \"kind\": \"lamp\", \"location\": [0, 0, 0]}]}"),
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"slots\": [{\"id\": \"a\", \"kind\": \"fixture\", \"location\": [0, 0, 0]}]}"),
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\", \"0x1\"], \"minimum\": 1, \"slots\": []}"),
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"slots\": [{\"id\": \"a\", \"kind\": \"wall_torch\", \"location\": [0, 0]}]}"),
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"slots\": [{\"id\": \"a\", \"kind\": \"wall_torch\", \"location\": [0, 0, 0]},")
			TEXT(" {\"id\": \"a\", \"kind\": \"wall_torch\", \"location\": [1, 0, 0]}]}"),
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"slots\": [{\"id\": \"a\", \"kind\": \"wall_torch\", \"location\": [0, 0, 0], \"gloomy\": \"false\"}]}"),
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"slots\": [{\"id\": \"a\", \"kind\": \"wall_torch\", \"location\": [0, 0, 0], \"rock\": 1}]}"),
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"slots\": [{\"id\": \"a\", \"kind\": \"fixture\", \"setup\": \"0x020001BC\", \"location\": [0, 0, 0], \"rock\": true}]}"),
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"gloomy_minimum\": \"1\", \"slots\": []}"),
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"gloomy_minimum\": -1, \"slots\": []}"),
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"gloomy_minimum\": 1.5, \"slots\": []}"),
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"gloomy_minimum\": 2147483648, \"slots\": []}"),
	};
	for (const TCHAR* Room : Bad)
	{
		FAcPrefabLightTable Table;
		FString BadError;
		TestFalse(FString::Printf(TEXT("rejects %s"), Room), Table.LoadFromString(Header + Room + TEXT("]}]}"), BadError));
	}
	FAcPrefabLightTable Rock;
	FString RockError;
	if (TestTrue(TEXT("a wall torch held from rock loads"), Rock.LoadFromString(Header +
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"slots\": [{\"id\": \"a\", \"kind\": \"wall_torch\", \"location\": [0, 0, 0], \"rock\": true}]}]}]}"),
		RockError)))
	{
		const FAcLightRoom* RockRoom = Rock.FindRoom(0x1);
		TestTrue(TEXT("its slot is held from rock"), RockRoom && RockRoom->Slots.Num() == 1 && RockRoom->Slots[0].bRock);
	}
	FAcPrefabLightTable Twins;
	FString TwinError;
	TestFalse(TEXT("rejects two rooms of one prefab with one name"), Twins.LoadFromString(Header +
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"slots\": []},")
		TEXT(" {\"name\": \"r\", \"cells\": [\"0x2\"], \"minimum\": 1, \"slots\": []}]}]}"), TwinError));
	FAcPrefabLightTable Marked;
	TestFalse(TEXT("rejects a generated marker that is not a boolean"), Marked.LoadFromString(
		TEXT("{\"schema\": \"mattekar.prefab-light-slots.v1\", \"prefabs\": [{\"name\": \"p\", \"generated\": \"false\", \"rooms\": []}]}"),
		TwinError));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrefabLightSlotDocumentTest,
	"Mattekar.Lighting.PrefabLightSlots.Document",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrefabLightSlotDocumentTest::RunTest(const FString&)
{
	// The slot editor rewrites the whole table on save: an untouched table must come back byte for byte,
	// so a saved edit diffs as only the slots it changed.
	FString Shipped;
	if (!TestTrue(TEXT("shipped table reads"), FFileHelper::LoadFileToString(Shipped, *FAcPrefabLightTable::ShippedPath())))
	{
		return false;
	}
	FAcPrefabLightSlotsDocument Document;
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("shipped table parses (%s)"), *Error), Document.Parse(Shipped, Error))) { return false; }
	TestEqual(TEXT("an untouched table writes back unchanged"), Document.Write(), Shipped);
	FAcPrefabLightSlotsDocument RockFixture;
	TestFalse(TEXT("a fixture held from rock is refused, as the table refuses it"), RockFixture.Parse(
		TEXT("{\"schema\": \"mattekar.prefab-light-slots.v1\", \"prefabs\": [{\"name\": \"p\", \"rooms\": [{\"name\": \"r\", ")
		TEXT("\"cells\": [\"0x00010000\"], \"minimum\": 1, \"slots\": [{\"id\": \"a\", \"kind\": \"fixture\", \"setup\": \"0x020001BC\", ")
		TEXT("\"location\": [0, 0, 0], \"rock\": true}]}]}]}"), Error));

	FAcLightPrefabEntry* Prefab = nullptr;
	FAcLightRoomEntry* Hall = Document.FindRoomForShape(0x034E0004, &Prefab);
	if (!TestNotNull(TEXT("the tavern hall is found by a cell shape"), Hall)) { return false; }
	TestEqual(TEXT("its prefab"), Prefab->Name, FString(TEXT("tavern")));
	TestEqual(TEXT("an unused id stays"), FAcPrefabLightSlotsDocument::UniqueSlotId(*Hall, TEXT("sconce")), FString(TEXT("sconce")));
	TestEqual(TEXT("a used id gets a suffix"), FAcPrefabLightSlotsDocument::UniqueSlotId(*Hall, TEXT("chandelier")),
		FString(TEXT("chandelier-2")));
	FAcLightSlotEntry Slot;
	Slot.Id = TEXT("sconce");
	Slot.Kind = TEXT("wall_torch");
	Slot.Priority = 9;
	Slot.Location = FVector(12.04, -3.96, 150.0);
	Slot.Yaw = 270.0;
	Slot.bRequired = true;
	Slot.bGloomy = true;
	Slot.bRock = true;
	Hall->Slots.Add(Slot);
	Hall->Minimum = 8;
	Hall->GloomyMinimum = 3;
	// The light pass keeps claiming shapes, so the new room takes one the shipped table does not list (#3322).
	uint32 VaultShape = 0xFFFE0000;
	while (Document.FindRoomForShape(VaultShape))
	{
		++VaultShape;
	}
	FAcLightPrefabEntry& Generated = Document.FindOrAddPrefab(TEXT("cellar"));
	Generated.bGenerated = true;
	FAcLightRoomEntry& Cellar = Generated.Rooms.AddDefaulted_GetRef();
	Cellar.Name = TEXT("vault");
	Cellar.Cells.Add(FAcPrefabLightSlotsDocument::ShapeText(VaultShape));
	Cellar.Minimum = 1;

	const FString Written = Document.Write();
	TestTrue(TEXT("numbers are written to 0.1 and yaw normalized"),
		Written.Contains(TEXT("\"location\": [12, -4, 150], \"yaw\": -90, \"required\": true, \"gloomy\": true, \"rock\": true")));
	TestTrue(TEXT("the gloomy minimum is written"), Written.Contains(TEXT("\"gloomy_minimum\": 3")));
	TestTrue(TEXT("a generated prefab says so"), Written.Contains(TEXT("\"generated\": true")));
	FAcPrefabLightTable Table;
	if (!TestTrue(FString::Printf(TEXT("the edited table loads (%s)"), *Error), Table.LoadFromString(Written, Error))) { return false; }
	const FAcLightRoom* Room = Table.FindRoom(0x034E0011);
	if (TestNotNull(TEXT("the hall still owns its cells"), Room))
	{
		TestEqual(TEXT("the new minimum"), Room->Minimum, 8);
		const FAcLightSlot* Added = Room->Slots.FindByPredicate([](const FAcLightSlot& Each) { return Each.Id == TEXT("sconce"); });
		if (TestNotNull(TEXT("the added slot"), Added))
		{
			TestTrue(TEXT("its mount"), Added->Mount.GetLocation().Equals(FVector(12, -4, 150), 0.01));
			TestEqual(TEXT("its yaw"), Added->Mount.Rotator().Yaw, -90.0, 0.01);
			TestTrue(TEXT("required"), Added->bRequired);
			TestTrue(TEXT("gloomy"), Added->bGloomy);
		}
		TestEqual(TEXT("the gloomy minimum loads"), Room->GloomyMinimum, 3);
	}
	const FAcLightRoom* Vault = Table.FindRoom(VaultShape);
	if (TestNotNull(TEXT("the new room owns its shape"), Vault))
	{
		TestEqual(TEXT("in its new prefab"), Vault->Prefab + TEXT("/") + Vault->Name, FString(TEXT("cellar/vault")));
		TestEqual(TEXT("an empty room is valid"), Vault->Slots.Num(), 0);
	}
	FAcPrefabLightSlotsDocument Reparsed;
	TestTrue(TEXT("the written text parses back"), Reparsed.Parse(Written, Error));
	TestEqual(TEXT("and writes the same text"), Reparsed.Write(), Written);

	// The editor reads the new fields as strictly as the table does.
	FAcPrefabLightSlotsDocument Strict;
	TestFalse(TEXT("the editor rejects a gloomy flag that is not a boolean"), Strict.Parse(Written.Replace(
		TEXT("\"gloomy\": true"), TEXT("\"gloomy\": \"false\"")), Error));
	TestFalse(TEXT("and a gloomy minimum that is not a whole number"), Strict.Parse(Written.Replace(
		TEXT("\"gloomy_minimum\": 3"), TEXT("\"gloomy_minimum\": \"3\"")), Error));
	TestFalse(TEXT("and a generated marker that is not a boolean"), Strict.Parse(Written.Replace(
		TEXT("\"generated\": true"), TEXT("\"generated\": \"false\"")), Error));

	// The interior light pass rewrites generated prefabs; an edit in the slot editor adopts one (#3091).
	FAcPrefabLightSlotsDocument Edited = Reparsed;
	Edited.AdoptEditedPrefabs(Reparsed);
	TestTrue(TEXT("an untouched generated prefab stays generated"), Edited.FindOrAddPrefab(TEXT("cellar")).bGenerated);
	Edited.FindOrAddPrefab(TEXT("cellar")).Rooms[0].Minimum = 2;
	Edited.AdoptEditedPrefabs(Reparsed);
	TestFalse(TEXT("an edited generated prefab becomes hand-authored"), Edited.FindOrAddPrefab(TEXT("cellar")).bGenerated);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrefabLightSlotFinishRoomTest,
	"Mattekar.Lighting.PrefabLightSlots.FinishRooms",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrefabLightSlotFinishRoomTest::RunTest(const FString&)
{
	// #3356: a dungeon room is keyed by shape and finish, cell by cell. The Training Academy's
	// greeter room (plaster on slate, with its ceiling cap above) must not match its cave-finish
	// reuses, nor the stair room that shares its shape and finish but opens to a loft.
	const FString Header = TEXT("{\"schema\": \"mattekar.prefab-light-slots.v1\", \"prefabs\": [{\"name\": \"dungeon-01C9\", \"rooms\": [");
	const FString Greeter = TEXT("{\"name\": \"greeter\", \"finish_cells\": [")
		TEXT("{\"shape\": \"0x01C90000\", \"surfaces\": [\"0x08000374\", \"0x08000373\"], \"without\": [\"0x08000539\"]},")
		TEXT("{\"shape\": \"0x00CA0000\", \"surfaces\": [\"0x0800037F\"]}],")
		TEXT(" \"minimum\": 1, \"exposure\": {\"range_ev\": 0.5}, \"slots\": []}");
	FAcPrefabLightTable Table;
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("a dungeon room loads (%s)"), *Error), Table.LoadFromString(Header + Greeter + TEXT("]}]}"), Error)))
	{
		return false;
	}
	const TArray<uint32> Plaster = {0x08000034, 0x08000373, 0x08000374};
	const TArray<uint32> PlasterReordered = {0x08000374, 0x08000034, 0x08000373};
	const TArray<uint32> Cave = {0x08000034, 0x08000400, 0x08000401};
	const TArray<uint32> Corridor = {0x08000373, 0x08000374, 0x08000539};
	const TArray<uint32> Cap = {0x0800037F};
	const FAcLightRoom* Room = Table.FindFinishAnchor(0x01C90000, Plaster);
	if (!TestNotNull(TEXT("a plaster room on slate anchors it, an extra surface or not"), Room)) { return false; }
	TestNotNull(TEXT("surfaces are a set, in any order"), Table.FindFinishAnchor(0x01C90000, PlasterReordered));
	TestNull(TEXT("the shape under a cave finish is not it"), Table.FindFinishAnchor(0x01C90000, Cave));
	TestNull(TEXT("nor the plaster with the corridors' stone"), Table.FindFinishAnchor(0x01C90000, Corridor));
	TestNull(TEXT("its ceiling cap starts no copy"), Table.FindFinishAnchor(0x00CA0000, Cap));
	TestTrue(TEXT("its exposure narrows the range and leaves the bias inherited"),
		Room->Exposure.RangeEV.IsSet() && *Room->Exposure.RangeEV == 0.5f && !Room->Exposure.BiasEV.IsSet());

	// Landblock 8C04 in miniature: the greeter room under its cap, its arch to a corridor; the stair
	// room (same shape and finish) under a loft; a cave-finish copy of the shape next to the greeter.
	struct FCase
	{
		uint32 Shape = 0;
		TArray<uint32> Surfaces;
		TArray<uint32> Neighbours;
	};
	TMap<uint32, FCase> Cells;
	Cells.Add(0x8C0401AD, {0x01C90000, Plaster, {0x8C0402E2, 0x8C0401B4, 0x8C04019D}});
	Cells.Add(0x8C0402E2, {0x00CA0000, Cap, {0x8C0401AD}});
	Cells.Add(0x8C0401B4, {0x01B00000, Corridor, {0x8C0401AD, 0x8C0401B6}});
	Cells.Add(0x8C0401B6, {0x01C90000, Plaster, {0x8C0401B4, 0x8C0402E6}});
	Cells.Add(0x8C0402E6, {0x00630000, {0x0800037C, 0x0800037F}, {0x8C0401B6}});
	Cells.Add(0x8C04019D, {0x01C90000, Cave, {0x8C0401AD}});
	auto Find = [&Cells](uint32 Id, AcPrefabLightSlots::FFinishCellData& Out)
	{
		const FCase* Case = Cells.Find(Id);
		if (!Case) { return false; }
		Out.ShapeKey = Case->Shape;
		Out.Surfaces = Case->Surfaces;
		Out.Neighbours.Append(Case->Neighbours);
		return true;
	};
	TSet<uint32> Copy;
	TestTrue(TEXT("the greeter room is a copy"), AcPrefabLightSlots::GroupFinishCopy(*Room, 0x8C0401AD, Find, Copy));
	TestTrue(TEXT("of the room and its cap, not the corridor or the cave copy"),
		Copy.Num() == 2 && Copy.Contains(0x8C0401AD) && Copy.Contains(0x8C0402E2));
	TestFalse(TEXT("the stair room under its loft is no copy"), AcPrefabLightSlots::GroupFinishCopy(*Room, 0x8C0401B6, Find, Copy));
	TestTrue(TEXT("and holds no cells"), Copy.IsEmpty());
	TestFalse(TEXT("a cell no finish cell matches anchors nothing"), AcPrefabLightSlots::GroupFinishCopy(*Room, 0x8C0401B4, Find, Copy));

	const TCHAR* Bad[] = {
		// Both keys, or an exposure on a building room.
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"finish_cells\": [{\"shape\": \"0x2\", \"surfaces\": [\"0x3\"]}], \"minimum\": 1, \"slots\": []}"),
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"exposure\": {\"range_ev\": 1}, \"slots\": []}"),
		// A finish needs its surfaces, each once, never both needed and excluded.
		TEXT("{\"name\": \"r\", \"finish_cells\": [{\"shape\": \"0x2\", \"surfaces\": []}], \"minimum\": 1, \"slots\": []}"),
		TEXT("{\"name\": \"r\", \"finish_cells\": [{\"shape\": \"0x2\", \"surfaces\": [\"0x3\", \"0x3\"]}], \"minimum\": 1, \"slots\": []}"),
		TEXT("{\"name\": \"r\", \"finish_cells\": [{\"shape\": \"0x2\", \"surfaces\": [\"0x3\"], \"without\": [\"0x3\"]}], \"minimum\": 1, \"slots\": []}"),
		TEXT("{\"name\": \"r\", \"finish_cells\": [], \"minimum\": 1, \"slots\": []}"),
		// The anchor's finish twice in its room, or any finish one cell matches twice (one finish cell
		// already covers any number of cells).
		TEXT("{\"name\": \"r\", \"finish_cells\": [{\"shape\": \"0x2\", \"surfaces\": [\"0x3\"]}, {\"shape\": \"0x2\", \"surfaces\": [\"0x3\"]}], \"minimum\": 1, \"slots\": []}"),
		TEXT("{\"name\": \"r\", \"finish_cells\": [{\"shape\": \"0x2\", \"surfaces\": [\"0x3\"]}, {\"shape\": \"0x4\", \"surfaces\": [\"0x5\"]},")
			TEXT(" {\"shape\": \"0x4\", \"surfaces\": [\"0x5\", \"0x6\"]}], \"minimum\": 1, \"slots\": []}"),
		// A present field of the wrong type is malformed, not absent.
		TEXT("{\"name\": \"r\", \"finish_cells\": [{\"shape\": \"0x2\", \"surfaces\": [\"0x3\"], \"without\": \"0x4\"}], \"minimum\": 1, \"slots\": []}"),
		TEXT("{\"name\": \"r\", \"cells\": \"0x1\", \"finish_cells\": [{\"shape\": \"0x2\", \"surfaces\": [\"0x3\"]}], \"minimum\": 1, \"slots\": []}"),
		// An exposure out of range, of the wrong type, or with a field it does not have.
		TEXT("{\"name\": \"r\", \"finish_cells\": [{\"shape\": \"0x2\", \"surfaces\": [\"0x3\"]}], \"minimum\": 1, \"exposure\": {\"range_ev\": 5}, \"slots\": []}"),
		TEXT("{\"name\": \"r\", \"finish_cells\": [{\"shape\": \"0x2\", \"surfaces\": [\"0x3\"]}], \"minimum\": 1, \"exposure\": {\"bias_ev\": \"1\"}, \"slots\": []}"),
		TEXT("{\"name\": \"r\", \"finish_cells\": [{\"shape\": \"0x2\", \"surfaces\": [\"0x3\"]}], \"minimum\": 1, \"exposure\": {\"speed\": 1}, \"slots\": []}"),
	};
	for (const TCHAR* Entry : Bad)
	{
		FAcPrefabLightTable Rejected;
		FString Ignored;
		TestFalse(FString::Printf(TEXT("rejects %s"), Entry), Rejected.LoadFromString(Header + Entry + TEXT("]}]}"), Ignored));
	}
	FAcPrefabLightTable SameAnchor;
	TestFalse(TEXT("rejects two rooms anchored on one finish"), SameAnchor.LoadFromString(Header + Greeter + TEXT(",") +
		Greeter.Replace(TEXT("\"greeter\""), TEXT("\"twin\"")) + TEXT("]}]}"), Error));
	// Anchors are predicates: plaster alone and plaster on slate both match a plaster room on slate.
	const FString Loose = TEXT("{\"name\": \"loose\", \"finish_cells\": [{\"shape\": \"0x01C90000\", \"surfaces\": [\"0x08000374\"]}], \"minimum\": 1, \"slots\": []}");
	FAcPrefabLightTable Overlapping;
	TestFalse(TEXT("rejects anchors one cell can match together"),
		Overlapping.LoadFromString(Header + Greeter + TEXT(",") + Loose + TEXT("]}]}"), Error));
	FAcPrefabLightTable Apart;
	TestTrue(TEXT("accepts them once one excludes a surface the other needs"), Apart.LoadFromString(Header + Greeter + TEXT(",") +
		Loose.Replace(TEXT("\"surfaces\": [\"0x08000374\"]"), TEXT("\"surfaces\": [\"0x08000374\"], \"without\": [\"0x08000373\"]")) +
		TEXT("]}]}"), Error));
	FAcPrefabLightSlotsDocument Refused;
	TestFalse(TEXT("the editor refuses what the runtime refuses"),
		Refused.Parse(Header + Greeter + TEXT(",") + Loose + TEXT("]}]}"), Error));

	// The slot editor writes it in the canonical layout, surfaces ascending, and reads it back.
	FAcPrefabLightSlotsDocument Document;
	if (!TestTrue(FString::Printf(TEXT("the editor reads a dungeon room (%s)"), *Error),
		Document.Parse(Header + Greeter + TEXT("]}]}"), Error)))
	{
		return false;
	}
	const FString Written = Document.Write();
	TestTrue(TEXT("one finish cell per line, its surfaces ascending"), Written.Contains(
		TEXT("            {\"shape\": \"0x01C90000\", \"surfaces\": [\"0x08000373\", \"0x08000374\"], \"without\": [\"0x08000539\"]},\n")
		TEXT("            {\"shape\": \"0x00CA0000\", \"surfaces\": [\"0x0800037F\"]}\n")));
	TestTrue(TEXT("its exposure after the minimum"), Written.Contains(TEXT("\"minimum\": 1,\n          \"exposure\": {\"range_ev\": 0.5},")));
	FAcPrefabLightSlotsDocument Reread;
	TestTrue(TEXT("the written text reads back"), Reread.Parse(Written, Error));
	TestEqual(TEXT("and writes the same"), Reread.Write(), Written);
	FAcPrefabLightTable Loaded;
	TestTrue(TEXT("and the runtime loads it"), Loaded.LoadFromString(Written, Error));
	FAcLightRoomEntry* Entry = Reread.FindRoom(TEXT("dungeon-01C9"), TEXT("greeter"));
	if (TestNotNull(TEXT("found by prefab and name"), Entry))
	{
		Entry->Exposure = FAcRoomExposure();
		TestFalse(TEXT("a cleared exposure is not written"), Reread.Write().Contains(TEXT("\"exposure\"")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrefabLightSlotHeldTest,
	"Mattekar.Lighting.PrefabLightSlots.HeldSlots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrefabLightSlotHeldTest::RunTest(const FString&)
{
	// A slot a settled room already lights stays lit past a light that now covers it and past the
	// minimum; only a prop in its clearance still takes it.
	FAcPrefabLightTable Table;
	FString Error;
	const bool bLoaded = Table.LoadFromString(TEXT("{\"schema\": \"mattekar.prefab-light-slots.v1\", \"prefabs\": [{\"name\": \"p\", \"rooms\": [")
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"slots\": [")
		TEXT("{\"id\": \"a\", \"kind\": \"wall_torch\", \"priority\": 0, \"location\": [0, 0, 150]},")
		TEXT("{\"id\": \"b\", \"kind\": \"wall_torch\", \"priority\": 1, \"location\": [800, 0, 150]}]}]}]}"), Error);
	if (!TestTrue(FString::Printf(TEXT("room loads (%s)"), *Error), bLoaded)) { return false; }
	const FAcLightRoom& Room = *Table.GetRoom(0);
	const TArray<FVector> Covering = {FVector(0, 20, 150)};
	auto States = [&Room](const FAcLightSlotResolution& Result)
	{
		return FString(AcPrefabLightSlots::StateName(Result.States[0])) + TEXT(",") + AcPrefabLightSlots::StateName(Result.States[1]);
	};
	TestEqual(TEXT("unheld, the light already meets the minimum"),
		States(AcPrefabLightSlots::Resolve(Room, Covering, {})), FString(TEXT("not_needed,not_needed")));
	const TArray<bool> HoldA = {true, false};
	const FAcLightSlotResolution Held = AcPrefabLightSlots::Resolve(Room, Covering, {}, false, HoldA);
	TestEqual(TEXT("held, a stays lit and b is not needed"), States(Held), FString(TEXT("lit,not_needed")));
	TestEqual(TEXT("both lights count"), Held.LightCount, 2);
	const TArray<FBox> Crate = {FBox(FVector(-30, -10, 100), FVector(30, 60, 220))};
	TestEqual(TEXT("a prop in a held slot's clearance blocks it, and the next slot lights"),
		States(AcPrefabLightSlots::Resolve(Room, {}, Crate, false, HoldA)), FString(TEXT("blocked,lit")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrefabLightSlotCoversChandelierTest,
	"Mattekar.Lighting.PrefabLightSlots.CoversChandelier",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrefabLightSlotCoversChandelierTest::RunTest(const FString&)
{
	// A hall's own chandelier gives way to a lit chandelier hanging within its reach across the floor, at any height
	// (Glenden Wood's great hall hung both over the same bays); other lights and farther chandeliers leave it lit.
	FAcPrefabLightTable Table;
	FString Error;
	const bool bLoaded = Table.LoadFromString(TEXT("{\"schema\": \"mattekar.prefab-light-slots.v1\", \"prefabs\": [{\"name\": \"p\", \"rooms\": [")
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 9, \"slots\": [")
		TEXT("{\"id\": \"bay\", \"kind\": \"fixture\", \"setup\": \"0x02000081\", \"location\": [0, 0, 1000], \"covers_cm\": 0,")
		TEXT(" \"covers_chandelier_cm\": 600}]}]}]}"), Error);
	if (!TestTrue(FString::Printf(TEXT("room loads (%s)"), *Error), bLoaded)) { return false; }
	const FAcLightRoom& Room = *Table.GetRoom(0);
	TestEqual(TEXT("the reach reads"), Room.Slots[0].CoversChandelierCm, 600.0f);
	auto State = [&Room](TConstArrayView<FVector> Lights, TConstArrayView<FVector> Chandeliers)
	{
		return FString(AcPrefabLightSlots::StateName(AcPrefabLightSlots::Resolve(Room, Lights, {}, false, {}, Chandeliers).States[0]));
	};
	const TArray<FVector> Near = {FVector(510, 0, 300)};
	TestEqual(TEXT("a chandelier 5.1 m across the floor, 7 m lower, lights the bay"), State({}, Near), FString(TEXT("suppressed")));
	TestEqual(TEXT("a torch there does not"), State(Near, {}), FString(TEXT("lit")));
	TestEqual(TEXT("nor does a chandelier 8 m away"), State({}, {FVector(800, 0, 1000)}), FString(TEXT("lit")));
	// The hall settles before the table room it reaches finishes loading, so its chandelier arrives later.
	const TArray<bool> Held = {true};
	auto HeldState = [&Room, &Held](TConstArrayView<FVector> Lights, TConstArrayView<FVector> Chandeliers)
	{
		return FString(AcPrefabLightSlots::StateName(AcPrefabLightSlots::Resolve(Room, Lights, {}, false, Held, Chandeliers).States[0]));
	};
	TestEqual(TEXT("a chandelier lit after the hall settled still takes its bay"), HeldState({}, Near), FString(TEXT("suppressed")));
	TestEqual(TEXT("a settled slot keeps its light past a torch"), HeldState(Near, {}), FString(TEXT("lit")));
	FAcPrefabLightTable Bad;
	TestFalse(TEXT("a negative reach is refused"), Bad.LoadFromString(TEXT("{\"schema\": \"mattekar.prefab-light-slots.v1\", \"prefabs\": [")
		TEXT("{\"name\": \"p\", \"rooms\": [{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"slots\": [{\"id\": \"a\", \"kind\": \"fixture\",")
		TEXT(" \"setup\": \"0x02000081\", \"location\": [0, 0, 0], \"covers_chandelier_cm\": -1}]}]}]}"), Error));
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrefabLightSlotChainTest,
	"Mattekar.Lighting.PrefabLightSlots.Chain",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrefabLightSlotChainTest::RunTest(const FString&)
{
	// A chandelier slot names its chain length (#4281): read by the runtime table and the editor's document
	// alike, written back by the document, and part of what a placed slot is.
	const FString Header = TEXT("{\"schema\": \"mattekar.prefab-light-slots.v1\", \"prefabs\": [{\"name\": \"p\", \"rooms\": [")
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"slots\": [");
	const FString Footer = TEXT("]}]}]}");
	const FString Fixture = TEXT("{\"id\": \"a\", \"kind\": \"fixture\", \"setup\": \"0x02000081\", \"location\": [0, 0, 0]");
	FString Error;
	FAcPrefabLightTable Table;
	if (TestTrue(TEXT("medium and long chains and an unnamed one load"), Table.LoadFromString(Header + Fixture +
		TEXT(", \"chain\": \"long\"}, ") + Fixture.Replace(TEXT("\"a\""), TEXT("\"b\"")) + TEXT(", \"chain\": \"medium\"}, ") +
		Fixture.Replace(TEXT("\"a\""), TEXT("\"c\"")) + TEXT("}") + Footer, Error)))
	{
		const FAcLightRoom* Room = Table.FindRoom(0x1);
		if (TestTrue(TEXT("all three slots"), Room && Room->Slots.Num() == 3))
		{
			TestTrue(TEXT("long"), Room->Slots[0].Chain == EAcChandelierChain::Long);
			TestTrue(TEXT("medium"), Room->Slots[1].Chain == EAcChandelierChain::Medium);
			TestTrue(TEXT("no chain is retail's short one"), Room->Slots[2].Chain == EAcChandelierChain::Short);
		}
	}
	const FString Refused[] = {
		Fixture + TEXT(", \"chain\": \"very-long\"}"),
		Fixture + TEXT(", \"chain\": 2}"),
		TEXT("{\"id\": \"a\", \"kind\": \"wall_torch\", \"location\": [0, 0, 0], \"chain\": \"long\"}"),
		TEXT("{\"id\": \"a\", \"kind\": \"fixture\", \"setup\": \"0x02000081junk\", \"location\": [0, 0, 0], \"chain\": \"long\"}"),
		// A lantern has no chain to lengthen.
		TEXT("{\"id\": \"a\", \"kind\": \"fixture\", \"setup\": \"0x020001BC\", \"location\": [0, 0, 0], \"chain\": \"long\"}"),
	};
	for (const FString& Slot : Refused)
	{
		FAcPrefabLightTable Bad;
		TestFalse(FString::Printf(TEXT("the table refuses %s"), *Slot), Bad.LoadFromString(Header + Slot + Footer, Error));
		FAcPrefabLightSlotsDocument BadDocument;
		TestFalse(FString::Printf(TEXT("the document refuses %s"), *Slot), BadDocument.Parse(Header + Slot + Footer, Error));
	}

	FAcPrefabLightSlotsDocument Document;
	if (!TestTrue(TEXT("the document reads a chain and its pool"), Document.Parse(Header + Fixture + TEXT(", \"chain\": \"extra-long\", \"broad_chandelier\": true}") + Footer, Error)))
	{
		return false;
	}
	const FString Written = Document.Write();
	TestTrue(TEXT("and writes it back"), Written.Contains(TEXT("\"chain\": \"extra-long\"")));
	FAcPrefabLightTable Reloaded;
	TestTrue(TEXT("which the table reads"), Reloaded.LoadFromString(Written, Error) && Reloaded.FindRoom(0x1) &&
		Reloaded.FindRoom(0x1)->Slots[0].Chain == EAcChandelierChain::ExtraLong && Reloaded.FindRoom(0x1)->Slots[0].bBroadChandelier);

	FAcLightSlot Slot;
	Slot.Id = TEXT("a");
	Slot.Kind = EAcLightSlotKind::Fixture;
	Slot.FixtureSetup = 0x02000081;
	Slot.Chain = EAcChandelierChain::Long;
	UAcPrefabLightSlotComponent* Placed = NewObject<UAcPrefabLightSlotComponent>();
	Placed->Kind = Slot.Kind;
	Placed->FixtureSetup = Slot.FixtureSetup;
	Placed->Chain = Slot.Chain;
	TestTrue(TEXT("a placed slot matches its own chain"), Placed->Matches(Slot, false));
	Slot.Chain = EAcChandelierChain::Medium;
	TestFalse(TEXT("so a new chain rebuilds it"), Placed->Matches(Slot, false));
	return true;
}
#endif
