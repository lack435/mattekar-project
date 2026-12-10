#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

// #7113: native answers the use-with target cursor's question with its port of the client's own check,
// so a tool over a target it will not take shows the "will not take" cursor.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeUseTargetTest,
	"Mattekar.NativeCore.Gameplay.UseTargetCursor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeUseTargetTest>
{
	static bool Run(FAcNativeUseTargetTest& Test, const FString& Parameters);
};

bool FAcNativeUseTargetTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeUseTargetTest>::Run(*this, Parameters);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeUseTargetTest>::Run(FAcNativeUseTargetTest& Test, const FString& Parameters)
{
	constexpr uint32 Player = 0x50001234;
	constexpr uint32 Key = 0x80000001;
	constexpr uint32 Door = 0x80000002;
	constexpr uint32 Rock = 0x80000003;
	constexpr uint32 HealingKit = 0x80000004;
	constexpr uint32 OtherOnlyKit = 0x80000005;
	constexpr uint32 WrongTargetKit = 0x80000006;
	constexpr uint32 Unknown = 0x80000009;
	FString Password;
	TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
		*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000, TEXT("fixture"), Password, FString());
	Worker->PlayerId = Player;
	Test.TestFalse(TEXT("Not askable before the world"), Worker->IsUseTargetCompatible(Key, Door).has_value());
	Worker->Publish(EAcNativeSessionPhase::InWorld);
	// A key in the player's pack (used from the pack, on a remote target of type 0x80), a door of that
	// type and a rock of another.
	const std::vector<std::vector<uint32>> Messages{
		{0xF746, Player},
		{0xF745, Key, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x84010, 0x784F0002, 0x0031000A, 1, 0, 0x00200008, 0x80, Player},
		{0xF745, Door, 0x11, 0, 0, 0, 0, 0, 0, 1, 0, 0x784F0002, 0x0031000A, 0x80, 0},
		{0xF745, Rock, 0x11, 0, 0, 0, 0, 0, 0, 1, 0, 0x784F0002, 0x0031000A, 1, 0},
		{0xF745, HealingKit, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x84010, 0, 631, 0x80, 0, 0x00220008, 0x10, Player},
		{0xF745, OtherOnlyKit, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x84010, 0, 631, 0x80, 0, 0x00200008, 0x10, Player},
		{0xF745, WrongTargetKit, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x84010, 0, 631, 0x80, 0, 0x00220008, 0x01, Player},
	};
	for (const std::vector<uint32>& Words : Messages)
	{
		AcCore::FInboundMessage Message;
		if (!Test.TestTrue(TEXT("Fixture message decodes"), Worker->WorldState.Consume(reinterpret_cast<const uint8*>(Words.data()),
			Words.size() * sizeof(uint32), Message, 5.0) == AcCore::EInboundDecode::Decoded))
		{
			return false;
		}
	}
	Test.TestTrue(TEXT("The key takes the door"), Worker->IsUseTargetCompatible(Key, Door) == std::optional<bool>(true));
	Test.TestTrue(TEXT("The key will not take the rock"), Worker->IsUseTargetCompatible(Key, Rock) == std::optional<bool>(false));
	Test.TestFalse(TEXT("An unknown target cannot be asked"), Worker->IsUseTargetCompatible(Key, Unknown).has_value());
	const AcCore::FInventoryIntent HealSelf{AcCore::EInventoryIntent::UseOnTarget, HealingKit, Player};
	const AcCore::FInventoryDecision Decision = AcCore::PlanInventoryAction(Worker->WorldState, HealSelf, 0);
	const AcCore::FUseWithTarget* Use = std::get_if<AcCore::FUseWithTarget>(&Decision.Payload);
	Test.TestTrue(TEXT("The kit uses the logged-in player IID before the player object arrives"),
		Decision.Type == AcCore::EInventoryActionType::UseWithTarget && Use &&
		Use->ToolId == HealingKit && Use->TargetId == Player);
	Test.TestTrue(TEXT("The native targeted-use dispatcher accepts the same request"),
		Worker->PlanTargetedInventoryUse(HealSelf, 5.0));
	Test.TestTrue(TEXT("The in-game target cursor accepts self too"),
		Worker->IsUseTargetCompatible(HealingKit, Player) == std::optional<bool>(true));
	Test.TestTrue(TEXT("The source still has to allow self"),
		Worker->IsUseTargetCompatible(OtherOnlyKit, Player) == std::optional<bool>(false));
	Test.TestTrue(TEXT("The source target mask still has to allow creatures"),
		Worker->IsUseTargetCompatible(WrongTargetKit, Player) == std::optional<bool>(false));
	return true;
}

#endif
