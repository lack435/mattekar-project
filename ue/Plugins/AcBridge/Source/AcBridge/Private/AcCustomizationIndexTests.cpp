#include "AcCharacterPresentationDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCharacterTextureRemaps.h"
#include "AcNativePaletteStamps.h"
#include "AcObjectMirror.h"
#include "AcRestoredOutfits.h"
#include "Engine/GameInstance.h"
#include "Engine/SkeletalMesh.h"
#include "MattekarRenditionSubsystem.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "ac_bridge_protocol.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCustomizationIndexTest, "Mattekar.Rendering.Presentation.CustomizationIndex",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCustomizationIndexTest::RunTest(const FString&)
{
	TStrongObjectPtr<UAcCharacterPresentationDomain> Domain(NewObject<UAcCharacterPresentationDomain>());
	TUniquePtr<AcBridgeFrame> Frame(new AcBridgeFrame());
	FMemory::Memzero(*Frame);
	Frame->header.object_count = 1;
	Frame->objects[0].object_id = 7;
	Frame->objects[0].setup_id = 0x02000001;
	Frame->header.part_swap_count = 1;
	Frame->part_swaps[0].object_id = 7;
	Frame->part_swaps[0].part_index = 2;
	Frame->part_swaps[0].gfx_did = 0x01000010;
	Frame->header.override_count = 1;
	Frame->overrides[0] = {7, 0x05000001, 0x05000002};
	Frame->header.palette_count = 1;
	Frame->palettes[0].num_colors = 2;
	Frame->header.pal_shift_count = 1;
	Frame->pal_shifts[0] = {7, 2, 0};

	// Each step is a new frame, as the client publishes one; true when the index was built again.
	uint32 Epoch = 1;
	const auto Rebuilt = [&Domain, &Frame, &Epoch]()
	{
		const uint32 Before = Domain->CustomizationRows.Revision;
		++Frame->header.frame_index;
		Domain->RefreshFrameCustomizationIndex(*Frame, Epoch);
		return Domain->CustomizationRows.Revision != Before;
	};
	const auto& Index = Domain->CustomizationIndex;
	TestTrue(TEXT("The first frame builds the index"), Rebuilt());
	TestEqual(TEXT("Swapped part"), Index.PartGfxByObject.FindChecked(7).Parts[2], 0x01000010u);
	TestEqual(TEXT("Shift rows"), Index.PalShiftsByObject.FindChecked(7).Num(), 1);
	TestFalse(TEXT("A frame that repeats its rows keeps it"), Rebuilt());

	const uint32 Hash = Index.PalHashes[0];
	Frame->palettes[0].colors[1] = 0xFF112233;
	TestFalse(TEXT("New palette colours move no row"), Rebuilt());
	TestNotEqual(TEXT("They are still read"), Index.PalHashes[0], Hash);

	{
		// The native client numbers its palettes: the same number is the same palette, and any other is read.
		const auto HashOf = [&Domain, &Frame, &Epoch, &Index](uint64 Stamp)
		{
			FAcNativePaletteStamps Stamps;
			Stamps.Slots[0] = Stamp;
			++Frame->header.frame_index;
			Domain->RefreshFrameCustomizationIndex(*Frame, Epoch, &Stamps);
			return Index.PalHashes[0];
		};
		const uint32 First = HashOf(5);
		Frame->palettes[0].colors[1] = 0xFF445566;
		TestEqual(TEXT("A palette already read is not read again"), HashOf(5), First);
		const uint32 Second = HashOf(6);
		TestNotEqual(TEXT("A new one is"), Second, First);
		TestEqual(TEXT("Its colours are kept"), (*Domain->RetainedPalettes[0].Colors)[1], 0xFF445566u);
		Frame->palettes[0].colors[1] = 0xFF778899;
		const uint32 Third = HashOf(0);
		TestNotEqual(TEXT("One without a number always is"), Third, Second);
		Frame->palettes[0].colors[1] = 0xFF445566;
		TestEqual(TEXT("And ends what the slot was known to hold"), HashOf(6), Second);
	}

	Frame->overrides[0].new_tex = 0x05000003;
	TestTrue(TEXT("A new texture"), Rebuilt());
	TestEqual(TEXT("It is indexed"), Index.RetargetByObject.FindChecked(7).FindChecked(0x05000001), 0x05000003u);
	Frame->part_swaps[0].gfx_did = 0x01000011;
	TestTrue(TEXT("A new part"), Rebuilt());
	TestEqual(TEXT("It is indexed"), Index.PartGfxByObject.FindChecked(7).Parts[2], 0x01000011u);
	Frame->objects[0].setup_id = 0x02000002;
	TestTrue(TEXT("A new Setup under the same swaps"), Rebuilt());
	TestEqual(TEXT("The parts belong to it"), Index.PartGfxByObject.FindChecked(7).SetupId, 0x02000002u);

	Frame->header.flags |= AC_FRAME_PART_SWAPS_TRUNCATED;
	TestTrue(TEXT("Swaps that no longer fit the frame"), Rebuilt());
	TestFalse(TEXT("No rows to compose from"), Index.PartSwapsByObject.Contains(7));
	TestTrue(TEXT("The last known parts stay"), Index.PartGfxByObject.Contains(7));
	Frame->header.flags = 0;
	Frame->header.part_swap_count = 0;
	TestTrue(TEXT("Undressed"), Rebuilt());
	TestFalse(TEXT("No parts are left"), Index.PartGfxByObject.Contains(7));
	++Epoch;
	TestTrue(TEXT("Another session never keeps the last one's index"), Rebuilt());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcKeptOutfitTest, "Mattekar.Rendering.Presentation.KeptOutfit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcKeptOutfitTest::RunTest(const FString&)
{
	// Two townspeople of one Setup in one outfit. No rig is composed here, so a character whose outfit is looked for again
	// answers its Classic rig: that is how the test sees the kept outfit let go.
	constexpr uint32 Setup = 0x02000001;
	constexpr uint32 First = 7;
	constexpr uint32 Second = 8;
	TStrongObjectPtr<UGameInstance> GameInstance(NewObject<UGameInstance>(GetTransientPackage()));
	TStrongObjectPtr<UAcCharacterPresentationDomain> Domain(NewObject<UAcCharacterPresentationDomain>());
	TStrongObjectPtr<USkeletalMesh> Rig(NewObject<USkeletalMesh>());
	TStrongObjectPtr<USkeletalMesh> Outfit(NewObject<USkeletalMesh>());
	Domain->RenditionSubsystem = NewObject<UMattekarRenditionSubsystem>(GameInstance.Get());
	Domain->bCreatureRenditionCommitted = true;
	Domain->CommittedCharactersRequest = static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered);
	UAcCharacterPresentationDomain::FRestoredResolution& Resolution = Domain->RestoredResolutions.Add(Setup);
	Resolution.PlanEpoch = Domain->RuntimePlanEpoch;
	Resolution.Request = Domain->CommittedCharactersRequest;
	Resolution.bRestored = true;
	Domain->EnsureRestoredOutfits();
	Domain->RestoredOutfits->Joints.Add(Setup);

	TUniquePtr<AcBridgeFrame> Frame(new AcBridgeFrame());
	FMemory::Memzero(*Frame);
	Frame->header.object_count = 2;
	Frame->header.part_swap_count = 2;
	Frame->header.override_count = 2;
	for (uint32 Index = 0; Index < 2; ++Index)
	{
		Frame->objects[Index].object_id = First + Index;
		Frame->objects[Index].setup_id = Setup;
		Frame->part_swaps[Index].object_id = First + Index;
		Frame->part_swaps[Index].part_index = 2;
		Frame->part_swaps[Index].gfx_did = 0x01000010;
		Frame->overrides[Index] = {First + Index, 0x05000001, 0x05000002};
	}
	const auto Publish = [&Domain, &Frame]()
	{
		++Frame->header.frame_index;
		Domain->RefreshFrameCustomizationIndex(*Frame, 1);
	};
	// What a character that draws Outfit is given this frame, as ApplyCommittedCharacterRigSteady asks for it.
	TMap<uint32, FAcActorMirrorState> States;
	// The texture changes of the parts it shows, which reach the character beside the frame's rows.
	TArray<AcCore::FTextureMapChange> Textures;
	const auto Keeps = [&](uint32 ObjectId)
	{
		TGuardValue<uint32> Object(Domain->PresentingObjectId, ObjectId);
		TGuardValue<uint32> Flags(Domain->PresentingObjectFlags, AC_OBJ_IS_CREATURE);
		TGuardValue<TConstArrayView<AcCore::FTextureMapChange>> Changes(Domain->PresentingPartTextureChanges, Textures);
		TGuardValue<USkeletalMesh*> Held(Domain->PresentingHeldOutfit, Outfit.Get());
		TGuardValue<FAcPresentedOutfit*> Memo(Domain->PresentingOutfitMemo, &States.FindOrAdd(ObjectId).PresentedOutfit);
		return Domain->PresentedRuntimeMesh(Setup, 1, Rig.Get()) == Outfit.Get();
	};
	// Record Outfit as the one just found for this character, from everything that chooses it now.
	const auto Found = [&](uint32 ObjectId)
	{
		TGuardValue<uint32> Object(Domain->PresentingObjectId, ObjectId);
		FAcPresentedOutfit& Memo = States.FindOrAdd(ObjectId).PresentedOutfit;
		Memo.Outfit = Outfit.Get();
		Memo.RigidMesh = Rig.Get();
		Memo.PlanEpoch = Domain->RuntimePlanEpoch;
		Memo.SetupId = Setup;
		Memo.MotionKey = 1;
		Memo.CustomizationRevision = Domain->CustomizationRows.Revision;
		Memo.TextureSignature = FAcCharacterTextureRemaps::PartSignature(Textures, 0u);
		Memo.PaletteSignature = Domain->GetPresentingPaletteSignature();
		Memo.Reloads = UAcRestoredOutfits::GetReloads();
		Memo.CharactersRequest = Domain->CommittedCharactersRequest;
	};
	Publish();
	TestFalse(TEXT("A character not found in an outfit yet looks for it"), Keeps(First));
	Found(First);
	Found(Second);
	Publish();
	TestTrue(TEXT("The first keeps its outfit"), Keeps(First));
	TestTrue(TEXT("So does the second"), Keeps(Second));

	Frame->overrides[1].new_tex = 0x05000003;
	Publish();
	TestFalse(TEXT("The second's clothes in another colour are looked for in that frame"), Keeps(Second));
	Found(Second);
	Frame->part_swaps[1].gfx_did = 0x01000011;
	Publish();
	TestFalse(TEXT("So is another piece of armour"), Keeps(Second));
	Found(Second);
	TestTrue(TEXT("And then kept"), Keeps(Second));

	// Two robes on the same meshes and textures differ by their palette's colours alone, which may even keep its slot.
	Frame->header.pal_shift_count = 1;
	Frame->pal_shifts[0].object_id = Second;
	Frame->pal_shifts[0].part_index = 2;
	Frame->header.palette_count = 1;
	Frame->palettes[0].num_colors = 2;
	Publish();
	Found(Second);
	Publish();
	TestTrue(TEXT("The same colours keep the outfit"), Keeps(Second));
	Frame->palettes[0].colors[1] = 0xFF102030;
	Publish();
	TestFalse(TEXT("Other colours in the same palette slot are looked for"), Keeps(Second));
	// A crowded frame may leave out some of its parts' colours, or all.
	for (const uint32 Left : {1u, 0u})
	{
		Frame->header.pal_shift_count = Left;
		Frame->header.flags |= AC_FRAME_PALETTES_TRUNCATED;
		Publish();
		Found(Second);
		TestTrue(TEXT("A crowded frame without its colours keeps the outfit"), Keeps(Second));
		Frame->header.flags &= ~AC_FRAME_PALETTES_TRUNCATED;
		Publish();
		TestFalse(TEXT("The complete frame that follows shows what it draws with"), Keeps(Second));
	}

	// The second leaves and another character comes in under its id: despawning drops the state.
	States.Remove(Second);
	TestFalse(TEXT("A newcomer under the same id does not get the last one's outfit"), Keeps(Second));
	// Even with the state left behind, its own clothes choose.
	Found(Second);
	Frame->part_swaps[1].gfx_did = 0x01000012;
	Publish();
	TestFalse(TEXT("Nor when the state is still there"), Keeps(Second));
	AcCore::FTextureMapChange& Change = Textures.AddDefaulted_GetRef();
	Change.PartIndex = 2;
	Change.OldTextureId = 0x05000001;
	Change.NewTextureId = 0x05000004;
	TestFalse(TEXT("A part's own texture change is looked for though no row moved"), Keeps(First));
	Found(First);
	TestTrue(TEXT("And then kept"), Keeps(First));
	Change.NewTextureId = 0x05000005;
	TestFalse(TEXT("So is another texture on that part"), Keeps(First));
	Found(First);
	Domain->RestoredOutfits->ReloadWorn();
	TestFalse(TEXT("Reloaded outfits are looked for again"), Keeps(First));
	Found(First);
	Resolution.PlanEpoch = ++Domain->RuntimePlanEpoch;
	TestFalse(TEXT("So are all outfits under a new presentation plan"), Keeps(First));
	Found(First);
	TestTrue(TEXT("Everything as it was found"), Keeps(First));
	Domain->CommittedCharactersRequest = static_cast<uint8>(EMattekarRenditionChoiceV1::Restored);
	Resolution.Request = Domain->CommittedCharactersRequest;
	TestFalse(TEXT("A new Characters setting looks for it again"), Keeps(First));
	return true;
}

#endif
