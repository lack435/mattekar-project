#include "AcBridgeInputWriter.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"

// #2110: while AC_BRIDGE_TEST_SECTION points the reader at a synthetic Harness section, the input
// writer opens no section, so nothing a UI gallery sends can reach a live client's server. The test
// never creates or opens a section under a production name: a client starting mid-test could share
// it. With a live client running, the refusal is checked against its real section.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBridgeInputWriterHarnessSectionTest,
	"Mattekar.Bridge.InputWriter.HarnessSectionOpensNothing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBridgeInputWriterHarnessSectionTest::RunTest(const FString&)
{
	const TCHAR* const OverrideVariable = TEXT("AC_BRIDGE_TEST_SECTION");
	const FString PriorOverride = FPlatformMisc::GetEnvironmentVariable(OverrideVariable);
	FPlatformMisc::SetEnvironmentVar(OverrideVariable, TEXT("Local\\AC1Bridge.Harness.WriterTest"));

	FAcBridgeInputWriter Writer;
	TestFalse(TEXT("with the override armed the writer opens nothing"), Writer.EnsureOpen());
	TestFalse(TEXT("and stays disconnected"), Writer.IsConnected());

	FAcHousingActionRequest Housing;
	Housing.RequestId = 1u;
	Housing.Action = AC_HOUSING_ACTION_BUY;
	uint32 HousingSeq = 0u;
	TestFalse(TEXT("a housing action sends nothing"), Writer.SubmitHousingAction(Housing, HousingSeq));
	FAcInventoryOperationRequest Inventory;
	Inventory.RequestId = 1u;
	Inventory.Action = AC_INVENTORY_ACTION_MOVE_EXACT;
	TestFalse(TEXT("an inventory move sends nothing"), Writer.SubmitInventoryOperation(Inventory));
	FAcCharacterOperationRequest Train;
	Train.RequestId = 1u;
	Train.BridgeEpoch = 1u;
	Train.PlayerEpoch = 1u;
	Train.ExpectedGeneration = 1u;
	Train.PlayerIid = 0x50000001u;
	Train.Operation = AC_CHARACTER_OPERATION_TRAIN_SKILL;
	Train.TargetId = 37u;
	uint32 TrainSeq = 0u;
	TestFalse(TEXT("training sends nothing"), Writer.SubmitCharacterOperation(Train, TrainSeq));
	TestEqual(TEXT("and publishes no request sequence"), TrainSeq, 0u);

	FPlatformMisc::SetEnvironmentVar(OverrideVariable, *PriorOverride);
	return true;
}
#endif
