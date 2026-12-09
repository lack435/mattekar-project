#include "AcCreatureAppearance.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCharacterPresentationDomain.h"
#include "AcCreaturePilotRegistration.h"
#include "AcNativeOriginalViewFrame.h"
#include "ac_bridge_protocol.h"
#include "Algo/Reverse.h"
#include "GameFramework/Actor.h"
#include "UObject/Package.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"

namespace AcCreatureAppearanceTestPrivate
{
	// The same fixture and digest are pinned by tools/harness/test_creature_appearance.py.
	const TCHAR* FixtureDigest = TEXT("ff9efefa58696d84153af29cf39a1f442a2a0656");
	const uint32 Colors[2] = {0xFF102030u,0xFF405060u};

	FAcCreatureAppearanceInput Fixture(bool bReversed)
	{
		FAcCreatureAppearanceInput Input;
		Input.Textures = {{0x050018E9u,0x050018EAu},{0x050018E5u,0x050018E6u},{0x050018E5u,0x050018E6u}};
		Input.PartSwaps = {{7u,0x01001234u}};
		Input.Palettes = {{1u,0x04000F70u,TArrayView<const uint32>(Colors,2)},{0u,0x04000F70u,TArrayView<const uint32>(Colors,2)}};
		if (bReversed)
		{
			Algo::Reverse(Input.Textures);
			Algo::Reverse(Input.Palettes);
		}
		return Input;
	}

	struct FSyntheticFrame
	{
		AcBridgeFrame* Frame = static_cast<AcBridgeFrame*>(FMemory::MallocZeroed(sizeof(AcBridgeFrame)));
		~FSyntheticFrame() { FMemory::Free(Frame); }
		void Override(uint32 Object, uint32 Old, uint32 New)
		{ Frame->overrides[Frame->header.override_count++] = {Object,Old,New}; }
		void Shift(uint32 Object, uint32 Part, uint32 Palette)
		{ Frame->pal_shifts[Frame->header.pal_shift_count++] = {Object,Part,Palette}; }
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCreatureAppearanceTest,
	"AcBridge.CreaturePilot.CorpseAppearance", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCreatureAppearanceTest::RunTest(const FString& Parameters)
{
	using namespace AcCreatureAppearanceTestPrivate;
	const FSHAHash Digest = AcHashCreatureAppearance(Fixture(false));
	TestTrue(TEXT("digest matches the Python mirror"),Digest.ToString().Equals(FixtureDigest,ESearchCase::IgnoreCase));
	TestTrue(TEXT("channel order is irrelevant"),AcHashCreatureAppearance(Fixture(true)) == Digest);
	FAcCreatureAppearanceInput Fewer = Fixture(false);
	Fewer.Textures.Pop();
	TestFalse(TEXT("duplicate overrides are significant"),AcHashCreatureAppearance(MoveTemp(Fewer)) == Digest);

	// The frame gather must describe exactly the object's own channels.
	FSyntheticFrame Frame;
	Frame.Frame->header.palette_count = 1;
	Frame.Frame->palettes[0].base_did = 0x04000F70u;
	Frame.Frame->palettes[0].num_colors = 2;
	FMemory::Memcpy(Frame.Frame->palettes[0].colors,Colors,sizeof(Colors));
	Frame.Override(5,0x050018E5u,0x050018E6u);
	Frame.Override(6,0x05000001u,0x05000002u);
	Frame.Override(5,0x050018E9u,0x050018EAu);
	Frame.Override(5,0x050018E5u,0x050018E6u);
	Frame.Frame->part_swaps[0] = {5,7,0x01001234u,0,0,0};
	Frame.Frame->part_swaps[1] = {6,1,0x01000001u,0,0,0};
	Frame.Frame->header.part_swap_count = 2;
	Frame.Shift(6,0,0);
	Frame.Shift(5,1,0);
	Frame.Shift(5,0,0);
	FAcCreatureAppearanceInput Gathered;
	TestTrue(TEXT("complete frame gathers"),AcGatherCreatureAppearance(*Frame.Frame,5,Gathered));
	TestTrue(TEXT("gathered channels hash like the fixture"),AcHashCreatureAppearance(MoveTemp(Gathered)) == Digest);

	// Native's flat projection collapses an edit shared by two parts. The paired
	// native appearance still has both occurrences that the registration hashes.
	--Frame.Frame->header.override_count;
	FAcNativeOriginalViewFrame NativeFrame;
	NativeFrame.Appearance.Add(5).Textures = {
		{1, 0x050018E5u, 0x050018E6u},
		{2, 0x050018E9u, 0x050018EAu},
		{3, 0x050018E5u, 0x050018E6u},
		{4, 0x050018E9u, 0x050018E9u},
	};
	TestTrue(TEXT("native frame gathers with paired part changes"),AcGatherCreatureAppearance(*Frame.Frame,5,Gathered,&NativeFrame));
	TestTrue(TEXT("native hashes repeated edits and ignores identity pairs like retail capture"),
		AcHashCreatureAppearance(MoveTemp(Gathered)) == Digest);

	Frame.Frame->header.flags = AC_FRAME_OVERRIDES_TRUNCATED;
	TestFalse(TEXT("retail waits for a complete flat override channel"),AcGatherCreatureAppearance(*Frame.Frame,5,Gathered));
	TestTrue(TEXT("native part edits are complete during flat override overflow"),
		AcGatherCreatureAppearance(*Frame.Frame,5,Gathered,&NativeFrame));
	TestTrue(TEXT("flat override overflow preserves the native digest"),AcHashCreatureAppearance(MoveTemp(Gathered)) == Digest);

	Frame.Frame->header.flags = 0;
	TestTrue(TEXT("object without channels still gathers"),AcGatherCreatureAppearance(*Frame.Frame,9,Gathered));
	TestFalse(TEXT("another object's channels are not attributed"),AcHashCreatureAppearance(MoveTemp(Gathered)) == Digest);
	for (const uint32 Flag : {uint32(AC_FRAME_PART_SWAPS_TRUNCATED),uint32(AC_FRAME_PALETTES_TRUNCATED)})
	{
		Frame.Frame->header.flags = Flag;
		TestFalse(TEXT("truncated channel cannot describe an object"),AcGatherCreatureAppearance(*Frame.Frame,5,Gathered));
		TestFalse(TEXT("native also requires complete part swaps and palettes"),
			AcGatherCreatureAppearance(*Frame.Frame,5,Gathered,&NativeFrame));
	}
	Frame.Frame->header.flags = 0;
	Frame.Frame->header.palette_count = 0;
	TestFalse(TEXT("unpublished palette cannot describe an object"),AcGatherCreatureAppearance(*Frame.Frame,5,Gathered));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCorpseAppearanceCacheTest,
	"AcBridge.CreaturePilot.CorpseAppearanceCache", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCorpseAppearanceCacheTest::RunTest(const FString& Parameters)
{
	using namespace AcCreatureAppearanceTestPrivate;
	UAcCharacterPresentationDomain* Domain = NewObject<UAcCharacterPresentationDomain>();
	AActor* Owner = NewObject<AActor>(GetTransientPackage());
	Domain->CreatureReplacements.Add(AcCreaturePilotRegistrationKey(0x020007DDu,1631),Owner);
	FSyntheticFrame Frame;
	Frame.Frame->header.palette_count = 1;
	Frame.Frame->palettes[0].base_did = 0x04000F70u;
	Frame.Frame->palettes[0].num_colors = 2;
	FMemory::Memcpy(Frame.Frame->palettes[0].colors,Colors,sizeof(Colors));
	Frame.Override(5,0x050018E9u,0x050018EAu);
	Frame.Shift(5,0,0);
	FAcCoherentPresentationFrameV1 Presentation;
	FAcAnimatedObjectPresentationFrameV1 Corpse;
	Corpse.Object.object_id = 5; Corpse.Object.setup_id = 0x020007DDu; Corpse.Object.cell_id = 1;
	Corpse.Object.weenie_class_id = AcCorpseWeenieClassId; Corpse.ObjectEpoch = 1;
	Presentation.Objects.Add(Corpse);
	Domain->RefreshCorpseAppearances(*Frame.Frame,Presentation);
	const FSHAHash* Complete = Domain->FindCorpseAppearance(5);
	if (!TestNotNull(TEXT("complete frame publishes the corpse appearance"),Complete)) { return false; }
	const FSHAHash Expected = *Complete;
	Frame.Frame->header.flags = AC_FRAME_PALETTES_TRUNCATED;
	Domain->RefreshCorpseAppearances(*Frame.Frame,Presentation);
	TestTrue(TEXT("truncated frame keeps the same lifetime's identity"),
		Domain->FindCorpseAppearance(5) && *Domain->FindCorpseAppearance(5) == Expected);
	Presentation.Objects[0].ObjectEpoch = 2;
	Domain->RefreshCorpseAppearances(*Frame.Frame,Presentation);
	TestNull(TEXT("a new lifetime never inherits a digest from a truncated frame"),Domain->FindCorpseAppearance(5));
	Frame.Frame->header.flags = 0;
	Domain->RefreshCorpseAppearances(*Frame.Frame,Presentation);
	TestTrue(TEXT("the new lifetime is described once complete"),
		Domain->FindCorpseAppearance(5) && *Domain->FindCorpseAppearance(5) == Expected);
	Presentation.Objects[0].Object.weenie_class_id = 1631;
	Domain->RefreshCorpseAppearances(*Frame.Frame,Presentation);
	TestNull(TEXT("only corpses are published"),Domain->FindCorpseAppearance(5));
	return true;
}

// #6057: a corpse wears its creature's part swaps, so it is dressed (and gated) as the creature is.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCorpseCreatureBodyTest,
	"AcBridge.CreaturePilot.CorpseIsCreatureBody", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcCorpseCreatureBodyTest::RunTest(const FString& Parameters)
{
	TestTrue(TEXT("a creature is a creature body"),AcIsCreatureBody(true,1631));
	TestTrue(TEXT("a corpse, never itself a creature, is one too"),AcIsCreatureBody(false,AcCorpseWeenieClassId));
	TestFalse(TEXT("another animated object (a door) is not"),AcIsCreatureBody(false,412));
	TestFalse(TEXT("an object with no weenie class is not"),AcIsCreatureBody(false,0));
	return true;
}
#endif
