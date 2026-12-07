#include "AcSettingsDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcFrameContext.h"
#include "AcPlayerOptionCatalog.h"
#include "Misc/AutomationTest.h"

struct FAcSettingsDomainTestAccess
{
	static void ReceiveSnapshot(UAcSettingsDomain& Domain)
	{
		Domain.SnapshotGeneration = 7;
		Domain.SnapshotBridgeEpoch = 2;
		Domain.SnapshotPlayerIid = 0x50000001;
		// Published but not writable through the retail mailbox.
		Domain.SnapshotSupportedBits = 0;
		Domain.SnapshotValueBits = (uint64{1} << AcPlayerOptionCatalog::DisplayWorldTooltipsOptionId) |
			(uint64{1} << HearPkDeathMessagesOptionId);
	}

	// The last option index either backend publishes (#6484, #7119).
	static constexpr uint32 HearPkDeathMessagesOptionId = 52u;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPresentationOptionOwnershipTest,
	"Mattekar.UI.Settings.Gameplay.PresentationSnapshotOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPresentationOptionOwnershipTest::RunTest(const FString& Parameters)
{
	UAcSettingsDomain* Domain = NewObject<UAcSettingsDomain>();
	FAcFrameContextV2 Context;
	Context.bInWorld = true;
	Context.PlayerGuid = 0x50000001;
	Context.BridgeEpoch = 2;
	FAcSettingsDomainTestAccess::ReceiveSnapshot(*Domain);
	Domain->TickDomain(Context, 0.0f);
	bool bEnabled = false;
	TestTrue(TEXT("a current published value reads even when not writable"),
		Domain->ReadPlayerOption(AcPlayerOptionCatalog::DisplayWorldTooltipsOptionId, bEnabled) && bEnabled);
	// The Character page's preview reads the current value first (RequestNativeGameplayOptions).
	bEnabled = false;
	TestTrue(TEXT("option 52 reads from the snapshot"),
		Domain->ReadPlayerOption(FAcSettingsDomainTestAccess::HearPkDeathMessagesOptionId, bEnabled) && bEnabled);
	// Past the last published index is unknown, not unchecked.
	TestFalse(TEXT("an index past the published options does not read"),
		Domain->ReadPlayerOption(FAcSettingsDomainTestAccess::HearPkDeathMessagesOptionId + 1u, bEnabled));
	Context.PlayerGuid = 0x50000002;
	Domain->TickDomain(Context, 0.0f);
	TestFalse(TEXT("no fresh snapshot after a character change cannot reuse the previous value"),
		Domain->ReadPlayerOption(AcPlayerOptionCatalog::DisplayWorldTooltipsOptionId, bEnabled));
	FAcSettingsDomainTestAccess::ReceiveSnapshot(*Domain);
	Context.PlayerGuid = 0x50000001;
	Context.BridgeEpoch = 3;
	Domain->TickDomain(Context, 0.0f);
	TestFalse(TEXT("a new bridge epoch also invalidates the retained options"),
		Domain->ReadPlayerOption(AcPlayerOptionCatalog::DisplayWorldTooltipsOptionId, bEnabled));
	FAcSettingsDomainTestAccess::ReceiveSnapshot(*Domain);
	Context.BridgeEpoch = 2;
	Context.bInWorld = false;
	Domain->TickDomain(Context, 0.0f);
	TestFalse(TEXT("leaving the world clears the retained options without a new snapshot"),
		Domain->ReadPlayerOption(AcPlayerOptionCatalog::DisplayWorldTooltipsOptionId, bEnabled));
	return true;
}

#endif
