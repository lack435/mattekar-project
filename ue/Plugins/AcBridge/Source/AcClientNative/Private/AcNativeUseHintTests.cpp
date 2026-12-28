#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeGameplay.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

// #10023: what the player is shown that a gamepad's use button uses is what a press uses. Which object that is:
// AcClientCoreTests/selection_cycle_test.cpp.

using FAcNativeUseHintTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeUseHintTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeUseHintTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;

	/** In world, facing north, with nothing else there. */
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000, TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		Deliver(*Worker, {0xF746, Player});
		Deliver(*Worker, {0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		constexpr uint32 HasCapacities = 0x6;
		constexpr uint32 MainPackAndSidePacks = 0x0766;
		Place(*Worker, Player, 0.0f, 0.0f, 0x10, 0x8, MainPackAndSidePacks, HasCapacities);
		return Worker;
	}

	static void Deliver(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 0.0);
	}

	/** North and East of the player, in meters. */
	static void Place(FAcNativeSessionWorker& Worker, uint32 Id, float North, float East, uint32 ItemType, uint32 Flags,
		uint32 Useability, uint32 Header = 1u << 4)
	{
		const auto Word = [](float Value)
		{
			uint32 Bits = 0;
			FMemory::Memcpy(&Bits, &Value, sizeof(Bits));
			return Bits;
		};
		constexpr uint32 HasPosition = 1u << 15;
		Deliver(Worker, {0xF745, Id, 0x11, HasPosition, 0, 0xDA55001D, Word(10.0f + East), Word(10.0f + North), 0, Word(1.0f), 0, 0,
			0, 0, 0, 0, 0, 0, Header, 0, 0x03450321, ItemType, Flags, Useability});
	}

	static void SetCombatMode(FAcNativeSessionWorker& Worker, uint8 Mode)
	{
		const uint8 Bytes[] = {0xCD, 0x02, 0, 0, 1, 0x28, 0, 0, 0, Mode, 0, 0, 0};
		Worker.HandleMessage(Bytes, sizeof(Bytes), 0, 0.0);
	}

	static FAcNativeUseHint Ask(FAcNativeSessionWorker& Worker, uint32 ShownId = 0, TArray<uint32> BehindWall = {}, double Now = 0.0)
	{
		Worker.AskUseHint(MoveTemp(BehindWall), ShownId);
		Worker.TickUseHint(Now);
		uint32 Revision = 0;
		FAcNativeUseHint Hint;
		Worker.CopyUseHint(Revision, Hint);
		return Hint;
	}

	/** What the press picks, before it is sent. */
	static uint32 FindPress(const FAcNativeSessionWorker& Worker, uint32 ShownId, const TArray<uint32>& BehindWall = {})
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		return Worker.FindUsePickLocked(BehindWall, ShownId, /*bPressed=*/true, 0.0).value_or(0u);
	}

	static uint32 GetSelection(const FAcNativeSessionWorker& Worker) { return Worker.SelectedObjectId; }
	static uint32 GetSent(const FAcNativeSessionWorker& Worker) { return Worker.LastActionSequence.load(); }
	static void Hold(FAcNativeSessionWorker& Worker) { Worker.HoldInventoryLocked(); }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeUseHintTest, "Mattekar.NativeCore.Selection.GamepadUseHint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeUseHintTest::RunTest(const FString&)
{
	using Access = FAcNativeUseHintTestAccess;
	constexpr uint32 Smith = 0x80003001;
	constexpr uint32 Door = 0x80003002;
	constexpr uint32 Corpse = 0x80003003;
	constexpr uint32 Sword = 0x80003004;
	constexpr uint32 Monster = 0x80003005;
	constexpr uint32 Portal = 0x80003006;
	constexpr uint32 Creature = 0x10;
	constexpr uint32 Misc = 0x80;
	constexpr uint32 Stuck = 0x4;
	constexpr uint32 Attackable = 0x10;
	constexpr uint32 DoorFlag = 0x1000;
	constexpr uint32 CorpseFlag = 0x2000;
	constexpr uint32 PortalFlag = 0x40000;
	constexpr uint32 Remote = 0x20;
	const auto PlaceSmith = [](FAcNativeSessionWorker& Worker, float North, float East)
	{
		Access::Place(Worker, Smith, North, East, Creature, Stuck, Remote);
	};
	const auto PlaceDoor = [](FAcNativeSessionWorker& Worker, float North, float East)
	{
		Access::Place(Worker, Door, North, East, Misc, Stuck | DoorFlag, Remote);
	};
	const auto PlaceCorpse = [](FAcNativeSessionWorker& Worker, float North)
	{
		Access::Place(Worker, Corpse, North, 0.0f, 0x200, Stuck | CorpseFlag | 1u, Remote);
	};
	const auto TestBoth = [this](const TCHAR* What, FAcNativeSessionWorker& Worker, uint32 Expected, EAcNativeUseKind Kind,
		uint32 ShownId = 0, TArray<uint32> BehindWall = {})
	{
		const uint32 Selected = Access::GetSelection(Worker);
		const FAcNativeUseHint Hint = Access::Ask(Worker, ShownId, BehindWall);
		TestEqual(FString::Printf(TEXT("%s: shown"), What), Hint.ObjectId, Expected);
		TestEqual(FString::Printf(TEXT("%s: pressed"), What), Access::FindPress(Worker, Hint.ObjectId, BehindWall), Expected);
		TestTrue(FString::Printf(TEXT("%s: what it does"), What), Expected == 0 || Hint.Kind == Kind);
		TestTrue(FString::Printf(TEXT("%s: showing it selects and sends nothing"), What),
			Access::GetSelection(Worker) == Selected && Access::GetSent(Worker) == 0);
	};

	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
		TestBoth(TEXT("nothing near"), *Worker, 0, EAcNativeUseKind::Use);
		PlaceSmith(*Worker, 2.0f, 0.0f);
		TestBoth(TEXT("someone in front"), *Worker, Smith, EAcNativeUseKind::Talk);
		PlaceDoor(*Worker, 2.2f, 0.5f);
		TestBoth(TEXT("a door beside them, farther"), *Worker, Smith, EAcNativeUseKind::Talk);
		PlaceDoor(*Worker, 1.8f, 0.0f);
		TestBoth(TEXT("a door a little nearer does not take over"), *Worker, Smith, EAcNativeUseKind::Talk, Smith);
		TestBoth(TEXT("though it is what is picked afresh"), *Worker, Door, EAcNativeUseKind::Use);
		TestEqual(TEXT("and the press takes what was shown"), Access::FindPress(*Worker, Smith), Smith);
		PlaceDoor(*Worker, 0.8f, 0.0f);
		TestBoth(TEXT("much nearer it does"), *Worker, Door, EAcNativeUseKind::Use, Smith);
		TestEqual(TEXT("the press still takes what was shown until then"), Access::FindPress(*Worker, Smith), Smith);
		PlaceSmith(*Worker, 30.0f, 0.0f);
		TestEqual(TEXT("but not once that is too far"), Access::FindPress(*Worker, Smith), Door);
		Worker->SetSelection(Smith);
		TestBoth(TEXT("a target chosen far away yields to what is near"), *Worker, Door, EAcNativeUseKind::Use);
		PlaceSmith(*Worker, 8.0f, 0.0f);
		TestBoth(TEXT("chosen within reach it is used"), *Worker, Smith, EAcNativeUseKind::Talk);
		TestEqual(TEXT("whatever was shown before it was chosen"), Access::FindPress(*Worker, Door), Smith);
		Access::Hold(*Worker);
		TestBoth(TEXT("nothing while the last use is on its way"), *Worker, 0, EAcNativeUseKind::Use);
	}
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
		Access::Place(*Worker, Sword, 1.0f, 0.0f, 0x1, 0, 0);
		TestBoth(TEXT("an item on the ground"), *Worker, Sword, EAcNativeUseKind::PickUp);
		Access::Place(*Worker, Portal, 0.6f, 0.0f, 0x10000, Stuck | PortalFlag, Remote);
		TestBoth(TEXT("a portal"), *Worker, Portal, EAcNativeUseKind::Enter);
	}
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
		PlaceCorpse(*Worker, 3.0f);
		TestBoth(TEXT("a corpse"), *Worker, Corpse, EAcNativeUseKind::Open);
		TestBoth(TEXT("one behind a wall"), *Worker, 0, EAcNativeUseKind::Open, 0, {Corpse});
		TestTrue(TEXT("is named to be looked at"), Access::Ask(*Worker).Corpses == TArray<uint32>{Corpse});
		Access::Place(*Worker, Monster, 4.0f, 0.0f, Creature, Attackable, 0);
		Access::SetCombatMode(*Worker, 2);
		Worker->SetSelection(Monster);
		TestBoth(TEXT("nothing in a fight"), *Worker, 0, EAcNativeUseKind::Open, Corpse);
	}
	return true;
}

#endif
