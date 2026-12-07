#include "AcCreaturePilotFaces.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreaturePilotFacesTest,
	"AcBridge.CreaturePilot.Faces", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCreaturePilotFacesTest::RunTest(const FString& Parameters)
{
	// The Virindi's face plate: 0x05000F6C unless clothing swaps it; two masks have tiles, the third keeps the
	// authored face.
	const FString Valid = TEXT("{\"format\": \"mattekar-authored-creature-faces-1\", \"surface\": \"0x05000F6C\", ")
		TEXT("\"rect\": [0.5, 0, 0.75, 0.25], \"tiles\": [\"0x05000F6C\", \"0x05000f69\"]}");
	FAcCreaturePilotFaces Faces;
	FString Error;
	TestTrue(TEXT("a well-formed faces.json reads"), AcReadCreaturePilotFaces(Valid, Faces, Error));
	TestEqual(TEXT("the surface texture"), Faces.Surface, 0x05000F6Cu);
	TestTrue(TEXT("the rect, in the authored UVs"), Faces.Rect.Equals(FVector4f(0.5f, 0.0f, 0.75f, 0.25f)));
	TestEqual(TEXT("the default face is the first tile"), Faces.FindTile(0x05000F6Cu), 0);
	TestEqual(TEXT("a swapped face finds its tile, whatever the hex case"), Faces.FindTile(0x05000F69u), 1);
	TestEqual(TEXT("a texture with no tile keeps the authored face"), Faces.FindTile(0x05000F6Bu), static_cast<int32>(INDEX_NONE));
	TestEqual(TEXT("faces-1: every setup draws the surface"), Faces.SurfaceFor(0x02001A8Bu), 0x05000F6Cu);

	// faces-2: the Dreamslayer's setup draws the Apostate texture on its own plate, with no clothing swapping it.
	const FString Setups = TEXT("{\"format\": \"mattekar-authored-creature-faces-2\", \"surface\": \"0x05000F6C\", ")
		TEXT("\"rect\": [0.5, 0, 0.75, 0.25], \"tiles\": [\"0x05000F6C\", \"0x05002F8A\"], ")
		TEXT("\"setup_surfaces\": {\"0x02001A8B\": \"0x05002F8A\"}}");
	FAcCreaturePilotFaces Dreamslayer;
	TestTrue(TEXT("faces-2 reads its setup surfaces"), AcReadCreaturePilotFaces(Setups, Dreamslayer, Error));
	TestEqual(TEXT("a listed setup draws its own surface"), Dreamslayer.SurfaceFor(0x02001A8Bu), 0x05002F8Au);
	TestEqual(TEXT("another setup draws the surface"), Dreamslayer.SurfaceFor(0x02000041u), 0x05000F6Cu);

	const TCHAR* const Broken[] = {
		TEXT("{\"format\": \"mattekar-authored-creature-faces-1\", \"surface\": \"0x05000F6C\", \"rect\": [0.5, 0, 0.75, 0.25], \"tiles\": [\"0x05000F6C\"], \"note\": 1}"),
		TEXT("{\"format\": \"mattekar-authored-creature-faces-1\", \"surface\": \"0x01000D9E\", \"rect\": [0.5, 0, 0.75, 0.25], \"tiles\": [\"0x05000F6C\"]}"),
		TEXT("{\"format\": \"mattekar-authored-creature-faces-1\", \"surface\": \"0x05000F6C\", \"rect\": [0.5, 0, 0.5, 0.25], \"tiles\": [\"0x05000F6C\"]}"),
		TEXT("{\"format\": \"mattekar-authored-creature-faces-1\", \"surface\": \"0x05000F6C\", \"rect\": [0.5, 0, 0.75, 1.5], \"tiles\": [\"0x05000F6C\"]}"),
		TEXT("{\"format\": \"mattekar-authored-creature-faces-1\", \"surface\": \"0x05000F6C\", \"rect\": [0.5, 0, 0.75, 0.25], \"tiles\": []}"),
		TEXT("{\"format\": \"mattekar-authored-creature-faces-1\", \"surface\": \"0x05000F6C\", \"rect\": [0.5, 0, 0.75, 0.25], \"tiles\": [\"0x05000F6C\", \"0x05000f6c\"]}"),
		// faces-1 carries no setup surfaces; faces-2's map setups to surface textures.
		TEXT("{\"format\": \"mattekar-authored-creature-faces-1\", \"surface\": \"0x05000F6C\", \"rect\": [0.5, 0, 0.75, 0.25], \"tiles\": [\"0x05000F6C\"], \"setup_surfaces\": {}}"),
		TEXT("{\"format\": \"mattekar-authored-creature-faces-2\", \"surface\": \"0x05000F6C\", \"rect\": [0.5, 0, 0.75, 0.25], \"tiles\": [\"0x05000F6C\"], \"setup_surfaces\": {\"0x01004493\": \"0x05002F8A\"}}"),
		TEXT("{\"format\": \"mattekar-authored-creature-faces-2\", \"surface\": \"0x05000F6C\", \"rect\": [0.5, 0, 0.75, 0.25], \"tiles\": [\"0x05000F6C\"], \"setup_surfaces\": {\"0x02001A8B\": \"0x08001639\"}}"),
		TEXT("{\"format\": \"mattekar-authored-creature-faces-2\", \"surface\": \"0x05000F6C\", \"rect\": [0.5, 0, 0.75, 0.25], \"tiles\": [\"0x05000F6C\"], \"setup_surfaces\": [\"0x02001A8B\"]}"),
	};
	for (const TCHAR* Json : Broken)
	{
		FAcCreaturePilotFaces Ignored;
		FString BrokenError;
		TestFalse(FString::Printf(TEXT("refused: %s"), Json), AcReadCreaturePilotFaces(Json, Ignored, BrokenError));
	}
	return true;
}
#endif
