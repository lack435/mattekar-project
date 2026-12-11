// v199: the native inventory header carries the player's gender (int 113) and PK status (int 134), and a status
// change alone republishes it.

#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Sockets.h"
#include "SocketSubsystem.h"

using FAcNativePlayerIdentityTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativePlayerIdentityTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativePlayerIdentityTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;

	static TUniquePtr<FAcNativeSessionWorker> MakeInWorldWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Inbound(*Worker, {AcCore::CreatePlayerMessageType, Player});
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		return Worker;
	}

	static void Inbound(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0);
	}

	static void InboundBytes(FAcNativeSessionWorker& Worker, const TArray<uint8>& Bytes)
	{
		Worker.HandleMessage(Bytes.GetData(), Bytes.Num(), 0, 5.0);
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativePlayerIdentityTest,
	"Mattekar.NativeCore.Gameplay.Inventory.PlayerIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativePlayerIdentityTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativePlayerIdentityTestAccess;
	constexpr uint32 Player = Access::Player;
	constexpr uint32 IdentityFlags = AC_INVENTORY_SNAPSHOT_GENDER_KNOWN | AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN;
	TUniquePtr<AcInventorySnapshot> Snapshot = MakeUnique<AcInventorySnapshot>();
	{
		// A PlayerDescription (ints: the load and a Female gender, no PK status) and no player object: the status
		// stays unknown rather than guessed.
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeInWorldWorker();
		Access::Inbound(*Worker, {0xF7B0, Player, 1, 0x13, 0x01, 1, 2u | (8u << 16), 5, 2000, 113, 2, 0x001, Player,
			0x01, 0, 100, 0, 0, 0, 0, 0, 0});
		uint32 Revision = 0;
		if (!TestTrue(TEXT("the inventory publishes"), Worker->CopyInventory(Revision, *Snapshot)))
		{
			return false;
		}
		TestEqual(TEXT("only the gender is known"), Snapshot->header.flags & IdentityFlags,
			static_cast<uint32>(AC_INVENTORY_SNAPSHOT_GENDER_KNOWN));
		TestEqual(TEXT("Female"), Snapshot->header.gender, 2u);
		TestEqual(TEXT("no status published"), Snapshot->header.player_killer_status, 0u);
	}

	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeInWorldWorker();
	Access::Inbound(*Worker, {0xF7B0, Player, 1, 0x13, 0x01, 1, 3u | (8u << 16), 5, 2000, 113, 1, 134, 64, 0x001,
		Player, 0x01, 0, 100, 0, 0, 0, 0, 0, 0});
	uint32 Revision = 0;
	if (!TestTrue(TEXT("the described player publishes"), Worker->CopyInventory(Revision, *Snapshot)))
	{
		return false;
	}
	TestEqual(TEXT("both are known"), Snapshot->header.flags & IdentityFlags, IdentityFlags);
	TestEqual(TEXT("Male"), Snapshot->header.gender, 1u);
	TestEqual(TEXT("PK Lite"), Snapshot->header.player_killer_status,
		static_cast<uint32>(AC_PLAYER_KILLER_STATUS_PLAYER_KILLER_LITE));

	// A private int update (0x02CD): sequence, int 134, Player Killer (4).
	TArray<uint8> Update;
	const auto Put = [&Update](uint32 Word) { Update.Append(reinterpret_cast<const uint8*>(&Word), sizeof(Word)); };
	Put(0x02CD);
	Update.Add(2);
	Put(134);
	Put(4);
	Access::InboundBytes(*Worker, Update);
	TestTrue(TEXT("a PK status change republishes"), Worker->CopyInventory(Revision, *Snapshot));
	TestEqual(TEXT("as a Player Killer"), Snapshot->header.player_killer_status,
		static_cast<uint32>(AC_PLAYER_KILLER_STATUS_PLAYER_KILLER));
	TestEqual(TEXT("the gender is kept"), Snapshot->header.gender, 1u);
	return true;
}

#endif
