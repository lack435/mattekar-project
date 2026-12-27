#include "AcNativeDecalSessionTestAccess.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcRynthLink.h"
#include "AcNativeRynthLink.h"

// Rynth's vendor and trade actions (#9329), up to the datagram the server gets.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthCommerceTest,
	"Mattekar.NativeCore.RynthLink.VendorAndTrade", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeRynthCommerceTest>
{
	static bool Run(FAcNativeRynthCommerceTest& Test);
};

bool FAcNativeRynthCommerceTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeRynthCommerceTest>::Run(*this);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeRynthCommerceTest>::Run(FAcNativeRynthCommerceTest& Test)
{
	using Fixture = FAcNativeDecalSessionTestAccess;
	using EStatus = AcCore::RynthLink::EActionStatus;
	namespace Types = AcCore::RynthLink::ActionType;
	constexpr uint32 Player = Fixture::Player;
	constexpr uint32 Merchant = 0x70001234;
	constexpr uint32 Arrows = 0x80000001;
	constexpr uint32 Pyreals = 0x80000003;
	constexpr uint32 Apple = 0x80000004;
	constexpr uint32 Bread = 0x80000005;
	constexpr uint32 Gem = 0x80000006;
	constexpr uint32 Partner = 0x50004321;
	constexpr uint32 PartnerItem = 0x80000007;
	Fixture::FLoopbackSession Session;
	if (!Test.TestTrue(TEXT("The loopback session opens"), Fixture::OpenLoopbackSession(Session)))
	{
		return false;
	}
	FAcNativeSessionWorker& Worker = *Session.Worker;
	// What the session sent is noted only with a link.
	Worker.RynthLink = MakeUnique<FAcNativeRynthLink>(*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM),
		FAcRynthLinkHello{}, FString());
	const auto Inbound = [&](std::initializer_list<uint32> Words) { Fixture::SalvageInbound(Worker, Words); };
	const auto Run = [&](uint32 Type, uint32 Object, uint32 Second = 0, std::vector<uint32_t> Items = {},
		std::vector<uint32_t> Amounts = {}, std::vector<uint32_t> PartnerItems = {}, double Stamp = 3.0)
	{
		AcCore::RynthLink::FAction Action;
		Action.Type = Type;
		Action.Object = Object;
		Action.Second = Second;
		Action.Items = MoveTemp(Items);
		Action.Amounts = MoveTemp(Amounts);
		Action.PartnerItems = MoveTemp(PartnerItems);
		Action.Stamp = Stamp;
		Worker.RynthSend = {};
		Worker.RynthSend.bActive = true;
		const EStatus Status = Worker.RunRynthAction(Action, FPlatformTime::Seconds());
		Worker.RynthSend = {};
		return Status;
	};
	// The game actions the server got since the last call: each its type, then its payload.
	const auto Sent = [&]
	{
		TArray<TArray<uint32>> Actions;
		uint8 Datagram[1024]{};
		int32 Read = 0;
		while (Session.Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(50))
			&& Session.Peer->Recv(Datagram, sizeof(Datagram), Read))
		{
			for (int32 Offset = 0; Offset + 12 <= Read; Offset += 4)
			{
				uint32 Opcode = 0;
				FMemory::Memcpy(&Opcode, Datagram + Offset, 4);
				if (Opcode == 0xF7B1)
				{
					TArray<uint32>& Action = Actions.AddDefaulted_GetRef();
					for (int32 Word = Offset + 8; Word + 4 <= Read; Word += 4)
					{
						FMemory::Memcpy(&Action.AddDefaulted_GetRef(), Datagram + Word, 4);
					}
					break;
				}
			}
		}
		return Actions;
	};
	using FSent = TArray<TArray<uint32>>;

	Inbound({AcCore::CreatePlayerMessageType, Player});
	Inbound({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 1, 6, 0x784F0002, 0x0031000A, 0x10, 8, 0xFFFF});
	// An empty player description, which the combat mode is kept in.
	Inbound({0xF7B0, Player, 1, 0x0013, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	Inbound({0xF745, Merchant, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0});
	const auto Own = [&](uint32 Item) { Inbound({0xF7B0, Player, 1, 0x0022, Item, Player, 0, 0}); };
	// Six arrows worth 42, a hundred pyreals and a gem.
	Inbound({0xF745, Arrows, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x3008, 0, 258, 1, 0, 42, 0x00640006});
	Own(Arrows);
	Inbound({0xF745, Pyreals, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x3008, 0, 273, 1, 0, 100, 0x00640064});
	Own(Pyreals);
	Inbound({0xF745, Gem, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x3008, 0, 259, 1, 0, 5, 0x00640001});
	Own(Gem);
	Test.TestTrue(TEXT("No vendor is open yet"), Run(Types::VendorBuy, Merchant, 0, {Bread}, {2}) == EStatus::Refused);
	// Apples without limit at 7, ten breads at 5.
	const auto Stock = [&]
	{
		Inbound({0xF7B0, Player, 6, 0x62, Merchant, 1, 0, 25000, 1, 0x3F800000, 0x3F800000, 0, 0, 0, 2,
			0xFFFFFFFF, Apple, 0x3008, 0x784F0002, 0x0031000A, 1, 0, 7, 0x00640001,
			0xFF00000A, Bread, 0x3008, 0x78410002, 0x0031000B, 1, 0, 5, 0x00640001});
	};
	Stock();
	const uint32 Generation = Worker.Vendor.Generation;

	// The player's own basket, which no Rynth order touches.
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		Worker.SyncDecalVendorLocked(FPlatformTime::Seconds());
		Test.TestTrue(TEXT("The player picks apples"), Worker.SetVendorBuyLineLocked(Apple, 3));
	}
	const uint64 Basket = Worker.DecalVendorStage.Revision;
	Sent();

	Test.TestTrue(TEXT("A buy is sent"), Run(Types::VendorBuy, Merchant, 0, {Bread}, {2}) == EStatus::Accepted);
	Test.TestTrue(TEXT("as the vendor window's"), Sent() == FSent{{0x005F, Merchant, 1, 2, Bread, 0}});
	Test.TestTrue(TEXT("Another waits its turn"), Run(Types::VendorSell, Merchant, 0, {Arrows}, {6}) == EStatus::Busy);
	Stock();
	Test.TestTrue(TEXT("A sale follows the answer"), Run(Types::VendorSell, Merchant, 0, {Arrows}, {6}) == EStatus::Accepted);
	Test.TestTrue(TEXT("as the vendor window's too"), Sent() == FSent{{0x0060, Merchant, 1, 6, Arrows}});
	Stock();
	Test.TestTrue(TEXT("The basket is as the player left it"), Worker.DecalVendorStage.Revision == Basket
		&& Worker.DecalVendorStage.BuyItems.Num() == 1 && Worker.DecalVendorStage.BuyItems[0].Quantity == 3);
	Test.TestTrue(TEXT("and the vendor is still open"), Worker.Vendor.Id == Merchant && Worker.Vendor.Generation == Generation);

	Test.TestTrue(TEXT("Another vendor"), Run(Types::VendorBuy, Merchant + 1, 0, {Bread}, {2}) == EStatus::Refused);
	Test.TestTrue(TEXT("Another currency"), Run(Types::VendorBuy, Merchant, 9999, {Bread}, {2}) == EStatus::Refused);
	Test.TestTrue(TEXT("More than the stock"), Run(Types::VendorBuy, Merchant, 0, {Bread}, {11}) == EStatus::Refused);
	Test.TestTrue(TEXT("More than the purse"), Run(Types::VendorBuy, Merchant, 0, {Apple}, {50}) == EStatus::Refused);
	Test.TestTrue(TEXT("Part of a stack"), Run(Types::VendorSell, Merchant, 0, {Arrows}, {2}) == EStatus::Refused);
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		Test.TestTrue(TEXT("The player offers the arrows"), Worker.SetVendorSellLineLocked(Arrows, 6, 0, false,
			FPlatformTime::Seconds()) == AcDecal::EResult::Succeeded);
	}
	Test.TestTrue(TEXT("What the player is selling stays theirs"),
		Run(Types::VendorSell, Merchant, 0, {Arrows}, {6}) == EStatus::Refused);
	Test.TestTrue(TEXT("A refused order holds nothing"), !Worker.bInventoryQueued);
	Test.TestTrue(TEXT("and sends nothing"), Sent().IsEmpty());

	// Reopening the same vendor bumps Generation; a stale basket from the earlier opening must not block Rynth (#9347).
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		Worker.CloseVendorLocked(0);
	}
	Stock();
	Test.TestTrue(TEXT("Reopening the same vendor bumps Generation"), Worker.Vendor.Generation != Generation);
	Test.TestTrue(TEXT("A stale basket from an earlier opening does not block Rynth"),
		Run(Types::VendorSell, Merchant, 0, {Arrows}, {6}) == EStatus::Accepted);
	Test.TestTrue(TEXT("and the sale goes out"), Sent() == FSent{{0x0060, Merchant, 1, 6, Arrows}});
	Stock();

	// A trade with another player (weenie description flag 0x08).
	Inbound({0xF745, Partner, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x08});
	Inbound({0xF745, PartnerItem, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0});
	Test.TestTrue(TEXT("Peace, as a trade needs"), Fixture::SetCombatMode(Worker, AcCore::ECombatMode::NonCombat));
	Test.TestTrue(TEXT("Nothing to add to yet"), Run(Types::TradeAdd, Gem) == EStatus::Refused);
	Test.TestTrue(TEXT("A merchant does not trade"), Run(Types::TradeOpen, Merchant) == EStatus::Refused);
	Test.TestTrue(TEXT("A player does"), Run(Types::TradeOpen, Partner) == EStatus::Accepted);
	Test.TestTrue(TEXT("The offer to trade goes"), Sent() == FSent{{0x01F6, Partner}});
	Inbound({0xF7B0, Player, 2, 0x01FD, Player, Partner, 0, 0x40080000});
	Test.TestTrue(TEXT("Items go one behind another"), Run(Types::TradeAdd, Gem) == EStatus::Accepted
		&& Run(Types::TradeAdd, Arrows) == EStatus::Accepted);
	Test.TestTrue(TEXT("each as its own action"), Sent() == FSent{{0x01F8, Gem, 0}, {0x01F8, Arrows, 0}});
	Inbound({0xF7B0, Player, 3, 0x0200, Gem, 1, 0});
	Inbound({0xF7B0, Player, 4, 0x0200, Arrows, 1, 1});
	Inbound({0xF7B0, Player, 5, 0x0200, PartnerItem, 2, 0});
	Test.TestTrue(TEXT("A trade that changed is not accepted"),
		Run(Types::TradeAccept, Partner, 0, {Gem, Arrows}) == EStatus::Refused);
	Test.TestTrue(TEXT("nor with someone else"),
		Run(Types::TradeAccept, Partner + 1, 0, {Gem, Arrows}, {}, {PartnerItem}) == EStatus::Refused);
	Test.TestTrue(TEXT("nor the same items in an earlier trade"),
		Run(Types::TradeAccept, Partner, 0, {Gem, Arrows}, {}, {PartnerItem}, 2.0) == EStatus::Refused);
	Test.TestTrue(TEXT("Nothing was sent for them"), Sent().IsEmpty());
	Test.TestTrue(TEXT("The trade shown is"),
		Run(Types::TradeAccept, Partner, 0, {Gem, Arrows}, {}, {PartnerItem}) == EStatus::Accepted);
	Test.TestTrue(TEXT("with the session's own Trade object"), Sent() == FSent{{0x01FA, Partner, 0, 0x40080000, 2, 1, 1, 0,
		2, Gem, 0, Arrows, 0, 1, PartnerItem, 0}});
	Test.TestTrue(TEXT("Decline, reset and close"), Run(Types::TradeDecline, 0) == EStatus::Accepted
		&& Run(Types::TradeReset, 0) == EStatus::Accepted && Run(Types::TradeClose, 0) == EStatus::Accepted);
	Test.TestTrue(TEXT("go as they are"), Sent() == FSent{{0x01FB}, {0x0204}, {0x01F7}});

	// Every type this client does not know is named, each once.
	Test.AddExpectedMessagePlain(TEXT("refused action 0x01e9"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	Test.AddExpectedMessagePlain(TEXT("refused action 0x0999"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	TArray<FAcRynthLinkAction> Unknown;
	for (const uint32 Type : {0x01E9u, 0x0999u, 0x01E9u, 0x0999u})
	{
		Unknown.AddDefaulted_GetRef().Action.Type = Type;
	}
	Worker.RunRynthActions(Unknown, FPlatformTime::Seconds());
	return true;
}

#endif
