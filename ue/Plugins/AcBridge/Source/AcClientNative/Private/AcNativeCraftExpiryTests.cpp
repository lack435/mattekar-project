#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Timespan.h"
#include "Sockets.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCraftExpiryTest,
	"Mattekar.NativeCore.Gameplay.CraftChanceExpiry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeCraftExpiryTest>
{
	static bool Run(FAcNativeCraftExpiryTest& Test, const FString& Parameters);
};

bool FAcNativeCraftExpiryTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeCraftExpiryTest>::Run(*this, Parameters);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeCraftExpiryTest>::Run(FAcNativeCraftExpiryTest& Test, const FString& Parameters)
{
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Craft expiry peer"), FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetIp(0x7F000001u);
	Address->SetPort(0);
	if (!Test.TestTrue(TEXT("the private loopback peer binds"), Peer && Peer->Bind(*Address) && Peer->SetNonBlocking(true)))
	{
		return false;
	}
	Peer->GetAddress(*Address);
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	FString Password;
	TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
		Sockets, TEXT("127.0.0.1"), 9000, TEXT("fixture"), Password, FString());
	Worker->Socket = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Craft expiry client"), FNetworkProtocolTypes::IPv4);
	Worker->SendAddress = &Destination.Get();
	if (!Test.TestTrue(TEXT("the private client socket opens"), Worker->Socket.IsValid()))
	{
		return false;
	}
	// Complete the core handshake in memory. Only the later confirmation replies reach the loopback socket.
	constexpr uint8 Challenge[] = {
		0, 0, 0, 0, 0, 0, 4, 0, 0x80, 0x96, 0xEC, 0x22, 11, 0, 5, 0, 32, 0, 7, 0,
		0, 0, 0, 0, 0, 0, 0x50, 0x40, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
		0x33, 0x22, 0xBB, 0xAA, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0, 1, 2, 3, 4
	};
	constexpr uint8 Confirm[] = {1, 0, 0, 0, 0, 0, 0, 0, 0xE9, 0x70, 0xFD, 0xBA, 11, 0, 5, 0, 0, 0, 7, 0};
	const AcCore::FTransportEndpoint Endpoint{{127, 0, 0, 1}, static_cast<uint16>(Address->GetPort())};
	const double Now = FPlatformTime::Seconds();
	Worker->Connection.BeginLogin(Endpoint, {}, Now);
	Worker->Connection.Receive(Endpoint, Challenge, sizeof(Challenge), Now);
	if (!Test.TestTrue(TEXT("the transport connects to the fixture"),
		Worker->Connection.Receive(Endpoint, Confirm, sizeof(Confirm), Now).State == AcCore::ETransportState::Connected))
	{
		return false;
	}
	constexpr uint32 Player = 0x50001234;
	Worker->PlayerId = Player;
	Worker->Phase = EAcNativeSessionPhase::InWorld;
	const auto Question = [&Worker](uint32 Context, double Time)
	{
		const uint32 Words[] = {0xF7B0, Player, Context, 0x0274, 5, Context, 0x3F410002}; // "A?"
		Worker->ObserveConfirmation(reinterpret_cast<const uint8*>(Words), sizeof(Words), Time, 0);
	};
	const auto HasReply = [&Peer](uint32 Sequence, uint32 Context, bool bAccepted)
	{
		if (!Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(100)))
		{
			return false;
		}
		uint8 Datagram[2048]{};
		int32 Received = 0;
		if (!Peer->Recv(Datagram, sizeof(Datagram), Received))
		{
			return false;
		}
		const uint32 Words[] = {0xF7B1, Sequence, 0x0275, 5, Context, bAccepted ? 1u : 0u};
		const uint8* Expected = reinterpret_cast<const uint8*>(Words);
		return std::search(Datagram, Datagram + Received, Expected, Expected + sizeof(Words)) != Datagram + Received;
	};
	Worker->CraftingRequestDeadline = 31.0;
	Question(101, 4.0);
	Test.TestEqual(TEXT("the question keeps the earlier request deadline"), Worker->CraftingPromptDeadline, 31.0);
	Question(102, 10.0);
	Worker->ExpireCraftingPrompt(30.99);
	Test.TestEqual(TEXT("no answer before the deadline"), Worker->LastActionSequence.load(), 0u);
	Worker->ExpireCraftingPrompt(31.0);
	Test.TestTrue(TEXT("expiry sends the exact negative server context"), HasReply(1, 101, false));
	Test.TestTrue(TEXT("the next unexpired question stays answerable"),
		Worker->CraftingPrompt.bActive && Worker->CraftingPrompt.ServerContext == 102);
	Worker->ExpireCraftingPrompt(31.1);
	Test.TestEqual(TEXT("expiry answers only once"), Worker->LastActionSequence.load(), 1u);
	Worker->ExpireCraftingPrompt(40.0);
	Test.TestTrue(TEXT("the queued question expires on its own deadline"), HasReply(2, 102, false));
	Test.TestFalse(TEXT("no question remains after both expirations"), Worker->CraftingPrompt.bActive);

	Question(103, 50.0);
	Question(106, 51.0);
	Worker->ReplyToCraftConfirmation(5, 103, true);
	Test.TestTrue(TEXT("the player's affirmative reply is sent"), HasReply(3, 103, true));
	Worker->ExpireCraftingPrompt(51.1);
	Test.TestTrue(TEXT("an answered question releases its reservation without ConfirmationDone"),
		Worker->CraftingPrompt.bActive && Worker->CraftingPrompt.ServerContext == 106);
	Worker->ReplyToCraftConfirmation(5, 106, false);
	Test.TestTrue(TEXT("the queued question still accepts the player's negative reply"), HasReply(4, 106, false));
	Worker->ExpireCraftingPrompt(51.2);
	Test.TestFalse(TEXT("a declined question also releases before its deadline"), Worker->CraftingPrompt.bActive);
	Worker->ExpireCraftingPrompt(80.0);
	Test.TestEqual(TEXT("answered questions are never declined again on expiry"), Worker->LastActionSequence.load(), 4u);
	Question(104, 90.0);
	Question(105, 91.0);
	Worker->ExpireCraftingPrompt(121.0);
	Test.TestTrue(TEXT("a delayed pump declines the active context"), HasReply(5, 104, false));
	Test.TestTrue(TEXT("a delayed pump also declines an expired queued context"), HasReply(6, 105, false));
	Test.TestFalse(TEXT("expired queued questions cannot be shown again"), Worker->CraftingPrompt.bActive);

	Worker->LocalCraftConfirmation = AcCore::FLocalCraftConfirmation{{1, 2}, "Local warning"};
	Worker->CraftingPrompt.bActive = true;
	Worker->CraftingPrompt.bServerChance = false;
	Worker->CraftingPromptDeadline = 130.0;
	Worker->PendingInventoryRequestId = 55;
	Worker->ExpireCraftingPrompt(130.0);
	Test.TestFalse(TEXT("a local warning still cancels locally"), Worker->LocalCraftConfirmation.has_value());
	Test.TestEqual(TEXT("a local warning sends no server response"), Worker->LastActionSequence.load(), 6u);
	Test.TestEqual(TEXT("the local inventory operation is cancelled"),
		Worker->InventoryResult.State, static_cast<uint32>(AC_INVENTORY_OPERATION_CANCELLED));
	Worker->PendingInventory.Type = AcCore::EInventoryActionType::UseWithTarget;
	Worker->PendingInventory.Payload = AcCore::FUseWithTarget{1, 2};
	Worker->SendInventoryDecision(1, 140.0);
	Test.TestEqual(TEXT("targeted use starts the confirmation timer before a server question"),
		Worker->CraftingRequestDeadline, 170.0);
	return true;
}

#endif
