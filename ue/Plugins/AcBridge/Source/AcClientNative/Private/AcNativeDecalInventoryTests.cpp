#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNativeDecalChannel.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

using FAcNativeDecalInventoryTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeDecalInventoryTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeDecalInventoryTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;
	static constexpr uint32 Source = 0x80000001;
	static constexpr uint32 Pack = 0x80000002;
	static constexpr uint32 Target = 0x80000003;
	static constexpr uint32 Foreign = 0x80000004;

	struct FResult
	{
		AcDecal::EResult Result = AcDecal::EResult::Unavailable;
		AcCore::FInventoryDecision Decision{};
	};

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		// Player and pack capacities, then two compatible stacks and an unowned stack.
		const std::vector<std::vector<uint32>> Messages{
			{0xF746, Player},
			{0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 1, 6, 0x784F0002, 0x0031000A, 0x10, 8, 0xFFFF},
			{0xF745, Pack, 0x11, 0, 0, 0, 0, 0, 0, 1, 6, 0x784F0002, 0x0031000A, 0x200, 1, 0xFF},
			{0xF7B0, Player, 1, 0x22, Pack, Player, 0, 1},
			{0xF745, Source, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x7000, 0x784F0002, 0x0031000A, 1, 0, 0x00FA0019, Player},
			{0xF745, Target, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x7000, 0x784F0002, 0x0031000A, 1, 0, 0x00FA0014, Pack},
			{0xF745, Foreign, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x3000, 0x784F0002, 0x0031000A, 1, 0, 0x00FA0014},
		};
		for (const std::vector<uint32>& Words : Messages)
		{
			AcCore::FInboundMessage Message;
			if (Worker->WorldState.Consume(reinterpret_cast<const uint8*>(Words.data()),
				Words.size() * sizeof(uint32), Message, 5.0) != AcCore::EInboundDecode::Decoded)
			{
				return nullptr;
			}
		}
		return Worker;
	}

	static bool Consume(FAcNativeSessionWorker& Worker, const std::vector<uint32>& Words)
	{
		AcCore::FInboundMessage Message;
		return Worker.WorldState.Consume(reinterpret_cast<const uint8*>(Words.data()), Words.size() * sizeof(uint32),
			Message, 5.0) == AcCore::EInboundDecode::Decoded;
	}

	static FResult Plan(const FAcNativeSessionWorker& Worker, const AcDecal::FRequest& Request)
	{
		AcCore::FInventoryIntent Intent{};
		FResult Result;
		Result.Result = Worker.MakeDecalInventoryIntent(Request, Intent);
		if (Result.Result == AcDecal::EResult::Succeeded)
		{
			Result.Decision = AcCore::PlanInventoryAction(Worker.WorldState, Intent, 0);
		}
		return Result;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalInventoryTest,
	"Mattekar.NativeCore.Gameplay.DecalInventory", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalInventoryTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalInventoryTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestNotNull(TEXT("inventory fixture decodes"), Worker.Get()))
	{
		return false;
	}
	AcDecal::FRequest Request{};
	Request.Action = AcDecal::EAction::MoveItem;
	Request.First = Access::Source;
	Request.Second = Access::Pack;
	Request.Third = 3;
	Request.Quantity = 25;
	Access::FResult Result = Access::Plan(*Worker, Request);
	const AcCore::FPutInContainer* Put = std::get_if<AcCore::FPutInContainer>(&Result.Decision.Payload);
	TestTrue(TEXT("whole-stack move uses the validated ordinary placement"),
		Result.Result == AcDecal::EResult::Succeeded && Result.Decision.Refusal == AcCore::EInventoryRefusal::None &&
		Put && Put->ItemId == Access::Source && Put->ContainerId == Access::Pack && Put->Slot == 3);
	Request.Quantity = 2;
	Result = Access::Plan(*Worker, Request);
	const AcCore::FSplitToContainer* Split = std::get_if<AcCore::FSplitToContainer>(&Result.Decision.Payload);
	TestTrue(TEXT("selected partial quantity becomes a split with the same slot"),
		Split && Split->Amount == 2 && Split->Placement.ContainerId == Access::Pack && Split->Placement.Slot == 3);
	Request.AutoStack = 1;
	Result = Access::Plan(*Worker, Request);
	const AcCore::FStackMerge* Merge = std::get_if<AcCore::FStackMerge>(&Result.Decision.Payload);
	TestTrue(TEXT("stacking finds a compatible stack in the destination pack"),
		Merge && Merge->SourceId == Access::Source && Merge->DestinationId == Access::Target && Merge->Amount == 2);
	Request.Action = AcDecal::EAction::MergeStack;
	Request.Second = Access::Target;
	Request.Third = Request.AutoStack = 0;
	Result = Access::Plan(*Worker, Request);
	TestTrue(TEXT("explicit merge uses the same inventory planner"), Result.Decision.Type == AcCore::EInventoryActionType::MergeStacks);
	Request.Quantity = 26;
	Result = Access::Plan(*Worker, Request);
	TestTrue(TEXT("an excessive selected quantity is refused by ordinary inventory validation"),
		Result.Decision.Refusal == AcCore::EInventoryRefusal::InvalidQuantity);
	Request.Quantity = 2;
	Request.Second = Access::Foreign;
	Result = Access::Plan(*Worker, Request);
	TestTrue(TEXT("an unowned stack cannot be merged into"), Result.Decision.Refusal == AcCore::EInventoryRefusal::InvalidTarget);
	Request.Quantity = 0;
	TestTrue(TEXT("zero quantity sends no action"), Access::Plan(*Worker, Request).Result == AcDecal::EResult::Refused);
	Request.Quantity = 2;
	Request.ConfirmationRecord = 99;
	TestTrue(TEXT("inventory cannot repurpose a confirmation record"),
		Access::Plan(*Worker, Request).Result == AcDecal::EResult::InvalidArgument);
	Request = {};
	Request.Action = AcDecal::EAction::GiveItem;
	Request.First = Access::Source;
	Request.Second = Access::Foreign;
	Request.Quantity = 2;
	Result = Access::Plan(*Worker, Request);
	const AcCore::FGiveItem* Give = std::get_if<AcCore::FGiveItem>(&Result.Decision.Payload);
	TestTrue(TEXT("give uses the ordinary inventory recipient, source and selected quantity"),
		Result.Result == AcDecal::EResult::Succeeded && Result.Decision.Refusal == AcCore::EInventoryRefusal::None &&
		Give && Give->RecipientId == Access::Foreign && Give->ItemId == Access::Source && Give->Amount == 2);
	Request.Third = 1;
	TestTrue(TEXT("give cannot carry a placement slot"),
		Access::Plan(*Worker, Request).Result == AcDecal::EResult::InvalidArgument);
	Request.Third = 0;
	Request.AutoStack = 1;
	TestTrue(TEXT("give cannot request auto-merge"),
		Access::Plan(*Worker, Request).Result == AcDecal::EResult::InvalidArgument);
	Request.AutoStack = 0;
	Request.Quantity = 26;
	TestTrue(TEXT("give cannot exceed the source stack"),
		Access::Plan(*Worker, Request).Decision.Refusal == AcCore::EInventoryRefusal::InvalidTarget);
	Request.Quantity = 2;
	Request.First = Access::Foreign;
	Request.Second = Access::Target;
	TestTrue(TEXT("give cannot transfer an unowned source"),
		Access::Plan(*Worker, Request).Decision.Refusal == AcCore::EInventoryRefusal::InvalidTarget);
	Request.First = Access::Source;
	Request.Second = Access::Player;
	TestTrue(TEXT("give cannot target the player"),
		Access::Plan(*Worker, Request).Decision.Refusal == AcCore::EInventoryRefusal::InvalidTarget);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalAutoWieldTest,
	"Mattekar.NativeCore.Gameplay.DecalAutoWield", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalAutoWieldTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeDecalInventoryTestAccess;
	static constexpr uint32 Dagger = 0x80000011;
	static constexpr uint32 Shield = 0x80000012;
	static constexpr uint32 Arrows = 0x80000013;
	static constexpr uint32 Sword = 0x80000014;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	// A dagger, a shield and seven arrows in the main pack, each with its valid wield locations.
	const bool bDecoded = Worker &&
		Access::Consume(*Worker, {0xF745, Dagger, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x14000, 0x784F0002, 0x0031000A,
			1, 0, Access::Player, 0x00100000}) &&
		Access::Consume(*Worker, {0xF745, Shield, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x14000, 0x784F0002, 0x0031000A,
			2, 0, Access::Player, 0x00200000}) &&
		Access::Consume(*Worker, {0xF745, Arrows, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x17000, 0x784F0002, 0x0031000A,
			0x100, 0, 0x03E80007, Access::Player, 0x00800000});
	if (!TestTrue(TEXT("auto-wield fixture decodes"), bDecoded))
	{
		return false;
	}
	const auto Wields = [](const Access::FResult& Result, uint32 ItemId, uint32 Location)
	{
		const AcCore::FWieldItem* Wield = std::get_if<AcCore::FWieldItem>(&Result.Decision.Payload);
		return Result.Result == AcDecal::EResult::Succeeded && Result.Decision.Refusal == AcCore::EInventoryRefusal::None &&
			Result.Decision.Type == AcCore::EInventoryActionType::GetAndWield && Wield && Wield->ItemId == ItemId &&
			Wield->LocationMask == Location;
	};
	AcDecal::FRequest Request{};
	Request.Action = AcDecal::EAction::AutoWield;
	Request.First = Dagger;
	TestTrue(TEXT("side 0 wields a weapon in empty hands at its own location"),
		Wields(Access::Plan(*Worker, Request), Dagger, 0x00100000));
	Request.First = Arrows;
	TestTrue(TEXT("side 0 wields the whole ammunition stack without a count"),
		Wields(Access::Plan(*Worker, Request), Arrows, 0x00800000));
	Request.First = Shield;
	Request.Second = 1;
	TestTrue(TEXT("side 1 wields a shield in the off hand"), Wields(Access::Plan(*Worker, Request), Shield, 0x00200000));
	Request.Second = 2;
	TestTrue(TEXT("an unmeasured side is rejected"), Access::Plan(*Worker, Request).Result == AcDecal::EResult::InvalidArgument);
	Request.Second = 0;
	Request.Quantity = 1;
	TestTrue(TEXT("auto-wield carries no quantity"), Access::Plan(*Worker, Request).Result == AcDecal::EResult::InvalidArgument);
	Request.Quantity = 0;
	Request.First = Access::Foreign;
	TestTrue(TEXT("an unowned item is refused by the planner"),
		Access::Plan(*Worker, Request).Decision.Refusal == AcCore::EInventoryRefusal::InvalidItem);
	// A wielded sword: the dagger's automatic wield first stows it in the main pack, as the swap retries do.
	if (!TestTrue(TEXT("wielded sword decodes"), Access::Consume(*Worker, {0xF745, Sword, 0x11, 0, 0, 0, 0, 0, 0, 1,
		0x38000, 0x784F0002, 0x0031000A, 1, 0, Access::Player, 0x00100000, 0x00100000})))
	{
		return false;
	}
	Request.First = Dagger;
	const Access::FResult Swap = Access::Plan(*Worker, Request);
	const AcCore::FPutInContainer* Stow = std::get_if<AcCore::FPutInContainer>(&Swap.Decision.Payload);
	TestTrue(TEXT("a swap first displaces the wielded weapon to the player's main pack"),
		Swap.Result == AcDecal::EResult::Succeeded && Stow && Stow->ItemId == Sword &&
		Stow->ContainerId == Access::Player && Stow->Slot == 0);
	return true;
}

#endif
