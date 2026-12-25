#include "AcTeleportGate.h"
#include "AcBridgeReaderTypes.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPortalLogoutLifecycleTest,
	"Mattekar.Streaming.Portal.LogoutLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPortalLogoutLifecycleTest::RunTest(const FString&)
{
	UAcTeleportGate* Gate = NewObject<UAcTeleportGate>();
	FAcPreWorldSnapshotState Snapshot{};
	Snapshot.bValid = true;
	Snapshot.bComplete = true;
	Snapshot.Mode = AC_PREWORLD_MODE_IN_WORLD;
	Gate->bObservedWorldSession = true;
	TestFalse(TEXT("old in-world snapshot is not a confirmed exit"), Gate->IsWorldExitSnapshot(Snapshot));
	TestTrue(TEXT("first out-of-world frame stays covered until the roster arrives"),
		Gate->IsPreWorldPresentationPending());
	Snapshot.Mode = AC_PREWORLD_MODE_CHARACTER_LIST;
	TestTrue(TEXT("authoritative roster catches a missed native arc"), Gate->IsWorldExitSnapshot(Snapshot));
	Snapshot.Mode = AC_PREWORLD_MODE_UNAVAILABLE;
	TestFalse(TEXT("client error screen is not a character-list exit"), Gate->IsWorldExitSnapshot(Snapshot));
	TestFalse(TEXT("client error screen remains accessible without a reader disconnect"),
		Gate->IsPreWorldPresentationPending());
	Gate->bHolding = true;
	Gate->bWorldExitHold = true;
	Gate->bObservedWorldSession = true;
	Gate->HoldStartSeconds = 100.0;
	TestFalse(TEXT("world collapse does not complete the logout"),
		Gate->AdvanceWorldExitVisual(nullptr, 100.5));
	TestFalse(TEXT("world remains the source before the cut"), Gate->bWorldExitPortalPhase);
	Gate->AdvanceWorldExitVisual(nullptr, 101.0);
	TestTrue(TEXT("portal opening starts after the collapse"), Gate->bWorldExitPortalPhase);
	Gate->ConfirmWorldExit(101.1);
	TestEqual(TEXT("world teardown preserves an opening already in progress"),
		Gate->WorldExitPortalStartSeconds, 101.0);
	Gate->ConfirmWorldExit(101.3);
	TestEqual(TEXT("confirmed on every tick, the wait for the character counts from the first"),
		Gate->RosterWaitStartSeconds, 101.1);
	TestFalse(TEXT("loss of native warp cannot shorten the portal opening"),
		Gate->AdvanceWorldExitVisual(nullptr, 101.5));
	TestTrue(TEXT("roster waits while the portal opens"), Gate->IsPreWorldPresentationPending());
	// A rig is unnecessary here: UpdatePortal accepts an unavailable capture, and the
	// lifecycle must retain even that final frame until the earlier-ticking roster is ready.
	Gate->bPortalActive = true;
	TestTrue(TEXT("completed opening hands off to character select"),
		Gate->AdvanceWorldExitVisual(nullptr, 102.0));
	TestFalse(TEXT("roster is released after the visual"), Gate->IsPreWorldPresentationPending());
	TestTrue(TEXT("final portal frame survives until the roster's next tick"), Gate->bPortalActive);
	bool bDebugHandled = false;
	Gate->TickDebugHold(nullptr, bDebugHandled);
	TestFalse(TEXT("idle capture is removed after the handoff"), Gate->bPortalActive);

	Gate->ResetState();
	Gate->bHolding = true;
	Gate->bWorldExitHold = true;
	Gate->bObservedWorldSession = true;
	Gate->HoldStartSeconds = 200.0;
	Gate->ConfirmWorldExit(200.0); // the whole native arc was missed, including world collapse
	TestTrue(TEXT("missed arc starts directly on the portal source"), Gate->bWorldExitPortalPhase);
	TestFalse(TEXT("immediate character list cannot cut the fallback short"),
		Gate->AdvanceWorldExitVisual(nullptr, 200.5));
	TestTrue(TEXT("missing assets still have a bounded handoff"),
		Gate->AdvanceWorldExitVisual(nullptr, 201.0));

	Gate->ResetState();
	Gate->bHolding = true;
	Gate->bWorldExitHold = true;
	Gate->bObservedWorldSession = true;
	Gate->HoldStartSeconds = 300.0;
	Gate->ConfirmWorldExit(310.0); // UE stalled through the native arc and world teardown
	TestFalse(TEXT("a late frame still gives the portal a full opening"),
		Gate->AdvanceWorldExitVisual(nullptr, 310.0));
	TestTrue(TEXT("late opening completes normally"), Gate->AdvanceWorldExitVisual(nullptr, 311.0));

	Gate->ResetState();
	Gate->bHolding = true;
	Gate->bWorldExitHold = true;
	Gate->bObservedWorldSession = true;
	Gate->HoldStartSeconds = 400.0;
	Gate->AdvanceWorldExitVisual(nullptr, 401.0);
	TestTrue(TEXT("an unconfirmed arc eventually restores the world"),
		Gate->AdvanceWorldExitVisual(nullptr, 408.0));
	TestFalse(TEXT("cancelled logout does not strand a hold"), Gate->IsHolding());
	TestTrue(TEXT("a later real logout can still be recognized"), Gate->IsPreWorldPresentationPending());
	Gate->OnBridgeLost();
	TestFalse(TEXT("actual disconnection clears the retained session"), Gate->IsPreWorldPresentationPending());
	return true;
}
#endif
