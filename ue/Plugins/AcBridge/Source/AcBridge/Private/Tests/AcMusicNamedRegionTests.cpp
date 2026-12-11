#if WITH_DEV_AUTOMATION_TESTS
#include "AcMusicNamedRegionTable.h"
#include "Misc/AutomationTest.h"

static const TCHAR* const AcMusicNamedRegionFixture = TEXT(R"json({
  "schema": "mattekar.music.named-regions.v1",
  "source": {},
  "regions": {"aerlinthe": ["B3EA", "B3EB"], "obsidianplains": ["2F2F"]}
})json");

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicNamedRegionTableTest,
	"Mattekar.Audio.Music.NamedRegionTableMapsLandblocks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicNamedRegionTableTest::RunTest(const FString&)
{
	FAcMusicNamedRegionTable Table;
	FString Error;
	if (!TestTrue(TEXT("The fixture loads"), Table.LoadFromString(AcMusicNamedRegionFixture, Error)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("A listed landblock has its region"), Table.Find(0xB3EB), EAcMusicNamedRegion::Aerlinthe);
	TestEqual(TEXT("An unlisted one has none"), Table.Find(0xA9B4), EAcMusicNamedRegion::None);

	TestEqual(TEXT("Outdoors on a listed landblock the region resolves"),
		ResolveAcMusicNamedRegion(Table, true, true, 0x2F2F), EAcMusicNamedRegion::ObsidianPlains);
	TestEqual(TEXT("Outside the table there is none"),
		ResolveAcMusicNamedRegion(Table, true, true, 0xA9B4), EAcMusicNamedRegion::None);
	TestEqual(TEXT("An interior has none"),
		ResolveAcMusicNamedRegion(Table, false, true, 0x2F2F), EAcMusicNamedRegion::None);
	TestEqual(TEXT("Without a landblock there is none"),
		ResolveAcMusicNamedRegion(Table, true, false, 0x2F2F), EAcMusicNamedRegion::None);

	for (const TCHAR* Broken : {
		TEXT(R"({"schema": "mattekar.music.named-regions.v1", "regions": {"atlantis": ["B3EA"]}})"),
		TEXT(R"({"schema": "mattekar.music.named-regions.v1", "regions": {"none": ["B3EA"]}})"),
		TEXT(R"({"schema": "mattekar.music.named-regions.v1", "regions": {"aerlinthe": ["B3G0"]}})"),
		TEXT(R"({"schema": "mattekar.music.named-regions.v1", "regions": {"aerlinthe": ["B3EA0"]}})"),
		TEXT(R"({"schema": "mattekar.music.named-regions.v1", "regions": {"aerlinthe": ["B3EA"], "darkisle": ["B3EA"]}})"),
		TEXT(R"({"schema": "mattekar.music.interior-classes.v1", "regions": {}})")})
	{
		FAcMusicNamedRegionTable Rejected;
		TestFalse(FString::Printf(TEXT("Rejects %s"), Broken), Rejected.LoadFromString(Broken, Error));
		TestEqual(TEXT("A rejected table lists nothing"), Rejected.Find(0xB3EA), EAcMusicNamedRegion::None);
	}

	EAcMusicNamedRegion Parsed = EAcMusicNamedRegion::None;
	TestTrue(TEXT("Audition names parse"), ParseAcMusicNamedRegionName(TEXT("halaetanisles"), Parsed));
	TestEqual(TEXT("to their region"), Parsed, EAcMusicNamedRegion::HalaetanIsles);
	TestTrue(TEXT("Northern Direlands audition name parses"), ParseAcMusicNamedRegionName(TEXT("northerndirelands"), Parsed));
	TestEqual(TEXT("to Northern Direlands"), Parsed, EAcMusicNamedRegion::NorthernDirelands);

	FAcMusicNamedRegionTable Shipped;
	if (TestTrue(TEXT("The shipped table loads"), Shipped.LoadShipped(Error)))
	{
		// Landblock 2F2F holds the Obsidian Plains' point (64.1S 63.8W); 2581 is Fort Tethana; A9B4 is Holtburg.
		TestEqual(TEXT("The shipped table knows the Obsidian Plains"), Shipped.Find(0x2F2F), EAcMusicNamedRegion::ObsidianPlains);
		TestEqual(TEXT("The shipped table knows the Northern Direlands canyon"), Shipped.Find(0x2581), EAcMusicNamedRegion::NorthernDirelands);
		TestEqual(TEXT("and leaves Holtburg to the terrain"), Shipped.Find(0xA9B4), EAcMusicNamedRegion::None);
	}
	else
	{
		AddError(Error);
	}
	return true;
}

#endif
