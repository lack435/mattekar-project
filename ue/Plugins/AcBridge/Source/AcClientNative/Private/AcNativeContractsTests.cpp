#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeContracts.h"
#include "AcNativeGameplay.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

#include <cstring>
#include <vector>

// #5403: the native session's contract trackers for retail's Contracts tab: the server's table and updates reach the
// published rows with each row's receipt time, a delete removes its row, and Abandon queues retail's 0x0316 action
// (its bytes are AcClientCoreTests/contract_table_test.cpp).

using FAcNativeContractsTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeContractsTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeContractsTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		return Worker;
	}

	static void SetPhase(FAcNativeSessionWorker& Worker, EAcNativeSessionPhase Phase)
	{
		Worker.Publish(Phase);
	}

	static void Inbound(FAcNativeSessionWorker& Worker, const std::vector<uint8>& Bytes, double Now)
	{
		Worker.HandleMessage(Bytes.data(), Bytes.size(), 0, Now);
	}

	/** The command Abandon queued, taken off the gameplay queue (the pump would send on the unconnected fixture). */
	static uint32 TakeAbandon(FAcNativeSessionWorker& Worker)
	{
		FAcNativeGameplayCommand Command;
		if (Worker.GameplayCommands.Dequeue(Command))
		{
			if (const FAcNativeAbandonContractCommand* Abandon = std::get_if<FAcNativeAbandonContractCommand>(&Command))
			{
				return Abandon->ContractId;
			}
		}
		return 0;
	}
};

template <typename ValueType>
static void AppendContractValue(std::vector<uint8>& Bytes, ValueType Value)
{
	const size_t Offset = Bytes.size();
	Bytes.resize(Offset + sizeof(Value));
	std::memcpy(Bytes.data() + Offset, &Value, sizeof(Value));
}

static std::vector<uint8> ContractEvent(uint32 Sequence, uint32 Type)
{
	std::vector<uint8> Bytes;
	for (const uint32 Word : {0xF7B0u, FAcNativeContractsTestAccess::Player, Sequence, Type})
	{
		AppendContractValue(Bytes, Word);
	}
	return Bytes;
}

static void AppendTracker(std::vector<uint8>& Bytes, uint32 Id, uint32 Stage, double Done, double Repeat)
{
	AppendContractValue(Bytes, 0u);
	AppendContractValue(Bytes, Id);
	AppendContractValue(Bytes, Stage);
	AppendContractValue(Bytes, Done);
	AppendContractValue(Bytes, Repeat);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeContractsTest,
	"Mattekar.NativeCore.Gameplay.Contracts.TrackersAndAbandon", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeContractsTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeContractsTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	TestTrue(TEXT("Abandon is refused out of world"),
		Worker->RequestAbandonContract(192) == EAcNativeGameplayResult::Unavailable);
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	// The player's description names the player.
	std::vector<uint8> Description = ContractEvent(1, 0x0013);
	for (const uint32 Word : {0u, 1u, 0u, Access::Player, 0u, 0u, 0u, 0u, 0u})
	{
		AppendContractValue(Description, Word);
	}
	Access::Inbound(*Worker, Description, 5.0);

	// An update before the login's table: its row shows, but the list is not the whole table yet.
	uint32 EarlyRevision = 0;
	FAcNativeContracts Early;
	std::vector<uint8> EarlyUpdate = ContractEvent(2, 0x0315);
	AppendTracker(EarlyUpdate, 7, 2, 0.0, 0.0);
	AppendContractValue(EarlyUpdate, 0u);
	AppendContractValue(EarlyUpdate, 1u);
	Access::Inbound(*Worker, EarlyUpdate, 7.0);
	TestTrue(TEXT("An update before the table is published, not as the whole table"),
		Worker->CopyContracts(EarlyRevision, Early) && !Early.bHasTable && Early.Rows.Num() == 1 &&
		Early.Rows[0].ContractId == 7u);

	// The login's table: two rows, both received now.
	std::vector<uint8> Table = ContractEvent(3, 0x0314);
	AppendContractValue(Table, uint16{2});
	AppendContractValue(Table, uint16{32});
	AppendContractValue(Table, 192u);
	AppendTracker(Table, 192, 2, 0.0, 0.0);
	AppendContractValue(Table, 9u);
	AppendTracker(Table, 9, 3, 0.0, 72000.0);
	Access::Inbound(*Worker, Table, 10.0);
	uint32 Revision = 0;
	FAcNativeContracts Contracts;
	if (TestTrue(TEXT("The table is published"), Worker->CopyContracts(Revision, Contracts)) &&
		TestEqual(TEXT("with its two rows"), Contracts.Rows.Num(), 2))
	{
		TestTrue(TEXT("as the whole table, which replaces the early row"), Contracts.bHasTable);
		TestEqual(TEXT("for the player"), Contracts.PlayerId, Access::Player);
		TestTrue(TEXT("in id order"), Contracts.Rows[0].ContractId == 9u && Contracts.Rows[1].ContractId == 192u);
		TestTrue(TEXT("the stage and repeat time"), Contracts.Rows[0].Stage == 3u &&
			Contracts.Rows[0].TimeWhenRepeats == 72000.0);
		TestEqual(TEXT("stamped as it arrived"), Contracts.Rows[0].TimeOfServerUpdate, 10.0);
	}
	TestFalse(TEXT("Nothing new: no copy"), Worker->CopyContracts(Revision, Contracts));

	// An update stamps its row; a delete removes it.
	std::vector<uint8> Update = ContractEvent(4, 0x0315);
	AppendTracker(Update, 192, 4, 0.0, 0.0);
	AppendContractValue(Update, 0u);
	AppendContractValue(Update, 1u);
	Access::Inbound(*Worker, Update, 20.0);
	TestTrue(TEXT("An update is published"), Worker->CopyContracts(Revision, Contracts) &&
		Contracts.Rows.Num() == 2 && Contracts.Rows[1].Stage == 4u && Contracts.Rows[1].TimeOfServerUpdate == 20.0 &&
		Contracts.Rows[0].TimeOfServerUpdate == 10.0);
	std::vector<uint8> Delete = ContractEvent(5, 0x0315);
	AppendTracker(Delete, 192, 4, 0.0, 0.0);
	AppendContractValue(Delete, 1u);
	AppendContractValue(Delete, 0u);
	Access::Inbound(*Worker, Delete, 30.0);
	TestTrue(TEXT("A delete removes the row"), Worker->CopyContracts(Revision, Contracts) &&
		Contracts.Rows.Num() == 1 && Contracts.Rows[0].ContractId == 9u);

	// Abandon queues one action with the contract's id, at once.
	TestTrue(TEXT("Abandon is queued"), Worker->RequestAbandonContract(9) == EAcNativeGameplayResult::Queued);
	TestEqual(TEXT("for that contract"), Access::TakeAbandon(*Worker), 9u);
	TestEqual(TEXT("once"), Access::TakeAbandon(*Worker), 0u);
	TestTrue(TEXT("No contract id: nothing"), Worker->RequestAbandonContract(0) == EAcNativeGameplayResult::Unavailable);
	return true;
}

#endif
