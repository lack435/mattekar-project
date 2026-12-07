#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTestAccess.h"
#include "AcCore/AcShadowState.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/UniquePtr.h"

#include <initializer_list>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCoreTitleSourceReplayTest,
	"Mattekar.NativeCore.Gameplay.Titles.SourceReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCoreTitleSourceReplayTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* Source = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DomainSource.Titles"));
	if (!TestNotNull(TEXT("Titles source console variable"), Source))
	{
		return false;
	}
	if ((Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
	{
		TestEqual(TEXT("Retail Titles defaults to core"), Source->GetString(), FString(TEXT("core")));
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
	Source->Set(TEXT("bridge"), ECVF_SetByConsole);

	constexpr uint32 Player = 0x50001234u;
	constexpr uint32 BridgeEpoch = 7u;
	const TUniquePtr<AcBridgeShared> Shared = MakeUnique<AcBridgeShared>();
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcTitleSnapshot& Retail = Shared->title_extension.snapshot;
	Retail.seq = 2u;
	Retail.schema = AC_TITLE_SCHEMA;
	Retail.byte_size = sizeof(Retail);
	Retail.flags = AC_TITLE_SNAPSHOT_VALID | AC_TITLE_SNAPSHOT_COMPLETE;
	Retail.bridge_epoch = BridgeEpoch;
	Retail.player_epoch = 4u;
	Retail.player_iid = Player;
	Retail.generation_lo = 20u;
	Retail.title_count = 1;
	Retail.title_ids[0] = 14u;

	AcCore::FShadowState Shadow;
	const auto Inbound = [&Shadow](std::initializer_list<uint32> Words)
	{
		AcCore::FInboundMessage Message;
		Shadow.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), Message);
	};
	Inbound({0xF746u, Player});
	Inbound({0xF7B0u, Player, 1u, AcCore::CharacterTitleTableEventType, 1u, 0u, 1u, 15u});

	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared.Get());
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	uint32 Sequence = 0;
	FAcTitleSnapshotState View;
	TestTrue(TEXT("Bridge source reads earned titles"), Reader.ReadTitles(Sequence, View));
	TestTrue(TEXT("Bridge supplies its title ID"), View.TitleIds == TArray<uint32>({14u}));

	Source->Set(TEXT("core"), ECVF_SetByConsole);
	FAcBridgeReaderTestAccess::ProjectTitles(Reader, BridgeEpoch, Shadow);
	TestTrue(TEXT("Source switch reads the same retail generation"), Reader.ReadTitles(Sequence, View));
	TestTrue(TEXT("Core supplies the earned title ID"), View.TitleIds == TArray<uint32>({15u}));
	TestEqual(TEXT("Retail action generation"), View.Generation, uint64{20});
	TestEqual(TEXT("Retail action player epoch"), View.PlayerEpoch, 4u);

	Inbound({0xF7B0u, Player, 2u, AcCore::AddOrSetCharacterTitleEventType, 18u, 1u});
	Retail.seq = 3u;
	FAcBridgeReaderTestAccess::ProjectTitles(Reader, BridgeEpoch, Shadow);
	TestFalse(TEXT("An in-progress write preserves the current view"), Reader.ReadTitles(Sequence, View));
	Retail.seq = 4u;
	Retail.generation_lo = 21u;
	Retail.title_count = 2u;
	Retail.display_title_id = 18u;
	Retail.title_ids[0] = 18u;
	Retail.title_ids[1] = 15u;
	FAcBridgeReaderTestAccess::ProjectTitles(Reader, BridgeEpoch, Shadow);
	TestTrue(TEXT("The paired generation publishes the gained title"), Reader.ReadTitles(Sequence, View));
	TestTrue(TEXT("Core learn puts the new title first"), View.TitleIds == TArray<uint32>({18u, 15u}));
	TestEqual(TEXT("Core display title"), View.DisplayTitleId, 18u);
	TestEqual(TEXT("Updated retail action generation"), View.Generation, uint64{21});
	TestFalse(TEXT("The projection consumes the envelope once"), Reader.ReadTitles(Sequence, View));
	return true;
}

#endif
