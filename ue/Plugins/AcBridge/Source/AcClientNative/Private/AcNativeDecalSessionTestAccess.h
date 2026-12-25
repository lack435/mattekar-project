#pragma once

// The session-worker test access the native Decal session tests share
// (AcNativeDecalSessionTests.cpp, AcNativeDecalSalvageTests.cpp).

#include "AcNativeSessionWorker.h"

#include "AcCore/AcCombatGameplay.h"
#include "AcNativeDecalChannel.h"
#include "AcNativeServerDialogSnapshot.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "ac_bridge_protocol.h"
#include "ac_server_dialog_policy.h"

#include <initializer_list>
#include <limits>

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "ac_decal_message_ring.h"
#include "Windows/HideWindowsPlatformTypes.h"
#endif

using FAcNativeDecalSessionTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeDecalSessionTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeDecalSessionTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker(bool bHostActive)
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Worker->GameplayCommands.Open();
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		Worker->Decal = MakeUnique<FAcNativeDecalChannel>();
		Worker->DecalEndpoint = TEXT("1.fixture");
		Worker->SetDecalHostActive(bHostActive);
		return Worker;
	}

	static int32 QueuedOffers(const FAcNativeSessionWorker& Worker) { return Worker.QueuedChatOffers.Num(); }
	static float DesiredAttackPower(const FAcNativeSessionWorker& Worker)
	{
		return Worker.Combat.MakeBar(AcCore::ECombatMode::Melee, 0.0, 0, std::nullopt).desired_power;
	}
	static void PublishSliderPower(FAcNativeSessionWorker& Worker, float Power) { Worker.Decal->PublishRequestedAttackPower(Power); }
	static void ResetCharacter(FAcNativeSessionWorker& Worker) { Worker.ResetCharacterLocked(); }
	static int32 GameplayCommandCount(const FAcNativeSessionWorker& Worker) { return Worker.GameplayCommands.Num(); }
	static AcDecal::EResult Fellowship(FAcNativeSessionWorker& Worker, const AcDecal::FRequest& Request)
	{
		return Worker.SendDecalFellowship(Request);
	}
	static bool AddKnownFellowshipTarget(FAcNativeSessionWorker& Worker)
	{
		const uint32 Words[] = {0xF745, 0x50004321, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0};
		AcCore::FInboundMessage Message;
		return Worker.WorldState.Consume(reinterpret_cast<const uint8*>(Words), sizeof(Words), Message, 5.0)
			== AcCore::EInboundDecode::Decoded;
	}
	static bool HasFellowship(const FAcNativeSessionWorker& Worker) { return Worker.WorldState.GetFellowship().Profile.has_value(); }

	/** A fellowship-style server question (type 7) whose ring record is RecordSequence. */
	static void Question(FAcNativeSessionWorker& Worker, uint32 Context, uint32 RecordSequence)
	{
		const uint32 Words[] = {0xF7B0, Player, 1, 0x0274, 7, Context, 0x3F410002}; // "A?"
		Worker.ObserveConfirmation(reinterpret_cast<const uint8*>(Words), sizeof(Words), 5.0, RecordSequence);
	}

	static bool QuestionShown(const FAcNativeSessionWorker& Worker, uint32& InOutRevision)
	{
		FAcNativeServerDialogSnapshot Snapshot;
		return Worker.CopyServerDialogs(InOutRevision, Snapshot) &&
			AcServerDialog_FindOpen(Snapshot, Snapshot.latest_serial) != nullptr;
	}

#if PLATFORM_WINDOWS
	/** A session at the character list with an open endpoint, no character logged in. */
	static TUniquePtr<FAcNativeSessionWorker> MakeCharacterListWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->Update.Characters = {
			FAcNativeCharacter{0x50000001u, TEXT("Able"), 0, false},
			FAcNativeCharacter{0x50000002u, TEXT("Greyed"), 3600, false},
			FAcNativeCharacter{0x50000003u, TEXT("Gone"), 0, true},
		};
		Worker->Publish(EAcNativeSessionPhase::CharacterList);
		Worker->Decal = MakeUnique<FAcNativeDecalChannel>();
		if (!Worker->Decal->Open())
		{
			return nullptr;
		}
		Worker->DecalEndpoint = Worker->Decal->GetEndpoint();
		Worker->SetDecalHostActive(true);
		return Worker;
	}

	static FString Endpoint(const FAcNativeSessionWorker& Worker) { return Worker.DecalEndpoint; }
	/** The item action sent and awaiting the server, as the session publishes it for Decal's BusyState. */
	static void PublishPendingItem(FAcNativeSessionWorker& Worker, AcCore::EInventoryActionType Type, uint32 ItemId)
	{
		Worker.PendingInventory.Type = Type;
		Worker.PendingInventoryItem = ItemId;
		Worker.PublishDecalBusyState();
	}

	static bool ConnectSalvageTransport(FAcNativeSessionWorker& Worker, FInternetAddr& Destination, uint16 Port)
	{
		Worker.Socket = Worker.Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Decal salvage client"),
			FNetworkProtocolTypes::IPv4);
		Worker.SendAddress = &Destination;
		if (!Worker.Socket || !Worker.Decal->Open())
		{
			return false;
		}
		Worker.DecalEndpoint = Worker.Decal->GetEndpoint();

		// Synthetic connect request and confirmation. Only gameplay enters the loopback socket.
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

	/** A session in the world whose game transport sends to Peer, a bound loopback socket. */
	struct FLoopbackSession
	{
		FUniqueSocket Peer;
		TSharedPtr<FInternetAddr> Destination;
		TUniquePtr<FAcNativeSessionWorker> Worker; // Last: it holds Destination.
	};
	static bool OpenLoopbackSession(FLoopbackSession& Out)
	{
		ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		Out.Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Decal test peer"), FNetworkProtocolTypes::IPv4);
		const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		Address->SetIp(0x7F000001u);
		Address->SetPort(0);
		if (!Out.Peer || !Out.Peer->Bind(*Address) || !Out.Peer->SetNonBlocking(true))
		{
			return false;
		}
		Out.Peer->GetAddress(*Address);
		Out.Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		Out.Worker = MakeWorker(true);
		return ConnectSalvageTransport(*Out.Worker, *Out.Destination, static_cast<uint16>(Address->GetPort()));
	}
	static void SalvageInbound(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0);
	}

	static void PumpGameplay(FAcNativeSessionWorker& Worker, double Now = 5.0) { Worker.PumpGameplay(Now); }
	/** A self spell (Flags 0x08) with one component, as casting_gameplay_test builds it. */
	static void LoadSelfSpell(FAcNativeSessionWorker& Worker, uint32 SpellId)
	{
		Worker.SpellDat.Spells[SpellId].Flags = 0x08;
		Worker.SpellDat.Spells[SpellId].Formula.front() = 1;
		Worker.SpellDat.ComponentClasses[1] = 123;
		Worker.bSpellDatReady = true;
	}
	/** The player's combat mode, as a sent stance change or the server's CombatMode quality leaves it. */
	static bool SetCombatMode(FAcNativeSessionWorker& Worker, AcCore::ECombatMode Mode)
	{
		return AcCore::SetSentPlayerCombatMode(Worker.WorldState, Mode);
	}
	/** The stance key, applied by the gameplay pump: the request waits there for the combat pump to send it. */
	static bool ToggleStance(FAcNativeSessionWorker& Worker)
	{
		if (Worker.RequestCombat({EAcNativeCombatInputKind::Toggle}) != EAcNativeGameplayResult::Queued)
		{
			return false;
		}
		Worker.PumpGameplay(5.0);
		return true;
	}
	/** The player's cast as the spell bar queues it, through the gameplay pump. */
	static bool QueueSpellCast(FAcNativeSessionWorker& Worker, uint32 SpellId)
	{
		if (Worker.RequestSpellCast(SpellId) != EAcNativeGameplayResult::Queued)
		{
			return false;
		}
		Worker.PumpGameplay(5.0);
		return true;
	}
	/** The spell the session last sent and has not yet seen a UseDone for, 0 for none. */
	static uint32 CastAwaitingDone(const FAcNativeSessionWorker& Worker) { return Worker.CastAwaitingDone; }
	/** The newest gameplay notice in the UI ring, empty for none. */
	static FString LastNotice(const FAcNativeSessionWorker& Worker)
	{
		const FAcNativeGameplayText* Text = Worker.UiEvents.IsEmpty() ? nullptr :
			std::get_if<FAcNativeGameplayText>(&Worker.UiEvents.Last().Payload);
		return Text ? Text->Text : FString();
	}

	/** One request through the endpoint's pipe, as the plugin host sends it, and the session's answer. */
	static void PumpEndpoint(FAcNativeSessionWorker& Worker, double Now = 5.0)
	{
		if (Worker.Phase == EAcNativeSessionPhase::InWorld)
		{
			if (Worker.bAwaitingLogoff)
			{
				Worker.PumpRequests(Now);
			}
			else
			{
				Worker.HandleDecalRequest(Now);
			}
		}
		else
		{
			Worker.PumpDecalPreWorld();
		}
	}

	static AcDecal::EResult ExchangeRequest(FAcNativeSessionWorker& Worker, AcDecal::FRequest Request, double Now = 5.0,
		const FString& Text = FString(), uint32* OutDetail = nullptr)
	{
		PumpEndpoint(Worker, Now);
		const FString Pipe = FString(AcDecal::ActionsPrefix) + Worker.Decal->GetEndpoint();
		const HANDLE Client = CreateFileW(*Pipe, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		if (Client == INVALID_HANDLE_VALUE)
		{
			return AcDecal::EResult{};
		}
		Request.RequestId = ++NextRequest;
		Request.DeadlineMilliseconds = GetTickCount64() + 1000;
		AcDecal::FReply Reply{};
		DWORD Written = 0;
		DWORD Read = 0;
		// A text request's UTF-16LE line or name follows the fixed request.
		TArray<uint8> Message;
		Message.Append(reinterpret_cast<const uint8*>(&Request), sizeof(Request));
		const FTCHARToUTF16 Units(*Text);
		Message.Append(reinterpret_cast<const uint8*>(Units.Get()), Units.Length() * sizeof(UTF16CHAR));
		if (WriteFile(Client, Message.GetData(), Message.Num(), &Written, nullptr) && Written == static_cast<DWORD>(Message.Num()))
		{
			PumpEndpoint(Worker, Now);
			DWORD Available = 0;
			if (!PeekNamedPipe(Client, nullptr, 0, nullptr, &Available, nullptr) || Available != sizeof(Reply)
				|| !ReadFile(Client, &Reply, sizeof(Reply), &Read, nullptr))
			{
				Reply = {};
			}
		}
		CloseHandle(Client);
		PumpEndpoint(Worker, Now);
		if (OutDetail)
		{
			*OutDetail = Reply.Detail;
		}
		return Reply.Result;
	}

	/** The player's options as an empty description leaves them. */
	static void BeginPlayerState(FAcNativeSessionWorker& Worker) { Worker.PlayerState.emplace(AcCore::FPlayerDescriptionOptions{}); }
	static uint32 NextActionSequence(const FAcNativeSessionWorker& Worker) { return Worker.LastActionSequence.load() + 1u; }

	static AcDecal::EResult Exchange(FAcNativeSessionWorker& Worker, AcDecal::EAction Action, uint32 PlayerId,
		uint32 First, uint32 Second = 0, double Now = 5.0)
	{
		AcDecal::FRequest Request{};
		Request.PlayerId = PlayerId;
		Request.Action = Action;
		Request.First = First;
		Request.Second = Second;
		return ExchangeRequest(Worker, Request, Now);
	}

	/** The player's own local crafting question (a mana drain's or salvage's "Are you sure"), if one is up. */
	static FString LocalCraftQuestion(const FAcNativeSessionWorker& Worker)
	{
		return Worker.CraftingPrompt.bActive && !Worker.CraftingPrompt.bServerChance && Worker.LocalCraftConfirmation ?
			Worker.CraftingPrompt.Text : FString();
	}

	static uint32 RequestedCharacter(const FAcNativeSessionWorker& Worker) { return Worker.RequestedCharacter.load(); }
	static void SetPhase(FAcNativeSessionWorker& Worker, EAcNativeSessionPhase Phase) { Worker.Publish(Phase); }
	static void StartEntry(FAcNativeSessionWorker& Worker)
	{
		Worker.SelectedId = Player;
		Worker.Publish(EAcNativeSessionPhase::Entering);
	}
	static void EnterWorld(FAcNativeSessionWorker& Worker)
	{
		Worker.PlayerId = Player;
		Worker.GameplayCommands.Open();
		Worker.ApplicationDeadline = 100.0;
		Worker.Publish(EAcNativeSessionPhase::InWorld);
	}
	static bool IsLogoffRequested(const FAcNativeSessionWorker& Worker) { return Worker.bCharacterLogoffRequested.load(); }
	static void AwaitLogoffServer(FAcNativeSessionWorker& Worker) { Worker.bAwaitingLogoff = true; }
	static uint32 QueueServerText(FAcNativeSessionWorker& Worker, TCHAR Letter, double Now)
	{
		const uint32 Words[] = {0xF7E0, (static_cast<uint32>(Letter) << 16) | 1u, 3};
		FAcNativeGameplayText Text;
		Text.Text.AppendChar(Letter);
		Worker.PublishServerChatLocked({MoveTemp(Text)}, reinterpret_cast<const uint8*>(Words), sizeof(Words), Now);
		return Worker.NextServerChatOfferSequence;
	}
	static void TickServerText(FAcNativeSessionWorker& Worker, double Now) { Worker.ReleaseServerChatOffers(Now); }
	/** A line the session prints with no server message in Decal's form (#7502), and the offer sequence after it. */
	static uint32 QueueLine(FAcNativeSessionWorker& Worker, FAcNativeGameplayText Text, double Now)
	{
		Worker.PublishServerChatLocked({MoveTemp(Text)}, nullptr, 0, Now);
		return Worker.NextServerChatOfferSequence;
	}
	static uint32 CombatText(FAcNativeSessionWorker& Worker, uint32 Type, TCHAR Letter, double Now, uint32 Target = Player)
	{
		const uint32 Words[] = {0xF7B0, Target, 1, Type, (static_cast<uint32>(Letter) << 16) | 1u};
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words), sizeof(Words), 0, Now);
		return Worker.NextServerChatOfferSequence;
	}
	static void CombatPacket(FAcNativeSessionWorker& Worker, const uint8* Bytes, size_t Size, double Now)
	{
		Worker.HandleMessage(Bytes, Size, 0, Now);
	}
	static uint32 LastServerChatOffer(const FAcNativeSessionWorker& Worker) { return Worker.NextServerChatOfferSequence; }
	static TArray<FAcNativeCombatFeedback> CombatFeedback(const FAcNativeSessionWorker& Worker)
	{
		TArray<FAcNativeCombatFeedback> Feedback;
		for (const FAcNativeUiEvent& Event : Worker.UiEvents)
		{
			if (const FAcNativeCombatFeedback* Combat = std::get_if<FAcNativeCombatFeedback>(&Event.Payload))
			{
				Feedback.Add(*Combat);
			}
		}
		return Feedback;
	}
	static TArray<FString> ServerLines(const FAcNativeSessionWorker& Worker)
	{
		TArray<FString> Lines;
		for (const FAcNativeUiEvent& Event : Worker.UiEvents)
		{
			if (const FAcNativeGameplayText* Text = std::get_if<FAcNativeGameplayText>(&Event.Payload))
			{
				Lines.Add(Text->Text);
			}
		}
		return Lines;
	}
	static inline uint32 NextRequest = 0;
#endif
};
