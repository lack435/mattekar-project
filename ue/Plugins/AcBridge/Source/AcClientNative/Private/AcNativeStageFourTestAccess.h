#pragma once

// The session-worker test access the native stage four tests share
// (AcNativeStageFourTests.cpp, AcNativeStageFourDecalTests.cpp).

#include "AcNativeSessionWorker.h"

#include "AcCore/AcCommunicationEvents.h"
#include "AcNativeDecalChannel.h"
#include "AcNativeSpellbook.h"
#include "HAL/PlatformTime.h"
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
