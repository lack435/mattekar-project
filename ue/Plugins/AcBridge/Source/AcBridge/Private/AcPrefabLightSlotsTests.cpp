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
	// Retail's own tavern lanterns take the ironwork fitted beside them (#10209); one elsewhere keeps its place.
	const FAcLightSlot* Hold = Shipped.FindLanternHold(0x034E0012, FVector(-431, 267, 300));
	TestTrue(TEXT("the tavern's north lantern is held by its bracket"), Hold && Hold->Fixing == EAcLanternFixing::Bracket);
	TestNull(TEXT("a lantern across the tavern's hall is not"), Shipped.FindLanternHold(0x034E0012, FVector(312, 709, 294)));
	TestNull(TEXT("nor is one in another building"), Shipped.FindLanternHold(0x03E20015, FVector(182, 68, 363)));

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
	FAcLightRoom Fallback = Room;
	Fallback.Minimum = 2;
	Fallback.bRetailLightsFirst = true;
	TestEqual(TEXT("one retained light replaces the whole fallback even below the minimum"),
		States(AcPrefabLightSlots::Resolve(Fallback, Covering, {})), FString(TEXT("suppressed,suppressed")));
	TestEqual(TEXT("the unlit copy still receives both lights"),
		States(AcPrefabLightSlots::Resolve(Fallback, {}, {})), FString(TEXT("lit,lit")));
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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMineLanternTest, "Mattekar.Lighting.PrefabLightSlots.MineLantern",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMineLanternTest::RunTest(const FString&)
{
	FAcLightRoom Room;
	Room.Minimum = 1;
	Room.bRetailLightsFirst = true;
	FJsonObject Mount;
	Mount.SetStringField(TEXT("id"), TEXT("left"));
	Mount.SetStringField(TEXT("kind"), TEXT("mine_lantern"));
	FString Error;
	FAcLightSlot Left;
	if (!TestTrue(TEXT("Read lantern"), AcPrefabLightSlots::ReadSlot(Mount, Left, Error, false))) { return false; }
	FAcLightSlot WorkLight;
	Mount.SetStringField(TEXT("kind"), TEXT("mine_bracket"));
	if (!TestTrue(TEXT("Read bracket"), AcPrefabLightSlots::ReadSlot(Mount, WorkLight, Error, false))) { return false; }
	WorkLight.Mount.SetLocation(FVector(0., 0., 210.));
	TestTrue(TEXT("Accessible wick and room for the backplate"), WorkLight.LightLocation().Z < 180. &&
		WorkLight.PrefabClearance().IsInside(FVector(0., -52., 210.)));
	FAcLightRoom Entrance;
	Entrance.Minimum = 1;
	Entrance.bRetailLightsFirst = true;
	Entrance.Slots.Add_GetRef(WorkLight).Id = TEXT("bank-door");
	const TArray<FVector> AcrossBank{WorkLight.LightLocation() + FVector(570., 0., 0.)};
	Entrance.FitMineLanterns(0x105, AcrossBank, {});
	TestTrue(TEXT("A distant light leaves a working doorway wick"), Entrance.Slots[0].Wick == EAcLanternWick::Full &&
		AcPrefabLightSlots::Resolve(Entrance, AcrossBank, {}).States[0] == EAcLightSlotState::Lit);
	const TArray<FBox> Obstruction{WorkLight.PrefabClearance()};
	TestTrue(TEXT("Door lamp still clears scenery"),
		AcPrefabLightSlots::Resolve(Entrance, AcrossBank, Obstruction).States[0] == EAcLightSlotState::Blocked);
	const TArray<FVector> ByDoor{WorkLight.LightLocation() + FVector(150., 0., 0.)};
	Entrance.FitMineLanterns(0x105, ByDoor, {});
	TestTrue(TEXT("A nearby retail flame takes the doorway back"),
		AcPrefabLightSlots::Resolve(Entrance, ByDoor, {}).States[0] == EAcLightSlotState::Suppressed);
	FAcLightRoom Bend;
	Bend.Minimum = 1;
	Bend.bRetailLightsFirst = true;
	FAcLightSlot& Bracket = Bend.Slots.Add_GetRef(WorkLight);
	Bracket.Id = TEXT("outer-bend");
	Bracket.CoversCm = 335.f;
	const TArray<FVector> AroundCorner{Bracket.LightLocation() + FVector(310., 215., 0.)};
	FAcLightSlot& Turn = Bend.Slots.AddDefaulted_GetRef();
	Turn.Id = TEXT("turn");
	Turn.Mount.SetLocation(FVector(140., 0., 155.));
	Turn.Clearance = FBox(FVector(-20., 0., -90.), FVector(20., 45., 80.));
	Bend.FitMineLanterns(0x105, AroundCorner, {});
	TestTrue(TEXT("A torch beyond the bend leaves the approach lamp lit"),
		AcPrefabLightSlots::Resolve(Bend, AroundCorner, {}).States[0] == EAcLightSlotState::Lit);
	Bend.FitMineLanterns(0x105, ByDoor, {});
	TestTrue(TEXT("A torch on the same arm takes the lamp's place"),
		AcPrefabLightSlots::Resolve(Bend, ByDoor, {}).States[0] == EAcLightSlotState::Suppressed);
	Bend.FitMineLanterns(0x105, {}, Obstruction);
	const FAcLightSlotResolution Fallback = AcPrefabLightSlots::Resolve(Bend, {}, Obstruction);
	TestTrue(TEXT("A blocked bracket leaves the other torch seat available"),
		Fallback.States[0] == EAcLightSlotState::Blocked && Fallback.States[1] == EAcLightSlotState::Lit);
	Mount.SetStringField(TEXT("kind"), TEXT("mine_hoist"));
	if (!TestTrue(TEXT("Read hoist"), AcPrefabLightSlots::ReadSlot(Mount, WorkLight, Error, false))) { return false; }
	WorkLight.Mount.SetLocation(FVector(0., 0., 375.));
	TestTrue(TEXT("Hoist clears heads and checks up to its ceiling plate"), WorkLight.PrefabClearance().Min.Z > 225. &&
		WorkLight.PrefabClearance().Max.Z >= 600. && WorkLight.LightLocation().Z > 310.);
	FAcLightRoom Gallery;
	Gallery.Minimum = 1;
	Gallery.bRetailLightsFirst = true;
	Gallery.Slots.Add(WorkLight);
	const TArray<FBox> Tree{FBox(FVector(-400., -400., 0.), FVector(400., 400., 700.))};
	const TArray<FBox> Platform{FBox(FVector(-400., -400., 0.), FVector(400., 400., 50.))};
	const TArray<bool> WasLit{true};
	const FAcLightSlotResolution Decorated = AcPrefabLightSlots::Resolve(Gallery, {}, Tree, false, WasLit);
	TestTrue(TEXT("Large seasonal scenery displaces the hoist and light"),
		Decorated.States[0] == EAcLightSlotState::Blocked && Decorated.LightCount == 0);
	TestTrue(TEXT("Hoist returns above low scenery"), AcPrefabLightSlots::Resolve(Gallery, {}, Platform).LightCount == 1);
	const TArray<FVector> DistantFlame{FVector(800., 0., 100.)};
	Gallery.FitMineLanterns(0x100, DistantFlame, Tree);
	TestTrue(TEXT("Suppression leaves no spent housing in the tree"), Gallery.Slots[0].Wick == EAcLanternWick::Full);
	Gallery.Slots[0] = Left;
	Gallery.Slots[0].Mount.SetLocation(FVector(0., 0., 279.));
	TestTrue(TEXT("Ordinary hangers still ignore enclosing shells"), AcPrefabLightSlots::Resolve(Gallery, {}, Tree).LightCount == 1);
	Mount.SetStringField(TEXT("kind"), TEXT("mine_lantern"));
	Left.Mount.SetLocation(FVector(-151., 0., 279.));
	Room.Slots.Add(Left);
	FAcLightSlot Right = Left;
	Right.Id = TEXT("right");
	Right.Mount.SetLocation(FVector(151., 0., 279.));
	Room.Slots.Add(Right);
	FAcLightSlot& Torch = Room.Slots.AddDefaulted_GetRef();
	Torch.Id = TEXT("backup");
	Torch.Clearance = FBox(FVector(-10.), FVector(10.));
	const TArray<FBox> Crates{Left.PrefabClearance(), Right.PrefabClearance()};
	const TArray<FVector> Lights{Left.LightLocation()};
	const TArray<bool> Held{false, true, false};
	bool bSawCold = false;
	bool bSawLow = false;
	for (uint32 Cell = 0x100; Cell < 0x110 && !(bSawLow && bSawCold); ++Cell)
	{
		Room.FitMineLanterns(Cell, Lights, {});
		const EAcLanternWick Spare = Room.Slots[1].Wick;
		bSawCold |= Spare == EAcLanternWick::Out;
		bSawLow |= Spare == EAcLanternWick::Low;
		TestTrue(TEXT("No housing beside the flame"), Room.Slots[0].Wick == EAcLanternWick::Full);
		const FAcLightSlotResolution Lit = AcPrefabLightSlots::Resolve(Room, Lights, {}, false, Held);
		TestTrue(TEXT("Only the late torch counts toward coverage"), Lit.LightCount == 1 && Lit.States[1] == EAcLightSlotState::Suppressed);
		Room.FitMineLanterns(Cell, Lights, Crates);
		TestTrue(TEXT("No spent lantern through a prop"), Room.Slots[1].Wick == EAcLanternWick::Full);
		Room.FitMineLanterns(Cell, {}, {});
		TestTrue(TEXT("An empty cut gets a working lantern"),
			Room.Slots[1].Wick == EAcLanternWick::Full && AcPrefabLightSlots::Resolve(Room, {}, {}).States[2] == EAcLightSlotState::NotNeeded);
	}
	TestTrue(TEXT("Both low and extinguished wicks occur"), bSawCold && bSawLow);
	TestTrue(TEXT("Blocked hangers fall back to torch"), AcPrefabLightSlots::Resolve(Room, {}, Crates).States[2] == EAcLightSlotState::Lit);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPassageClearanceTest, "Mattekar.Lighting.PrefabLightSlots.PassageClearance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPassageClearanceTest::RunTest(const FString&)
{
	FAcLightRoom Room;
	Room.Name = TEXT("gray-straight");
	Room.Minimum = 1;
	Room.bRetailLightsFirst = true;
	FAcLightSlot& Slot = Room.Slots.AddDefaulted_GetRef();
	Slot.Kind = EAcLightSlotKind::QuartzPocket;
	Slot.Clearance = FBox(FVector(-40., 0., -30.), FVector(40., 50., 24.));
	const TArray<FBox> Roots{
		FBox(FVector(-340., -160., 100.), FVector(-180., 160., 340.)),
		FBox(FVector(180., -160., 100.), FVector(340., 160., 340.))};
	Room.FitPassageQuartz(8);
	const FVector Preferred = Slot.Mount.GetLocation();
	TestTrue(TEXT("Roots obstruct the middle of the hall"),
		AcPrefabLightSlots::Resolve(Room, {}, Roots).States[0] == EAcLightSlotState::Blocked);
	Room.FitPassageQuartz(8, Roots);
	const FVector Shifted = Slot.Mount.GetLocation();
	TestTrue(TEXT("The same bank has a free seat away from both thresholds"),
		Shifted.X == Preferred.X && Shifted.Z == Preferred.Z && FMath::Abs(Shifted.Y) < 350. &&
		AcPrefabLightSlots::Resolve(Room, {}, Roots).States[0] == EAcLightSlotState::Lit);
	const TArray<FVector> Lamp{Slot.LightLocation()};
	TestTrue(TEXT("A late lamp still wins the shifted seat"),
		AcPrefabLightSlots::Resolve(Room, Lamp, Roots).States[0] == EAcLightSlotState::Suppressed);
	Room.Name = TEXT("warm-elbow");
	Slot.bCeilingQuartz = true;
	const FTransform Original(FRotator(0., -34., 90.), FVector(-95., 95., 416.));
	Slot.Mount = Original;
	Room.FitPassageQuartz(1);
	const FTransform Crown = Slot.Mount;
	const FVector Point = Crown.GetLocation();
	const TArray<FBox> Pendant{FBox::BuildAABB(Point, FVector(8., 8., 36.))};
	Slot.Mount = Original;
	Room.FitPassageQuartz(1, Pendant);
	TestTrue(TEXT("The seam moves along the turn and shines down from the high roof"),
		Slot.Mount.GetLocation().Z > 390. && Slot.LightLocation().Z < Slot.Mount.GetLocation().Z &&
		!Slot.PrefabClearance().Intersect(Pendant[0]) && AcPrefabLightSlots::Resolve(Room, {}, Pendant).LightCount == 1);
	Room.FitPassageQuartz(1);
	TestTrue(TEXT("Removing the obstruction restores the same crown"), Slot.Mount.Equals(Crown));
	const TArray<FBox> Column{FBox(FVector(-240., -70., 300.), FVector(70., 178., 480.))};
	Room.FitPassageQuartz(1, Column);
	TestTrue(TEXT("A central column leaves a short seam before the far lintel"),
		Slot.PrefabClearance().Min.Y > 178. && Slot.PrefabClearance().Max.Y < 302. &&
		AcPrefabLightSlots::Resolve(Room, {}, Column).States[0] == EAcLightSlotState::Lit);
	TestTrue(TEXT("The approach still yields to a torch"),
		AcPrefabLightSlots::Resolve(Room, Lamp, Column).States[0] == EAcLightSlotState::Suppressed);
	TArray<FBox> Cover{FBox(FVector(-371., -70., 300.), FVector(70., 300., 480.))};
	Room.FitPassageQuartz(1, Cover);
	TestTrue(TEXT("A web over the bend leaves a downward pocket on the outgoing panel"),
		Slot.PrefabClearance().Min.Y > 302. && Slot.PrefabClearance().Max.Y < 450. &&
		Slot.LightLocation().Z < Slot.Mount.GetLocation().Z && AcPrefabLightSlots::Resolve(Room, {}, Cover).LightCount == 1);
	Cover.Add(Slot.PrefabClearance());
	Room.FitPassageQuartz(1, Cover);
	TestTrue(TEXT("A bend cannot borrow the connecting junction's ceiling"),
		AcPrefabLightSlots::Resolve(Room, {}, Cover).States[0] == EAcLightSlotState::Blocked);
	Room.FitPassageQuartz(1, Cover, true);
	TestTrue(TEXT("An elbow with its own clear west arm moves the pocket onto that roof"),
		Slot.PrefabClearance().Max.X < -371. && Slot.PrefabClearance().Min.X > -500. &&
		AcPrefabLightSlots::Resolve(Room, {}, Cover).LightCount == 1);
	Cover.Add(Slot.PrefabClearance());
	Room.FitPassageQuartz(1, Cover, true);
	TestTrue(TEXT("A fully obstructed vault stays dark"),
		AcPrefabLightSlots::Resolve(Room, {}, Cover).States[0] == EAcLightSlotState::Blocked);
	for (const TCHAR* Junction : {TEXT("gray-four-way"), TEXT("warm-three-way"), TEXT("gray-compact-three-way")})
	{
		Room.Name = Junction;
		Room.FitPassageQuartz(11);
		const FTransform First = Slot.Mount;
		TestTrue(TEXT("The junction pocket emits down from the raised roof"),
			First.GetLocation().Z > 375. && Slot.LightLocation().Z < First.GetLocation().Z);
		Room.FitPassageQuartz(16);
		TestFalse(TEXT("Consecutive junctions vary the roof seam"), Slot.Mount.GetLocation().Equals(First.GetLocation()));
		const TArray<FBox> Obstruction{FBox::BuildAABB(First.GetLocation(), FVector(12., 12., 30.))};
		Room.FitPassageQuartz(11, Obstruction);
		TestTrue(TEXT("A pendant leaves a clear alternative on the other shoulder"),
			!Slot.PrefabClearance().Intersect(Obstruction[0]) && AcPrefabLightSlots::Resolve(Room, {}, Obstruction).LightCount == 1);
		Room.FitPassageQuartz(11);
		TestTrue(TEXT("Revisiting restores the same station and strike"), Slot.Mount.Equals(First));
	}
	Room.Name = TEXT("gray-four-way");
	Slot.Mount = Original;
	const TArray<FBox> Pillar{FBox(FVector(-155., -155., 0.), FVector(155., 155., 460.))};
	Room.FitPassageQuartz(11, Pillar);
	TestTrue(TEXT("A centre pillar leaves a lit approach on the crossing"),
		Slot.Mount.GetLocation().Z > 375. && Slot.MoodyQuartzSpill > .8f &&
		AcPrefabLightSlots::Resolve(Room, {}, Pillar).LightCount == 1);
	const TArray<FBox> Vault{FBox(FVector(-270., -270., 0.), FVector(270., 270., 460.))};
	Room.FitPassageQuartz(11, Vault);
	TestTrue(TEXT("No seam through an obstructed arm"), AcPrefabLightSlots::Resolve(Room, {}, Vault).LightCount == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPassageQuartzTest, "Mattekar.Lighting.PrefabLightSlots.PassageQuartz",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPassageQuartzTest::RunTest(const FString&)
{
	FAcLightRoom Room;
	Room.Name = TEXT("gray-descent");
	Room.Minimum = 1;
	FAcLightSlot& Slot = Room.Slots.AddDefaulted_GetRef();
	Slot.Kind = EAcLightSlotKind::QuartzPocket;
	Slot.Clearance = FBox(FVector(-40., 0., -30.), FVector(40., 50., 24.));
	bool bLeft = false;
	bool bRight = false;
	for (uint32 Cell = 1; Cell <= 8; ++Cell)
	{
		Room.FitPassageQuartz(Cell);
		const FTransform First = Slot.Mount;
		Room.FitPassageQuartz(Cell);
		TestTrue(TEXT("Streaming the same cell repeats its mount"), First.Equals(Slot.Mount));
		const FVector Base = Slot.Mount.GetLocation();
		bLeft |= Base.X < 0.;
		bRight |= Base.X > 0.;
		const double Height = Base.Z + .6 * (Base.Y + 500.);
		TestTrue(TEXT("The pocket marks the upper half of the grade"), Base.Y > -500. && Base.Y < 0.);
		TestTrue(TEXT("Root stays in the middle course"), Height >= 210. && Height < 310.);
		TestTrue(TEXT("Glow faces into the passage"), FMath::Abs(Slot.LightLocation().X) < FMath::Abs(Base.X));
	}
	TestTrue(TEXT("Both banks carry quartz"), bLeft && bRight);
	Room.bRetailLightsFirst = true;
	const TArray<FVector> LandingTorch{FVector(0., 490., -380.)};
	const TArray<bool> LitGrade{true};
	TestTrue(TEXT("A late lower landing torch replaces the uphill pocket"),
		AcPrefabLightSlots::Resolve(Room, LandingTorch, {}, false, LitGrade).States[0] == EAcLightSlotState::Suppressed);
	Room.bRetailLightsFirst = false;
	TArray<FBox> Props;
	Props.Add(Slot.PrefabClearance());
	TestTrue(TEXT("A prop at the fitted root blocks the light"),
		AcPrefabLightSlots::Resolve(Room, {}, Props).States[0] == EAcLightSlotState::Blocked);
	const FTransform Preferred = Slot.Mount;
	Room.bRetailLightsFirst = true;
	Room.FitPassageQuartz(8, Props);
	const FVector Reflected = Preferred.GetLocation() * FVector(-1., 1., 1.);
	TestTrue(TEXT("A blocked grade keeps its station on the opposite bank"),
		Slot.Mount.GetLocation().Equals(Reflected) && AcPrefabLightSlots::Resolve(Room, {}, Props).LightCount == 1);
	TestTrue(TEXT("A retail torch also suppresses the opposite bank"),
		AcPrefabLightSlots::Resolve(Room, LandingTorch, Props).States[0] == EAcLightSlotState::Suppressed);
	Props.Add(Slot.PrefabClearance());
	Room.FitPassageQuartz(8, Props);
	TestTrue(TEXT("Two obstructions keep the original blocked slot"),
		Slot.Mount.Equals(Preferred) && AcPrefabLightSlots::Resolve(Room, {}, Props).LightCount == 0);
	Room.bRetailLightsFirst = false;

	Room.Name = TEXT("narrow-end");
	Room.FitPassageQuartz(1);
	TestTrue(TEXT("An alcove keeps its pool local"), Slot.MoodyQuartzSpill < 1.f);
	Room.Name = TEXT("narrow");
	Room.FitPassageQuartz(1);
	TestEqual(TEXT("A through passage gets full reach again"), Slot.MoodyQuartzSpill, 1.f);

	// Fit the same vault in a turn and at a crossing. The landmark can
	// grow sideways only, and its full width participates in prop clearance.
	Slot.Id = TEXT("crossing-vault");
	Slot.bCeilingQuartz = true;
	Slot.Mount = FTransform(FRotator(0., 0., 90.), FVector(110., -120., 399.));
	bool bFoundLandmark = false;
	bool bFoundLocalGlow = false;
	for (uint32 Cell = 1; Cell <= 32; ++Cell)
	{
		Room.Name = TEXT("gray-elbow");
		Room.FitPassageQuartz(Cell);
		TestEqual(TEXT("A turn keeps its only pool"), Slot.MoodyQuartzSpill, 1.f);
		const FVector Glow = Slot.LightLocation();
		const FBox Ordinary = Slot.PrefabClearance();
		Room.Name = TEXT("gray-four-way");
		Room.FitPassageQuartz(Cell);
		bFoundLocalGlow |= Slot.MoodyQuartzSpill == 0.f;
		TestTrue(TEXT("Changing the crown preserves the light"), Glow.Equals(Slot.LightLocation()));
		if (Slot.PrefabClearance().Max.X > Ordinary.Max.X)
		{
			bFoundLandmark = true;
			TestEqual(TEXT("A landmark still lights the floor"), Slot.MoodyQuartzSpill, 1.f);
			TestTrue(TEXT("Only cool crowns grow"), (AcPrefabLightSlots::MineralSeed(Cell, Slot.Id) & 1u) == 0);
			FBox Obstacle = Slot.PrefabClearance();
			Obstacle.Min.X = Ordinary.Max.X + 1.;
			Props[0] = Obstacle;
			TestTrue(TEXT("A prop blocking just the wider crown suppresses it"),
				AcPrefabLightSlots::Resolve(Room, {}, Props).States[0] == EAcLightSlotState::Blocked);
		}
	}
	TestTrue(TEXT("Some crossings carry a landmark"), bFoundLandmark);
	TestTrue(TEXT("Some crossings leave the floor in shadow"), bFoundLocalGlow);

	Room.Name = TEXT("warm-four-way");
	Room.bRetailLightsFirst = true;
	FAcLightSlot& Bank = Room.Slots.AddDefaulted_GetRef();
	Bank.Id = TEXT("diagonal-bank");
	Bank.Kind = EAcLightSlotKind::QuartzPocket;
	Bank.Mount.SetLocation(FVector(-344., 346., 262.));
	Bank.Clearance = Room.Slots[0].Clearance;
	Room.FitPassageQuartz(0x6448016A);
	const FAcLightSlotResolution FirstCrossing = AcPrefabLightSlots::Resolve(Room, {}, {});
	TestTrue(TEXT("One crown leads the first crossing"), FirstCrossing.States[0] == EAcLightSlotState::Lit &&
		FirstCrossing.LightCount == 1);
	Room.FitPassageQuartz(0x6448016F);
	TestTrue(TEXT("The next crossing leads with the bank"),
		AcPrefabLightSlots::Resolve(Room, {}, {}).States[1] == EAcLightSlotState::Lit);
	Props[0] = Bank.PrefabClearance();
	TestTrue(TEXT("A blocked bank falls back to the crown"),
		AcPrefabLightSlots::Resolve(Room, {}, Props).States[0] == EAcLightSlotState::Lit);
	const TArray<FVector> RetainedLight = {FVector::ZeroVector};
	TestEqual(TEXT("A retained light fills the crossing on its own"),
		AcPrefabLightSlots::Resolve(Room, RetainedLight, {}).LightCount, 1);

	Room.Name = TEXT("gray-four-way");
	Room.Minimum = 2;
	Room.FitPassageQuartz(0x6448016A);
	const TArray<bool> Held = {true, true};
	const TArray<FVector> FarTorch = {FVector(430., -425., 210.)};
	TestEqual(TEXT("An unlit junction gets both pockets"), AcPrefabLightSlots::Resolve(Room, {}, {}).LightCount, 2);
	const FAcLightSlotResolution Late = AcPrefabLightSlots::Resolve(Room, FarTorch, {}, false, Held);
	TestTrue(TEXT("One late torch replaces both settled pockets across the room"),
		Late.LightCount == 1 && Late.States[0] == EAcLightSlotState::Suppressed && Late.States[1] == EAcLightSlotState::Suppressed);
	TestEqual(TEXT("Losing the torch restores both pockets"), AcPrefabLightSlots::Resolve(Room, {}, {}, false, Held).LightCount, 2);
	Room.bRetailLightsFirst = false;
	TestEqual(TEXT("Ordinary rooms keep their settled mounts"),
		AcPrefabLightSlots::Resolve(Room, FarTorch, {}, false, Held).LightCount, 3);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrefabLightSlotLanternFixingTest,
	"Mattekar.Lighting.PrefabLightSlots.LanternFixing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrefabLightSlotLanternFixingTest::RunTest(const FString&)
{
	// A wall lantern slot names the ironwork that holds it (#10175).
	const FString Header = TEXT("{\"schema\": \"mattekar.prefab-light-slots.v1\", \"prefabs\": [{\"name\": \"p\", \"rooms\": [")
		TEXT("{\"name\": \"r\", \"cells\": [\"0x1\"], \"minimum\": 1, \"slots\": [");
	const FString Footer = TEXT("]}]}]}");
	const FString Lantern = TEXT("{\"id\": \"a\", \"kind\": \"fixture\", \"setup\": \"0x020001BC\", \"location\": [0, 0, 0]");
	FString Error;
	FAcPrefabLightSlotsDocument Document;
	if (!TestTrue(TEXT("the document reads every fixing"), Document.Parse(Header + Lantern + TEXT(", \"fixing\": \"bracket\", \"warm\": true}, ") +
		Lantern.Replace(TEXT("\"a\""), TEXT("\"b\"")).Replace(TEXT("1BC"), TEXT("1BD")) + TEXT(", \"fixing\": \"chain\"}, ") +
		Lantern.Replace(TEXT("\"a\""), TEXT("\"d\"")) + TEXT(", \"fixing\": \"ceiling_chain\"}, ") +
		Lantern.Replace(TEXT("\"a\""), TEXT("\"c\"")) + TEXT("}") + Footer, Error)))
	{
		return false;
	}
	FAcPrefabLightTable Table;
	if (!TestTrue(TEXT("the table reads what the document writes"), Table.LoadFromString(Document.Write(), Error)))
	{
		return false;
	}
	const FAcLightRoom* Room = Table.FindRoom(0x1);
	if (!TestTrue(TEXT("all four slots"), Room && Room->Slots.Num() == 4))
	{
		return false;
	}
	TestTrue(TEXT("bracket"), Room->Slots[0].Fixing == EAcLanternFixing::Bracket);
	TestTrue(TEXT("chain"), Room->Slots[1].Fixing == EAcLanternFixing::Chain);
	TestTrue(TEXT("ceiling chain"), Room->Slots[2].Fixing == EAcLanternFixing::CeilingChain);
	TestTrue(TEXT("a slot that names none has none"), Room->Slots[3].Fixing == EAcLanternFixing::None);

	TestTrue(TEXT("a warm slot burns warm"), Room->Slots[0].bWarm);
	TestFalse(TEXT("ironwork alone leaves the light as it is"), Room->Slots[1].bWarm);

	const FString Refused[] = {
		Lantern + TEXT(", \"warm\": 1}"),
		Lantern.Replace(TEXT("0x020001BC"), TEXT("0x02000081")) + TEXT(", \"warm\": true}"),
		Lantern + TEXT(", \"fixing\": \"rope\"}"),
		Lantern + TEXT(", \"fixing\": 1}"),
		TEXT("{\"id\": \"a\", \"kind\": \"wall_torch\", \"location\": [0, 0, 0], \"fixing\": \"bracket\"}"),
		Lantern.Replace(TEXT("\"fixture\""), TEXT("\"wall_torch\"")) + TEXT(", \"fixing\": \"bracket\"}"),
		Lantern.Replace(TEXT("0x020001BC"), TEXT("0x02000081")) + TEXT(", \"fixing\": \"chain\"}"),
	};
	for (const FString& Slot : Refused)
	{
		FAcPrefabLightTable Bad;
		TestFalse(FString::Printf(TEXT("the table refuses %s"), *Slot), Bad.LoadFromString(Header + Slot + Footer, Error));
		FAcPrefabLightSlotsDocument BadDocument;
		TestFalse(FString::Printf(TEXT("the document refuses %s"), *Slot), BadDocument.Parse(Header + Slot + Footer, Error));
	}

	FAcLightSlot Slot = Room->Slots[0];
	UAcPrefabLightSlotComponent* Placed = NewObject<UAcPrefabLightSlotComponent>();
	Placed->Kind = Slot.Kind;
	Placed->FixtureSetup = Slot.FixtureSetup;
	Placed->Fixing = Slot.Fixing;
	Placed->bWarm = Slot.bWarm;
	TestTrue(TEXT("a placed slot matches its own fixing"), Placed->Matches(Slot, false));
	Slot.bWarm = false;
	TestFalse(TEXT("another light rebuilds it"), Placed->Matches(Slot, false));
	Slot.bWarm = true;
	Slot.Fixing = EAcLanternFixing::Chain;
	TestFalse(TEXT("so a new fixing rebuilds it"), Placed->Matches(Slot, false));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPrefabLightSlotHoldingGateTest,
	"Mattekar.Lighting.PrefabLightSlots.HoldingGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPrefabLightSlotHoldingGateTest::RunTest(const FString&)
{
	// A slot that should show but stays dark names what holds it (#8625); a slot dark by choice names nothing.
	using FHoldState = UAcPrefabLightSlotComponent::FHoldState;
	FHoldState Shown;
	Shown.bRemasteredWanted = true;
	Shown.bBuilt = true;
	Shown.bEffectiveRemastered = true;
	Shown.bAnchorDrawn = true;
	TestNull(TEXT("a built slot in a drawn Remastered room is not held"), UAcPrefabLightSlotComponent::HoldingGate(Shown));

	FHoldState Classic = Shown;
	Classic.bRemasteredWanted = false;
	Classic.bBuilt = false;
	TestNull(TEXT("Classic World Art keeps the slot dark by choice"), UAcPrefabLightSlotComponent::HoldingGate(Classic));

	auto ExpectGate = [this](const TCHAR* What, const FHoldState& State, const TCHAR* Expected)
	{
		const TCHAR* Gate = UAcPrefabLightSlotComponent::HoldingGate(State);
		TestEqual(What, FString(Gate ? Gate : TEXT("(none)")), FString(Expected));
	};
	FHoldState Loading = Shown;
	Loading.bBuilt = false;
	ExpectGate(TEXT("an unbuilt slot in a drawn room waits on its assets"), Loading,
		TEXT("its assets are still loading"));
	FHoldState Failed = Loading;
	Failed.bBuildFailed = true;
	ExpectGate(TEXT("a failed build says so"), Failed, TEXT("its assets failed to load"));
	FHoldState Pending = Shown;
	Pending.bEffectiveRemastered = false;
	ExpectGate(TEXT("a requested rendition not yet in effect holds it"), Pending,
		TEXT("Remastered World Art is requested but not yet in effect"));
	FHoldState Wall = Shown;
	Wall.bWallMissing = true;
	ExpectGate(TEXT("recessed quartz waits on its fitted wall"), Wall, TEXT("the fitted wall its recessed quartz needs is not shown"));
	FHoldState Hidden = Wall;
	Hidden.bOwnerHidden = true;
	TestNull(TEXT("a hidden room keeps its lights dark by design"), UAcPrefabLightSlotComponent::HoldingGate(Hidden));
	FHoldState Undrawn = Wall;
	Undrawn.bAnchorDrawn = false;
	TestNull(TEXT("so does an undrawn shell"), UAcPrefabLightSlotComponent::HoldingGate(Undrawn));
	FHoldState UndrawnLoading = Loading;
	UndrawnLoading.bAnchorDrawn = false;
	TestNull(TEXT("even while its slot is still loading"), UAcPrefabLightSlotComponent::HoldingGate(UndrawnLoading));
	return true;
}
#endif
