#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcCommunicationEvents.h"
#include "AcNativeDecalChannel.h"
#include "AcNativeSpellbook.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Sockets.h"
#include "ac_server_dialog_policy.h"

#if PLATFORM_WINDOWS
#include "../../AcClientCoreTests/DatTestFile.h"
#include "ac_decal_message_ring.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

using FAcNativeRouteTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeRouteTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeRouteTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;
	static constexpr uint32 Board = 0x70005678;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		return Worker;
	}

	static void SetTargetedUse(FAcNativeSessionWorker& Worker)
	{
		Worker.PendingInventory.Type = AcCore::EInventoryActionType::UseWithTarget;
		Worker.PendingInventoryItem = 0x80001234;
		Worker.PendingInventoryRequestId = 7;
	}

	static void Confirmation(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words, uint32 Record = 0)
	{
		Worker.ObserveConfirmation(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 5.0, Record);
	}

	static void SetPhase(FAcNativeSessionWorker& Worker, EAcNativeSessionPhase Phase)
	{
		Worker.Publish(Phase);
	}

	static void Inbound(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0);
	}

	static void InboundBytes(FAcNativeSessionWorker& Worker, const TArray<uint8>& Bytes)
	{
		Worker.HandleMessage(Bytes.GetData(), Bytes.Num(), 0, 5.0);
	}

	static void Popup(FAcNativeSessionWorker& Worker, uint32 Recipient)
	{
		Inbound(Worker, {0xF7B0, Recipient, 1, 0x0004, 0x69480002}); // "Hi"
	}

	static void IdentifyPlayer(FAcNativeSessionWorker& Worker)
	{
		Inbound(Worker, {AcCore::CreatePlayerMessageType, Player});
	}

	static void NoHouseReply(FAcNativeSessionWorker& Worker)
	{
		Inbound(Worker, {0xF7B0, Player, 5, 0x0226, 0});
	}

	static void AwaitAbandonHouseReply(FAcNativeSessionWorker& Worker)
	{
		Worker.AbandonHouseQueryDeadline = 13.0;
		Worker.bAbandonHousePromptPending = true;
	}

	static void OwnedHouseReply(FAcNativeSessionWorker& Worker)
	{
		// HouseData with no payments, followed by the cell, origin and identity orientation.
		Inbound(Worker, {0xF7B0, Player, 2, 0x0225, 100, 200, 2, 0, 0, 0,
			0xA9B40019, 0, 0, 0, 0x3F800000, 0, 0, 0});
	}

	static bool FinishStartupHouseAccess(FAcNativeSessionWorker& Worker)
	{
		// Complete the scheduled read without a socket in the dialog fixture.
		if (!Worker.Housing.TakeAccessRefresh(5.0))
		{
			return false;
		}
		Inbound(Worker, {0xF7B0, Player, 3, 0x0257, 0x10000002, 0, 0, 0, 0});
		return true;
	}

	static bool ConsumeIntoWorld(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		AcCore::FInboundMessage Message;
		return Worker.WorldState.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32),
			Message, 5.0) == AcCore::EInboundDecode::Decoded;
	}

	static void PumpGameplay(FAcNativeSessionWorker& Worker)
	{
		Worker.PumpGameplay(5.0);
	}

	static uint32 LastActionSequence(const FAcNativeSessionWorker& Worker)
	{
		return Worker.LastActionSequence.load();
	}

	static void EnableDecal(FAcNativeSessionWorker& Worker)
	{
		Worker.Decal = MakeUnique<FAcNativeDecalChannel>();
		Worker.SetDecalHostActive(true);
	}

	static AcDecal::EResult PresentDecalConfirmation(FAcNativeSessionWorker& Worker, uint32 Context, uint32 Record)
	{
		AcDecal::FRequest Request{};
		Request.First = 4;
		Request.Second = Context;
		Request.ConfirmationRecord = Record;
		return Worker.PresentDecalConfirmation(Request);
	}

	static void TickDecal(FAcNativeSessionWorker& Worker, double Now)
	{
		Worker.PumpDecalAction(Now);
	}

#if PLATFORM_WINDOWS
	static bool OpenDecalSelection(FAcNativeSessionWorker& Worker)
	{
		SetPhase(Worker, EAcNativeSessionPhase::InWorld);
		EnableDecal(Worker);
		if (!Worker.Decal->Open())
		{
			return false;
		}
		Worker.DecalEndpoint = Worker.Decal->GetEndpoint();
		return true;
	}

	static bool ConnectDecalAppraisal(FAcNativeSessionWorker& Worker, FInternetAddr& Destination, uint16 Port)
	{
		Worker.Socket = Worker.Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Decal appraisal client"),
			FNetworkProtocolTypes::IPv4);
		Worker.SendAddress = &Destination;
		Worker.SelectedObjectId = Board;
		SetPhase(Worker, EAcNativeSessionPhase::InWorld);
		EnableDecal(Worker);
		if (!Worker.Socket || !Worker.Decal->Open())
		{
			return false;
		}

		// Synthetic connect request and sequenced confirmation. No login goes onto the socket.
		constexpr uint8 Challenge[] = {
			0, 0, 0, 0, 0, 0, 4, 0, 0x80, 0x96, 0xEC, 0x22, 11, 0, 5, 0, 32, 0, 7, 0,
			0, 0, 0, 0, 0, 0, 0x50, 0x40, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
			0x33, 0x22, 0xBB, 0xAA, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0, 1, 2, 3, 4
		};
		constexpr uint8 Confirm[] = {1, 0, 0, 0, 0, 0, 0, 0, 0xE9, 0x70, 0xFD, 0xBA, 11, 0, 5, 0, 0, 0, 7, 0};
		const AcCore::FTransportEndpoint Peer{{127, 0, 0, 1}, Port};
		const double Now = FPlatformTime::Seconds();
		return Worker.Connection.BeginLogin(Peer, {}, Now).State == AcCore::ETransportState::AwaitingConnect
			&& Worker.Connection.Receive(Peer, Challenge, sizeof(Challenge), Now).State == AcCore::ETransportState::AwaitingConfirmation
			&& Worker.Connection.Receive(Peer, Confirm, sizeof(Confirm), Now).State == AcCore::ETransportState::Connected;
	}

	static AcDecal::FReply ExchangeDecalRequest(FAcNativeSessionWorker& Worker, AcDecal::FRequest Request)
	{
		TickDecal(Worker, FPlatformTime::Seconds());
		const FString Pipe = FString(AcDecal::ActionsPrefix) + Worker.Decal->GetEndpoint();
		const HANDLE Client = CreateFileW(*Pipe, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		AcDecal::FReply Reply{};
		if (Client == INVALID_HANDLE_VALUE)
		{
			return Reply;
		}
		Request.DeadlineMilliseconds = GetTickCount64() + 1000;
		DWORD Written = 0;
		if (WriteFile(Client, &Request, sizeof(Request), &Written, nullptr) && Written == sizeof(Request))
		{
			TickDecal(Worker, FPlatformTime::Seconds());
			DWORD Available = 0;
			DWORD Read = 0;
			if (!PeekNamedPipe(Client, nullptr, 0, nullptr, &Available, nullptr) || Available != sizeof(Reply)
				|| !ReadFile(Client, &Reply, sizeof(Reply), &Read, nullptr) || Read != sizeof(Reply))
			{
				Reply = {};
			}
		}
		CloseHandle(Client);
		TickDecal(Worker, FPlatformTime::Seconds());
		return Reply;
	}

	static constexpr uint32 MovementCell = 0x12340001;
	static constexpr uint32 MovementSetup = 0x02000001;

	static bool OpenAutorunMovement(FAcNativeSessionWorker& Worker, const std::filesystem::path& Folder, double Now)
	{
		if (!Worker.PlayerMovement.Open(Folder))
		{
			return false;
		}
		const auto Observe = [&Worker, Now](std::initializer_list<uint32> Words)
		{
			const uint8* Bytes = reinterpret_cast<const uint8*>(Words.begin());
			AcCore::FInboundMessage Message;
			return Worker.WorldState.Consume(Bytes, Words.size() * sizeof(uint32), Message, Now) == AcCore::EInboundDecode::Decoded;
		};
		constexpr uint32 Ten = 0x41200000;
		constexpr uint32 One = 0x3F800000;
		if (!Observe({AcCore::CreatePlayerMessageType, Player}) ||
			!Observe({AcCore::CreateObjectMessageType, Player, 0x11,
				AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup,
				0x400, MovementCell, Ten, Ten, 0, One, 0, 0, 0, MovementSetup, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0}))
		{
			return false;
		}
		Worker.AdvanceMovement(Now, false);
		return Worker.PlayerMovement.GetSnapshot().bGrounded;
	}

	static AcCore::FPlayerMovementSnapshot AdvanceDecalMovement(FAcNativeSessionWorker& Worker, double Now)
	{
		Worker.AdvanceMovement(Now, false);
		return Worker.PlayerMovement.GetSnapshot();
	}

	static bool TakeDecalMovementReport(FAcNativeSessionWorker& Worker)
	{
		bool bReported = false;
		for (std::vector<uint8> Bytes = Worker.PlayerMovement.TakeAction(1); !Bytes.empty();
			Bytes = Worker.PlayerMovement.TakeAction(1))
		{
			uint32 Envelope[3]{};
			if (Bytes.size() >= sizeof(Envelope))
			{
				FMemory::Memcpy(Envelope, Bytes.data(), sizeof(Envelope));
				bReported |= Envelope[0] == AcCore::GameActionMessageType && Envelope[2] == AcCore::MoveToStateActionType;
			}
		}
		return bReported;
	}

	static uint32 DecalSelection(const FAcNativeSessionWorker& Worker)
	{
		return Worker.SelectedObjectId;
	}
#endif

	static void FinishUse(FAcNativeSessionWorker& Worker)
	{
		AcCore::FInboundMessage Message;
		AcCore::FInventoryEvent Event;
		Event.Envelope.ObjectId = Player;
		Event.Type = AcCore::EInventoryEventType::UseDone;
		Event.Payload = uint32{0};
		Message.Payload = Event;
		Worker.ObserveInventory(Message);
	}

	static void SetLocalCraftWarning(FAcNativeSessionWorker& Worker)
	{
		Worker.PendingInventoryRequestId = 7;
		Worker.LocalCraftConfirmation = AcCore::FLocalCraftConfirmation{{0x80001234, 0x80002345}, "Fixture"};
		Worker.CraftingPrompt.bActive = true;
		Worker.CraftingPrompt.Generation = 1;
	}

	static void AnswerLocalCraftWarning(FAcNativeSessionWorker& Worker)
	{
		Worker.SendConfirmation({1, 0, 0, true}, 5.0);
		Worker.ResumeConfirmedCraftUse(5.0);
	}

	static void ResumeCraftUse(FAcNativeSessionWorker& Worker)
	{
		Worker.ResumeConfirmedCraftUse(5.0);
	}

	static void SetSalvageTimeout(FAcNativeSessionWorker& Worker)
	{
		constexpr uint32 Item = 0x80001234;
		Worker.OpenSalvage(0x80000001);
		Worker.Salvage.Stage(Item, {{Item, {61, 1, true, false, {}}}}, true);
		Worker.Publish(EAcNativeSessionPhase::InWorld);
		Worker.SalvageRequest = 7;
		Worker.SalvageDeadline = 5.0;
		Worker.bAwaitingSalvageResult = true;
		Worker.InventoryRevision = 42;
		Worker.ExpireSalvage(5.0);
	}

	static void FinishSalvage(FAcNativeSessionWorker& Worker)
	{
		AcCore::FInventoryEvent Event;
		Event.Envelope.ObjectId = Player;
		Event.Type = AcCore::EInventoryEventType::SalvageResult;
		Event.Payload = AcCore::FSalvageResult{};
		AcCore::FInboundMessage Message;
		Message.Payload = MoveTemp(Event);
		Worker.ObserveSalvage(Message);
	}

	static void AttachDecalEndpoint(FAcNativeSessionWorker& Worker, bool bHostActive = true)
	{
		Worker.Decal = MakeUnique<FAcNativeDecalChannel>();
		Worker.DecalEndpoint = TEXT("1.fixture");
		Worker.SetDecalHostActive(bHostActive);
	}
	static void OpenGameplay(FAcNativeSessionWorker& Worker) { Worker.GameplayCommands.Open(); }
	static void SeedMagicSnapshot(FAcNativeSessionWorker& Worker)
	{
		AcCore::FSpellBase Helpful;
		Helpful.Flags = 0x04u;
		Helpful.Name = "Timed buff";
		Worker.SpellDat.Spells.emplace(37, MoveTemp(Helpful));
		AcCore::FSpellBase Harmful;
		Harmful.Name = "Sustained effect";
		Worker.SpellDat.Spells.emplace(38, MoveTemp(Harmful));
		Worker.bSpellDatReady = true;

		const uint32 Header[] = {0xf7b0, Player, 1, AcCore::PlayerDescriptionEventType,
			0, 1, 0x300, Player, // No properties. Qualities contain the spellbook and registry.
			0x00070001, 37, 0x40000000, // One learned spell with a modern spellbook page.
			3, 1}; // Registry has both lists. One multiplicative row follows.
		TArray<uint8> Bytes;
		Bytes.Append(reinterpret_cast<const uint8*>(Header), sizeof(Header));
		const auto Put = [&Bytes](const auto& Value)
		{
			Bytes.Append(reinterpret_cast<const uint8*>(&Value), static_cast<int32>(sizeof(Value)));
		};
		const auto PutEffect = [&Put](const AcCore::FPlayerDescriptionEnchantment& Record)
		{
			Put(Record.EnchantmentId);
			Put(static_cast<uint32>(Record.SpellCategory) | 0x10000u); // Version 1 carries the spell set.
			Put(Record.PowerLevel);
			Put(Record.WireStartTimeOffset);
			Put(Record.Duration);
			Put(Record.CasterId);
			Put(Record.DegradationModifier);
			Put(Record.DegradationLimit);
			Put(Record.WireLastDegradedOffset);
			Put(Record.StatModifierType);
			Put(Record.StatModifierKey);
			Put(Record.StatModifierValue);
			Put(Record.SpellSetId.value_or(0u));
		};
		AcCore::FPlayerDescriptionEnchantment Timed;
		Timed.EnchantmentId = 0x00010025u;
		Timed.SpellCategory = 77;
		Timed.WireStartTimeOffset = -10.0;
		Timed.Duration = 60.0;
		Timed.CasterId = Player;
		Timed.SpellSetId = 19u;
		Timed.StatModifierType = 0x4000u;
		Timed.StatModifierValue = 1.1f;
		PutEffect(Timed);
		Put(uint32{1}); // One additive row follows.
		AcCore::FPlayerDescriptionEnchantment Sustained = Timed;
		Sustained.EnchantmentId = 0x00020026u;
		Sustained.PowerLevel = Timed.PowerLevel + 1;
		Sustained.Duration = -1.0;
		Sustained.CasterId = 0x80000001u;
		Sustained.StatModifierType = 0x8000u;
		PutEffect(Sustained);
		const uint32 Tail[] = {0, 0, 0, 0, 0}; // Options, first favorite list, inventory and equipment.
		Bytes.Append(reinterpret_cast<const uint8*>(Tail), sizeof(Tail));
		Worker.HandleMessage(Bytes.GetData(), Bytes.Num(), 0, FPlatformTime::Seconds());
	}
	static int32 QueuedOffers(const FAcNativeSessionWorker& Worker) { return Worker.QueuedChatOffers.Num(); }
	static double ChatAnswerSeconds() { return FAcNativeSessionWorker::ChatAnswerSeconds; }
	static int32 PendingOffers(const FAcNativeSessionWorker& Worker) { return Worker.PendingChatOffers.Num(); }
	static int32 GameplayCommandCount(const FAcNativeSessionWorker& Worker) { return Worker.GameplayCommands.Num(); }
	static void PumpOffers(FAcNativeSessionWorker& Worker, double Now)
	{
		Worker.SendChatOffers(Now);
		Worker.ReleaseChatOffers(Now);
	}
	static bool AcknowledgeOffer(FAcNativeSessionWorker& Worker, uint32 Sequence, double Now)
	{
		return Worker.AcknowledgeChatOffer(Sequence, Now);
	}
	static void AnswerOffer(FAcNativeSessionWorker& Worker, uint32 Sequence, bool bEaten, double Now)
	{
		Worker.AnswerChatOffer(Sequence, bEaten, Now);
		Worker.ReleaseChatOffers(Now);
	}
	static FString NextSpeech(FAcNativeSessionWorker& Worker)
	{
		FAcNativeGameplayCommand Command;
		const FAcNativeChatCommand* Chat = Worker.GameplayCommands.Dequeue(Command)
			? std::get_if<FAcNativeChatCommand>(&Command) : nullptr;
		return Chat ? Chat->Text : FString();
	}
	static void EnterChatWorld(FAcNativeSessionWorker& Worker)
	{
		Worker.Publish(EAcNativeSessionPhase::InWorld);
	}
	static void LeaveChatWorld(FAcNativeSessionWorker& Worker)
	{
		Worker.Publish(EAcNativeSessionPhase::Closing);
	}
	static void ReceiveChat(FAcNativeSessionWorker& Worker, uint32 Sender, uint32 Target, bool bDirect,
		bool bOlthoiSpeaker = false)
	{
		const uint32 Message[] = {
			static_cast<uint32>(bDirect ? AcCore::ECommunicationEventType::HearDirectSpeech :
				AcCore::ECommunicationEventType::HearSpeech),
			0x00410001u, // One packed byte "A".
			bOlthoiSpeaker ? 0x26420002u : 0x00420001u, // Sender name "B&" or "B".
			Sender, bDirect ? Target : 0u, 3u, 0u,
		};
		Worker.HandleGameplayText(reinterpret_cast<const uint8*>(Message),
			bDirect ? sizeof(Message) : sizeof(Message) - 2 * sizeof(uint32));
	}
	static std::vector<uint8_t> NextChatAction(FAcNativeSessionWorker& Worker)
	{
		FAcNativeGameplayCommand Command;
		const FAcNativeChatCommand* Chat = Worker.GameplayCommands.Dequeue(Command)
			? std::get_if<FAcNativeChatCommand>(&Command) : nullptr;
		return Chat ? AcEncodeNativeChatCommand(9, *Chat) : std::vector<uint8_t>{};
	}
	static void ReceiveGroupChat(FAcNativeSessionWorker& Worker, uint32 Channel, bool bEcho)
	{
		const uint32 Message[] = {0x0147u, Channel, bEcho ? 0u : 0x00420001u, 0x00410001u};
		Worker.HandleGameplayText(reinterpret_cast<const uint8*>(Message), sizeof(Message));
	}
	static void ReceiveChatError(FAcNativeSessionWorker& Worker, uint32 ErrorCode)
	{
		const uint32 Message[] = {0x028Au, ErrorCode};
		Worker.HandleGameplayText(reinterpret_cast<const uint8*>(Message), sizeof(Message));
	}
	static AcDecal::EResult ShowDecalText(FAcNativeSessionWorker& Worker, uint32 Color, uint32 Flags, const TCHAR* Text)
	{
		return Worker.ShowDecalText(Color, 0, Flags, Text);
	}
	static TArray<FAcNativeGameplayText> GameplayText(const FAcNativeSessionWorker& Worker)
	{
		TArray<FAcNativeGameplayText> TextEvents;
		for (const FAcNativeUiEvent& Event : Worker.UiEvents)
		{
			if (const FAcNativeGameplayText* Text = std::get_if<FAcNativeGameplayText>(&Event.Payload))
			{
				TextEvents.Add(*Text);
			}
		}
		return TextEvents;
	}
	static bool OpenDecal(FAcNativeSessionWorker& Worker)
	{
		Worker.Decal = MakeUnique<FAcNativeDecalChannel>();
		if (!Worker.Decal->Open())
		{
			return false;
		}
		Worker.DecalEndpoint = Worker.Decal->GetEndpoint();
		Worker.SetDecalHostActive(true);
		return true;
	}
	static void SendChatLinkClicks(FAcNativeSessionWorker& Worker) { Worker.SendChatLinkClicks(); }
	static AcDecal::EResult RunDecalCommand(FAcNativeSessionWorker& Worker, const TCHAR* Line)
	{
		return Worker.RunDecalCommand(Line);
	}
	/** Writes one vendor-close notice and returns the ring's committed count after it. */
	static uint32 ProbeRing(FAcNativeSessionWorker& Worker)
	{
		const AcDecal::FNotice Notice{AcDecal::ENotice::VendorClosed, 0};
		return Worker.Decal->Record(AcDecal::LocalNoticeDirection, 0, reinterpret_cast<const uint8*>(&Notice), sizeof(Notice));
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCraftChanceTest,
	"Mattekar.NativeCore.Gameplay.CraftChance", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCraftChanceTest::RunTest(const FString& Parameters)
{
	TUniquePtr<FAcNativeSessionWorker> Worker = FAcNativeRouteTestAccess::MakeWorker();
	FAcNativeRouteTestAccess::SetTargetedUse(*Worker);
	FAcNativeRouteTestAccess::FinishUse(*Worker);
	FAcNativeInventoryResult Use;
	TestTrue(TEXT("UseDone released the use lifecycle"), Worker->TakeInventoryResult(Use));

	constexpr uint32 Player = FAcNativeRouteTestAccess::Player;
	// A two-byte length and the two text bytes '5' and '%'.
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 1, 0x0274, 5, 40, 0x25350002});
	FAcNativeCraftingPrompt Prompt;
	uint32 Revision = 0;
	TestTrue(TEXT("a chance prompt arriving after UseDone is published"), Worker->CopyCraftingPrompt(Revision, Prompt));
	TestTrue(TEXT("the server prompt has its own identity"), Prompt.bActive && Prompt.ServerContext == 40 && !Prompt.RequestId);
	TestEqual(TEXT("the server chance is kept verbatim with the retail suffix"), Prompt.Text, FString(TEXT("5% Continue?")));
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 2, 0x0276, 5, 41});
	TestFalse(TEXT("a different context cannot dismiss the prompt"), Worker->CopyCraftingPrompt(Revision, Prompt));
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 3, 0x0274, 5, 41, 0x25390002});
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 4, 0x0276, 5, 40});
	TestTrue(TEXT("only the matching prompt is dismissed"), Worker->CopyCraftingPrompt(Revision, Prompt) &&
		Prompt.bActive && Prompt.ServerContext == 41);
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 5, 0x0276, 5, 41});
	TestTrue(TEXT("the last matching done clears the prompt"), Worker->CopyCraftingPrompt(Revision, Prompt) && !Prompt.bActive);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalPromptTest,
	"Mattekar.NativeCore.Gameplay.DecalPrompt", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalPromptTest::RunTest(const FString& Parameters)
{
	using AcDecal::EResult;
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::EnableDecal(*Worker);
	FAcNativeSocialSnapshot Social;
	uint32 Revision = 0;
	constexpr uint32 Player = Access::Player;
	constexpr uint32 Text = 0x3F410002; // "A?"

	Access::Confirmation(*Worker, {0xF7B0, Player, 1, 0x0274, 4, 40, Text}, 10);
	TestTrue(TEXT("The Decal question starts hidden"), Worker->CopySocial(Revision, Social) && !Social.FellowshipInvite.bPending);
	TestEqual(TEXT("A stale token cannot show a prompt"), Access::PresentDecalConfirmation(*Worker, 40, 9), EResult::StaleConfirmation);
	TestFalse(TEXT("A stale token produces no UI update"), Worker->CopySocial(Revision, Social));
	TestEqual(TEXT("The matching fallback releases the prompt"), Access::PresentDecalConfirmation(*Worker, 40, 10), EResult::Succeeded);
	TestTrue(TEXT("The native window receives the pending question"), Worker->CopySocial(Revision, Social) &&
		Social.FellowshipInvite.bPending && Social.FellowshipInvite.Context == 40 && Social.FellowshipInvite.Text == TEXT("A?"));

	Access::Confirmation(*Worker, {0xF7B0, Player, 2, 0x0274, 4, 41, Text}, 11);
	TestTrue(TEXT("The replacement starts hidden"), Worker->CopySocial(Revision, Social) && !Social.FellowshipInvite.bPending);
	Access::Confirmation(*Worker, {0xF7B0, Player, 3, 0x0276, 4, 41}, 12);
	TestEqual(TEXT("A canceled prompt cannot be shown"), Access::PresentDecalConfirmation(*Worker, 41, 11), EResult::StaleConfirmation);
	TestTrue(TEXT("Cancellation leaves the native window clear"), Worker->CopySocial(Revision, Social) && !Social.FellowshipInvite.bPending);

	Access::Confirmation(*Worker, {0xF7B0, Player, 4, 0x0274, 4, 42, Text}, 13);
	TestTrue(TEXT("The replacement begins with a grace period"), Worker->CopySocial(Revision, Social) && !Social.FellowshipInvite.bPending);
	Access::TickDecal(*Worker, 6.0);
	TestTrue(TEXT("A silent sidecar releases the prompt before the server deadline"), Worker->CopySocial(Revision, Social) &&
		Social.FellowshipInvite.bPending && Social.FellowshipInvite.Context == 42);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeServerDialogTest,
	"Mattekar.NativeCore.Gameplay.ServerDialogs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeServerDialogTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	uint32 Revision = 0;
	FAcNativeServerDialogSnapshot Snapshot;
	constexpr uint32 Player = Access::Player;
	constexpr uint32 Text = 0x3F410002; // "A?"

	Access::SetPhase(*Worker, EAcNativeSessionPhase::Entering);
	Access::IdentifyPlayer(*Worker);
	Access::Popup(*Worker, Player);
	Access::Inbound(*Worker, {0xF7B0, Player, 2, 0x0274, 1, 20, Text});
	Access::Inbound(*Worker, {0xF7B0, Player, 3, 0x0274, 4, 21, Text});
	Access::Inbound(*Worker, {0xF7B0, Player, 4, 0x0274, 5, 22, 0x25350002});
	TestFalse(TEXT("a welcome is retained during entry"), Worker->CopyServerDialogs(Revision, Snapshot));
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::NoHouseReply(*Worker);
	uint32 SocialRevision = 0;
	FAcNativeSocialSnapshot Social;
	TestTrue(TEXT("social invitations received during entry are available in world"),
		Worker->CopySocial(SocialRevision, Social) && Social.AllegianceInvite.bPending &&
		Social.AllegianceInvite.Context == 20 && Social.FellowshipInvite.bPending && Social.FellowshipInvite.Context == 21);
	uint32 CraftingRevision = 0;
	FAcNativeCraftingPrompt Crafting;
	TestTrue(TEXT("a craft chance received during entry is available in world"),
		Worker->CopyCraftingPrompt(CraftingRevision, Crafting) && Crafting.bActive && Crafting.ServerContext == 22);
	TestTrue(TEXT("the welcome publishes in world"), Worker->CopyServerDialogs(Revision, Snapshot));
	TestEqual(TEXT("the popup text survives the inbound decoder"), FString(UTF8_TO_TCHAR(Snapshot.entries[0].text)), TEXT("Hi"));
	Access::Popup(*Worker, Player + 1);
	TestFalse(TEXT("an event addressed to another character is ignored"), Worker->CopyServerDialogs(Revision, Snapshot));

	for (uint32 Type : {2u, 3u, 6u, 7u})
	{
		Access::Confirmation(*Worker, {0xF7B0, Player, Type, 0x0274, Type, 40, Text});
	}
	TestTrue(TEXT("/die is a local command"), Worker->RequestChatCommand(TEXT("/die")) == EAcNativeGameplayResult::Queued);
	Access::PumpGameplay(*Worker);
	for (int32 Index = 0; Index < 8; ++Index)
	{
		Access::Popup(*Worker, Player);
	}
	TestTrue(TEXT("questions and the latest popup publish together"), Worker->CopyServerDialogs(Revision, Snapshot));
	for (uint32 Serial = 2; Serial <= 5; ++Serial)
	{
		const AcServerDialogEntry* Entry = AcServerDialog_FindOpen(Snapshot, Serial);
		if (TestNotNull(TEXT("popups preserve each open server type"), Entry))
		{
			TestEqual(TEXT("retail suffix is specific to the reset and augmentation types"),
				FString(UTF8_TO_TCHAR(Entry->text)), Serial == 5 ? TEXT("A?") : TEXT("A? Continue?"));
		}
	}
	if (const AcServerDialogEntry* Entry = AcServerDialog_FindOpen(Snapshot, 6))
	{
		TestTrue(TEXT("the client question can be declined"), Worker->AnswerServerDialog(Entry->serial, false));
		Access::PumpGameplay(*Worker);
		TestEqual(TEXT("declining /die did not send a GameAction"), Access::LastActionSequence(*Worker), 0u);
	}
	else
	{
		AddError(TEXT("the local question did not survive newer popups"));
	}
	TestTrue(TEXT("declining publishes a close"), Worker->CopyServerDialogs(Revision, Snapshot));
	TestFalse(TEXT("a closed local question rejects another answer"), Worker->AnswerServerDialog(6, true));

	Access::EnableDecal(*Worker);
	Access::Confirmation(*Worker, {0xF7B0, Player, 8, 0x0274, 7, 41, Text}, 100);
	TestTrue(TEXT("a deferred replacement closes the previous context"), Worker->CopyServerDialogs(Revision, Snapshot) &&
		!AcServerDialog_FindOpen(Snapshot, 5));
	const uint32 BeforeReveal = Snapshot.latest_serial;
	Access::Confirmation(*Worker, {0xF7B0, Player, 9, 0x0276, 7, 40});
	TestFalse(TEXT("an older withdrawal leaves the newer context alone"), Worker->CopyServerDialogs(Revision, Snapshot));
	Access::TickDecal(*Worker, 6.0);
	TestTrue(TEXT("an expired Decal grace shows the replacement"), Worker->CopyServerDialogs(Revision, Snapshot) &&
		Snapshot.latest_serial == BeforeReveal + 1);
	const uint32 Replacement = Snapshot.latest_serial;
	TestTrue(TEXT("a valid answer can be queued"), Worker->AnswerServerDialog(Replacement, false));
	Access::Confirmation(*Worker, {0xF7B0, Player, 10, 0x0276, 7, 41});
	Access::PumpGameplay(*Worker);
	TestEqual(TEXT("Done before dispatch invalidates the queued answer"), Access::LastActionSequence(*Worker), 0u);
	TestTrue(TEXT("Done publishes the close"), Worker->CopyServerDialogs(Revision, Snapshot) &&
		!AcServerDialog_FindOpen(Snapshot, Replacement));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeNoticeDeliveryTest,
	"Mattekar.NativeCore.Gameplay.NoticeDelivery", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeNoticeDeliveryTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	uint32 Revision = 0;
	FAcNativeServerDialogSnapshot Snapshot;
	Access::Inbound(*Worker, {0x0318, 0x69480002});
	TestTrue(TEXT("unwrapped popup alias publishes a notice"), Worker->CopyServerDialogs(Revision, Snapshot));
	TestEqual(TEXT("the alias preserves popup text"), FString(UTF8_TO_TCHAR(Snapshot.entries[0].text)), TEXT("Hi"));
	Access::Inbound(*Worker, {0xF7B0, Access::Player, 1, 0x0318, 0x69480002});
	TestTrue(TEXT("wrapped popup alias publishes a notice"), Worker->CopyServerDialogs(Revision, Snapshot));
	Access::Inbound(*Worker, {0xF7B0, Access::Player + 1, 2, 0x0318, 0x69480002});
	TestFalse(TEXT("another character's popup alias is ignored"), Worker->CopyServerDialogs(Revision, Snapshot));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLateHouseDialogTest,
	"Mattekar.NativeCore.Gameplay.LateHouseDialog", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLateHouseDialogTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::IdentifyPlayer(*Worker);
	uint32 Revision = 0;
	FAcNativeServerDialogSnapshot Snapshot;

	Access::AwaitAbandonHouseReply(*Worker);
	Access::OwnedHouseReply(*Worker);
	TestTrue(TEXT("a current house reply opens its first question"), Worker->CopyServerDialogs(Revision, Snapshot));
	const AcServerDialogEntry* HouseQuestion = AcServerDialog_FindOpen(Snapshot, Snapshot.latest_serial);
	TestTrue(TEXT("the first question refers to the owned house"),
		HouseQuestion && FString(UTF8_TO_TCHAR(HouseQuestion->text)) ==
			TEXT("Do you really want to abandon your house? Any items in the house (on hooks or in storage) will stay with the house, and you will lose access to them."));
	TestTrue(TEXT("the fixture completes the owned property's initial access read"), Access::FinishStartupHouseAccess(*Worker));
	if (HouseQuestion)
	{
		const uint32 BeforeAnswer = Access::LastActionSequence(*Worker);
		TestTrue(TEXT("accepting the first question queues the second"), Worker->AnswerServerDialog(HouseQuestion->serial, true));
		Access::PumpGameplay(*Worker);
		TestTrue(TEXT("the second question publishes"), Worker->CopyServerDialogs(Revision, Snapshot));
		const AcServerDialogEntry* FinalQuestion = AcServerDialog_FindOpen(Snapshot, Snapshot.latest_serial);
		TestTrue(TEXT("the final question uses the stock warning"), FinalQuestion &&
			FString(UTF8_TO_TCHAR(FinalQuestion->text)) ==
				TEXT("Are you absolutely certain you wish to abandon your house? Click yes only if you are sure!"));
		TestTrue(TEXT("the final question can be cancelled"), Worker->AnswerServerDialog(Snapshot.latest_serial, false));
		Access::PumpGameplay(*Worker);
		TestEqual(TEXT("neither first acceptance nor final cancellation abandons the house"),
			Access::LastActionSequence(*Worker), BeforeAnswer);
	}
	Access::AwaitAbandonHouseReply(*Worker);
	TestTrue(TEXT("/die queues a newer local question"), Worker->RequestChatCommand(TEXT("/die")) == EAcNativeGameplayResult::Queued);
	Access::PumpGameplay(*Worker);
	TestTrue(TEXT("the newer question publishes"), Worker->CopyServerDialogs(Revision, Snapshot));
	const uint32 NewerSerial = Snapshot.latest_serial;
	TestTrue(TEXT("the newer question supersedes the first house prompt"), !Worker->AnswerServerDialog(1, false));

	Access::OwnedHouseReply(*Worker);
	TestFalse(TEXT("the late house reply leaves the newer question unchanged"), Worker->CopyServerDialogs(Revision, Snapshot));
	TestTrue(TEXT("the newer question can still be declined"), Worker->AnswerServerDialog(NewerSerial, false));
	Access::PumpGameplay(*Worker);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLocalCraftDeferredTest,
	"Mattekar.NativeCore.Gameplay.LocalCraftDeferred", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLocalCraftDeferredTest::RunTest(const FString& Parameters)
{
	TUniquePtr<FAcNativeSessionWorker> Worker = FAcNativeRouteTestAccess::MakeWorker();
	FAcNativeRouteTestAccess::SetLocalCraftWarning(*Worker);
	constexpr uint32 Player = FAcNativeRouteTestAccess::Player;
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 1, 0x0274, 5, 40, 0x25350002});
	FAcNativeRouteTestAccess::AnswerLocalCraftWarning(*Worker);
	FAcNativeInventoryResult Result;
	TestFalse(TEXT("accepting the local warning waits behind the server chance"), Worker->TakeInventoryResult(Result));
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 2, 0x0276, 5, 40});
	FAcNativeRouteTestAccess::ResumeCraftUse(*Worker);
	TestTrue(TEXT("the use revalidates its items when the server chance clears"), Worker->TakeInventoryResult(Result));
	TestEqual(TEXT("unavailable items are rejected"), Result.State, static_cast<uint32>(AC_INVENTORY_OPERATION_FAILED));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSalvageTimeoutTest,
	"Mattekar.NativeCore.Gameplay.LateSalvage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSalvageTimeoutTest::RunTest(const FString& Parameters)
{
	TUniquePtr<FAcNativeSessionWorker> Worker = FAcNativeRouteTestAccess::MakeWorker();
	FAcNativeRouteTestAccess::SetSalvageTimeout(*Worker);
	AcCraftingOperationResult Result{};
	TestTrue(TEXT("the UI can show the timeout"), Worker->TakeSalvageResult(Result));
	TestEqual(TEXT("the timeout waits for an uncorrelated late result"), Result.error_code,
		static_cast<uint32>(AC_CRAFTING_ERROR_TIMEOUT));
	const FAcNativeSalvageCommand Retry{8, Worker->CopySalvagePanel().Generation};
	TestTrue(TEXT("a retry cannot take the result slot"), Worker->RequestSalvage(Retry) == EAcNativeGameplayResult::Busy);
	FAcNativeRouteTestAccess::FinishSalvage(*Worker);
	TestTrue(TEXT("the server result settles the original request"), Worker->TakeSalvageResult(Result));
	TestEqual(TEXT("the late response belongs to the original request"), Result.request_id_lo, 7u);
	TestEqual(TEXT("the result does not stamp a wire revision as an inventory generation"),
		Result.observed_inventory_generation_lo, 0u);
	TestTrue(TEXT("a new request can take the slot after settlement"),
		Worker->RequestSalvage(Retry) == EAcNativeGameplayResult::Queued);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeMagicEffectsTest,
	"Mattekar.NativeCore.Gameplay.MagicEffects", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeMagicEffectsTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::SeedMagicSnapshot(*Worker);
	uint32 Revision = 0;
	FAcNativeSpellbook Snapshot;
	if (!TestTrue(TEXT("the first read publishes the Magic snapshot"), Worker->CopySpellbook(Revision, Snapshot)) ||
		!TestEqual(TEXT("one effect wins the category"), Snapshot.Effects.Num(), 1) ||
		!TestEqual(TEXT("the learned spell and visible effect have definitions"), Snapshot.Spells.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("only the learned spell is marked learned"), Snapshot.Spells[0].bLearned && !Snapshot.Spells[1].bLearned);
	const AcMagicEffect& Sustained = Snapshot.Effects[0];
	TestEqual(TEXT("the higher-power sustained record wins"), Sustained.raw_enchantment_id, 0x00020026u);
	TestEqual(TEXT("sustained effect can be harmful"), Sustained.flags,
		static_cast<uint32>(AC_MAGIC_EFFECT_HARMFUL | AC_MAGIC_EFFECT_SOURCE_SUSTAINED));
	TestTrue(TEXT("sustained rows carry no countdown"), Sustained.duration_seconds == 0.0f && Sustained.remaining_seconds == 0.0f);
	TestFalse(TEXT("the same revision does not republish"), Worker->CopySpellbook(Revision, Snapshot));

	Access::Inbound(*Worker, {0xF7B0, Access::Player, 1, 0x02C3, 0x00020026u});
	if (!TestTrue(TEXT("server removal republishes"), Worker->CopySpellbook(Revision, Snapshot)) ||
		!TestEqual(TEXT("the timed row takes over when the winner is removed"), Snapshot.Effects.Num(), 1))
	{
		return false;
	}
	TestEqual(TEXT("an unlearned effect's metadata is dropped with its last row"), Snapshot.Spells.Num(), 1);
	const AcMagicEffect& Timed = Snapshot.Effects[0];
	TestTrue(TEXT("the timed row retains raw ID, source, spell, category and set"), Timed.raw_enchantment_id == 0x00010025u &&
		Timed.source_iid == Access::Player && Timed.spell_id == 37u && Timed.category == 77u && Timed.spell_set_id == 19u);
	TestEqual(TEXT("timed row is helpful"), Timed.flags,
		static_cast<uint32>(AC_MAGIC_EFFECT_HELPFUL | AC_MAGIC_EFFECT_TIMING_VALID));
	TestTrue(TEXT("the login wire offset ages the countdown"), Timed.duration_seconds == 60.0f &&
		Timed.remaining_seconds > 48.0f && Timed.remaining_seconds <= 50.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSocialConfirmationTest,
	"Mattekar.NativeCore.Gameplay.SocialConfirmation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSocialConfirmationTest::RunTest(const FString& Parameters)
{
	TUniquePtr<FAcNativeSessionWorker> Worker = FAcNativeRouteTestAccess::MakeWorker();
	constexpr uint32 Player = FAcNativeRouteTestAccess::Player;
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 1, 0x0274, 1, 19, 0x41410002});
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 2, 0x0274, 4, 19, 0x42420002});
	FAcNativeSocialSnapshot Snapshot;
	uint32 Revision = 0;
	TestTrue(TEXT("both types can be pending independently"), Worker->CopySocial(Revision, Snapshot) &&
		Snapshot.AllegianceInvite.bPending && Snapshot.FellowshipInvite.bPending);
	FAcNativeRouteTestAccess::Confirmation(*Worker, {0xF7B0, Player, 3, 0x0276, 1, 19});
	TestTrue(TEXT("done requires both type and context"), Worker->CopySocial(Revision, Snapshot) &&
		!Snapshot.AllegianceInvite.bPending && Snapshot.FellowshipInvite.bPending);

	FAcNativeSocialCommand Command;
	TestTrue(TEXT("native chat parses the friend-clear action"), AcParseNativeSocialCommand(TEXT("/friends remove -all"), Command) &&
		Command.Action.Type == AcCore::ESocialActionType::ClearFriends);
	TestTrue(TEXT("a directly typed at command retains the social route"),
		AcParseNativeSocialCommand(TEXT("@friends remove -all"), Command) &&
		Command.Action.Type == AcCore::ESocialActionType::ClearFriends);
	TestFalse(TEXT("an explicit say does not reparse its text as a social command"),
		AcParseNativeSocialCommand(TEXT("/say @friends remove -all"), Command));
	TestTrue(TEXT("the authorization request comes from the normal command path"),
		AcParseNativeSocialCommand(TEXT("/allegiance name set \"Fellowship of Dawn\""), Command) &&
		Command.Action.Type == AcCore::ESocialActionType::SetAllegianceName && Command.Action.Text == "Fellowship of Dawn");
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalChatOfferTest,
	"Mattekar.NativeCore.Gameplay.DecalChatOffer", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalChatOfferTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::OpenGameplay(*Worker);

	// Without a sidecar endpoint the line goes straight to the session.
	TestTrue(TEXT("direct speech is queued"), Worker->RequestChatCommand(TEXT("/say Good day")) == EAcNativeGameplayResult::Queued);
	TestEqual(TEXT("direct speech reaches the session"), Access::GameplayCommandCount(*Worker), 1);

	Access::AttachDecalEndpoint(*Worker);
	TestTrue(TEXT("an offered line counts as accepted"),
		Worker->RequestChatCommand(TEXT("/vt start")) == EAcNativeGameplayResult::Queued);
	TestEqual(TEXT("the line waits for the plugins"), Access::QueuedOffers(*Worker), 1);
	Access::PumpOffers(*Worker, 1.0);
	TestEqual(TEXT("the offer is open"), Access::PendingOffers(*Worker), 1);
	Access::AnswerOffer(*Worker, 1, true, 1.1);
	TestEqual(TEXT("an eaten line is closed"), Access::PendingOffers(*Worker), 0);
	TestEqual(TEXT("an eaten line never reaches the session"), Access::GameplayCommandCount(*Worker), 1);

	Worker->RequestChatCommand(TEXT("@create 7"));
	Access::PumpOffers(*Worker, 2.0);
	TestEqual(TEXT("the server command also waits for its plugin offer"), Access::GameplayCommandCount(*Worker), 1);
	Access::AnswerOffer(*Worker, 2, false, 2.1);
	TestEqual(TEXT("an uneaten server command reaches the session"), Access::GameplayCommandCount(*Worker), 2);

	Worker->RequestChatCommand(TEXT("/say Anyone there"));
	Access::PumpOffers(*Worker, 3.0);
	Access::PumpOffers(*Worker, 3.1);
	TestEqual(TEXT("an offer waits for its answer"), Access::GameplayCommandCount(*Worker), 2);
	Access::PumpOffers(*Worker, 3.5);
	TestEqual(TEXT("an unanswered offer falls back to the session"), Access::GameplayCommandCount(*Worker), 3);
	Access::AnswerOffer(*Worker, 3, true, 3.6);
	TestEqual(TEXT("a late answer changes nothing"), Access::GameplayCommandCount(*Worker), 3);

	// Typed order holds: a later line answered first waits for the earlier one.
	TestEqual(TEXT("ordinary speech precedes the server command"), Access::NextSpeech(*Worker), FString(TEXT("Good day")));
	TestEqual(TEXT("the server command reaches Talk without prefixing it with say"),
		Access::NextSpeech(*Worker), FString(TEXT("@create 7")));
	TestEqual(TEXT("the timed-out offer is speech"), Access::NextSpeech(*Worker), FString(TEXT("Anyone there")));
	Worker->RequestChatCommand(TEXT("/say First"));
	Worker->RequestChatCommand(TEXT("/say Second"));
	Worker->RequestChatCommand(TEXT("/say Third"));
	Access::PumpOffers(*Worker, 4.0);
	Access::AnswerOffer(*Worker, 5, false, 4.1);
	TestEqual(TEXT("an answered line waits behind an open one"), Access::GameplayCommandCount(*Worker), 0);
	Access::PumpOffers(*Worker, 4.4);
	TestEqual(TEXT("lines expiring together keep their order"), Access::NextSpeech(*Worker), FString(TEXT("First")));
	TestEqual(TEXT("second line"), Access::NextSpeech(*Worker), FString(TEXT("Second")));
	TestEqual(TEXT("third line"), Access::NextSpeech(*Worker), FString(TEXT("Third")));

	// #5647: a plugin acting on the line (a VTank mexec cast) answers after the pickup window. The
	// sidecar's acknowledgment holds the line until the answer, so an eaten line never leaks.
	Worker->RequestChatCommand(TEXT("/vt mexec cast"));
	Access::PumpOffers(*Worker, 5.0);
	TestTrue(TEXT("the sidecar acknowledges its open offer"), Access::AcknowledgeOffer(*Worker, 7, 5.1));
	Access::PumpOffers(*Worker, 7.0);
	TestEqual(TEXT("an acknowledged offer outlasts the pickup window"), Access::PendingOffers(*Worker), 1);
	Access::AnswerOffer(*Worker, 7, true, 7.5);
	TestEqual(TEXT("a slow eaten line never reaches the session"), Access::GameplayCommandCount(*Worker), 0);
	TestFalse(TEXT("a closed offer cannot be acknowledged"), Access::AcknowledgeOffer(*Worker, 7, 7.6));
	Worker->RequestChatCommand(TEXT("/say Hung"));
	Access::PumpOffers(*Worker, 8.0);
	Access::AcknowledgeOffer(*Worker, 8, 8.1);
	Access::PumpOffers(*Worker, 8.1 + Access::ChatAnswerSeconds() + 0.1);
	TestEqual(TEXT("a plugin that never answers still releases the line"), Access::NextSpeech(*Worker),
		FString(TEXT("Hung")));

	// A line typed behind one the plugins are still running on is not late: the sidecar takes lines
	// one at a time, so it gets its pickup window once the held line closes.
	Worker->RequestChatCommand(TEXT("/vt mexec slow"));
	Worker->RequestChatCommand(TEXT("/vt stop"));
	Access::PumpOffers(*Worker, 30.0);
	Access::AcknowledgeOffer(*Worker, 9, 30.1);
	Access::PumpOffers(*Worker, 32.0);
	TestEqual(TEXT("a line behind a held one waits"), Access::PendingOffers(*Worker), 2);
	Access::AnswerOffer(*Worker, 9, true, 32.5);
	TestEqual(TEXT("it outlives the held line's answer"), Access::PendingOffers(*Worker), 1);
	TestTrue(TEXT("and the sidecar can still take it"), Access::AcknowledgeOffer(*Worker, 10, 32.6));
	Access::AnswerOffer(*Worker, 10, true, 32.7);
	TestEqual(TEXT("neither eaten line reaches the session"), Access::GameplayCommandCount(*Worker), 0);
	Worker->RequestChatCommand(TEXT("/say Busy"));
	Worker->RequestChatCommand(TEXT("/say Behind"));
	Access::PumpOffers(*Worker, 40.0);
	Access::AcknowledgeOffer(*Worker, 11, 40.1);
	Access::PumpOffers(*Worker, 41.0);
	Access::AnswerOffer(*Worker, 11, false, 41.0);
	Access::PumpOffers(*Worker, 41.2);
	TestEqual(TEXT("a line behind gets a fresh pickup window"), Access::GameplayCommandCount(*Worker), 1);
	Access::PumpOffers(*Worker, 41.5);
	TestEqual(TEXT("and releases once it passes unanswered"), Access::GameplayCommandCount(*Worker), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeTellHistoryTest,
	"Mattekar.NativeCore.Gameplay.TellHistory", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeTellHistoryTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	constexpr uint32 Teller = 0x50001001u;
	constexpr uint32 Other = 0x50001002u;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::EnterChatWorld(*Worker);

	TestTrue(TEXT("empty-history shortcuts are consumed locally"),
		Worker->RequestChatCommand(TEXT("/reply hello")) == EAcNativeGameplayResult::Queued &&
		Worker->RequestChatCommand(TEXT("/retell hello")) == EAcNativeGameplayResult::Queued);
	Worker->RequestChatCommand(TEXT("/reply"));
	Worker->RequestChatCommand(TEXT("/rt"));
	const TArray<FAcNativeGameplayText> Notices = Access::GameplayText(*Worker);
	TestTrue(TEXT("retail feedback distinguishes missing text, teller and named recipient; empty retell is silent"),
		Notices.Num() == 3 && Notices[0].ChatType == 0x1A && Notices[0].bScreen &&
		Notices[0].Text == TEXT("Someone must @tell you first!") &&
		Notices[1].Text == TEXT("You must first provide a name using @tell") &&
		Notices[2].Text == TEXT("You must specify the text you wish to say!"));
	TestEqual(TEXT("nothing is sent for a textless or unresolved shortcut"), Access::GameplayCommandCount(*Worker), 0);

	Worker->RequestChatCommand(TEXT("/tell Other Player, first"));
	TestTrue(TEXT("the ordinary explicit tell is sent by name"),
		Access::NextChatAction(*Worker) == AcCore::EncodeTalkDirectByName(9, "first", "Other Player"));
	Access::ReceiveChat(*Worker, Teller, Access::Player, true);
	Access::ReceiveChat(*Worker, Other, 0, false);
	Access::ReceiveChat(*Worker, Other, Teller, true);
	Access::ReceiveChat(*Worker, Access::Player, Access::Player, true);
	Access::ReceiveChat(*Worker, Other, Access::Player, true, true);
	Worker->RequestChatCommand(TEXT("@RP  answer "));
	Access::ReceiveChat(*Worker, Other, Access::Player, true);
	TestTrue(TEXT("reply uses the previous eligible incoming IID at submit"),
		Access::NextChatAction(*Worker) == AcCore::EncodeTalkDirect(9, "answer", Teller));
	Worker->RequestChatCommand(TEXT("/rt again"));
	TestTrue(TEXT("retell still uses the explicit outgoing name"),
		Access::NextChatAction(*Worker) == AcCore::EncodeTalkDirectByName(9, "again", "Other Player"));

	Access::LeaveChatWorld(*Worker);
	Access::EnterChatWorld(*Worker);
	Worker->RequestChatCommand(TEXT("/r hello"));
	Worker->RequestChatCommand(TEXT("@retell hello"));
	TestEqual(TEXT("recipient history cannot send across sessions"), Access::GameplayCommandCount(*Worker), 0);
	TestEqual(TEXT("both missing-history notices are emitted in the next session"),
		Access::GameplayText(*Worker).Num(), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeGroupChatTest,
	"Mattekar.NativeCore.Gameplay.GroupChat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeGroupChatTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::EnterChatWorld(*Worker);
	struct FGroupCase
	{
		const TCHAR* Command;
		uint32 Channel;
	};
	const FGroupCase Groups[] = {
		{TEXT("/f hello"), 0x800u}, {TEXT("/p hello"), 0x2000u}, {TEXT("@MONARCH hello"), 0x4000u},
		{TEXT("/c hello"), 0x1000000u}, {TEXT("/vassal hello"), 0x1000u},
	};
	for (const FGroupCase& Group : Groups)
	{
		TestTrue(Group.Command, Worker->RequestChatCommand(Group.Command) == EAcNativeGameplayResult::Queued &&
			Access::NextChatAction(*Worker) == AcCore::EncodeChannelBroadcast(9, Group.Channel, "hello"));
	}
	TestTrue(TEXT("textless group chat is consumed without sending"),
		Worker->RequestChatCommand(TEXT("/fellowship")) == EAcNativeGameplayResult::Queued &&
		Access::GameplayCommandCount(*Worker) == 0);
	Access::ReceiveChatError(*Worker, 0x50Fu);
	Access::ReceiveChatError(*Worker, 0x414u);
	Access::ReceiveChatError(*Worker, 0x423u);
	Access::ReceiveGroupChat(*Worker, 0x800u, true);
	Access::ReceiveGroupChat(*Worker, 0x2000u, false);
	Access::ReceiveGroupChat(*Worker, 0x2000000u, false);
	Access::ReceiveGroupChat(*Worker, 0x2000000u, true);
	Access::ReceiveGroupChat(*Worker, 0x4000000u, false);
	const TArray<FAcNativeGameplayText> Lines = Access::GameplayText(*Worker);
	if (!TestEqual(TEXT("UI lines come from local prompts and server events"), Lines.Num(), 9))
	{
		return false;
	}
	TestTrue(TEXT("a channel without its own presentation reaches the chat (#5915)"),
		Lines[8].Text == TEXT("B says on the FellowBroadcast channel, \"A\"") && Lines[8].ChatType == 0x08);
	TestTrue(TEXT("empty and server refusals use transient notice presentation"),
		Lines[0].Text == TEXT("You must specify the text you wish to broadcast!") &&
		Lines[1].Text == TEXT("You do not belong to a Fellowship.") &&
		Lines[2].Text == TEXT("You are not in an allegiance!") &&
		Lines[3].Text == TEXT("You can't use that channel.") && Lines[3].ChatType == 0x1A && Lines[3].bScreen);
	TestTrue(TEXT("fellowship reflects an empty-name server echo"),
		Lines[4].Text == TEXT("[Fellowship] You say, \"A\"") && Lines[4].ChatType == 0x13 &&
		Lines[4].SpeakerStart == INDEX_NONE);
	TestTrue(TEXT("patron receives the vassal as a name-only speaker"),
		Lines[5].Text == TEXT("Your vassal B says to you, \"A\"") && Lines[5].ChatType == 0x0A &&
		Lines[5].SpeakerStart == 12 && Lines[5].SpeakerName == TEXT("B") && Lines[5].SpeakerId == 0);
	TestTrue(TEXT("legacy allegiance receipt links the name and uses the Social category"),
		Lines[6].Text == TEXT("[Allegiance Broadcast] B says, \"A\"") && Lines[6].ChatType == 0x0A &&
		Lines[6].SpeakerStart == 23 && Lines[6].SpeakerName == TEXT("B") && Lines[6].SpeakerId == 0 &&
		Lines[6].bChannelBroadcast && !Lines[6].bSpeech);
	TestTrue(TEXT("legacy allegiance echo displays as a single Social line without a link"),
		Lines[7].Text == TEXT("[Allegiance Broadcast] You say, \"A\"") && Lines[7].ChatType == 0x0A &&
		Lines[7].SpeakerStart == INDEX_NONE && Lines[7].bChannelBroadcast && !Lines[7].bSpeech);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalChatTextTest,
	"Mattekar.NativeCore.Gameplay.DecalChatText", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalChatTextTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	using AcDecal::EResult;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::OpenGameplay(*Worker);

	// A plugin's batch: each LF-separated line is one local system line in the plugin's color.
	TestTrue(TEXT("plugin text is shown"),
		Access::ShowDecalText(*Worker, 0x05, 0, TEXT("[VTank] Help:\n  /vt start\r\n\n  /vt stop")) == EResult::Succeeded);
	const TArray<FAcNativeGameplayText> Text = Access::GameplayText(*Worker);
	if (TestEqual(TEXT("blank lines are dropped"), Text.Num(), 3))
	{
		TestEqual(TEXT("first line"), Text[0].Text, FString(TEXT("[VTank] Help:")));
		TestEqual(TEXT("indentation is kept and the CR is trimmed"), Text[1].Text, FString(TEXT("  /vt start")));
		TestEqual(TEXT("the plugin's color is the chat type"), Text[2].ChatType, 0x05u);
		TestFalse(TEXT("plugin text is not speech"), Text[2].bSpeech);
		TestFalse(TEXT("chat text is not a screen notice"), Text[2].bScreen);
	}
	TestEqual(TEXT("plugin text never reaches the server"), Access::GameplayCommandCount(*Worker), 0);

	TestTrue(TEXT("status text is shown"),
		Access::ShowDecalText(*Worker, 0, AcDecal::ChatTextStatus, TEXT("Looting")) == EResult::Succeeded);
	const TArray<FAcNativeGameplayText> WithStatus = Access::GameplayText(*Worker);
	TestTrue(TEXT("status text is a transient screen notice"),
		WithStatus.Num() == 4 && WithStatus[3].ChatType == 0x1Au && WithStatus[3].bScreen);
	TestTrue(TEXT("empty text is refused"), Access::ShowDecalText(*Worker, 0, 0, TEXT("")) == EResult::InvalidArgument);
	TestTrue(TEXT("unknown flags are refused"), Access::ShowDecalText(*Worker, 0, 2, TEXT("x")) == EResult::InvalidArgument);

	// A chat link's click (#5489) goes to the sidecar only with one attached, written by the transport thread.
	TestFalse(TEXT("no sidecar, no link click"), Worker->RequestChatLinkClick(7, TEXT("vt3:setalinco")));
#if PLATFORM_WINDOWS
	if (TestTrue(TEXT("a sidecar channel opens"), Access::OpenDecal(*Worker)))
	{
		const uint32 Before = Access::ProbeRing(*Worker);
		TestTrue(TEXT("with one, the click is queued"), Worker->RequestChatLinkClick(7, TEXT("vt3:setalinco")));
		TestFalse(TEXT("an empty link text is refused"), Worker->RequestChatLinkClick(7, FString()));
		Access::SendChatLinkClicks(*Worker);
		TestEqual(TEXT("and written to the ring once"), Access::ProbeRing(*Worker), Before + 2u);
		Access::SendChatLinkClicks(*Worker);
		TestEqual(TEXT("never twice"), Access::ProbeRing(*Worker), Before + 3u);

		// A plugin's command line no plugin ate (InvokeChatParser): handled as typed, not offered to the plugins again.
		const int32 Commands = Access::GameplayCommandCount(*Worker);
		TestTrue(TEXT("a plugin's command line is handled"),
			Access::RunDecalCommand(*Worker, TEXT(" /myquests ")) == EResult::Succeeded);
		TestEqual(TEXT("as a typed line"), Access::GameplayCommandCount(*Worker), Commands + 1);
		TestEqual(TEXT("never offered to the plugins again"), Access::QueuedOffers(*Worker), 0);
	}
#endif

#if PLATFORM_WINDOWS
	// The channel carries the line after the request header in the same pipe message.
	FAcNativeDecalChannel Channel;
	if (!TestTrue(TEXT("the channel opens"), Channel.Open()))
	{
		return false;
	}
	const FString PipeName = FString(AcDecal::ActionsPrefix) + Channel.GetEndpoint();
	const auto SendMessage = [&PipeName](AcDecal::EAction Action, const TCHAR* Line, int32 ExtraBytes)
	{
		HANDLE Client = CreateFileW(*PipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		if (Client == INVALID_HANDLE_VALUE)
		{
			return static_cast<HANDLE>(nullptr);
		}
		AcDecal::FRequest Request{AcDecal::ActionVersion, 7, Access::Player, Action, 0x05};
		Request.DeadlineMilliseconds = GetTickCount64() + 1000;
		TArray<uint8> Message;
		Message.Append(reinterpret_cast<const uint8*>(&Request), sizeof(Request));
		Message.Append(reinterpret_cast<const uint8*>(Line), FCString::Strlen(Line) * 2 + ExtraBytes);
		DWORD Written = 0;
		WriteFile(Client, Message.GetData(), Message.Num(), &Written, nullptr);
		return Client;
	};
	AcDecal::FRequest Received{};
	uint64 Ticket = 0;
	HANDLE Client = SendMessage(AcDecal::EAction::ChatText, TEXT("Hello from a plugin"), 0);
	TestTrue(TEXT("a ChatText message is received"), Client && Channel.Receive(Received, Ticket));
	TestTrue(TEXT("its request is intact"), Received.Action == AcDecal::EAction::ChatText && Received.First == 0x05u);
	TestEqual(TEXT("its line follows the request"), Channel.GetRequestText(), FString(TEXT("Hello from a plugin")));
	Channel.Reply(Ticket, EResult::Succeeded);
	if (Client)
	{
		CloseHandle(Client);
	}
	Channel.Receive(Received, Ticket); // Notices the closed client and drops the connection.
	Channel.Receive(Received, Ticket); // Listens for the next client.
	Client = SendMessage(AcDecal::EAction::SelectItem, TEXT("x"), 0);
	TestTrue(TEXT("a second client connects"), Client != nullptr);
	TestFalse(TEXT("text after any other request is refused"), Channel.Receive(Received, Ticket));
	if (Client)
	{
		CloseHandle(Client);
	}
	Channel.Close();
#endif
	return true;
}

#if PLATFORM_WINDOWS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalSelectionTest,
	"Mattekar.NativeCore.Gameplay.DecalSelection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalSelectionTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("native Decal endpoint opens"), Access::OpenDecalSelection(*Worker)))
	{
		return false;
	}
	const FString RingName = FString(AcDecal::MessagesPrefix) + Worker->GetDecalEndpoint();
	HANDLE Mapping = OpenFileMappingW(FILE_MAP_READ, false, *RingName);
	if (!TestTrue(TEXT("reader opens the same ring"), Mapping != nullptr))
	{
		return false;
	}
	ON_SCOPE_EXIT { CloseHandle(Mapping); };
	const auto* Ring = static_cast<const AcDecal::FNativeMessageSection*>(
		MapViewOfFile(Mapping, FILE_MAP_READ, 0, 0, sizeof(AcDecal::FNativeMessageSection)));
	if (!TestTrue(TEXT("reader maps the ring"), Ring != nullptr))
	{
		return false;
	}
	ON_SCOPE_EXIT { UnmapViewOfFile(Ring); };
	AcMessageRingReader Reader{};
	AcMessageRecord Record{};
	uint8 Bytes[128]{};
	const auto Read = [&]
	{
		return AcMessageRing_ReadNextSized(&Ring->Header, Ring->Data, AcDecal::NativeMessageDataBytes, &Reader, &Record,
			Bytes, sizeof(Bytes));
	};

	Access::Inbound(*Worker, {AcCore::CreateObjectMessageType, Access::Board, 0x11,
		AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup,
		0x400, 0x12340001, 0, 0, 0, 0x3F800000, 0, 0, 0, 0x02000001, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
	Worker->SetSelection(Access::Board);
	Worker->RequestChatCommand(TEXT("/vt testmonster"));
	Access::TickDecal(*Worker, 1.0);
	AcDecal::FNotice Notice{};
	if (!TestTrue(TEXT("the chat offer reaches the ring"), Read() == AC_MESSAGE_READ_RECORD &&
		Record.direction == AcDecal::LocalNoticeDirection && Record.payload_bytes > sizeof(Notice)))
	{
		return false;
	}
	FMemory::Memcpy(&Notice, Bytes, sizeof(Notice));
	TestTrue(TEXT("the offer is a chat command"), Notice.Kind == AcDecal::ENotice::ChatCommand);
	TestEqual(TEXT("UI selection is visible at the chat offer"), static_cast<uint32>(Ring->SelectedObjectId), Access::Board);
	TestEqual(TEXT("selection publishes without consuming ring space"), Read(), AC_MESSAGE_READ_NONE);
	Worker->SetSelection(0);
	Access::TickDecal(*Worker, 1.2);
	TestEqual(TEXT("the UI clear is published"), static_cast<uint32>(Ring->SelectedObjectId), 0u);
	const AcDecal::FReply Reply = Access::ExchangeDecalRequest(*Worker, {AcDecal::ActionVersion, 1, Access::Player,
		AcDecal::EAction::SelectItem, Access::Board});
	TestTrue(TEXT("plugin selection succeeds"), Reply.Result == AcDecal::EResult::Succeeded);
	TestEqual(TEXT("plugin selection publishes its object"), static_cast<uint32>(Ring->SelectedObjectId), Access::Board);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalAppraiseTest,
	"Mattekar.NativeCore.Gameplay.DecalAppraise", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalAppraiseTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	using AcDecal::EResult;
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Decal appraisal peer"), FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetIp(0x7F000001u);
	Address->SetPort(0);
	if (!TestTrue(TEXT("loopback peer binds"), Peer && Peer->Bind(*Address) && Peer->SetNonBlocking(true)))
	{
		return false;
	}
	Peer->GetAddress(*Address);
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("native transport and pipe open"),
		Access::ConnectDecalAppraisal(*Worker, *Destination, static_cast<uint16>(Address->GetPort()))))
	{
		return false;
	}
	const auto RequestAppraise = [&](uint32 RequestId, uint32 PlayerId, uint32 ObjectId)
	{
		return Access::ExchangeDecalRequest(*Worker, {AcDecal::ActionVersion, RequestId, PlayerId,
			AcDecal::EAction::Appraise, ObjectId});
	};

	constexpr uint32 Object = 0x80003412u;
	const AcDecal::FReply Accepted = RequestAppraise(7, Access::Player, Object);
	TestTrue(TEXT("the pipe acknowledges transport acceptance"), Accepted.RequestId == 7
		&& Accepted.PlayerId == Access::Player && Accepted.Result == EResult::Succeeded);
	uint8 Datagram[512]{};
	int32 Read = 0;
	const uint32 Expected[] = {0xF7B1, 1, 0x00C8, Object};
	TestTrue(TEXT("the loopback peer receives the exact GameAction"), Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
		&& Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= static_cast<int32>(sizeof(Expected))
		&& FMemory::Memcmp(Datagram + Read - sizeof(Expected), Expected, sizeof(Expected)) == 0);
	TestTrue(TEXT("zero object id is rejected"), RequestAppraise(8, Access::Player, 0).Result == EResult::InvalidArgument);
	TestTrue(TEXT("stale character is rejected"), RequestAppraise(9, Access::Player + 1, Object).Result == EResult::StaleSession);
	TestEqual(TEXT("only the accepted action advances the sequence"), Access::LastActionSequence(*Worker), 1u);
	uint32 Pending = 0;
	TestFalse(TEXT("rejected requests send no datagrams"), Peer->HasPendingData(Pending));
	TestEqual(TEXT("appraisal leaves selection alone"), Access::DecalSelection(*Worker), Access::Board);

	Access::IdentifyPlayer(*Worker);
	Access::NoHouseReply(*Worker);
	TestTrue(TEXT("an empty UI selection cannot be appraised"), Worker->RequestAppraise(0) == EAcNativeGameplayResult::Unavailable);
	TestTrue(TEXT("the UI queues an appraisal"), Worker->RequestAppraise(Object) == EAcNativeGameplayResult::Queued);
	TestEqual(TEXT("enqueue does not allocate a wire sequence"), Access::LastActionSequence(*Worker), 1u);
	Access::PumpGameplay(*Worker);
	const uint32 ExpectedUi[] = {0xF7B1, 2, 0x00C8, Object};
	TestTrue(TEXT("the UI sends the same GameAction with the next sequence"),
		Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
		&& Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= static_cast<int32>(sizeof(ExpectedUi))
		&& FMemory::Memcmp(Datagram + Read - sizeof(ExpectedUi), ExpectedUi, sizeof(ExpectedUi)) == 0);

	uint32 Cursor = ~0u;
	uint32 Dropped = 0;
	TArray<FAcNativeUiEvent> Events;
	Worker->ReadUiEvents(Cursor, Events, Dropped);
	Access::Inbound(*Worker, {0xF7B0, Access::Player + 1, 7, 0x00C9, Object, 0, 0});
	Access::Inbound(*Worker, {0xF7B0, Access::Player, 8, 0x01CB, Object});
	Worker->ReadUiEvents(Cursor, Events, Dropped);
	TestEqual(TEXT("AppraiseDone publishes no appraisal"), Events.Num(), 0);
	Access::Inbound(*Worker, {0xF7B0, Access::Player, 9, 0x00C9, Object, 1, 1, 0x00080001, 19, 0});
	Access::Inbound(*Worker, {0xF7B0, Access::Player, 10, 0x00C9, Object, 1, 1}); // Truncated table.
	Access::Inbound(*Worker, {0xF7B0, Access::Player, 11, 0x00C9, Object, 0, 0});
	Worker->ReadUiEvents(Cursor, Events, Dropped);
	if (TestEqual(TEXT("only complete replies for this player publish"), Events.Num(), 2))
	{
		const FAcNativeAppraisalRef* SuccessEvent = std::get_if<FAcNativeAppraisalRef>(&Events[0].Payload);
		const FAcNativeAppraisalRef* FailureEvent = std::get_if<FAcNativeAppraisalRef>(&Events[1].Payload);
		const FAcNativeAppraisal* Success = SuccessEvent ? &SuccessEvent->Get() : nullptr;
		const FAcNativeAppraisal* Failure = FailureEvent ? &FailureEvent->Get() : nullptr;
		TestTrue(TEXT("the successful reply preserves target identity and present zero value"),
			Success && Success->ObjectId == Object && Success->Profile.WireSuccess == 1 &&
			Success->Profile.Integers.Entries.count(19) == 1 && Success->Profile.Integers.Entries.at(19) == 0);
		TestTrue(TEXT("a negative reply also reaches the UI"),
			Failure && Failure->ObjectId == Object && Failure->Profile.WireSuccess == 0);
	}
	TestEqual(TEXT("no replies dropped"), Dropped, 0u);
	return true;
}

static bool WriteAutorunMovementDat(const std::filesystem::path& Folder)
{
	using AcCoreTest::AppendWords;
	using AcCoreTest::WriteMovementDat;
	constexpr uint32 Setup = FAcNativeRouteTestAccess::MovementSetup;
	constexpr uint32 Animation = 0x03000001;
	constexpr uint32 MotionTable = 0x09000001;
	constexpr uint32 Style = 0x8000003D;
	constexpr uint32 Block = (FAcNativeRouteTestAccess::MovementCell & 0xFFFF0000) | 0xFFFF;
	constexpr uint32 One = 0x3F800000;
	constexpr uint32 Half = 0x3F000000;
	constexpr uint32 Quarter = 0x3E800000;
	constexpr uint32 Thirty = 0x41F00000;
	std::map<uint32_t, std::vector<uint8>> Portal{{Setup, {}}, {Animation, AcCoreTest::MakeUnposedAnimation(Animation)},
		{MotionTable, {}}, {0x0E000003, {}}, {0x0E000004, {}}, {0x0E000018, {}}, {0x13000000, {}}};
	AppendWords(Portal[Setup], {Setup, 0, 0, 0, 0, 0, 0, 1, 0, 0, Quarter, Quarter, One, Quarter, Half, Half});
	Portal[Setup].resize(Portal[Setup].size() + 32); // Sorting and selection spheres.
	AppendWords(Portal[Setup], {0, Animation, 0, MotionTable, 0, 0});
	AppendWords(Portal[MotionTable], {MotionTable, Style, 1, Style, AcCore::MotionCommand::Ready, 3,
		0x003D0003, 1, Animation, 0, 0, Thirty,
		0x003D0005, 0x00010001, Animation, 0, 0, Thirty, 0, One, 0,
		0x003D0007, 0x00010001, Animation, 0, 0, Thirty, 0, One, 0, 0, 0});
	AppendWords(Portal[0x0E000003], {0x0E000003});
	Portal[0x0E000003].resize(4 + 18 * 4);
	AppendWords(Portal[0x0E000004], {0x0E000004, 0});
	AppendWords(Portal[0x0E000018], {0x0E000018});
	Portal[0x0E000018].resize(4 + 12 * 4);
	AppendWords(Portal[0x13000000], {0x13000000, 1, 3, 0});
	Portal[0x13000000].resize(16 + 32 + 256 * 4);
	std::map<uint32_t, std::vector<uint8>> Cells{{Block, {}}};
	AppendWords(Cells[Block], {Block, 0});
	Cells[Block].resize(252);
	return WriteMovementDat(Folder / "client_portal.dat", Portal) && WriteMovementDat(Folder / "client_cell_1.dat", Cells);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalAutorunTest,
	"Mattekar.NativeCore.Gameplay.DecalAutorun", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalAutorunTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	using AcDecal::EResult;
	const FString SavedDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	const FString FixtureDirectory = SavedDirectory / TEXT("Automation") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const std::filesystem::path Folder(*FixtureDirectory);
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove(Folder / "client_portal.dat", Error);
		std::filesystem::remove(Folder / "client_cell_1.dat", Error);
		std::filesystem::remove(Folder, Error);
	};
	std::error_code DirectoryError;
	if (!TestTrue(TEXT("the flat movement DATs are written"),
		std::filesystem::create_directories(Folder, DirectoryError) && WriteAutorunMovementDat(Folder)))
	{
		return false;
	}

	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	if (!TestTrue(TEXT("the sidecar pipe opens"), Access::OpenDecal(*Worker)))
	{
		return false;
	}
	if (!TestTrue(TEXT("the fixture player starts grounded"), Access::OpenAutorunMovement(*Worker, Folder, 1.0)))
	{
		return false;
	}
	Access::TakeDecalMovementReport(*Worker); // Drain the initial movement report.

	const auto SetAutorun = [&](uint32 RequestId, uint32 PlayerId, uint32 Mode, uint32 Reserved = 0)
	{
		return Access::ExchangeDecalRequest(*Worker, {AcDecal::ActionVersion, RequestId, PlayerId,
			AcDecal::EAction::SetAutorun, Mode, Reserved});
	};
	TestTrue(TEXT("invalid values are refused"), SetAutorun(1, Access::Player, 2).Result == EResult::InvalidArgument);
	TestTrue(TEXT("reserved words must be zero"), SetAutorun(2, Access::Player, 1, 1).Result == EResult::InvalidArgument);
	TestTrue(TEXT("stale players cannot start"), SetAutorun(3, Access::Player + 1, 1).Result == EResult::StaleSession);
	const AcCore::FPlayerMovementSnapshot Idle = Access::AdvanceDecalMovement(*Worker, 1.01);
	TestEqual(TEXT("refused requests leave the interpreter idle"), Idle.Movement.Forward.Command, AcCore::MotionCommand::Ready);
	const AcDecal::FReply Started = SetAutorun(4, Access::Player, 1);
	TestTrue(TEXT("the start is acknowledged"), Started.Result == EResult::Succeeded && Started.RequestId == 4);
	const AcCore::FPlayerMovementSnapshot StartedMoving = Access::AdvanceDecalMovement(*Worker, 1.02);
	TestEqual(TEXT("the interpreter runs forward after the request pipe closes"),
		StartedMoving.Movement.Forward.Command, AcCore::MotionCommand::RunForward);
	TestTrue(TEXT("start emits a movement report"), Access::TakeDecalMovementReport(*Worker));
	TestTrue(TEXT("starting from the same process is idempotent"), SetAutorun(5, Access::Player, 1).Result == EResult::Succeeded);
	const AcCore::FPlayerMovementSnapshot Running = Access::AdvanceDecalMovement(*Worker, 1.12);
	TestTrue(TEXT("the player advances across the flat cell"), Running.Position.Origin.Y > Idle.Position.Origin.Y);
	TestTrue(TEXT("the process can stop"), SetAutorun(6, Access::Player, 0).Result == EResult::Succeeded);
	const AcCore::FPlayerMovementSnapshot Stopped = Access::AdvanceDecalMovement(*Worker, 1.13);
	TestEqual(TEXT("stop releases the interpreter on the next frame"), Stopped.Movement.Forward.Command, AcCore::MotionCommand::Ready);
	TestTrue(TEXT("stop emits a movement report"), Access::TakeDecalMovementReport(*Worker));
	TestTrue(TEXT("stopping again is idempotent"), SetAutorun(7, Access::Player, 0).Result == EResult::Succeeded);
	TestEqual(TEXT("configuration requests do not consume a gameplay sequence"), Access::LastActionSequence(*Worker), 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeWorldNameTest,
	"Mattekar.NativeCore.Gameplay.WorldNameQuery", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeWorldNameTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	constexpr uint32 Sword = 0x80001234;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	FAcNativeWorldName Answer;
	TestFalse(TEXT("nothing is named out of world"), Worker->QueryWorldName(Sword, Answer));
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	// A dropped "Sword": placed, item type 1 (a melee weapon), no description flags (#5706).
	TestTrue(TEXT("the sword decodes"), Access::ConsumeIntoWorld(*Worker, {
		AcCore::CreateObjectMessageType, Sword, 0x11,
		AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup, 0,
		0xA9B40019, 0, 0, 0, 0x3F800000u, 0, 0, 0, 0x02000001, 0, 0, 0, 0, 1,
		0, 0x77530005, 0x0064726F, 1, 1, 0}));
	TestTrue(TEXT("a placed object is answered"), Worker->QueryWorldName(Sword, Answer));
	TestEqual(TEXT("with its name"), Answer.Name, FString(TEXT("Sword")));
	TestEqual(TEXT("and its item type"), Answer.ItemType, 1u);
	TestFalse(TEXT("an object the world does not hold is not"), Worker->QueryWorldName(Sword + 1, Answer));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalCombatModeTest,
	"Mattekar.NativeCore.Gameplay.DecalCombatMode", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalCombatModeTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	using AcDecal::EResult;
	const FString SavedDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	const std::filesystem::path Folder(*(SavedDirectory / TEXT("Automation") / FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove(Folder / "client_portal.dat", Error);
		std::filesystem::remove(Folder / "client_cell_1.dat", Error);
		std::filesystem::remove(Folder, Error);
	};
	std::error_code DirectoryError;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	// A grounded bare-handed player at peace: no properties, so its combat mode is the default.
	if (!TestTrue(TEXT("the player is in world with the sidecar pipe open"),
		std::filesystem::create_directories(Folder, DirectoryError) && WriteAutorunMovementDat(Folder)
		&& Access::OpenDecal(*Worker) && Access::OpenAutorunMovement(*Worker, Folder, 1.0)))
	{
		return false;
	}
	Access::SeedMagicSnapshot(*Worker);

	const auto SetCombatMode = [&](uint32 RequestId, uint32 PlayerId, uint32 Mode, uint32 Reserved = 0)
	{
		return Access::ExchangeDecalRequest(*Worker, {AcDecal::ActionVersion, RequestId, PlayerId,
			AcDecal::EAction::SetCombatMode, Mode, Reserved}).Result;
	};
	TestTrue(TEXT("a value that names no stance is invalid"), SetCombatMode(1, Access::Player, 3) == EResult::InvalidArgument);
	TestTrue(TEXT("reserved words must be zero"), SetCombatMode(2, Access::Player, 2, 1) == EResult::InvalidArgument);
	TestTrue(TEXT("a stale player is refused"), SetCombatMode(3, Access::Player + 1, 2) == EResult::StaleSession);
	TestTrue(TEXT("asking for the current stance changes nothing"), SetCombatMode(4, Access::Player, 1) == EResult::Succeeded);
	TestTrue(TEXT("magic needs a held caster"), SetCombatMode(5, Access::Player, 8) == EResult::Refused);
	TestTrue(TEXT("bare hands can enter melee"), SetCombatMode(6, Access::Player, 2) == EResult::Succeeded);
	TestTrue(TEXT("asking again while it waits is accepted"), SetCombatMode(7, Access::Player, 2) == EResult::Succeeded);
	TestTrue(TEXT("another stance waits for the first"), SetCombatMode(8, Access::Player, 1) == EResult::Busy);
	return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeBurdenRefreshTest,
	"Mattekar.NativeCore.Gameplay.Inventory.BurdenRefresh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeBurdenRefreshTest::RunTest(const FString& Parameters)
{
	// #5707: a Strength change alone moves the carrying capacity, so the inventory republishes without an
	// inventory change.
	using Access = FAcNativeRouteTestAccess;
	constexpr uint32 Player = Access::Player;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::IdentifyPlayer(*Worker);
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	// A PlayerDescription with int 5 (the load, 2000) and Strength alone: initial level 100, no ranks.
	Access::Inbound(*Worker, {0xF7B0, Player, 1, 0x13, 0x01, 1, 1u | (8u << 16), 5, 2000, 0x001, Player, 0x01,
		0, 100, 0, 0, 0, 0, 0, 0});
	TUniquePtr<AcInventorySnapshot> Snapshot = MakeUnique<AcInventorySnapshot>();
	uint32 Revision = 0;
	if (!TestTrue(TEXT("the inventory publishes"), Worker->CopyInventory(Revision, *Snapshot)))
	{
		return false;
	}
	TestEqual(TEXT("the capacity is Strength x 150"), Snapshot->header.maximum_burden, 15000u);
	TestFalse(TEXT("nothing new to publish"), Worker->CopyInventory(Revision, *Snapshot));

	// A private Strength update (0x02E3): timestamp, attribute 1, then ranks, initial level and experience.
	TArray<uint8> Update;
	const auto Put = [&Update](uint32 Word) { Update.Append(reinterpret_cast<const uint8*>(&Word), sizeof(Word)); };
	Put(0x02E3);
	Update.Add(2);
	Put(1);
	Put(0);
	Put(120);
	Put(0);
	Access::InboundBytes(*Worker, Update);
	TestTrue(TEXT("a Strength change republishes"), Worker->CopyInventory(Revision, *Snapshot));
	TestEqual(TEXT("with the new capacity"), Snapshot->header.maximum_burden, 18000u);
	TestEqual(TEXT("and the same load"), Snapshot->header.current_burden, 2000u);

	Access::InboundBytes(*Worker, Update);
	TestFalse(TEXT("the same Strength again publishes nothing"), Worker->CopyInventory(Revision, *Snapshot));
	return true;
}

#endif
