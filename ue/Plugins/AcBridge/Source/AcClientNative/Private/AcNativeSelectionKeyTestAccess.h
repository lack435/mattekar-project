#pragma once

#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcMagicCombatEvents.h"
#include "AcNativeGameplay.h"
#include "AcNativeUiEvent.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeLock.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

#include <string_view>
#include <vector>

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

/** What the selection and combat target tests reach into the worker for. */
using FAcNativeSelectionKeyTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeSelectionKeyTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeSelectionKeyTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		return Worker;
	}

	static void SetPhase(FAcNativeSessionWorker& Worker, EAcNativeSessionPhase Phase)
	{
		Worker.Publish(Phase);
	}

	static bool Create(FAcNativeSessionWorker& Worker, uint32 Id)
	{
		const std::initializer_list<uint32> Words{0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x10};
		AcCore::FInboundMessage Message;
		return Worker.WorldState.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32),
			Message) == AcCore::EInboundDecode::Decoded;
	}

	/** A key press as the input layer sends it, then taken off the gameplay queue as PumpGameplay takes it (the pump
	 *  itself would send on the fixture's unconnected transport, which closes the session). */
	static EAcNativeGameplayResult Press(FAcNativeSessionWorker& Worker, uint32 RetailAction, double Now = 0.0)
	{
		const EAcNativeGameplayResult Result = Worker.RequestSelectionKey(RetailAction);
		FAcNativeGameplayCommand Command;
		if (Worker.GameplayCommands.Dequeue(Command))
		{
			if (const FAcNativeSelectionKeyCommand* Key = std::get_if<FAcNativeSelectionKeyCommand>(&Command))
			{
				Worker.ApplySelectionKey(Key->RetailAction, Now);
			}
		}
		return Result;
	}

	/** #9506: a gamepad's target or use button, taken as Press takes a key. */
	static EAcNativeGameplayResult PressFocus(FAcNativeSessionWorker& Worker, EAcNativeFocusAction Action,
		uint32 AimSourceId = 0, TArray<uint32> BehindWall = {}, double Now = 0.0, bool bToGive = false,
		TOptional<TArray<uint32>> InSight = {}, bool bHelpsOthers = false)
	{
		const EAcNativeGameplayResult Result = Worker.RequestFocusAction(Action, AimSourceId, bHelpsOthers, bToGive,
			MoveTemp(BehindWall), MoveTemp(InSight));
		FAcNativeGameplayCommand Command;
		if (Worker.GameplayCommands.Dequeue(Command))
		{
			if (const FAcNativeFocusCommand* Focus = std::get_if<FAcNativeFocusCommand>(&Command))
			{
				Worker.ApplyFocusAction(*Focus, Now);
			}
		}
		return Result;
	}

	static void PlaceCorpse(FAcNativeSessionWorker& Worker, uint32 Id, float East, uint16 Instance = 0)
	{
		uint32 EastWord = 0;
		FMemory::Memcpy(&EastWord, &East, sizeof(EastWord));
		constexpr uint32 HasPosition = 1u << 15;
		constexpr uint32 HasUseability = 1u << 4;
		constexpr uint32 Ten = 0x41200000u;
		constexpr uint32 One = 0x3F800000u;
		constexpr uint32 ContainerType = 0x200u;
		constexpr uint32 OpenableStuckCorpse = 0x2005u;
		constexpr uint32 UsableRemote = 0x20u;
		Deliver(Worker, {0xF745, Id, 0x11, HasPosition, 0, 0xDA55001D, EastWord, Ten, 0, One, 0, 0, 0,
			0, 0, 0, 0, Instance, HasUseability, 0, 0x03450321, ContainerType, OpenableStuckCorpse, UsableRemote});
	}

	static bool ConnectLoopback(FAcNativeSessionWorker& Worker, FUniqueSocket& OutPeer,
		TSharedRef<FInternetAddr>& OutDestination)
	{
		ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		OutPeer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Selection corpse peer"), FNetworkProtocolTypes::IPv4);
		const TSharedRef<FInternetAddr> PeerAddress = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		PeerAddress->SetIp(0x7F000001u);
		PeerAddress->SetPort(0);
		Worker.Socket = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Selection corpse client"), FNetworkProtocolTypes::IPv4);
		Worker.SendAddress = &OutDestination.Get();
		if (!OutPeer || !OutPeer->Bind(*PeerAddress) || !Worker.Socket)
		{
			return false;
		}
		PeerAddress->SetPort(OutPeer->GetPortNo());
		constexpr uint8 Challenge[] = {
			0, 0, 0, 0, 0, 0, 4, 0, 0x80, 0x96, 0xEC, 0x22, 11, 0, 5, 0, 32, 0, 7, 0,
			0, 0, 0, 0, 0, 0, 0x50, 0x40, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
			0x33, 0x22, 0xBB, 0xAA, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0, 1, 2, 3, 4
		};
		constexpr uint8 Confirm[] = {1, 0, 0, 0, 0, 0, 0, 0, 0xE9, 0x70, 0xFD, 0xBA, 11, 0, 5, 0, 0, 0, 7, 0};
		const AcCore::FTransportEndpoint Endpoint{{127, 0, 0, 1}, static_cast<uint16>(PeerAddress->GetPort())};
		const double Now = FPlatformTime::Seconds();
		Worker.Connection.BeginLogin(Endpoint, {}, Now);
		Worker.Connection.Receive(Endpoint, Challenge, sizeof(Challenge), Now);
		return Worker.Connection.Receive(Endpoint, Confirm, sizeof(Confirm), Now).State == AcCore::ETransportState::Connected;
	}

	static uint32 ActionSequence(const FAcNativeSessionWorker& Worker)
	{
		return Worker.LastActionSequence.load();
	}

	static bool HasCorpseBeenOpened(const FAcNativeSessionWorker& Worker, uint32 ObjectId)
	{
		return Worker.ExternalContainer.HasCorpseBeenOpened(ObjectId);
	}

	/** The server's answer to a use. */
	static void AnswerUse(FAcNativeSessionWorker& Worker, uint32 Error)
	{
		Deliver(Worker, {0xF7B0, Player, 2, 0x01C7, Error}, FPlatformTime::Seconds());
	}

	static void ExpireFocusUse(FAcNativeSessionWorker& Worker) { Worker.FocusUse.SentAt = -60.0; }
	static void StartFocusUse(FAcNativeSessionWorker& Worker, double Now) { Worker.FocusUse.SentAt = Now; }

	static void MoveStick(FAcNativeSessionWorker& Worker, double Now)
	{
		Worker.ApplyMovementInput({}, Now);
		Worker.ApplyMovementInput({.Buttons = AC_IN_FORWARD, .Heading = 0.0f, .bEnabled = true}, Now);
	}

	static void PumpDeferredUse(FAcNativeSessionWorker& Worker, double Now) { Worker.PumpDeferredItemUse(Now); }
	static void Expire(FAcNativeSessionWorker& Worker, double Now) { Worker.ExpireInventory(Now); }

	/** A use without a request of its own, as a plugin's is once sent. */
	static void PluginUse(FAcNativeSessionWorker& Worker, uint32 ItemId, double Now)
	{
		Worker.HoldInventoryLocked();
		Worker.SendInventory(FAcNativeInventoryCommand{{AcCore::EInventoryIntent::Use, ItemId}, 0}, Now);
	}

	static uint32 Selection(const FAcNativeSessionWorker& Worker)
	{
		return Worker.SelectedObjectId;
	}

	static bool IsConfirmedCombatDeath(const FAcNativeSessionWorker& Worker, uint32 ObjectId)
	{
		return Worker.ConfirmedCombatDeaths.Contains(ObjectId);
	}

	static TArray<FAcNativeCombatFeedback> ReadCombatFeedback(const FAcNativeSessionWorker& Worker, uint32& InOutCursor)
	{
		TArray<FAcNativeUiEvent> Events;
		uint32 Dropped = 0;
		Worker.ReadUiEvents(InOutCursor, Events, Dropped);
		TArray<FAcNativeCombatFeedback> Feedback;
		for (const FAcNativeUiEvent& Event : Events)
		{
			if (const FAcNativeCombatFeedback* Hit = std::get_if<FAcNativeCombatFeedback>(&Event.Payload))
			{
				Feedback.Add(*Hit);
			}
		}
		return Feedback;
	}

	static void Deliver(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words, double Now = 0.0)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, Now);
	}

	static void PlaceCreature(FAcNativeSessionWorker& Worker, uint32 Id, float East, uint32 Flags,
		uint32 PackedName = 0, uint16 Instance = 0, float Height = 0.0f)
	{
		uint32 EastWord = 0;
		FMemory::Memcpy(&EastWord, &East, sizeof(EastWord));
		uint32 HeightWord = 0;
		FMemory::Memcpy(&HeightWord, &Height, sizeof(HeightWord));
		constexpr uint32 HasPosition = 1u << 15;
		constexpr uint32 HasRadar = 1u << 23;
		constexpr uint32 Ten = 0x41200000u;
		constexpr uint32 One = 0x3F800000u;
		Deliver(Worker, {0xF745, Id, 0x11, HasPosition, 0, 0xDA55001D, EastWord, Ten, HeightWord, One, 0, 0, 0,
			0, 0, 0, 0, Instance, HasRadar, PackedName, 0x03450321, 0x10, Flags, 4});
	}

	/** One who can be talked to: a creature in the world that a use from afar goes to. */
	static void PlaceTownsperson(FAcNativeSessionWorker& Worker, uint32 Id, float East)
	{
		uint32 EastWord = 0;
		FMemory::Memcpy(&EastWord, &East, sizeof(EastWord));
		constexpr uint32 HasPosition = 1u << 15;
		constexpr uint32 HasUseability = 1u << 4;
		constexpr uint32 Remote = 0x20;
		constexpr uint32 Ten = 0x41200000u;
		constexpr uint32 One = 0x3F800000u;
		Deliver(Worker, {0xF745, Id, 0x11, HasPosition, 0, 0xDA55001D, EastWord, Ten, 0, One, 0, 0, 0,
			0, 0, 0, 0, 0, HasUseability, 0, 0x03450321, 0x10, 0, Remote});
	}

	static bool QuerySelectionHealth(FAcNativeSessionWorker& Worker)
	{
		return !Worker.SelectionQueries.TakeAction(1, 0.0, 0.0).empty();
	}

	/** The server's line to the killer, as it comes on the wire. */
	static void DeliverKillerLine(FAcNativeSessionWorker& Worker, uint32 Sequence, std::string_view Line, double Now)
	{
		constexpr size_t HeaderWords = 4;
		const size_t TextBytes = sizeof(uint16) + Line.size();
		std::vector<uint32> Words(HeaderWords + (TextBytes + sizeof(uint32) - 1) / sizeof(uint32), 0u);
		Words[0] = 0xF7B0;
		Words[1] = Player;
		Words[2] = Sequence;
		Words[3] = 0x01AD;
		uint8* Text = reinterpret_cast<uint8*>(Words.data() + HeaderWords);
		const uint16 Length = static_cast<uint16>(Line.size());
		FMemory::Memcpy(Text, &Length, sizeof(Length));
		FMemory::Memcpy(Text + sizeof(Length), Line.data(), Line.size());
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.data()), Words.size() * sizeof(uint32), 0, Now);
	}

	static void NotifyCombatKill(FAcNativeSessionWorker& Worker, std::string Text)
	{
		AcCore::FMagicCombatEvent Event{};
		Event.Type = AcCore::EMagicCombatEventType::KillerNotification;
		Event.Payload = MoveTemp(Text);
		AcCore::FInboundMessage Message{};
		Message.Payload = MoveTemp(Event);
		Worker.ObserveCombatAutoTargetLocked(Message, 0.0);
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

	static bool SetAutoTarget(FAcNativeSessionWorker& Worker, bool bEnabled)
	{
		return SetOption(Worker, AC_PLAYER_OPTION_AUTO_TARGET, bEnabled);
	}

	static AcCore::FCombatMotionState ReadyCombatMotion()
	{
		AcCore::FCombatMotionState Motion;
		Motion.Style = 0x80000019;
		Motion.bAvailable = true;
		Motion.bForwardReady = true;
		Motion.bHasManeuverTable = true;
		return Motion;
	}

	static const TCHAR* ApplyCombatInput(FAcNativeSessionWorker& Worker, const FAcNativeCombatInput& Input, double Now)
	{
		return Worker.Combat.ApplyInput(Input, Worker.WorldState, ReadyCombatMotion(), Worker.SelectedObjectId, Now);
	}

	static FAcNativeCombatStep AdvanceCombat(FAcNativeSessionWorker& Worker, uint32 Sequence, double Now)
	{
		const uint64 Options = Worker.PlayerState ? AcCore::GetPlayerOptionBits(Worker.PlayerState->GetOptions()) : 0;
		return Worker.Combat.Advance(Worker.WorldState, ReadyCombatMotion(), Worker.SelectedObjectId, Options, Sequence, Now);
	}

	static AcCombatBar MakeCombatBar(const FAcNativeSessionWorker& Worker, double Now)
	{
		const uint64 Options = Worker.PlayerState ? AcCore::GetPlayerOptionBits(Worker.PlayerState->GetOptions()) : 0;
		return Worker.Combat.MakeBar(AcCore::GetPlayerCombatMode(Worker.WorldState), Now, Options, std::nullopt);
	}

	static bool IsAttackInProgress(const FAcNativeSessionWorker& Worker)
	{
		return Worker.Combat.IsAttacking();
	}

	static void SetCombatMode(FAcNativeSessionWorker& Worker, AcCore::ECombatMode Mode, uint8 Stamp)
	{
		const uint8 Bytes[] = {0xCD, 0x02, 0, 0, Stamp, 0x28, 0, 0, 0, static_cast<uint8>(Mode), 0, 0, 0};
		Worker.HandleMessage(Bytes, sizeof(Bytes), 0, 0.0);
	}

	static void SetCurrentAttacker(FAcNativeSessionWorker& Worker, uint32 Id)
	{
		uint8 Bytes[] = {0xD9, 0x02, 0, 0, 1, 0x0B, 0, 0, 0, 0, 0, 0, 0};
		FMemory::Memcpy(Bytes + 9, &Id, sizeof(Id));
		Worker.HandleMessage(Bytes, sizeof(Bytes), 0, 0.0);
	}

	static void PumpCombatAutoTarget(FAcNativeSessionWorker& Worker, double Now, bool bInPortal = false)
	{
		Worker.PumpCombatAutoTargetLocked(Now, bInPortal);
	}

	static void PumpSelectionLog(FAcNativeSessionWorker& Worker)
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		Worker.PumpSelectionLogLocked();
	}

	static void PumpRange(FAcNativeSessionWorker& Worker, double Now)
	{
		Worker.PumpSelectionRangeLocked(Now, false);
	}

	static void SelectionView(FAcNativeSessionWorker& Worker, EAcNativeSelectionViewEvent Event,
		uint32 Drawn, bool bWrongEntry = false)
	{
		Worker.ObserveSelectionView(Worker.Update.WorldEntrySequence + (bWrongEntry ? 1u : 0u), Event,
			[Drawn](uint32 Selected) { return Selected == Drawn; });
	}

	static void CloseVendor(FAcNativeSessionWorker& Worker)
	{
		FAcNativeVendorCommand Command;
		Command.Order.VendorId = Worker.Vendor.Id;
		Command.SessionGeneration = Worker.Vendor.Generation;
		Command.bClose = true;
		Worker.SendVendor(Command, 0.0);
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
