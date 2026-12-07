#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicInteriorTable.h"
#include "AcMusicTownContext.h"
#include "Misc/AutomationTest.h"

static const TCHAR* const AcMusicInteriorFixture = TEXT(R"json({
  "schema": "mattekar.music.interior-classes.v1",
  "source": {},
  "classes": {"hive": ["0117"], "friendly": ["0007"], "housing": ["021E"]},
  "cells": {"tavern": ["2CB50102", "2CB50103"], "casino": ["7E640112"]}
})json");

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicInteriorTableTest,
	"Mattekar.Audio.Music.InteriorTableNamesDungeonsAndTaverns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicInteriorTableTest::RunTest(const FString&)
{
	FAcMusicInteriorTable Table;
	FString Error;
	if (!TestTrue(TEXT("The fixture loads"), Table.LoadFromString(AcMusicInteriorFixture, Error)))
	{
		AddError(Error);
		return false;
	}
	EAcMusicInterior Interior = EAcMusicInterior::Dungeon;
	TestTrue(TEXT("A listed dungeon resolves by its landblock"), Table.Find(0x01170123, Interior));
	TestEqual(TEXT("It is a hive"), Interior, EAcMusicInterior::Hive);
	TestTrue(TEXT("A tavern cell resolves"), Table.Find(0x2CB50103, Interior));
	TestEqual(TEXT("It is a tavern"), Interior, EAcMusicInterior::Tavern);
	TestFalse(TEXT("Another cell of that landblock is not listed"), Table.Find(0x2CB50110, Interior));

	// Enclosed dungeons always have an interior score; buildings only when named.
	TestFalse(TEXT("Outdoors there is no interior"), ResolveAcMusicInterior(Table, false, false, 0x2CB50031, Interior));
	TestTrue(TEXT("An unlisted dungeon plays the generic one"), ResolveAcMusicInterior(Table, true, true, 0x01D20105, Interior));
	TestEqual(TEXT("as the generic dungeon"), Interior, EAcMusicInterior::Dungeon);
	TestTrue(TEXT("The town network is an interior"), ResolveAcMusicInterior(Table, true, true, 0x00070114, Interior));
	TestEqual(TEXT("and friendly"), Interior, EAcMusicInterior::Friendly);
	TestTrue(TEXT("A tavern is an interior though it sees outside"), ResolveAcMusicInterior(Table, true, false, 0x2CB50102, Interior));
	TestEqual(TEXT("with the tavern score"), Interior, EAcMusicInterior::Tavern);
	TestFalse(TEXT("An ordinary building keeps the surrounding score"), ResolveAcMusicInterior(Table, true, false, 0x2CB50110, Interior));

	for (const TCHAR* Broken : {
		TEXT(R"({"schema": "mattekar.music.interior-classes.v1", "classes": {"lair": ["0117"]}, "cells": {}})"),
		TEXT(R"({"schema": "mattekar.music.interior-classes.v1", "classes": {"hive": ["01G7"]}, "cells": {}})"),
		TEXT(R"({"schema": "mattekar.music.interior-classes.v1", "classes": {"hive": ["0117"], "sewer": ["0117"]}, "cells": {}})"),
		TEXT(R"({"schema": "mattekar.music.interior-classes.v1", "classes": {}, "cells": {"tavern": ["2CB5"]}})"),
		TEXT(R"({"schema": "mattekar.music.creature-types.v1", "classes": {}, "cells": {}})"),
		TEXT(R"({"schema": "mattekar.music.interior-classes.v1", "classes": {}, "cells": {}, "towns": {"125": "holtburg"}})")})
	{
		FAcMusicInteriorTable Rejected;
		TestFalse(FString::Printf(TEXT("Rejects %s"), Broken), Rejected.LoadFromString(Broken, Error));
		TestFalse(TEXT("A rejected table lists nothing"), Rejected.Find(0x01170100, Interior));
	}

	FAcMusicInteriorTable Shipped;
	if (TestTrue(TEXT("The shipped table loads"), Shipped.LoadShipped(Error)))
	{
		TestTrue(TEXT("The shipped table knows the town network"), Shipped.Find(0x00070100, Interior));
		TestEqual(TEXT("as friendly"), Interior, EAcMusicInterior::Friendly);
		// Each town's meeting hall is its own landblock, and plays its town's culture.
		const TPair<uint32, EAcMusicRegion> Halls[] =
		{
			{0x01250105, EAcMusicRegion::Aluvian}, {0x012B0105, EAcMusicRegion::Gharundim},
			{0x012F0105, EAcMusicRegion::Sho}, {0x01300105, EAcMusicRegion::Sho}
		};
		for (const TPair<uint32, EAcMusicRegion>& Hall : Halls)
		{
			const FString Context = FString::Printf(TEXT("Cell %08X"), Hall.Key);
			TestTrue(Context + TEXT(" is listed"), ResolveAcMusicInterior(Shipped, true, true, Hall.Key, Interior));
			TestEqual(Context + TEXT(" as a meeting hall"), Interior, EAcMusicInterior::MeetingHall);
			const FString* Town = Shipped.FindTown(Hall.Key);
			if (TestNotNull(Context + TEXT(" has its town"), Town))
			{
				TestEqual(Context + TEXT(" of its town's culture"), GetAcMusicTownCulture(*Town), Hall.Value);
			}
		}
		TestNull(TEXT("The town network has no town of its own"), Shipped.FindTown(0x00070100));
		TestTrue(TEXT("The shipped table knows the Marketplace"), ResolveAcMusicInterior(Shipped, true, true, 0x016C0105, Interior));
		TestEqual(TEXT("as the marketplace"), Interior, EAcMusicInterior::Marketplace);
		// The Wedding Hall (named by its portal) leaves the citadel tileset class it would read as.
		TestTrue(TEXT("The shipped table knows the Wedding Hall"), ResolveAcMusicInterior(Shipped, true, true, 0x0115017B, Interior));
		TestEqual(TEXT("as the wedding hall"), Interior, EAcMusicInterior::WeddingHall);
		// The arenas (named by their portals) leave the dungeon classes they would read as; the
		// Abandoned Arena, an ordinary dungeon, keeps its own.
		TestTrue(TEXT("The shipped table knows the Colosseum"), ResolveAcMusicInterior(Shipped, true, true, 0x00AF0118, Interior));
		TestEqual(TEXT("as an arena"), Interior, EAcMusicInterior::Arena);
		TestTrue(TEXT("and the PK Arena"), ResolveAcMusicInterior(Shipped, true, true, 0x00660103, Interior));
		TestEqual(TEXT("as an arena too"), Interior, EAcMusicInterior::Arena);
		TestTrue(TEXT("The Abandoned Arena is listed"), ResolveAcMusicInterior(Shipped, true, true, 0x01A80156, Interior));
		TestEqual(TEXT("as the citadel it reads as"), Interior, EAcMusicInterior::Citadel);
		// The great libraries are buildings on their towns' landblocks, each with its town's culture.
		const TPair<uint32, EAcMusicRegion> Libraries[] =
		{
			{0x7F900110, EAcMusicRegion::Gharundim}, {0xBA9F0100, EAcMusicRegion::Aluvian}, {0xE54E010A, EAcMusicRegion::Sho}
		};
		for (const TPair<uint32, EAcMusicRegion>& Library : Libraries)
		{
			const FString Context = FString::Printf(TEXT("Library cell %08X"), Library.Key);
			// A library's rooms see outside, as a tavern's do (the live game reports them not enclosed).
			TestTrue(Context + TEXT(" is an interior though it sees outside"), ResolveAcMusicInterior(Shipped, true, false, Library.Key, Interior));
			TestEqual(Context + TEXT(" as a library"), Interior, EAcMusicInterior::Library);
			const FString* Town = Shipped.FindTown(Library.Key);
			if (TestNotNull(Context + TEXT(" has its town"), Town))
			{
				TestEqual(Context + TEXT(" of its town's culture"), GetAcMusicTownCulture(*Town), Library.Value);
			}
		}
	}
	else
	{
		AddError(Error);
	}
	return true;
}
#endif
