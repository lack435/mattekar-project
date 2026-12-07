#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

using FAcNativeInitialLoginTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeInitialLoginTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeInitialLoginTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;
	static constexpr uint32 Item = 0x80001235;
	static constexpr uint32 Pack = 0x80001236;
	static constexpr uint32 Child = 0x80001237;
	static constexpr uint32 Equipment = 0x80001238;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Worker->Phase = EAcNativeSessionPhase::Entering;
		return Worker;
	}

	static bool Consume(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		AcCore::FInboundMessage Message;
		return Worker.WorldState.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32),
			Message, 5.0) == AcCore::EInboundDecode::Decoded;
	}

	static bool Create(FAcNativeSessionWorker& Worker, uint32 Id, uint32 ItemType = 1)
	{
		return Consume(Worker, {0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, ItemType, 0});
	}

	static std::optional<std::vector<uint8_t>> Take(FAcNativeSessionWorker& Worker)
	{
		return Worker.TakeInitialLoginComplete();
	}

	static void Close(FAcNativeSessionWorker& Worker) { Worker.bCloseRequested.store(true); }
	static void EnterWorld(FAcNativeSessionWorker& Worker) { Worker.Phase = EAcNativeSessionPhase::InWorld; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeInitialLoginReadinessTest,
	"Mattekar.NativeCore.Session.InitialLoginReadiness",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeInitialLoginReadinessTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeInitialLoginTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	TestTrue(TEXT("player description and inventory lists decode"), Access::Consume(*Worker,
		{0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0,
			2, Access::Item, 0, Access::Pack, 1, 1, Access::Equipment, 0x100000, 0}));
	TestFalse(TEXT("ownership placeholders cannot complete entry"), Access::Take(*Worker).has_value());
	TestTrue(TEXT("unrelated create decodes"), Access::Create(*Worker, 0x80009999));
	TestFalse(TEXT("unrelated object cannot complete entry"), Access::Take(*Worker).has_value());
	TestTrue(TEXT("player create decodes"), Access::Create(*Worker, Access::Player, 0x10));
	TestTrue(TEXT("direct item create decodes"), Access::Create(*Worker, Access::Item));
	TestTrue(TEXT("pack contents arrive before pack description"), Access::Consume(*Worker,
		{0xF7B0, Access::Player, 2, 0x196, Access::Pack, 1, Access::Child, 0}));
	TestFalse(TEXT("missing pack prevents entry"), Access::Take(*Worker).has_value());
	TestTrue(TEXT("pack create decodes"), Access::Create(*Worker, Access::Pack, 0x200));
	TestFalse(TEXT("missing nested item prevents entry"), Access::Take(*Worker).has_value());
	TestTrue(TEXT("nested item create decodes"), Access::Create(*Worker, Access::Child));
	TestFalse(TEXT("missing equipped object prevents entry"), Access::Take(*Worker).has_value());
	TestTrue(TEXT("equipped object create decodes"), Access::Create(*Worker, Access::Equipment));
	const std::optional<std::vector<uint8_t>> LoginComplete = Access::Take(*Worker);
	TestTrue(TEXT("contained and equipped objects complete entry"), LoginComplete.has_value());
	if (LoginComplete)
	{
		const std::vector<uint8_t> Expected = AcCore::EncodeLoginComplete({1u});
		TestTrue(TEXT("initial acknowledgment has sequence one"), *LoginComplete == Expected);
	}
	TestFalse(TEXT("acknowledgment is taken once before reentrant dispatch"), Access::Take(*Worker).has_value());
	Access::Create(*Worker, Access::Equipment);
	TestFalse(TEXT("later gear arrival cannot duplicate acknowledgment"), Access::Take(*Worker).has_value());

	TUniquePtr<FAcNativeSessionWorker> OrdinaryContainer = Access::MakeWorker();
	TestTrue(TEXT("ordinary-slot container ownership decodes"), Access::Consume(*OrdinaryContainer,
		{0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0,
			1, Access::Pack, 0, 0}));
	TestTrue(TEXT("ordinary-slot player's object decodes"), Access::Create(*OrdinaryContainer, Access::Player, 0x10));
	TestTrue(TEXT("ordinary-slot container contents precede its description"), Access::Consume(*OrdinaryContainer,
		{0xF7B0, Access::Player, 2, 0x196, Access::Pack, 1, Access::Child, 0}));
	TestTrue(TEXT("ordinary-slot container object decodes"), Access::Create(*OrdinaryContainer, Access::Pack, 0x200));
	TestFalse(TEXT("ordinary slot cannot hide missing container contents"), Access::Take(*OrdinaryContainer).has_value());
	TestTrue(TEXT("ordinary-slot nested object decodes"), Access::Create(*OrdinaryContainer, Access::Child));
	TestTrue(TEXT("ordinary-slot container completes with its contents"), Access::Take(*OrdinaryContainer).has_value());

	TUniquePtr<FAcNativeSessionWorker> Empty = Access::MakeWorker();
	TestTrue(TEXT("early player create decodes"), Access::Create(*Empty, Access::Player, 0x10));
	TestFalse(TEXT("player object alone cannot complete entry"), Access::Take(*Empty).has_value());
	TestTrue(TEXT("empty player description decodes"), Access::Consume(*Empty,
		{0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0}));
	TestTrue(TEXT("empty character can complete"), Access::Take(*Empty).has_value());
	Access::EnterWorld(*Empty);
	TestFalse(TEXT("later teleport phase cannot take initial acknowledgment"), Access::Take(*Empty).has_value());

	TUniquePtr<FAcNativeSessionWorker> Closing = Access::MakeWorker();
	Access::Create(*Closing, Access::Player, 0x10);
	Access::Consume(*Closing, {0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::Close(*Closing);
	TestFalse(TEXT("pending close prevents initial acknowledgment"), Access::Take(*Closing).has_value());
	return true;
}

#endif
