#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcPlayerStateActions.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

// Confirm Volatile Rare Use (player option 45, #6484): ItemHolder::UseObject asks before a volatile rare's own use, as
// it asks before an altar's; the use goes ahead once the player says yes.

using FAcNativeItemUseQuestionTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeItemUseQuestionTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeItemUseQuestionTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		return Worker;
	}

	static void Deliver(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 0.0);
	}

	static bool SetOption(FAcNativeSessionWorker& Worker, uint32 Option, bool bEnabled)
	{
		if (!Worker.PlayerState)
		{
			return false;
		}
		Worker.PlayerState->SetPlayerOption(Option, bEnabled, 0.0);
		return Worker.IsPlayerOptionEnabled(Option) == bEnabled;
	}

	static uint32 GetDescriptionFlags(const FAcNativeSessionWorker& Worker, uint32 Id)
	{
		const auto Found = Worker.WorldState.GetObjects().find(Id);
		return Found == Worker.WorldState.GetObjects().end() ? 0u : Found->second.Description.Weenie.DescriptionFlags;
	}

	/** The use as SendInventory reaches the question: planned as the item's own use, or as another action. */
	static bool Ask(FAcNativeSessionWorker& Worker, uint32 Id, AcCore::EInventoryActionType Planned,
		TOptional<uint16> ConfirmedInstance = {})
	{
		Worker.PendingInventory = {};
		Worker.PendingInventory.Type = Planned;
		Worker.ClientQuestion.Reset();
		FAcNativeInventoryCommand Command{{AcCore::EInventoryIntent::Use, Id}};
		Command.ConfirmedUseInstance = ConfirmedInstance;
		return Worker.ConfirmItemUse(Command);
	}

	static bool AskedToUse(const FAcNativeSessionWorker& Worker, uint32 Id)
	{
		return Worker.ClientQuestion && Worker.ClientQuestion->Action == EAcNativeClientQuestionAction::UseConfirmedItem &&
			Worker.ClientQuestion->ObjectId == Id;
	}

	static uint16 AskedInstance(const FAcNativeSessionWorker& Worker)
	{
		return Worker.ClientQuestion ? Worker.ClientQuestion->Instance : 0;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeVolatileRareQuestionTest,
	"Mattekar.NativeCore.Gameplay.VolatileRareQuestion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeVolatileRareQuestionTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeItemUseQuestionTestAccess;
	using AcCore::EInventoryActionType;
	constexpr uint32 Rare = 0x80001001;
	constexpr uint32 VolatileRareFlag = 0x10000000;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::Deliver(*Worker, {0xF745, Rare, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, VolatileRareFlag});
	if (!TestEqual(TEXT("the fixture rare carries the volatile rare flag"),
		Access::GetDescriptionFlags(*Worker, Rare) & VolatileRareFlag, VolatileRareFlag))
	{
		return false;
	}

	TestTrue(TEXT("the option is off"), Access::SetOption(*Worker, AcCore::ConfirmVolatileRareUseOptionId, false));
	TestFalse(TEXT("with the option off the rare is used without a question"),
		Access::Ask(*Worker, Rare, EInventoryActionType::Use));

	TestTrue(TEXT("the option is on"), Access::SetOption(*Worker, AcCore::ConfirmVolatileRareUseOptionId, true));
	TestTrue(TEXT("with the option on the use waits for the answer"), Access::Ask(*Worker, Rare, EInventoryActionType::Use));
	TestTrue(TEXT("the question names the rare"), Access::AskedToUse(*Worker, Rare));
	const uint16 Instance = Access::AskedInstance(*Worker);
	TestFalse(TEXT("yes re-issues the use, which goes ahead"),
		Access::Ask(*Worker, Rare, EInventoryActionType::Use, Instance));
	TestFalse(TEXT("a use that picks the rare up is not asked about"),
		Access::Ask(*Worker, Rare, EInventoryActionType::PutInContainer));
	return true;
}

#endif
