#if WITH_DEV_AUTOMATION_TESTS
#include "AcAssetLibrary.h"
#include "AcMusicShore.h"
#include "AcPresentationFrame.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMusicShoreTest,
	"Mattekar.Audio.Music.CoastIsSandBesideWater",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMusicShoreTest::RunTest(const FString&)
{
	using EFooting = EAcTerrainFootingV1;
	constexpr float NoWater = MAX_flt;
	TestFalse(TEXT("Sand with no water stays the desert"), IsAcMusicCoast(EFooting::YellowSand, NoWater, false));
	TestTrue(TEXT("Sand with water close by is the coast"), IsAcMusicCoast(EFooting::YellowSand, 24.0f, false));
	TestTrue(TEXT("Grey sand at the edge of the near ring is too"), IsAcMusicCoast(EFooting::GreySand, 48.0f, false));
	TestFalse(TEXT("Water only on the far ring does not start the coast"), IsAcMusicCoast(EFooting::YellowSand, 72.0f, false));
	TestTrue(TEXT("Standing in the shallows is the coast"), IsAcMusicCoast(EFooting::Water, 24.0f, false));
	TestFalse(TEXT("Grass beside water is not the coast"), IsAcMusicCoast(EFooting::Grass, 24.0f, false));
	TestFalse(TEXT("A forest shore keeps its own score"), IsAcMusicCoast(EFooting::Forest, 24.0f, false));
	TestFalse(TEXT("A marsh shore keeps its own score"), IsAcMusicCoast(EFooting::Marsh, 24.0f, false));
	TestFalse(TEXT("A snowy shore keeps its own score"), IsAcMusicCoast(EFooting::Snow, 24.0f, false));
	TestFalse(TEXT("A rocky shore keeps its own score"), IsAcMusicCoast(EFooting::Rock, 24.0f, false));
	// Walking the tideline: the water drifts out to the far ring and back.
	TestTrue(TEXT("Once on the coast, water on the far ring holds it"), IsAcMusicCoast(EFooting::YellowSand, 72.0f, true));
	TestFalse(TEXT("Grass ends it"), IsAcMusicCoast(EFooting::Grass, 24.0f, true));
	TestFalse(TEXT("Volcanic ground does not inherit it"), IsAcMusicCoast(EFooting::Volcanic, 24.0f, true));
	TestFalse(TEXT("Volcanic ground beside water is not the coast"), IsAcMusicCoast(EFooting::Volcanic, 24.0f, false));
	TestFalse(TEXT("Past the far ring the coast ends"), IsAcMusicCoast(EFooting::YellowSand, NoWater, true));
	TestFalse(TEXT("Walking into the forest ends it"), IsAcMusicCoast(EFooting::Forest, 24.0f, true));

	// The hold lasts only within the epoch the coast was found in.
	const FPresentationSourceEpochV1 Epoch{1, 4, 9};
	TestTrue(TEXT("The same epoch holds the coast"), IsAcMusicCoastHeld(EAcMusicBiome::Coast, Epoch, Epoch));
	TestFalse(TEXT("Only a coast holds"), IsAcMusicCoastHeld(EAcMusicBiome::Desert, Epoch, Epoch));
	TestFalse(TEXT("A teleport drops the hold"),
		IsAcMusicCoastHeld(EAcMusicBiome::Coast, Epoch, FPresentationSourceEpochV1{1, 5, 10}));
	TestFalse(TEXT("A new bridge epoch drops it"),
		IsAcMusicCoastHeld(EAcMusicBiome::Coast, Epoch, FPresentationSourceEpochV1{2, 1, 0}));
	TestFalse(TEXT("A cleared epoch (a new character) drops it"),
		IsAcMusicCoastHeld(EAcMusicBiome::Coast, FPresentationSourceEpochV1{}, FPresentationSourceEpochV1{}));
	// Teleporting from a beach onto sand with water only on the far ring does not start the coast.
	TestFalse(TEXT("After a teleport the far ring does not start the coast"), IsAcMusicCoast(EFooting::YellowSand, 72.0f,
		IsAcMusicCoastHeld(EAcMusicBiome::Coast, Epoch, FPresentationSourceEpochV1{1, 5, 10})));
	return true;
}

#endif
