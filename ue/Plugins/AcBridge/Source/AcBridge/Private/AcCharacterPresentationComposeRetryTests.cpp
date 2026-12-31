#include "AcCharacterPresentationUtilities.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcObjectMirror.h"
#include "Misc/AutomationTest.h"
#include "ac_bridge_protocol.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterComposeRetryTest,
	"AcBridge.CharacterPresentation.ComposeRetry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCharacterComposeRetryTest::RunTest(const FString&)
{
	using AcCharacterPresentationPrivate::ShouldRetryIncompleteComposition;
	const uint64 Hair = static_cast<uint64>(0x01000A11u) << 32;
	const uint64 Coat = static_cast<uint64>(0x05000C0Au) << 32;
	TSet<uint64> Pending{Hair, Coat};
	const auto IsPending = [&Pending](uint64 Key) { return Pending.Contains(Key); };

	FAcActorMirrorState Complete;
	TestFalse(TEXT("a complete composition is not retried"),
		ShouldRetryIncompleteComposition(Complete, 1, 1, IsPending));

	// Waiting on two queued requests: a cache committing other content (the arrival case) must not
	// retry it; either awaited key landing does.
	FAcActorMirrorState Waiting;
	Waiting.bRuntimeComposeIncomplete = true;
	Waiting.RuntimeComposeAwaitedContent = {Hair, Coat};
	Waiting.RuntimeComposeContentRevision = 10;
	Waiting.RuntimeComposeSkeletalRevision = 4;
	TestFalse(TEXT("unrelated commits do not retry a keyed wait"),
		ShouldRetryIncompleteComposition(Waiting, 11, 5, IsPending));
	Pending.Remove(Coat);
	TestTrue(TEXT("an awaited key that landed retries"),
		ShouldRetryIncompleteComposition(Waiting, 11, 5, IsPending));

	// A wait the keys cannot name (a refused request, a compose not yet resident) keeps the revision retry.
	FAcActorMirrorState Refused;
	Refused.bRuntimeComposeIncomplete = true;
	Refused.bRuntimeComposeAwaitsRevision = true;
	Refused.RuntimeComposeContentRevision = 10;
	Refused.RuntimeComposeSkeletalRevision = 4;
	TestFalse(TEXT("a revision wait holds while neither cache moves"),
		ShouldRetryIncompleteComposition(Refused, 10, 4, IsPending));
	TestTrue(TEXT("a content commit retries a revision wait"),
		ShouldRetryIncompleteComposition(Refused, 11, 4, IsPending));
	TestTrue(TEXT("a skeletal commit retries a revision wait"),
		ShouldRetryIncompleteComposition(Refused, 10, 5, IsPending));

	// Work off the game thread (a worn piece's recolour preparation, #4408) moves no revision: it retries every tick.
	FAcActorMirrorState Polling;
	Polling.bRuntimeComposeIncomplete = true;
	Polling.bRuntimeComposePolls = true;
	Polling.RuntimeComposeContentRevision = 10;
	Polling.RuntimeComposeSkeletalRevision = 4;
	TestTrue(TEXT("a polling wait retries though nothing moved"), ShouldRetryIncompleteComposition(Polling, 10, 4, IsPending));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcItemRecolorSignatureTest,
	"AcBridge.CharacterPresentation.ItemRecolorSignature",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcItemRecolorSignatureTest::RunTest(const FString&)
{
	using AcCharacterPresentationPrivate::ItemRecolorSignature;
	const TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	Frame->overrides[0].old_tex = 0x05000001u;
	Frame->overrides[0].new_tex = 0x05000002u;
	Frame->overrides[7] = Frame->overrides[0];
	Frame->overrides[8] = Frame->overrides[0];
	Frame->overrides[8].new_tex = 0x05000003u;
	const TArray<int32> First{0};
	const TArray<int32> Moved{7};
	const TArray<int32> Other{8};
	const uint32 Worn = ItemRecolorSignature(nullptr, 12u, true, 0x1234u, &First, *Frame);
	TestEqual(TEXT("an item whose rows moved in the frame is not recolored again"),
		ItemRecolorSignature(nullptr, 12u, true, 0x1234u, &Moved, *Frame), Worn);
	TestNotEqual(TEXT("another palette recolors it"),
		ItemRecolorSignature(nullptr, 12u, true, 0x1235u, &First, *Frame), Worn);
	TestNotEqual(TEXT("so does losing its palette"),
		ItemRecolorSignature(nullptr, 12u, false, 0u, &First, *Frame), Worn);
	TestNotEqual(TEXT("so does another texture"),
		ItemRecolorSignature(nullptr, 12u, true, 0x1234u, &Other, *Frame), Worn);
	return true;
}

#endif
