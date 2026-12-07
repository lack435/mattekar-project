#include "AcInteriorLightMoods.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInteriorLightMoodsTest,
	"Mattekar.Lighting.PrefabLightSlots.Moods",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInteriorLightMoodsTest::RunTest(const FString&)
{
	// An abandoned town is gloomy as a whole; hand building entries refine it, a generated one cannot.
	const FString Json = TEXT(R"({"schema": "mattekar.interior-light-moods.v1", "entries": [
		{"landblock": "0xAFC6", "mood": "gloomy", "source": "hand"},
		{"cell": "0xAFC60120", "mood": "lived", "source": "hand"},
		{"cell": "0xAFC60130", "mood": "lived", "source": "generated"},
		{"cell": "0xAFC60140", "mood": "lived", "source": "hand"},
		{"cell": "0xAFC60140", "mood": "gloomy", "source": "generated"},
		{"cell": "0xAFC60151", "mood": "lived", "source": "hand"},
		{"cell": "0xAFC60150", "mood": "gloomy", "source": "hand"},
		{"cell": "0xA9B40155", "mood": "gloomy", "source": "generated"}
	]})");
	FAcInteriorLightMoods Moods;
	FString Error;
	if (!TestTrue(FString::Printf(TEXT("loads (%s)"), *Error), Moods.LoadFromString(Json, Error))) { return false; }
	auto MoodOf = [&Moods](uint32 Landblock, TSet<uint32> Cells)
	{
		return Moods.Resolve(Landblock, [&Cells](uint32 Cell) { return Cells.Contains(Cell); });
	};
	TestEqual(TEXT("a building in the town takes the town's mood"),
		MoodOf(0xAFC6, {0xAFC60100, 0xAFC60101}), EAcInteriorLightMood::Gloomy);
	TestEqual(TEXT("a hand building entry beats the town's"),
		MoodOf(0xAFC6, {0xAFC60120, 0xAFC60121}), EAcInteriorLightMood::Lived);
	TestEqual(TEXT("a hand town entry beats a generated building entry"),
		MoodOf(0xAFC6, {0xAFC60130}), EAcInteriorLightMood::Gloomy);
	TestEqual(TEXT("a hand building entry beats a generated one"),
		MoodOf(0xAFC6, {0xAFC60140}), EAcInteriorLightMood::Lived);
	TestEqual(TEXT("two hand entries for one building: the lowest cell decides, not the file order"),
		MoodOf(0xAFC6, {0xAFC60150, 0xAFC60151}), EAcInteriorLightMood::Gloomy);
	TestEqual(TEXT("a generated building entry stands alone"),
		MoodOf(0xA9B4, {0xA9B40155}), EAcInteriorLightMood::Gloomy);
	TestEqual(TEXT("a building nothing names is lived in"),
		MoodOf(0xA9B4, {0xA9B40160}), EAcInteriorLightMood::Lived);

	for (const TCHAR* Bad : {
		TEXT(R"({"schema": "mattekar.interior-light-moods.v1", "entries": [{"landblock": "0xAFC6", "mood": "dim"}]})"),
		TEXT(R"({"schema": "mattekar.interior-light-moods.v1", "entries": [{"cell": "0xAFC60020", "mood": "gloomy"}]})"),
		TEXT(R"({"schema": "mattekar.interior-light-moods.v1", "entries": [{"landblock": "0xAFC6", "cell": "0xAFC60120", "mood": "gloomy"}]})"),
		TEXT(R"({"schema": "mattekar.interior-light-moods.v1", "entries": [{"landblock": "AFC6", "mood": "gloomy"}]})"),
		TEXT(R"({"schema": "mattekar.interior-light-moods.v1", "entries": [{"landblock": "0xAFC6", "mood": "gloomy"}, {"landblock": "0xAFC6", "mood": "lived"}]})")})
	{
		TestFalse(FString::Printf(TEXT("rejects %s"), Bad), Moods.LoadFromString(Bad, Error));
		TestEqual(TEXT("and keeps nothing"), Moods.Num(), 0);
	}

	FString Shipped;
	TestTrue(TEXT("the shipped moods read"), FFileHelper::LoadFileToString(Shipped, *FAcInteriorLightMoods::ShippedPath()));
	TestTrue(FString::Printf(TEXT("the shipped moods load (%s)"), *Error), Moods.LoadFromString(Shipped, Error));
	return true;
}
#endif
