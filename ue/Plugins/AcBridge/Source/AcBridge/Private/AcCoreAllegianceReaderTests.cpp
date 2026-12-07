#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTestAccess.h"
#include "AcCore/AcShadowState.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/UniquePtr.h"

#include <initializer_list>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCoreAllegianceSourceReplayTest,
	"Mattekar.NativeCore.Gameplay.Allegiance.SourceReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCoreAllegianceSourceReplayTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* Source = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DomainSource.Allegiance"));
	if (!TestNotNull(TEXT("Allegiance source selector"), Source))
	{
		return false;
	}
	if ((Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
	{
		TestEqual(TEXT("Retail Allegiance defaults to core"), Source->GetString(), FString(TEXT("core")));
	}
	const FString Previous = Source->GetString();
	const bool bHadConsoleOverride = (Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	ON_SCOPE_EXIT
	{
		if (bHadConsoleOverride)
		{
			Source->Set(*Previous, ECVF_SetByConsole);
		}
		else
		{
			Source->Unset(ECVF_SetByConsole);
		}
	};
	Source->Set(TEXT("core"), ECVF_SetByConsole);

	constexpr uint32 Monarch = 0x50000001u;
	constexpr uint32 Player = 0x50000002u;
	constexpr uint32 Follower = 0x50000003u;
	constexpr uint32 BridgeEpoch = 3u;
	AcCore::FShadowState Shadow;
	const auto Inbound = [&Shadow](std::initializer_list<uint32> Words)
	{
		AcCore::FInboundMessage Message{};
		return Shadow.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), Message)
			== AcCore::EInboundDecode::Decoded;
	};
	// Version 0 without a name or officer data, with level and integer time on all three nodes.
	if (!TestTrue(TEXT("Player identity"), Inbound({0xF746u, Player})) ||
		!TestTrue(TEXT("Three-node allegiance update"), Inbound({0xF7B0u, Player, 1u, 0x0020u, 0u, 3u, 1u, 3u,
			Monarch, 0u, 0u, 0xCu, 0x00010201u, 11u, 0u, 0u, 0u, 0x004D0001u,
			Monarch, Player, 16u, 22u, 0xCu, 0x00010201u, 7u, 0u, 0u, 0u, 0x00560001u,
			Player, Follower, 10u, 8u, 0xCu, 0x00010201u, 3u, 0u, 0u, 0u, 0x00460001u})))
	{
		return false;
	}

	const TUniquePtr<AcBridgeShared> Shared = MakeUnique<AcBridgeShared>();
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcAllegianceSnapshot& Retail = Shared->social_extension.allegiance;
	Retail.seq = 2;
	Retail.schema = AC_ALLEGIANCE_SCHEMA;
	Retail.byte_size = sizeof(Retail);
	Retail.flags = AC_ALLEGIANCE_SNAPSHOT_VALID | AC_ALLEGIANCE_SNAPSHOT_COMPLETE |
		AC_ALLEGIANCE_PRESENT | AC_ALLEGIANCE_SWEAR_INVITE_PENDING;
	Retail.bridge_epoch = BridgeEpoch;
	Retail.player_epoch = 4;
	Retail.player_iid = Player;
	Retail.generation_lo = 12;
	Retail.rank = 1;
	Retail.total_members = 3;
	Retail.total_followers = 1;
	Retail.monarch_iid = Monarch;
	Retail.patron_iid = Monarch;
	Retail.vassal_count = 1;
	Retail.pending_swear_context = 41;
	Retail.pending_swearer_name[0] = 'I';
	Retail.allegiance_name[0] = 'T';
	const auto SetMember = [](AcAllegianceMember& Row, uint32 Id)
	{
		Row.object_id = Id;
		Row.rank = 1;
		Row.heritage = 2;
		Row.gender = 1;
		Row.name[0] = 'R';
		Row.title[0] = 'T';
	};
	SetMember(Retail.self, Player);
	SetMember(Retail.monarch, Monarch);
	SetMember(Retail.patron, Monarch);
	SetMember(Retail.vassals[0], Follower);

	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared.Get());
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	FAcBridgeReaderTestAccess::ProjectAllegiance(Reader, BridgeEpoch, Shadow);
	FAcAllegianceSnapshotState Actual;
	uint32 Cursor = 0;
	if (!TestTrue(TEXT("Core pairs the populated vassal view"),
		Reader.HasCoreAllegiance() && Reader.ReadAllegiance(Cursor, Actual) && Actual.Vassals.Num() == 1))
	{
		return false;
	}
	TestEqual(TEXT("Patron is from the wire roster"), Actual.Patron.Name, FString(TEXT("M")));
	TestEqual(TEXT("Follower is from the wire roster"), Actual.Vassals[0].Name, FString(TEXT("F")));
	TestEqual(TEXT("The core supplies the vassal's tithe"), Actual.Self.XpProduced, 22u);
	TestEqual(TEXT("The retail rank title is preserved"), Actual.Self.Title, FString(TEXT("T")));
	TestEqual(TEXT("The older profile keeps the retail name"), Actual.AllegianceName, FString(TEXT("T")));
	TestEqual(TEXT("The retail generation is preserved"), Actual.Generation, uint64{12});
	TestTrue(TEXT("The retail invitation stays valid"), Actual.bInvitePending && Actual.PendingSwearContext == 41u);

	Retail.seq = 3;
	FAcBridgeReaderTestAccess::ProjectAllegiance(Reader, BridgeEpoch, Shadow);
	TestFalse(TEXT("Torn reads preserve the coherent view"), Reader.ReadAllegiance(Cursor, Actual));
	Retail.seq = 4;
	Retail.generation_lo = 13;
	Retail.vassal_count = 0;
	FAcBridgeReaderTestAccess::ProjectAllegiance(Reader, BridgeEpoch, Shadow);
	TestFalse(TEXT("Different direct rosters cannot be paired"), Reader.HasCoreAllegiance());
	TestTrue(TEXT("Consumers still receive the current retail snapshot"), Reader.ReadAllegiance(Cursor, Actual) &&
		Actual.Vassals.IsEmpty() && Actual.Generation == 13u);
	return true;
}
#endif
