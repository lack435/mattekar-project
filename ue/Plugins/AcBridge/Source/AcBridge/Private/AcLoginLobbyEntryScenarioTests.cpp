#include "AcTeleportGate.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTypes.h"
#include "AcFrameContext.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLoginLobbyEntryScenarioTest,
	"Mattekar.Lobby.Scenario.EntryCoverAndReentry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLoginLobbyEntryScenarioTest::RunTest(const FString&)
{
	struct FRecordedEntryFrame final : IAcPresentationFrameProvider
	{
		TSharedPtr<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> Frame =
			MakeShared<FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe>();
		TSharedPtr<const FAcCoherentPresentationFrameV1, ESPMode::ThreadSafe> GetPresentationFrame() const override
		{
			return Frame;
		}
		TSharedPtr<const FWorldPresentationContextV1, ESPMode::ThreadSafe> GetWorldPresentationContext() const override
		{
			return nullptr;
		}
	} Recorded;
	Recorded.Frame->PlayerLandblock = 0xA9B4;
	Recorded.Frame->PlayerCellId = 0xA9B40019;
	FAcFrameContextV2 Context;
	Context.PresentationProvider.Provider = &Recorded;
	UAcTeleportGate* Gate = NewObject<UAcTeleportGate>();
	for (uint32 Epoch : {1u, 2u})
	{
		bool bEntry = false;
		Context.bInWorld = false;
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			Gate->TrackOutOfWorldFrames(Context, bEntry);
		}
		TestFalse(TEXT("the roster is not an in-world entry"), bEntry);
		Context.bInWorld = true;
		Gate->TrackOutOfWorldFrames(Context, bEntry);
		TestTrue(TEXT("fresh login and roster re-entry both arm cover"), bEntry);
		FAcTeleportState Teleport;
		Teleport.NativeEpoch = Epoch;
		Gate->BeginTransitionHold(nullptr, Context, Teleport, false, false, bEntry, false, false);
		TestTrue(TEXT("native entry requests the same destination streaming window"),
			Gate->IsStreamingNativeWorldEntry(Epoch, 0xA9B4));
		TestFalse(TEXT("the old entry epoch cannot own the new window"),
			Gate->IsStreamingNativeWorldEntry(Epoch - 1, 0xA9B4));
		// Headless has no capture rig. Supply its availability, not rendered geometry; the live leg
		// checks the tunnel and first revealed world frame with actual content.
		Gate->bPortalActive = true;
		Gate->HoldStartSeconds = FPlatformTime::Seconds() - 2.0;
		bool bAssetsReady = true;
		Gate->UpdateDestinationReadiness(FPlatformTime::Seconds(), false, bAssetsReady);
		// With no asset services this isolates false readiness, not the arrival prerequisite.
		TestFalse(TEXT("missing destination assets keep readiness false"), bAssetsReady);
		Gate->TickHoldRelease(nullptr, Teleport, false);
		TestTrue(TEXT("portal space remains opaque while readiness is false"), Gate->IsHoldingPortalSpaceVisual());
		Gate->UpdateDestinationReadiness(FPlatformTime::Seconds(), true, bAssetsReady);
		TestFalse(TEXT("arrival without realized destination assets is not world-ready"), bAssetsReady);
		Gate->TickHoldRelease(nullptr, Teleport, false);
		TestTrue(TEXT("streaming cannot be exposed while the readiness result is false"), Gate->IsHoldingPortalSpaceVisual());
		// The fixture now delivers the readiness boundary. Real domain readiness is exercised live,
		// rather than manufacturing a terrain/biome/character asset graph in a unit fixture.
		Gate->bDestinationReady = true;
		Gate->TickHoldRelease(nullptr, Teleport, false);
		TestTrue(TEXT("complete readiness starts the reveal without a teleport ACK"), Gate->bRevealing);
		TestFalse(TEXT("the opaque hold ends only after world-ready"), Gate->IsHoldingPortalSpaceVisual());
		Gate->ResetState();
	}
	return true;
}

#endif
