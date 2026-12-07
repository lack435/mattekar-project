#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeReaderTestAccess.h"
#include "AcCore/AcShadowState.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/UniquePtr.h"

#include <initializer_list>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCoreFriendsSourceReplayTest,
	"Mattekar.NativeCore.Gameplay.Friends.SourceReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCoreFriendsSourceReplayTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* Source = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DomainSource.Friends"));
	if (!TestNotNull(TEXT("Friends source console variable"), Source))
	{
		return false;
	}
	if ((Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
	{
		TestEqual(TEXT("Retail Friends defaults to core"), Source->GetString(), FString(TEXT("core")));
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

	constexpr uint32 Player = 0x50001234u;
	constexpr uint32 Peer = 0x50001235u;
	constexpr uint32 Name = 0x412B0002u; // "+A"
	constexpr uint32 NameWithoutPrefix = 0x00410001u;
	constexpr uint32 BridgeEpoch = 7u;
	const TUniquePtr<AcBridgeShared> Shared = MakeUnique<AcBridgeShared>();
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcFriendsSnapshot& Retail = Shared->social_extension.friends;
	Retail.seq = 2u;
	Retail.schema = AC_FRIENDS_SCHEMA;
	Retail.byte_size = sizeof(Retail);
	Retail.flags = AC_FRIENDS_SNAPSHOT_VALID | AC_FRIENDS_SNAPSHOT_COMPLETE;
	Retail.bridge_epoch = BridgeEpoch;
	Retail.player_epoch = 4u;
	Retail.player_iid = Player;
	Retail.generation_lo = 20u;

	AcCore::FShadowState Shadow;
	const auto Inbound = [&Shadow](std::initializer_list<uint32> Words)
	{
		AcCore::FInboundMessage Message;
		Shadow.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), Message);
	};
	Inbound({0xF746u, Player});
	Inbound({0xF7B0u, Player, 1u, 0x0021u, 0u, 0u});

	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared.Get());
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	uint32 Sequence = 0;
	FAcFriendsSnapshotState View;
	FAcBridgeReaderTestAccess::ProjectFriends(Reader, BridgeEpoch, Shadow);
	TestTrue(TEXT("A complete empty wire table is available"), Reader.HasCoreFriends() && Reader.ReadFriends(Sequence, View));
	TestTrue(TEXT("The empty roster stays empty"), View.Friends.IsEmpty());

	Inbound({0xF7B0u, Player, 2u, 0x0021u, 1u, Peer, 1u, 0u, Name, 0u, 0u, 1u});
	Retail.seq = 3u;
	FAcBridgeReaderTestAccess::ProjectFriends(Reader, BridgeEpoch, Shadow);
	TestFalse(TEXT("An in-progress retail update preserves the previous roster"), Reader.ReadFriends(Sequence, View));
	Retail.seq = 4u;
	Retail.generation_lo = 21u;
	Retail.friend_count = 1;
	Retail.entries[0].object_id = Peer;
	Retail.entries[0].name[0] = 'R';
	FAcBridgeReaderTestAccess::ProjectFriends(Reader, BridgeEpoch, Shadow);
	if (!TestTrue(TEXT("A matched add emits the core row"), Reader.HasCoreFriends() && Reader.ReadFriends(Sequence, View)) ||
		!TestEqual(TEXT("One friend"), View.Friends.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("The core name is projected"), View.Friends[0].Name, FString(TEXT("+A")));
	TestFalse(TEXT("The initial presence comes from the retail display"), View.Friends[0].bOnline);
	TestEqual(TEXT("Retail action generation"), View.Generation, uint64{21});
	TestEqual(TEXT("Retail action player epoch"), View.PlayerEpoch, 4u);

	Inbound({0xF7B0u, Player, 3u, 0x0021u, 1u, Peer, 0u, 0u, Name, 0u, 0u, 4u});
	Inbound({0xF7B0u, Player, 4u, 0x0021u, 1u, Peer, 0u, 0u, NameWithoutPrefix, 0u, 0u, 2u});
	Retail.seq = 6u;
	Retail.generation_lo = 22u;
	Retail.entries[0].flags = AC_FRIEND_ONLINE;
	FAcBridgeReaderTestAccess::ProjectFriends(Reader, BridgeEpoch, Shadow);
	if (!TestTrue(TEXT("The core row survives the refresh and mismatched remove"), Reader.HasCoreFriends() &&
		Reader.ReadFriends(Sequence, View)) || !TestEqual(TEXT("One friend remains"), View.Friends.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("The presence refresh preserves the core name"), View.Friends[0].Name, FString(TEXT("+A")));
	TestTrue(TEXT("The retail presence refresh reaches the core-backed view"), View.Friends[0].bOnline);

	Inbound({0xF7B0u, Player, 5u, 0x0021u, 1u, Peer, 0u, 0u, Name, 0u, 0u, 2u});
	Retail.seq = 8u;
	Retail.generation_lo = 23u;
	Retail.friend_count = 0u;
	FAcBridgeReaderTestAccess::ProjectFriends(Reader, BridgeEpoch, Shadow);
	TestTrue(TEXT("An exact removal publishes the empty roster"), Reader.HasCoreFriends() && Reader.ReadFriends(Sequence, View));
	TestTrue(TEXT("The removed row disappears"), View.Friends.IsEmpty());
	return true;
}

#endif
