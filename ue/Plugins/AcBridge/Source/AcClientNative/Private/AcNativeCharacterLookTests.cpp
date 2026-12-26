#include "AcNativeCharacterLook.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeAppearance.h"
#include "AcTestScratch.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "../../AcClientCoreTests/DatTestFile.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterLookComposeTest,
	"Mattekar.NativeCore.CharacterLook.Compose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCharacterLookComposeTest::RunTest(const FString& Parameters)
{
	using namespace AcCoreTest;
	constexpr uint32 BodySetup = 0x02000001;
	constexpr uint32 SwordSetup = 0x02000002;
	constexpr uint32 One = 0x3F800000;
	constexpr uint32 Two = 0x40000000;
	std::map<uint32, std::vector<uint8>> Records;
	// Two parts; holding location 1 is on part 1, two metres along X.
	AppendWords(Records[BodySetup], {BodySetup, 0, 2, 0x01000001, 0x01000002, 1, 1, 1, Two, 0, 0, One, 0, 0, 0});
	Records[BodySetup].resize(Records[BodySetup].size() + 22 * sizeof(uint32)); // Empty sections and defaults.
	// A frame for placement 3 alone.
	AppendWords(Records[SwordSetup], {SwordSetup, 0, 1, 0x01000003, 0, 0, 1, 3, 0, 0, 0, One, 0, 0, 0, 0});
	Records[SwordSetup].resize(Records[SwordSetup].size() + 20 * sizeof(uint32));
	const FString DatDirectory = FPaths::Combine(AcTestScratch::Dir(),
		FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8));
	IFileManager::Get().MakeDirectory(*DatDirectory, true);
	TestTrue(TEXT("authored DAT fixture"), WriteMovementDat(
		std::filesystem::path(*FPaths::Combine(DatDirectory, TEXT("client_portal.dat"))), Records));

	FAcNativeCharacterLook Look;
	Look.CharacterId = 100;
	Look.Body.SetupId = BodySetup;
	Look.Body.Scale = 1.5f;
	Look.Body.PartChanges.Add({1, 0x01000009});
	FAcNativeHeldLook Sword;
	Sword.Object.SetupId = SwordSetup;
	Sword.Object.WeenieClassId = 7;
	Sword.LocationId = 1;
	Sword.PlacementId = 3;
	FAcNativeHeldLook UnknownModel = Sword;
	UnknownModel.Object.SetupId = 0x020000FF;
	FAcNativeHeldLook UnknownLocation = Sword;
	UnknownLocation.LocationId = 9;
	FAcNativeHeldLook Unposed = Sword;
	Unposed.PlacementId = 6;
	Look.Held = {UnknownModel, Sword, UnknownLocation, Unposed};
	{
		FAcNativeAppearance Appearance;
		FAcNativeCharacterAppearance Out;
		TestTrue(TEXT("a look composes"), Appearance.ComposeCharacterLook(Look, DatDirectory, Out));
		TestEqual(TEXT("the body's model"), Out.Body.SetupId, BodySetup);
		TestEqual(TEXT("the body's size"), Out.Scale, 1.5f);
		TestTrue(TEXT("the worn part"), Out.Body.PartSwaps.Num() == 1 && Out.Body.PartSwaps[0].part_index == 1 &&
			Out.Body.PartSwaps[0].gfx_did == 0x01000009);
		if (TestEqual(TEXT("only the items these DATs can hang on the body"), Out.Held.Num(), 2))
		{
			TestEqual(TEXT("the item's model"), Out.Held[0].Appearance.SetupId, SwordSetup);
			TestEqual(TEXT("the item's weenie"), Out.Held[0].Appearance.WeenieClassId, 7u);
			TestEqual(TEXT("its placement"), Out.Held[0].PlacementId, 3u);
			TestEqual(TEXT("a model without a frame for its placement takes the first"), Out.Held[1].PlacementId, 0u);
			TestEqual(TEXT("the part it rides"), Out.Held[0].ParentPart, 1u);
			TestEqual(TEXT("its place on the part"), Out.Held[0].PartRelative.Origin.X, 2.0f);
		}
		Look.Body.SetupId = 0x020000FE;
		TestFalse(TEXT("a body these DATs lack is no figure"), Appearance.ComposeCharacterLook(Look, DatDirectory, Out));
		TestTrue(TEXT("and leaves nothing to draw"), Out.Body.SetupId == 0u && Out.Held.IsEmpty());
	}
	IFileManager::Get().DeleteDirectory(*DatDirectory, false, true);
	return true;
}

#endif
