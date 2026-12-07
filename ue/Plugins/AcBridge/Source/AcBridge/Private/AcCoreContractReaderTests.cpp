#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTestAccess.h"
#include "AcCore/AcShadowState.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CString.h"
#include "Misc/ScopeExit.h"
#include "Templates/UniquePtr.h"

#include <initializer_list>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCoreContractSourceReplayTest,
	"Mattekar.NativeCore.Gameplay.Contracts.SourceReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCoreContractSourceReplayTest::RunTest(const FString&)
{
	IConsoleVariable* Source = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DomainSource.Contracts"));
	if (!TestNotNull(TEXT("Contracts source console variable"), Source))
	{
		return false;
	}
	const FString Previous = Source->GetString();
	const bool bWasConsoleOverride = (Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	ON_SCOPE_EXIT
	{
		if (bWasConsoleOverride)
		{
			Source->Set(*Previous, ECVF_SetByConsole);
		}
		else
		{
			Source->Unset(ECVF_SetByConsole);
		}
	};
	Source->Set(TEXT("core"), ECVF_SetByConsole);

	constexpr uint32 Player = 0x50000009u;
	constexpr uint32 ContractId = 99u;
	constexpr uint32 Epoch = 5u;
	const TUniquePtr<AcBridgeShared> Shared = MakeUnique<AcBridgeShared>();
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcJournalSnapshot& Retail = Shared->journal_extension.snapshot;
	Retail.seq = 2u;
	Retail.schema = AC_JOURNAL_SCHEMA;
	Retail.byte_size = sizeof(Retail);
	Retail.flags = AC_JOURNAL_VALID | AC_JOURNAL_COMPLETE;
	Retail.player_iid = Player;
	Retail.generation_lo = 11u;
	Retail.client_time = 50.0;
	AcContractActionState& Action = Shared->contract_action_extension.state;
	Action.seq = 2u;
	Action.schema = AC_CONTRACT_ACTION_STATE_SCHEMA;
	Action.byte_size = sizeof(Action);
	Action.bridge_epoch = Epoch;
	Action.player_epoch = 2u;
	Action.player_iid = Player;
	AcJournalContract& Row = Retail.contracts[0];
	Row.contract_id = ContractId;
	Row.stage = 1u;
	Row.flags = AC_JOURNAL_CONTRACT_METADATA_VALID;
	Row.time_when_done = 2.0;
	Row.time_when_repeats = 4.0;
	Row.time_of_server_update = 47.0;
	FCStringAnsi::Strncpy(Row.name, "Test contract", AC_JOURNAL_CONTRACT_NAME_MAX);

	AcCore::FShadowState Shadow;
	const auto Inbound = [&Shadow](std::initializer_list<uint32> Words)
	{
		AcCore::FInboundMessage Message;
		Shadow.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), Message);
	};
	Inbound({0xF746u, Player});
	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared.Get());
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	const auto Publish = [&]()
	{
		FAcBridgeReaderTestAccess::ProjectJournal(Reader, Epoch, Shadow);
	};

	Publish();
	uint32 Cursor = 0;
	FAcJournalSnapshotState View;
	TestTrue(TEXT("An unobserved empty journal stays on the bridge"),
		Reader.ReadJournal(Cursor, View) && View.Contracts.IsEmpty() && !Reader.HasCoreJournal() &&
		(Cursor & 1u) == 0u);

	Inbound({0xF7B0u, Player, 1u, 0x315u, 1u, ContractId, 1u, 0u, 0x40000000u, 0u, 0x40100000u, 0u, 0u});
	Publish();
	TestFalse(TEXT("A tracker insertion waits for the complete retail journal"), Reader.ReadJournal(Cursor, View));
	Retail.seq = 4u;
	Retail.generation_lo = 12u;
	Retail.source_count = 1u;
	Retail.contract_count = 1u;
	Publish();
	TestTrue(TEXT("A matching single update can project the populated journal"),
		Reader.ReadJournal(Cursor, View) && (Cursor & 1u) != 0u && View.Contracts.IsValidIndex(0) &&
		View.Contracts[0].Stage == 1u && View.Contracts[0].TimeWhenDone == 2.0 &&
		View.Contracts[0].TimeWhenRepeats == 4.0 && View.Contracts[0].Name == TEXT("Test contract") &&
		View.Contracts[0].TimeOfServerUpdate == 47.0 && View.ActionPlayerEpoch == 2u &&
		View.Generation == 12u);

	Inbound({0xF7B0u, Player, 2u, 0x315u, 1u, ContractId, 2u, 0u, 0x40080000u, 0u, 0x40100000u, 0u, 0u});
	Retail.seq = 5u;
	Publish();
	TestFalse(TEXT("A torn journal publication preserves the old view"), Reader.ReadJournal(Cursor, View));
	Retail.seq = 6u;
	Retail.generation_lo = 13u;
	Row.stage = 2u;
	Row.time_when_done = 3.0;
	Publish();
	TestTrue(TEXT("Stage and timer advance once at the matching publication"),
		Reader.ReadJournal(Cursor, View) && (Cursor & 1u) != 0u && View.Contracts.IsValidIndex(0) &&
		View.Contracts[0].Stage == 2u && View.Contracts[0].TimeWhenDone == 3.0 && View.Generation == 13u);

	Retail.seq = 8u;
	Retail.generation_lo = 14u;
	Retail.source_count = 0u;
	Retail.contract_count = 0u;
	Publish();
	TestTrue(TEXT("A bridge-first removal clears the journal immediately"),
		Reader.ReadJournal(Cursor, View) && (Cursor & 1u) == 0u && View.Contracts.IsEmpty());
	Inbound({0xF7B0u, Player, 3u, 0x315u, 1u, ContractId, 2u, 0u, 0x40080000u, 0u, 0x40100000u, 1u, 0u});
	Publish();
	TestFalse(TEXT("Wire catch-up does not publish the same removal twice"), Reader.ReadJournal(Cursor, View));
	TestTrue(TEXT("The observed empty journal can now pair"), Reader.HasCoreJournal() && (Cursor & 1u) != 0u);

	Shadow.Reset();
	Publish();
	TestFalse(TEXT("Losing wire observation selects bridge at the same generation"), Reader.ReadJournal(Cursor, View));
	TestTrue(TEXT("The bridge keeps the empty journal after reset"),
		!Reader.HasCoreJournal() && (Cursor & 1u) == 0u && View.Contracts.IsEmpty());
	return true;
}

#endif
