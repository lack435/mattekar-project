#include "AcCharacterPresentationUtilities.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcObjectMirror.h"
#include "Misc/AutomationTest.h"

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

#endif
