#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcMagicCombatEvents.h"
#include "AcNativeGameplay.h"
#include "AcNativeUiEvent.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// The keyboard selection keys through the worker (#5765): the gameplay queue takes them in world only, and the
// worker keeps retail's one-slot history, so Previous Selection toggles between the last two objects. Which object
// each cycling key picks is AcClientCoreTests/selection_cycle_test.cpp.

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSelectionKeyTest,
	"Mattekar.NativeCore.Selection.Keys", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSelectionKeyTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSelectionKeyTestAccess;
	constexpr uint32 PreviousSelection = 0x1000002Eu;
	constexpr uint32 First = 0x80001001;
	constexpr uint32 Second = 0x80001002;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	TestTrue(TEXT("nothing is taken out of world"),
		Worker->RequestSelectionKey(PreviousSelection) == EAcNativeGameplayResult::Unavailable);
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	TestTrue(TEXT("the fixture objects decode"), Access::Create(*Worker, First) && Access::Create(*Worker, Second));
	TestTrue(TEXT("an action that is not a selection key is refused"),
		Worker->RequestSelectionKey(0x10000094u) == EAcNativeGameplayResult::Unavailable);

	TestTrue(TEXT("with no history the key is queued"),
		Access::Press(*Worker, PreviousSelection) == EAcNativeGameplayResult::Queued);
	TestEqual(TEXT("and selects nothing"), Access::Selection(*Worker), 0u);

	Worker->SetSelection(First);
	Worker->SetSelection(Second);
	Access::Press(*Worker, PreviousSelection);
	TestEqual(TEXT("Previous Selection returns to the object before"), Access::Selection(*Worker), First);
	Access::Press(*Worker, PreviousSelection);
	TestEqual(TEXT("and again toggles back"), Access::Selection(*Worker), Second);
	Worker->SetSelection(0);
	Access::Press(*Worker, PreviousSelection);
	TestEqual(TEXT("a cleared selection keeps what it cleared"), Access::Selection(*Worker), Second);

	uint32 Revision = 0;
	uint32 ObjectId = 0;
	FString Name;
	AcSelectionUse Use{};
	bool bHealthValid = false;
	float Health = 0.0f;
	AcSelectionMana Mana{};
	uint32 CastFlags = 0;
	TestTrue(TEXT("the selection publishes"),
		Worker->ReadSelection(Revision, ObjectId, Name, Use, bHealthValid, Health, Mana, CastFlags));
	TestEqual(TEXT("as the key left it"), ObjectId, Second);

	Access::SetPhase(*Worker, EAcNativeSessionPhase::Closing);
	TestTrue(TEXT("nothing is taken once closing"),
		Worker->RequestSelectionKey(PreviousSelection) == EAcNativeGameplayResult::Unavailable);
	return true;
}

// #9506: the gamepad's target buttons select in world and only there. Which object each picks is
// AcClientCoreTests/selection_cycle_test.cpp.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeFocusActionTest,
	"Mattekar.NativeCore.Selection.GamepadTargets", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeFocusActionTest::RunTest(const FString&)
{
	using Access = FAcNativeSelectionKeyTestAccess;
	constexpr uint32 Near = 0x80001201;
	constexpr uint32 Far = 0x80001202;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	TestTrue(TEXT("nothing is taken out of world"),
		Worker->RequestFocusAction(EAcNativeFocusAction::NearestTarget) == EAcNativeGameplayResult::Unavailable);
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::Deliver(*Worker, {0xF746, Access::Player});
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::PlaceCreature(*Worker, Access::Player, 10.0f, 0x8);
	Access::PlaceCreature(*Worker, Near, 13.0f, 0);
	Access::PlaceCreature(*Worker, Far, 18.0f, 0);
	Access::PressFocus(*Worker, EAcNativeFocusAction::NearestTarget);
	TestEqual(TEXT("nearest"), Access::Selection(*Worker), Near);
	Access::PressFocus(*Worker, EAcNativeFocusAction::NextTarget);
	TestEqual(TEXT("next"), Access::Selection(*Worker), Far);
	Access::PressFocus(*Worker, EAcNativeFocusAction::PreviousTarget);
	TestEqual(TEXT("previous"), Access::Selection(*Worker), Near);
	Access::PressFocus(*Worker, EAcNativeFocusAction::NextLockTarget);
	TestEqual(TEXT("next while locked on"), Access::Selection(*Worker), Far);
	Access::PlaceCreature(*Worker, Far, 55.0f, 0);
	Access::PressFocus(*Worker, EAcNativeFocusAction::PreviousLockTarget);
	Access::PressFocus(*Worker, EAcNativeFocusAction::NextLockTarget);
	TestEqual(TEXT("but none too far to stay locked on to"), Access::Selection(*Worker), Near);

	// #10019: who is in sight comes first, and one lost from sight on the way keeps its place for a moment.
	constexpr uint32 Hidden = 0x80001208;
	Access::PlaceCreature(*Worker, Far, 18.0f, 0);
	Access::PlaceCreature(*Worker, Hidden, 12.0f, 0);
	const auto Press = [&Worker](EAcNativeFocusAction Action, double Now, TArray<uint32> InSight)
	{
		Access::PressFocus(*Worker, Action, 0, {}, Now, false, MoveTemp(InSight));
		return Access::Selection(*Worker);
	};
	TestEqual(TEXT("in sight before the nearer one behind a wall"),
		Press(EAcNativeFocusAction::NearestTarget, 10.0, {Near, Far}), Near);
	TestEqual(TEXT("the next in sight, though it just went out of it"), Press(EAcNativeFocusAction::NextTarget, 11.0, {Near}), Far);
	TestEqual(TEXT("then the one behind the wall"), Press(EAcNativeFocusAction::NextTarget, 12.0, {Near}), Hidden);
	TestEqual(TEXT("and round again"), Press(EAcNativeFocusAction::NextTarget, 13.0, {Near}), Near);
	Press(EAcNativeFocusAction::NextTarget, 14.0, {Near});
	TestEqual(TEXT("much later, from one out of sight: the nearest in sight"),
		Press(EAcNativeFocusAction::NextTarget, 30.0, {Near}), Near);
	Access::PlaceCreature(*Worker, Hidden, 12.0f, 0x10);
	Access::SetCurrentAttacker(*Worker, Hidden);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 2, 0x01B4, 0}, 31.0);
	TestEqual(TEXT("a monster that attacks from behind"), Press(EAcNativeFocusAction::NearestTarget, 32.0, {Near}), Hidden);
	TestEqual(TEXT("but not long after"), Press(EAcNativeFocusAction::NearestTarget, 47.0, {Near}), Near);
	Access::PlaceCreature(*Worker, Hidden, 200.0f, 0);
	Access::PlaceCreature(*Worker, Far, 55.0f, 0);

	// A healing kit waits for its target: other players alone, and none selects nothing.
	constexpr uint32 Kit = 0x80001203;
	constexpr uint32 Friend = 0x50001204;
	Access::Deliver(*Worker, {0xF745, Kit, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x84010, 0, 631, 0x80, 0x10000, 0x00220008, 0x10,
		Access::Player});
	TestTrue(TEXT("the kit takes the player"), Worker->IsAimTarget(Kit, Access::Player));
	TestFalse(TEXT("and no creature"), Worker->IsAimTarget(Kit, Near));
	Access::PressFocus(*Worker, EAcNativeFocusAction::NextTarget, Kit);
	TestEqual(TEXT("nobody to heal"), Access::Selection(*Worker), Near);
	Access::PlaceCreature(*Worker, Friend, 20.0f, 0x8);
	TestTrue(TEXT("it takes another player"), Worker->IsAimTarget(Kit, Friend));
	Access::PressFocus(*Worker, EAcNativeFocusAction::NextTarget, Kit);
	TestEqual(TEXT("the friend, past the nearer creature"), Access::Selection(*Worker), Friend);

	// #10029: a friend and an enemy are each gone back to.
	constexpr uint32 Enemy = 0x80001209;
	Access::PlaceCreature(*Worker, Enemy, 14.0f, 0x10);
	const auto Return = [&Worker](EAcNativeFocusAction Action, uint32 AimSourceId = 0)
	{
		Access::PressFocus(*Worker, Action, AimSourceId);
		return Access::Selection(*Worker);
	};
	Worker->SetSelection(Enemy);
	TestEqual(TEXT("back to the friend"), Return(EAcNativeFocusAction::ReturnToFriend), Friend);
	TestEqual(TEXT("and to the enemy"), Return(EAcNativeFocusAction::ReturnToEnemy), Enemy);
	TestEqual(TEXT("with a kit too"), Return(EAcNativeFocusAction::ReturnToFriend, Kit), Friend);
	constexpr uint32 OtherEnemy = 0x8000120A;
	Access::PlaceCreature(*Worker, OtherEnemy, 15.0f, 0x10);
	Access::SetCombatMode(*Worker, AcCore::ECombatMode::Magic, 1);
	const auto Help = [&Worker]()
	{
		Access::PressFocus(*Worker, EAcNativeFocusAction::NextTarget, 0, {}, 0.0, false, {}, /*bHelpsOthers=*/true);
		return Access::Selection(*Worker);
	};
	Worker->SetSelection(Enemy);
	TestEqual(TEXT("from the enemy fought, help starts at a friend"), Help(), Friend);
	TestEqual(TEXT("goes on to the enemies"), Help(), Enemy);
	TestEqual(TEXT("through them"), Help(), OtherEnemy);
	TestEqual(TEXT("and round"), Help(), Friend);
	TestEqual(TEXT("the enemy fought is still the one to go back to"), Return(EAcNativeFocusAction::ReturnToEnemy), Enemy);
	Access::SetCombatMode(*Worker, AcCore::ECombatMode::NonCombat, 2);
	Worker->SetSelection(OtherEnemy);
	TestEqual(TEXT("an enemy the player chose since stays"), Return(EAcNativeFocusAction::ReturnToEnemy), OtherEnemy);
	Worker->SetSelection(Access::Player);
	TestEqual(TEXT("the player, chosen for help, stays"), Return(EAcNativeFocusAction::ReturnToFriend), Access::Player);
	Worker->SetSelection(Near);
	Access::PlaceCreature(*Worker, Friend, 40.0f, 0x8);
	TestEqual(TEXT("a friend too far for a kit is left"), Return(EAcNativeFocusAction::ReturnToFriend, Kit), Near);
	Access::PlaceCreature(*Worker, Friend, 200.0f, 0x8);
	TestEqual(TEXT("and one out of range for a spell"), Return(EAcNativeFocusAction::ReturnToFriend), Near);
	Access::Deliver(*Worker, {0xF747, OtherEnemy, 0});
	TestEqual(TEXT("and an enemy that is gone"), Return(EAcNativeFocusAction::ReturnToEnemy), Near);
	Access::Deliver(*Worker, {0xF747, Enemy, 0});
	Access::PlaceCreature(*Worker, Friend, 20.0f, 0x8);

	// A carried tool targeting carried melee weapons: skipped by world aiming, offered in the Inventory.
	constexpr uint32 Tool = 0x80001206;
	constexpr uint32 CarriedWeapon = 0x80001207;
	Access::Deliver(*Worker, {0xF745, Tool, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x84010, 0, 631, 0x80, 0, 0x00080008, 0x01,
		Access::Player});
	Access::Deliver(*Worker, {0xF745, CarriedWeapon, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x04000, 0, 631, 0x01, 0, Access::Player});
	TestFalse(TEXT("world aiming skips carried items"), Worker->IsAimTarget(Tool, CarriedWeapon));
	TestTrue(TEXT("inventory aiming accepts compatible carried items"), Worker->IsAimTarget(Tool, CarriedWeapon, true));
	TestFalse(TEXT("inventory aiming still rejects self"), Worker->IsAimTarget(Tool, Tool, true));
	TestFalse(TEXT("and incompatible targets"), Worker->IsAimTarget(Tool, Near, true));

	// To give the kit away: people, and no monster.
	constexpr uint32 Monster = 0x80001205;
	Access::PlaceCreature(*Worker, Monster, 11.0f, 0x10);
	TestTrue(TEXT("townsfolk and players can be given things"), Worker->IsGiveTarget(Near) && Worker->IsGiveTarget(Friend));
	TestFalse(TEXT("a monster, the player and an item can't"), Worker->IsGiveTarget(Monster) ||
		Worker->IsGiveTarget(Access::Player) || Worker->IsGiveTarget(Kit));
	Access::PressFocus(*Worker, EAcNativeFocusAction::NearestTarget, Kit, {}, 0.0, true);
	TestEqual(TEXT("the nearest person, past the nearer monster"), Access::Selection(*Worker), Near);
	Access::PressFocus(*Worker, EAcNativeFocusAction::NextTarget, Kit, {}, 0.0, true);
	TestEqual(TEXT("then the next"), Access::Selection(*Worker), Friend);
	TestTrue(TEXT("they stand in the world"), Worker->IsPlaced(Near) && Worker->IsPlaced(Access::Player));
	TestFalse(TEXT("what the player carries doesn't"), Worker->IsPlaced(Kit));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSelectionRangeTest,
	"Mattekar.NativeCore.Selection.OriginalViewRange", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSelectionRangeTest::RunTest(const FString&)
{
	using Access = FAcNativeSelectionKeyTestAccess;
	using EView = EAcNativeSelectionViewEvent;
	constexpr uint32 InRange = 0x80001101;
	constexpr uint32 OutOfRange = 0x80001102;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::PlaceCreature(*Worker, Access::Player, 10.0f, 0x8);
	Access::PlaceCreature(*Worker, InRange, 85.0f, 0x10);
	Access::PlaceCreature(*Worker, OutOfRange, 86.0f, 0x10);

	Worker->SetSelection(OutOfRange);
	Access::SelectionView(*Worker, EView::Frame, OutOfRange);
	Access::PumpRange(*Worker, 0.0);
	Access::PumpRange(*Worker, 1.0);
	Access::SelectionView(*Worker, EView::Frame, 0);
	Access::SelectionView(*Worker, EView::WorldProbe, 0, true);
	Access::PumpRange(*Worker, 2.0);
	TestEqual(TEXT("a missing draw and an old world-entry probe leave visibility latched"),
		Access::Selection(*Worker), OutOfRange);

	Access::SelectionView(*Worker, EView::WorldProbe, OutOfRange);
	Access::PumpRange(*Worker, 2.5);
	TestEqual(TEXT("a world miss leaves selection until the scheduled check"), Access::Selection(*Worker), OutOfRange);
	Access::PumpRange(*Worker, 3.0);
	TestEqual(TEXT("the transport cannot clear during the probe before its next frame"),
		Access::Selection(*Worker), OutOfRange);
	Access::SelectionView(*Worker, EView::Frame, OutOfRange);
	Access::PumpRange(*Worker, 3.0);
	TestEqual(TEXT("the next frame can renew visibility before the due check"),
		Access::Selection(*Worker), OutOfRange);
	Access::SelectionView(*Worker, EView::WorldProbe, OutOfRange);
	Access::SelectionView(*Worker, EView::Frame, 0);
	Access::PumpRange(*Worker, 4.0);
	TestEqual(TEXT("a viewport reset cannot reuse the preceding frame's visible part"), Access::Selection(*Worker), 0u);

	Worker->SetSelection(InRange);
	Access::SelectionView(*Worker, EView::WorldProbe, 0);
	Access::SelectionView(*Worker, EView::Frame, 0);
	Access::PumpRange(*Worker, 5.0);
	Access::PumpRange(*Worker, 6.0);
	TestEqual(TEXT("a world miss preserves the inclusive indoor or outdoor range"), Access::Selection(*Worker), InRange);

	Worker->SetSelection(OutOfRange);
	Access::PumpRange(*Worker, 7.0);
	Access::SelectionView(*Worker, EView::Exit, 0);
	Access::PumpRange(*Worker, 9.0);
	TestEqual(TEXT("leaving Original View cancels its range check"), Access::Selection(*Worker), OutOfRange);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCombatAutoTargetTest,
	"Mattekar.NativeCore.Selection.CombatAutoTarget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCombatAutoTargetTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSelectionKeyTestAccess;
	using AcCore::ECombatMode;
	constexpr uint32 Near = 0x80001001;
	constexpr uint32 Middle = 0x80001002;
	constexpr uint32 Far = 0x80001003;
	constexpr uint32 NonHostile = 0x80001004;
	constexpr uint32 Replacement = 0x80001005;
	constexpr uint32 Distant = 0x80001006;
	constexpr uint32 Attackable = 0x10;
	constexpr uint32 FixturePlayerFlag = 0x8;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::PlaceCreature(*Worker, Access::Player, 10.0f, FixturePlayerFlag);
	Access::PlaceCreature(*Worker, Near, 14.0f, Attackable);
	Access::PlaceCreature(*Worker, Middle, 16.0f, Attackable);
	Access::PlaceCreature(*Worker, Far, 20.0f, Attackable);
	Access::PlaceCreature(*Worker, NonHostile, 12.0f, 0);
	if (!TestTrue(TEXT("the fixture loaded and enabled Auto Target"), Access::SetAutoTarget(*Worker, true)))
	{
		return false;
	}

	Access::PumpCombatAutoTarget(*Worker, 1.0);
	TestEqual(TEXT("peace mode does not acquire"), Access::Selection(*Worker), 0u);
	Access::SetCombatMode(*Worker, ECombatMode::Melee, 1);
	Access::PumpCombatAutoTarget(*Worker, 2.0);
	TestEqual(TEXT("entering melee acquires the closest monster"), Access::Selection(*Worker), Near);

	Access::Deliver(*Worker, {0xF747, Middle, 0}, 3.0);
	Access::PumpCombatAutoTarget(*Worker, 3.0);
	TestEqual(TEXT("unselected removal keeps the current target"), Access::Selection(*Worker), Near);
	Access::Deliver(*Worker, {0xF747, Near, 0}, 4.0);
	Access::PumpCombatAutoTarget(*Worker, 4.0, true);
	TestEqual(TEXT("portal space defers target loss acquisition"), Access::Selection(*Worker), 0u);
	Access::PumpCombatAutoTarget(*Worker, 4.5);
	TestEqual(TEXT("leaving portal space acts on the deferred target loss"), Access::Selection(*Worker), Far);

	Worker->SetSelection(0);
	Access::PumpCombatAutoTarget(*Worker, 5.0);
	TestEqual(TEXT("deliberate clear does not reacquire"), Access::Selection(*Worker), 0u);
	Access::SetCombatMode(*Worker, ECombatMode::Magic, 2);
	Access::PumpCombatAutoTarget(*Worker, 6.0);
	TestEqual(TEXT("entering magic does not acquire"), Access::Selection(*Worker), 0u);
	Access::SetCombatMode(*Worker, ECombatMode::Missile, 3);
	Access::PumpCombatAutoTarget(*Worker, 7.0, true);
	TestEqual(TEXT("portal space defers missile mode acquisition"), Access::Selection(*Worker), 0u);
	Access::PumpCombatAutoTarget(*Worker, 7.5);
	TestEqual(TEXT("leaving portal space observes the missile mode change"), Access::Selection(*Worker), Far);

	Access::PlaceCreature(*Worker, Replacement, 14.0f, Attackable);
	TestTrue(TEXT("the fixture disabled Auto Target"), Access::SetAutoTarget(*Worker, false));
	Access::Deliver(*Worker, {0xF747, Far, 0}, 8.0);
	Access::PumpCombatAutoTarget(*Worker, 8.0);
	TestEqual(TEXT("option off leaves a lost missile selection empty"), Access::Selection(*Worker), 0u);
	TestTrue(TEXT("the fixture re-enabled Auto Target"), Access::SetAutoTarget(*Worker, true));
	Access::PumpCombatAutoTarget(*Worker, 9.0);
	TestEqual(TEXT("enabling the option with neither trigger leaves selection alone"), Access::Selection(*Worker), 0u);

	Access::PlaceCreature(*Worker, Distant, 100.0f, Attackable);
	Access::SetCurrentAttacker(*Worker, Distant);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 2, 0x01B4, 0}, 10.0);
	Access::PumpCombatAutoTarget(*Worker, 10.0);
	TestEqual(TEXT("the recent attacker takes precedence over the closer monster"), Access::Selection(*Worker), Distant);
	Access::SetCombatMode(*Worker, ECombatMode::Magic, 4);
	Access::PumpCombatAutoTarget(*Worker, 24.0);
	Worker->SetSelection(0);
	Access::SetCombatMode(*Worker, ECombatMode::Missile, 5);
	Access::PumpCombatAutoTarget(*Worker, 25.0);
	TestEqual(TEXT("at fifteen seconds missile stance uses the regular fallback"), Access::Selection(*Worker), Replacement);

	Worker->SetSelection(Distant);
	Access::Deliver(*Worker, {0xF747, Distant, 0}, 26.0);
	Access::PumpCombatAutoTarget(*Worker, 26.0);
	TestEqual(TEXT("losing the missile target with the option on retargets"), Access::Selection(*Worker), Replacement);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeStanceAutoTargetTest,
	"Mattekar.NativeCore.Selection.StanceAutoTarget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeStanceAutoTargetTest::RunTest(const FString&)
{
	using Access = FAcNativeSelectionKeyTestAccess;
	using AcCore::ECombatMode;
	constexpr uint32 Attacker = 0x80002001;
	constexpr uint32 Adjacent = 0x80002002;
	constexpr uint32 Survivor = 0x80002003;
	constexpr uint32 Elevated = 0x80002004;
	constexpr uint32 Attackable = 0x10;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::PlaceCreature(*Worker, Access::Player, 10.0f, 0x8);
	Access::PlaceCreature(*Worker, Attacker, 30.0f, Attackable);
	Access::PlaceCreature(*Worker, Adjacent, 10.5f, Attackable);
	Access::PlaceCreature(*Worker, Survivor, 11.0f, Attackable);
	// Without setup data the fixture has zero-radius bodies. The elevated creature scores 0.96 on radar,
	// but its vertical gap puts it outside reach. The survivor is just inside at the 1 m boundary.
	Access::PlaceCreature(*Worker, Elevated, 10.0f, Attackable, 0, 0, 0.8f);
	Access::SetCurrentAttacker(*Worker, Attacker);
	Access::SetAutoTarget(*Worker, true);
	Worker->SetAutoTargetOptions(false, false, true);
	Access::SetCombatMode(*Worker, ECombatMode::Melee, 1);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 2, 0x01B4, 0}, 1.0);
	Access::PumpCombatAutoTarget(*Worker, 1.0);
	TestEqual(TEXT("faithful melee prefers the distant attacker"), Access::Selection(*Worker), Attacker);
	Worker->SetAutoTargetOptions(false, true, false);
	Access::PumpCombatAutoTarget(*Worker, 2.0);
	TestEqual(TEXT("applying a ranking preserves selection"), Access::Selection(*Worker), Attacker);
	Worker->SetSelection(0);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 3, 0x01B4, 0}, 3.0);
	Access::PumpCombatAutoTarget(*Worker, 3.0);
	TestEqual(TEXT("modern melee picks the nearest in reach"), Access::Selection(*Worker), Adjacent);
	Access::Deliver(*Worker, {0xF747, Adjacent, 0}, 4.0);
	Access::PumpCombatAutoTarget(*Worker, 4.0);
	TestEqual(TEXT("removal prefers reach over radar score"), Access::Selection(*Worker), Survivor);
	Worker->SetAutoTargetOptions(true, true, false);
	Access::Deliver(*Worker, {0xF74C, Survivor, 0x00010000, 0, 0x003D0000, 2, 0x11});
	Access::PumpCombatAutoTarget(*Worker, 5.0);
	TestEqual(TEXT("early death falls back to the nearest living monster"), Access::Selection(*Worker), Elevated);
	Worker->SetSelection(0);
	Access::SetCombatMode(*Worker, ECombatMode::Missile, 2);
	Access::PumpCombatAutoTarget(*Worker, 6.0);
	TestEqual(TEXT("faithful missile prefers the attacker"), Access::Selection(*Worker), Attacker);
	Worker->SetAutoTargetOptions(false, true, true);
	Worker->SetSelection(0);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 4, 0x01B4, 0}, 7.0);
	Access::PumpCombatAutoTarget(*Worker, 7.0);
	TestEqual(TEXT("modern missile picks the closest on radar"), Access::Selection(*Worker), Elevated);
	Worker->SetSelection(0);
	Access::SetCombatMode(*Worker, ECombatMode::Magic, 3);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 5, 0x01B4, 0}, 8.0);
	Access::PumpCombatAutoTarget(*Worker, 8.0);
	TestEqual(TEXT("magic ignores both switches"), Access::Selection(*Worker), 0u);

	// #10117: a gamepad with an attack spell selected.
	const auto LoseTarget = [&Worker](uint32 Id, double Now)
	{
		Worker->SetSelection(Id);
		Access::Deliver(*Worker, {0xF747, Id, 0}, Now);
		Access::PumpCombatAutoTarget(*Worker, Now);
	};
	Worker->GetNextCast().SetOptions(/*bInKeeps=*/true, /*bInAutoTargets=*/true);
	Access::PumpCombatAutoTarget(*Worker, 9.0);
	TestEqual(TEXT("in magic a pad gets no target out of nothing"), Access::Selection(*Worker), 0u);
	constexpr uint32 Next = 0x80002005;
	constexpr uint32 Last = 0x80002006;
	constexpr uint32 Bystander = 0x80002007;
	Access::PlaceCreature(*Worker, Bystander, 10.2f, 0);
	Access::PlaceCreature(*Worker, Next, 13.0f, Attackable);
	Access::PlaceCreature(*Worker, Last, 14.0f, Attackable);
	LoseTarget(Elevated, 10.0);
	TestEqual(TEXT("the next enemy comes, not the closer bystander"), Access::Selection(*Worker), Next);
	Worker->GetNextCast().SetOptions(true, false);
	LoseTarget(Next, 11.0);
	TestEqual(TEXT("not with a heal selected"), Access::Selection(*Worker), 0u);
	Worker->GetNextCast().SetOptions(true, true);
	Access::PumpCombatAutoTarget(*Worker, 12.0);
	TestEqual(TEXT("but as the attack spell is selected again"), Access::Selection(*Worker), Last);
	Worker->SetAutoTargetOptions(true, true, true);
	Worker->GetNextCast().SetOptions(true, false);
	Access::Deliver(*Worker, {0xF74C, Last, 0x00010000, 0, 0x003D0000, 2, 0x11}, 12.1);
	Access::PumpCombatAutoTarget(*Worker, 12.1);
	TestEqual(TEXT("an early death leaves the selection to a heal"), Access::Selection(*Worker), Last);
	Worker->GetNextCast().SetOptions(true, true);
	Access::PumpCombatAutoTarget(*Worker, 12.2);
	TestEqual(TEXT("and is not forgotten"), Access::Selection(*Worker), Attacker);
	Access::SetAutoTarget(*Worker, false);
	LoseTarget(Last, 13.0);
	TestEqual(TEXT("nor with Auto Target off"), Access::Selection(*Worker), 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeEarlyAutoTargetTest,
	"Mattekar.NativeCore.Selection.EarlyAutoTarget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeEarlyAutoTargetTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSelectionKeyTestAccess;
	constexpr uint32 First = 0x80001001;
	constexpr uint32 Second = 0x80001002;
	constexpr uint32 Third = 0x80001003;
	constexpr uint32 Attackable = 0x10;
	constexpr uint32 PackedBo = 0x6F420002;
	constexpr uint32 PackedJo = 0x6F4A0002;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::PlaceCreature(*Worker, Access::Player, 10.0f, 0x8);
	Access::PlaceCreature(*Worker, First, 12.0f, Attackable, PackedBo);
	Access::PlaceCreature(*Worker, Second, 14.0f, Attackable, PackedJo);
	Access::PlaceCreature(*Worker, Third, 16.0f, Attackable, PackedJo);
	Access::SetCombatMode(*Worker, AcCore::ECombatMode::Melee, 1);
	TestTrue(TEXT("Auto Target is enabled"), Access::SetAutoTarget(*Worker, true));
	Access::PumpCombatAutoTarget(*Worker, 1.0);
	TestEqual(TEXT("starts with the closest target"), Access::Selection(*Worker), First);
	TestTrue(TEXT("the native health query is sent"), Access::QuerySelectionHealth(*Worker));
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 2, 0x1C0, First, 0});
	Access::PumpCombatAutoTarget(*Worker, 2.0);
	TestEqual(TEXT("off by default waits for the original loss of selection"), Access::Selection(*Worker), First);

	// A positive response revives the fixture's target before the next death.
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 2, 0x1C0, First, 0x3F800000});
	Worker->SetAutoTargetOptions(true, false, false);
	Access::SetCurrentAttacker(*Worker, First);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 3, 0x01B4, 0}, 3.0);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 4, 0x1C0, Second, 0});
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 5, 0x1C0, First, 0xBF800000});
	Access::PumpCombatAutoTarget(*Worker, 3.0);
	TestEqual(TEXT("unrelated and invalid health cannot retarget"), Access::Selection(*Worker), First);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 6, 0x1C0, First, 0});
	Access::PumpCombatAutoTarget(*Worker, 4.0);
	TestEqual(TEXT("zero health skips the dead recent attacker before any removal"), Access::Selection(*Worker), Second);
	TestTrue(TEXT("retargeting alone queues no attack"), Access::AdvanceCombat(*Worker, 1, 4.0).Bytes.empty());

	Access::NotifyCombatKill(*Worker, "Joseph is incinerated by your assault!");
	Access::NotifyCombatKill(*Worker, "Jo is incinerated by your assault!");
	Access::PumpCombatAutoTarget(*Worker, 5.0);
	TestEqual(TEXT("a partial or ambiguous victim name keeps the selection"), Access::Selection(*Worker), Second);

	// A server-controlled F74C interpreted motion with a Dead forward command, first for a different instance.
	Access::Deliver(*Worker, {0xF74C, Second, 0x00010001, 0, 0x003D0000, 2, 0x11});
	Access::PumpCombatAutoTarget(*Worker, 6.0);
	TestEqual(TEXT("death motion for a different instance keeps the selection"), Access::Selection(*Worker), Second);
	Access::Deliver(*Worker, {0xF74C, Second, 0x00010000, 0, 0x003D0000, 2, 0x11});
	Access::PumpCombatAutoTarget(*Worker, 7.0);
	TestEqual(TEXT("server death motion selects the next living monster"), Access::Selection(*Worker), Third);

	Access::Deliver(*Worker, {0xF747, Second, 0});
	Access::PlaceCreature(*Worker, First, 12.0f, Attackable, PackedBo, 1);
	TestTrue(TEXT("the character disabled Auto Target"), Access::SetAutoTarget(*Worker, false));
	Access::NotifyCombatKill(*Worker, "Jo is incinerated by your assault!");
	Access::PumpCombatAutoTarget(*Worker, 8.0);
	TestEqual(TEXT("Modern respects the character option"), Access::Selection(*Worker), Third);
	TestTrue(TEXT("the character enabled Auto Target"), Access::SetAutoTarget(*Worker, true));
	Worker->SetSelection(First);
	Access::NotifyCombatKill(*Worker, "Bo is incinerated by your assault!");
	Access::PumpCombatAutoTarget(*Worker, 9.0);
	TestEqual(TEXT("a unique kill with no eligible target clears the selection"), Access::Selection(*Worker), 0u);
	Access::PlaceCreature(*Worker, First, 12.0f, Attackable, PackedBo, 2);
	Access::SetCombatMode(*Worker, AcCore::ECombatMode::Missile, 2);
	Access::PumpCombatAutoTarget(*Worker, 10.0);
	TestEqual(TEXT("a new instance is eligible in missile stance"), Access::Selection(*Worker), First);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeEarlyAutoTargetZeroDamageHitTest,
	"Mattekar.NativeCore.Selection.EarlyAutoTargetZeroDamageHit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeEarlyAutoTargetZeroDamageHitTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSelectionKeyTestAccess;
	constexpr uint32 First = 0x80001001;
	constexpr uint32 Second = 0x80001002;
	constexpr uint32 Attackable = 0x10;
	constexpr uint32 PackedBo = 0x6F420002;
	constexpr uint32 PackedJo = 0x6F4A0002;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::PlaceCreature(*Worker, Access::Player, 10.0f, 0x8);
	Access::PlaceCreature(*Worker, First, 12.0f, Attackable, PackedBo);
	Access::PlaceCreature(*Worker, Second, 14.0f, Attackable, PackedJo);
	Access::SetCombatMode(*Worker, AcCore::ECombatMode::Melee, 1);
	TestTrue(TEXT("Auto Target is enabled"), Access::SetAutoTarget(*Worker, true));
	Worker->SetAutoTargetOptions(true, false, false);
	Access::PumpCombatAutoTarget(*Worker, 1.0);
	TestEqual(TEXT("starts on the closest target"), Access::Selection(*Worker), First);
	TestTrue(TEXT("the native health query is sent"), Access::QuerySelectionHealth(*Worker));

	uint32 UiCursor = 0;
	Access::ReadCombatFeedback(*Worker, UiCursor);

	// 0x01B1 AttackerNotification: "Bo", bludgeoning (4), 0.0 damage fraction (two zero words), 0 damage, not crit, 0 conditions.
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 2, 0x01B1, PackedBo, 4, 0, 0, 0, 0, 0}, 2.0);
	const TArray<FAcNativeCombatFeedback> Hits = Access::ReadCombatFeedback(*Worker, UiCursor);
	if (TestEqual(TEXT("zero-damage attacker notification decodes into combat feedback"), Hits.Num(), 1))
	{
		TestEqual(TEXT("zero-damage hit amount"), Hits[0].Amount, 0);
		TestEqual(TEXT("zero-damage hit fraction"), Hits[0].DamageFraction, 0.0f);
		TestEqual(TEXT("zero-damage hit verb"), Hits[0].Text,
			FString(TEXT("You graze Bo for 0 points of bludgeoning damage!")));
	}
	TestFalse(TEXT("zero-damage attacker notification does not confirm death"),
		Access::IsConfirmedCombatDeath(*Worker, First));
	Access::PumpCombatAutoTarget(*Worker, 2.0);
	TestFalse(TEXT("zero-damage hit leaves target unconfirmed after pump"),
		Access::IsConfirmedCombatDeath(*Worker, First));
	TestEqual(TEXT("zero-damage hit keeps the selected target"), Access::Selection(*Worker), First);

	// Confirm Early Auto Target is still armed for a real death on the same fixture.
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 3, 0x1C0, First, 0}, 3.0);
	TestTrue(TEXT("zero health response confirms death"), Access::IsConfirmedCombatDeath(*Worker, First));
	Access::PumpCombatAutoTarget(*Worker, 3.0);
	TestEqual(TEXT("zero health response advances to the next target"), Access::Selection(*Worker), Second);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCombatRetargetTest,
	"Mattekar.NativeCore.Selection.CombatRetarget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCombatRetargetTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSelectionKeyTestAccess;
	constexpr uint32 First = 0x80001001;
	constexpr uint32 Second = 0x80001002;
	constexpr uint32 Attackable = 0x10;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::PlaceCreature(*Worker, Access::Player, 10.0f, 0x8);
	Access::PlaceCreature(*Worker, First, 12.0f, Attackable);
	Access::PlaceCreature(*Worker, Second, 14.0f, Attackable);
	Access::SetCombatMode(*Worker, AcCore::ECombatMode::Melee, 1);
	TestTrue(TEXT("auto repeat is on"), Access::SetOption(*Worker, AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK, true));
	Worker->SetSelection(First);
	TestTrue(TEXT("selecting before combat does not cancel"), Access::AdvanceCombat(*Worker, 1, 1.0).Bytes.empty());
	TestTrue(TEXT("the ordinary attack press is accepted"), Access::ApplyCombatInput(*Worker,
		{EAcNativeCombatInputKind::Press, AC_ATK_HEIGHT_MEDIUM}, 1.1) == nullptr);
	TestTrue(TEXT("the attack starts charging"), Access::AdvanceCombat(*Worker, 2, 1.1).Bytes.empty());
	Access::ApplyCombatInput(*Worker, {EAcNativeCombatInputKind::Release}, 1.2);
	TestTrue(TEXT("the first attack is addressed to the old target"), Access::AdvanceCombat(*Worker, 2, 1.7).Bytes ==
		AcCore::EncodeTargetedMeleeAttack(2, {First, AC_ATK_HEIGHT_MEDIUM, 0.5f}));
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 2, 0x01B8}, 1.75);
	if (!TestTrue(TEXT("the server began the first attack"), Access::IsAttackInProgress(*Worker)))
	{
		return false;
	}
	TestTrue(TEXT("keeping the same target sends no cancel"), Access::AdvanceCombat(*Worker, 3, 1.8).Bytes.empty());
	Worker->SetSelection(Second);
	TestEqual(TEXT("the replacement is selected"), Access::Selection(*Worker), Second);
	TestTrue(TEXT("retarget sends exactly the CancelAttack action"),
		Access::AdvanceCombat(*Worker, 3, 1.85).Bytes == AcCore::EncodeCancelAttack(3));
	TestTrue(TEXT("the active attack still owns the swing"), Access::IsAttackInProgress(*Worker));
	TestTrue(TEXT("the next tick does not repeat the cancel"), Access::AdvanceCombat(*Worker, 4, 1.9).Bytes.empty());
	TestTrue(TEXT("auto repeat is off"), Access::SetOption(*Worker, AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK, false));
	Worker->SetSelection(First);
	TestTrue(TEXT("retarget with auto repeat off sends no cancel"), Access::AdvanceCombat(*Worker, 5, 1.95).Bytes.empty());

	Access::Deliver(*Worker, {0xF7B0, Access::Player, 3, 0x01A7, 0}, 2.0);
	TestTrue(TEXT("auto repeat is back on"), Access::SetOption(*Worker, AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK, true));
	TestTrue(TEXT("a fresh attack press is accepted"), Access::ApplyCombatInput(*Worker,
		{EAcNativeCombatInputKind::Press, AC_ATK_HEIGHT_MEDIUM}, 2.1) == nullptr);
	TestTrue(TEXT("the fresh attack starts charging"), Access::AdvanceCombat(*Worker, 5, 2.1).Bytes.empty());
	Access::ApplyCombatInput(*Worker, {EAcNativeCombatInputKind::Release}, 2.2);
	TestTrue(TEXT("the fresh attack starts a new repeat"), Access::AdvanceCombat(*Worker, 5, 2.7).Bytes ==
		AcCore::EncodeTargetedMeleeAttack(5, {First, AC_ATK_HEIGHT_MEDIUM, 0.5f}));
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 4, 0x01A7, 0}, 2.8);
	TestTrue(TEXT("successful completion alone sends no cancel"), Access::AdvanceCombat(*Worker, 6, 2.8).Bytes.empty());
	Worker->SetSelection(Second);
	TestTrue(TEXT("retarget between repeat swings cancels the previous target"),
		Access::AdvanceCombat(*Worker, 6, 2.85).Bytes == AcCore::EncodeCancelAttack(6));
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 5, 0x01A7, 0x36}, 2.9);
	TestTrue(TEXT("a later failure does not cancel twice"), Access::AdvanceCombat(*Worker, 7, 2.9).Bytes.empty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeMeleeRepeatCompletionTest,
	"Mattekar.NativeCore.Selection.MeleeRepeatCompletion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeMeleeRepeatCompletionTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSelectionKeyTestAccess;
	constexpr uint32 First = 0x80001001;
	constexpr uint32 Second = 0x80001002;
	constexpr uint32 Attackable = 0x10;
	for (const bool bAutoRepeat : {true, false})
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
		Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
		Access::Deliver(*Worker, {0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
		Access::PlaceCreature(*Worker, Access::Player, 10.0f, 0x8);
		Access::PlaceCreature(*Worker, First, 12.0f, Attackable);
		Access::PlaceCreature(*Worker, Second, 14.0f, Attackable);
		Access::SetCombatMode(*Worker, AcCore::ECombatMode::Melee, 1);
		TestTrue(TEXT("repeat option is set for the fixture"),
			Access::SetOption(*Worker, AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK, bAutoRepeat));
		TestTrue(TEXT("Auto Target is enabled"), Access::SetAutoTarget(*Worker, true));
		Worker->SetSelection(First);
		Access::PumpCombatAutoTarget(*Worker, 1.0);

		TestTrue(TEXT("the attack press is accepted"), Access::ApplyCombatInput(*Worker,
			{EAcNativeCombatInputKind::Press, AC_ATK_HEIGHT_MEDIUM}, 1.0) == nullptr);
		TestTrue(TEXT("the attack charges before sending"), Access::AdvanceCombat(*Worker, 1, 1.0).Bytes.empty());
		Access::ApplyCombatInput(*Worker, {EAcNativeCombatInputKind::Release}, 1.2);
		TestTrue(TEXT("the first attack is addressed to the primary"), Access::AdvanceCombat(*Worker, 1, 1.6).Bytes ==
			AcCore::EncodeTargetedMeleeAttack(1, {First, AC_ATK_HEIGHT_MEDIUM, 0.5f}));

		Access::Deliver(*Worker, {0xF7B0, Access::Player, 2, 0x01A7, 0}, 1.8);
		TestTrue(TEXT("ordinary successful completion sends no cancel"),
			Access::AdvanceCombat(*Worker, 2, 1.8).Bytes.empty());
		Access::Deliver(*Worker, {0xF7B0, Access::Player, 3, 0x01A7, 0x36}, 2.0);
		TestEqual(TEXT("the failed completion comes before selection changes"), Access::Selection(*Worker), First);
		const FAcNativeCombatStep Step = Access::AdvanceCombat(*Worker, 2, 2.0);
		if (bAutoRepeat)
		{
			TestTrue(TEXT("failed repeat completion sends CancelAttack"), Step.Bytes == AcCore::EncodeCancelAttack(2));
		}
		else
		{
			TestTrue(TEXT("failed one-shot completion sends no cancel"), Step.Bytes.empty());
		}

		Access::Deliver(*Worker, {0xF747, First, 0}, 2.2);
		Access::PumpCombatAutoTarget(*Worker, 2.2);
		TestEqual(TEXT("Auto Target still selects the replacement"), Access::Selection(*Worker), Second);
		Access::Deliver(*Worker, {0xF7B0, Access::Player, 4, 0x01A7, 0x36}, 2.25);
		TestTrue(TEXT("replacement and repeated error send no second cancellation"),
			Access::AdvanceCombat(*Worker, 3, 2.25).Bytes.empty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAdvancedCombatTest,
	"Mattekar.NativeCore.Selection.AdvancedCombat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAdvancedCombatTest::RunTest(const FString& Parameters)
{
	// Player option 12 (#6484): the build needs no target, goes on release at the charge reached to whatever is
	// selected then, and rides the separate power bar. The option is read when the stance changes.
	using Access = FAcNativeSelectionKeyTestAccess;
	using AcCore::ECombatMode;
	constexpr uint32 Foe = 0x80001001;
	constexpr uint32 Attackable = 0x10;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::PlaceCreature(*Worker, Access::Player, 10.0f, 0x8);
	Access::PlaceCreature(*Worker, Foe, 12.0f, Attackable);
	if (!TestTrue(TEXT("the advanced combat interface is on, auto repeat off"),
		Access::SetOption(*Worker, AcCore::AdvancedCombatInterfaceOptionId, true) &&
		Access::SetOption(*Worker, AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK, false)))
	{
		return false;
	}
	Access::SetCombatMode(*Worker, ECombatMode::Melee, 1);
	TestTrue(TEXT("entering melee latches the option"), Access::AdvanceCombat(*Worker, 1, 1.0).Bytes.empty());
	TestEqual(TEXT("an idle stance keeps the combat bar"), Access::MakeCombatBar(*Worker, 1.0).power_bar_mode,
		uint32(AC_POWER_BAR_COMBAT));

	TestTrue(TEXT("the press needs no target"), Access::ApplyCombatInput(*Worker,
		{EAcNativeCombatInputKind::Press, AC_ATK_HEIGHT_HIGH}, 1.0) == nullptr);
	TestTrue(TEXT("the build starts"), Access::AdvanceCombat(*Worker, 1, 1.0).Bytes.empty());
	TestTrue(TEXT("a held build past the slider's power sends nothing"),
		Access::AdvanceCombat(*Worker, 1, 1.6).Bytes.empty());
	const AcCombatBar Building = Access::MakeCombatBar(*Worker, 1.6);
	TestEqual(TEXT("the build rides the advanced power bar"), Building.power_bar_mode, uint32(AC_POWER_BAR_ADVANCED_COMBAT));
	Worker->SetSelection(Foe);
	TestTrue(TEXT("selecting during the build keeps it"), Access::AdvanceCombat(*Worker, 1, 1.7).Bytes.empty());
	Access::ApplyCombatInput(*Worker, {EAcNativeCombatInputKind::Release}, 1.75);
	TestTrue(TEXT("release sends the attack at the level reached to the selection"),
		Access::AdvanceCombat(*Worker, 1, 1.75).Bytes ==
		AcCore::EncodeTargetedMeleeAttack(1, {Foe, AC_ATK_HEIGHT_HIGH, 0.75f}));
	const AcCombatBar Sent = Access::MakeCombatBar(*Worker, 1.8);
	TestTrue(TEXT("the power bar holds the released power until the server is done"),
		Sent.power_bar_mode == AC_POWER_BAR_ADVANCED_COMBAT && Sent.charge_power == 0.75f);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 2, 0x01A7, 0}, 2.0);
	TestEqual(TEXT("then the combat bar returns"), Access::MakeCombatBar(*Worker, 2.0).power_bar_mode,
		uint32(AC_POWER_BAR_COMBAT));

	Worker->SetSelection(0);
	Access::ApplyCombatInput(*Worker, {EAcNativeCombatInputKind::Press, AC_ATK_HEIGHT_HIGH}, 3.0);
	Access::AdvanceCombat(*Worker, 2, 3.0);
	Access::ApplyCombatInput(*Worker, {EAcNativeCombatInputKind::Release}, 3.4);
	const FAcNativeCombatStep NoTarget = Access::AdvanceCombat(*Worker, 2, 3.4);
	TestTrue(TEXT("a release with nothing selected sends nothing and says so"),
		NoTarget.Bytes.empty() && NoTarget.Notice != nullptr);

	TestTrue(TEXT("the option goes off"), Access::SetOption(*Worker, AcCore::AdvancedCombatInterfaceOptionId, false));
	Access::AdvanceCombat(*Worker, 2, 4.0);
	TestTrue(TEXT("within the stance the latched interface stays"), Access::ApplyCombatInput(*Worker,
		{EAcNativeCombatInputKind::Press, AC_ATK_HEIGHT_HIGH}, 4.0) == nullptr);
	Access::ApplyCombatInput(*Worker, {EAcNativeCombatInputKind::Cancel}, 4.1);
	Access::AdvanceCombat(*Worker, 2, 4.1);
	Access::SetCombatMode(*Worker, ECombatMode::NonCombat, 2);
	Access::AdvanceCombat(*Worker, 2, 5.0);
	Access::SetCombatMode(*Worker, ECombatMode::Melee, 3);
	Access::AdvanceCombat(*Worker, 2, 6.0);
	TestTrue(TEXT("the next stance reads the option again"), Access::ApplyCombatInput(*Worker,
		{EAcNativeCombatInputKind::Press, AC_ATK_HEIGHT_HIGH}, 6.0) != nullptr);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRemovedSelectionTest,
	"Mattekar.NativeCore.Selection.RemovedInventoryItem", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRemovedSelectionTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSelectionKeyTestAccess;
	constexpr uint32 Item = 0x80001001;
	constexpr uint32 Other = 0x80001002;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	TestTrue(TEXT("item description decodes"), Access::Create(*Worker, Item));
	Worker->SetSelection(Item);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 1, 0x22, Item, Access::Player, 0, 0});
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 2, 0x24, Other});
	TestEqual(TEXT("another item's removal preserves selection"), Access::Selection(*Worker), Item);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 3, 0x24, Item});
	TestEqual(TEXT("removal clears selection even without a delete packet"), Access::Selection(*Worker), 0u);
	Access::Press(*Worker, 0x1000002Eu);
	TestEqual(TEXT("previous selection cannot restore the consumed item"), Access::Selection(*Worker), 0u);

	constexpr uint32 Pack = 0x80001003;
	constexpr uint32 Merchant = 0x70000001;
	TestTrue(TEXT("the ownership fixture objects decode"),
		Access::Create(*Worker, Other) && Access::Create(*Worker, Pack) && Access::Create(*Worker, Merchant));
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 4, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 5, 0x22, Pack, Access::Player, 0, 1});
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 6, 0x22, Other, Access::Player, 0, 0});
	Worker->SetSelection(Other);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 7, 0x22, Other, Pack, 0, 0});
	TestEqual(TEXT("moving within owned packs preserves selection"), Access::Selection(*Worker), Other);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 8, 0x22, Other, Merchant, 0, 0});
	TestEqual(TEXT("losing ownership clears the cached selection"), Access::Selection(*Worker), 0u);
	Access::Press(*Worker, 0x1000002Eu);
	TestEqual(TEXT("previous selection cannot restore the transferred item"), Access::Selection(*Worker), 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeVendorSelectionTest,
	"Mattekar.NativeCore.Selection.VendorStock", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeVendorSelectionTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSelectionKeyTestAccess;
	constexpr uint32 Vendor = 0x70000001;
	constexpr uint32 Unlimited = 0x80001001;
	constexpr uint32 Finite = 0x80001002;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 2, 0x62, Vendor, 0x80, 0, 550, 0, 0x3F800000,
		0x3F800000, 0, 0, 0, 2, 0xFFFFFFFF, Unlimited, 0x08, 0x00610001, 0x00440037, 0x80, 0, 100,
		0xFF000002, Finite, 0x08, 0x00620001, 0x00440038, 0x80, 0, 100});
	Worker->SetSelection(Unlimited);
	TestEqual(TEXT("unlimited stock can be selected without a world object"), Access::Selection(*Worker), Unlimited);
	Worker->SetSelection(Finite);
	uint32 Revision = 0;
	uint32 ObjectId = 0;
	FString Name;
	AcSelectionUse Use{};
	bool bHealthValid = false;
	float Health = 0.0f;
	AcSelectionMana Mana{};
	uint32 CastFlags = 0;
	TestTrue(TEXT("selection publishes from the vendor description"),
		Worker->ReadSelection(Revision, ObjectId, Name, Use, bHealthValid, Health, Mana, CastFlags));
	TestEqual(TEXT("the second click selects finite stock"), ObjectId, Finite);
	TestEqual(TEXT("with the clicked item's display name"), Name, FString(TEXT("b")));
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 3, 0x62, Vendor, 0x80, 0, 550, 0, 0x3F800000,
		0x3F800000, 0, 0, 0, 1, 0xFFFFFFFF, Unlimited, 0x08, 0x00610001, 0x00440037, 0x80, 0, 100});
	TestEqual(TEXT("a refresh clears vanished stock"), Access::Selection(*Worker), 0u);
	Worker->SetSelection(Unlimited);
	Access::CloseVendor(*Worker);
	TestEqual(TEXT("closing clears the active vendor selection"), Access::Selection(*Worker), 0u);
	Worker->SetSelection(Unlimited);
	TestEqual(TEXT("stock cannot be selected after close"), Access::Selection(*Worker), 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeUnopenedCorpseSelectionTest,
	"Mattekar.NativeCore.Selection.UnopenedCorpses", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeUnopenedCorpseSelectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using Access = FAcNativeSelectionKeyTestAccess;
	constexpr uint32 ClosestCorpseKey = 0x10000121u;
	constexpr uint32 NextCorpseKey = 0x10000122u;
	constexpr uint32 UseClosestCorpseKey = 0x1000003Eu;
	constexpr uint32 UseNextCorpseKey = 0x1000003Fu;
	constexpr uint32 Monster = 0x80002001u;
	constexpr uint32 NearCorpse = 0x80002002u;
	constexpr uint32 MidCorpse = 0x80002003u;
	constexpr uint32 FarCorpse = 0x80002004u;

	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	FUniqueSocket Peer;
	TSharedRef<FInternetAddr> Destination = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	if (!TestTrue(TEXT("loopback transport connects"), Access::ConnectLoopback(*Worker, Peer, Destination)))
	{
		return false;
	}
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::Deliver(*Worker, {AcCore::CreatePlayerMessageType, Access::Player});
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::PlaceCreature(*Worker, Access::Player, 10.0f, 0x8u);
	Access::PlaceCreature(*Worker, Monster, 12.0f, 0x10u);
	Access::PlaceCorpse(*Worker, NearCorpse, 15.0f);
	Access::PlaceCorpse(*Worker, MidCorpse, 22.0f);
	Access::PlaceCorpse(*Worker, FarCorpse, 30.0f);

	// Select Closest/Next Unopened Corpse ignores the closer monster and cycles all three unopened corpses.
	TestTrue(TEXT("Select Closest queues"), Access::Press(*Worker, ClosestCorpseKey, 1.0) == EAcNativeGameplayResult::Queued);
	TestEqual(TEXT("Select Closest picks nearest unopened corpse"), Access::Selection(*Worker), NearCorpse);
	TestEqual(TEXT("Select Closest does not use the corpse"), Access::ActionSequence(*Worker), 0u);
	TestFalse(TEXT("Select Closest does not mark the corpse opened"), Access::HasCorpseBeenOpened(*Worker, NearCorpse));

	Access::Press(*Worker, NextCorpseKey, 1.5);
	TestEqual(TEXT("Select Next steps to middle corpse"), Access::Selection(*Worker), MidCorpse);
	Access::Press(*Worker, NextCorpseKey, 2.0);
	TestEqual(TEXT("Select Next steps to far corpse"), Access::Selection(*Worker), FarCorpse);
	Access::Press(*Worker, NextCorpseKey, 2.5);
	TestEqual(TEXT("Select Next wraps to nearest corpse"), Access::Selection(*Worker), NearCorpse);

	// Use Closest Unopened Corpse selects and sends Use, marking the corpse opened.
	Worker->SetSelection(Monster);
	Access::Press(*Worker, UseClosestCorpseKey, 3.0);
	TestEqual(TEXT("Use Closest selects nearest unopened corpse"), Access::Selection(*Worker), NearCorpse);
	TestEqual(TEXT("Use Closest sends Use action"), Access::ActionSequence(*Worker), 1u);
	TestTrue(TEXT("Use Closest records corpse as opened"), Access::HasCorpseBeenOpened(*Worker, NearCorpse));

	// Subsequent Select/Next cycles skip the opened corpse.
	Access::Press(*Worker, ClosestCorpseKey, 3.5);
	TestEqual(TEXT("Select Closest skips opened near corpse"), Access::Selection(*Worker), MidCorpse);
	Access::Press(*Worker, NextCorpseKey, 4.0);
	TestEqual(TEXT("Select Next steps to far corpse"), Access::Selection(*Worker), FarCorpse);
	Access::Press(*Worker, NextCorpseKey, 4.5);
	TestEqual(TEXT("Select Next wraps past opened near corpse to middle"), Access::Selection(*Worker), MidCorpse);

	// Use Next Unopened Corpse steps from middle to far, opens it, and marks it opened.
	Access::Press(*Worker, UseNextCorpseKey, 5.0);
	TestEqual(TEXT("Use Next selects far corpse"), Access::Selection(*Worker), FarCorpse);
	TestEqual(TEXT("Use Next leaves the first corpse and sends Use"), Access::ActionSequence(*Worker), 3u);
	TestTrue(TEXT("Use Next records far corpse as opened"), Access::HasCorpseBeenOpened(*Worker, FarCorpse));

	// Use Closest opens the last remaining unopened corpse (middle).
	Access::Press(*Worker, UseClosestCorpseKey, 6.0);
	TestEqual(TEXT("Use Closest selects last unopened corpse"), Access::Selection(*Worker), MidCorpse);
	TestEqual(TEXT("Use Closest leaves the last corpse and sends Use"), Access::ActionSequence(*Worker), 5u);
	TestTrue(TEXT("Use Closest records middle corpse as opened"), Access::HasCorpseBeenOpened(*Worker, MidCorpse));

	// With all corpses opened and a non-corpse selected, Use Closest neither changes selection nor sends Use.
	Worker->SetSelection(Monster);
	Access::Press(*Worker, UseClosestCorpseKey, 7.0);
	TestEqual(TEXT("no unopened corpse leaves non-corpse selection alone"), Access::Selection(*Worker), Monster);
	TestEqual(TEXT("and sends no Use on the non-corpse"), Access::ActionSequence(*Worker), 5u);

	// Deleting a corpse clears its opened record (retail SetCorpseDeleted).
	Access::Deliver(*Worker, {0xF747u, NearCorpse, 0u}, 8.0);
	TestFalse(TEXT("DeleteObject removes corpse from opened set"), Access::HasCorpseBeenOpened(*Worker, NearCorpse));
	return true;
}

// #9506: A through a pile of corpses. What it opened by itself does not hold its next press; what the player chose does,
// until it has been opened. A corpse the server refuses counts as opened, so it can't trap the button.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeGamepadLootPileTest,
	"Mattekar.NativeCore.Selection.GamepadLootsAPile", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeGamepadLootPileTest::RunTest(const FString&)
{
	using Access = FAcNativeSelectionKeyTestAccess;
	constexpr uint32 First = 0x80002101u;
	constexpr uint32 Second = 0x80002102u;
	constexpr uint32 Third = 0x80002103u;
	constexpr uint32 Hidden = 0x80002104u;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	FUniqueSocket Peer;
	TSharedRef<FInternetAddr> Destination = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	if (!TestTrue(TEXT("loopback transport connects"), Access::ConnectLoopback(*Worker, Peer, Destination)))
	{
		return false;
	}
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::Deliver(*Worker, {AcCore::CreatePlayerMessageType, Access::Player});
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::PlaceCreature(*Worker, Access::Player, 10.0f, 0x8u);
	Access::PlaceCorpse(*Worker, Hidden, 11.0f);
	Access::PlaceCorpse(*Worker, First, 11.5f);
	Access::PlaceCorpse(*Worker, Second, 12.5f);
	Access::PlaceCorpse(*Worker, Third, 14.0f);
	double Now = 0.0;
	const auto Use = [&Worker, &Now]()
	{
		// The last corpse's window is open, or its walk over.
		Now += 6.0;
		Access::PressFocus(*Worker, EAcNativeFocusAction::Use, 0, {Hidden}, Now);
		return Access::Selection(*Worker);
	};

	TestEqual(TEXT("A opens the nearest it can see"), Use(), First);
	TestEqual(TEXT("with one use"), Access::ActionSequence(*Worker), 1u);
	Access::PressFocus(*Worker, EAcNativeFocusAction::Use, 0, {Hidden}, Now + 1.0);
	TestEqual(TEXT("pressed again on the way there, it goes on to no other"), Access::Selection(*Worker), First);
	TestEqual(TEXT("and sends nothing more"), Access::ActionSequence(*Worker), 1u);
	TestTrue(TEXT("and it is done with"), Access::HasCorpseBeenOpened(*Worker, First));
	TestEqual(TEXT("closed and still selected, it does not open again: the next one does"), Use(), Second);
	TestEqual(TEXT("and the one after"), Use(), Third);
	TestEqual(TEXT("each used once, and the one before it left"), Access::ActionSequence(*Worker), 5u);
	TestEqual(TEXT("with nothing new the nearest opens again"), Use(), First);

	constexpr uint32 Fourth = 0x80002105u;
	Access::PlaceCorpse(*Worker, Fourth, 15.0f);
	Access::PressFocus(*Worker, EAcNativeFocusAction::NextTarget);
	TestNotEqual(TEXT("RB leaves one done with"), Access::Selection(*Worker), First);
	Worker->SetSelection(Third);
	TestEqual(TEXT("one the player chose opens again, before a new one"), Use(), Third);
	TestEqual(TEXT("but only once"), Use(), Fourth);

	// Still standing up from the last item: the server is too busy for the use, and one press is enough.
	constexpr uint32 Fifth = 0x80002106u;
	constexpr uint32 TooBusy = 0x1Du;
	Access::AnswerUse(*Worker, 0);
	Access::PlaceCorpse(*Worker, Fifth, 16.0f);
	Now = FPlatformTime::Seconds();
	TestEqual(TEXT("the press goes to the new corpse"), Use(), Fifth);
	const uint32 Sent = Access::ActionSequence(*Worker);
	Access::AnswerUse(*Worker, TooBusy);
	Access::PumpDeferredUse(*Worker, FPlatformTime::Seconds() + 1.0);
	TestEqual(TEXT("a busy server is asked again"), Access::ActionSequence(*Worker), Sent + 1);
	Access::AnswerUse(*Worker, 0);
	Access::PumpDeferredUse(*Worker, FPlatformTime::Seconds() + 2.0);
	TestEqual(TEXT("and once it answers, no more"), Access::ActionSequence(*Worker), Sent + 1);

	constexpr uint32 Sixth = 0x80002107u;
	Access::PlaceCorpse(*Worker, Sixth, 17.0f);
	Worker->SetSelection(0);
	Access::PressFocus(*Worker, EAcNativeFocusAction::Use, 0, {Hidden}, FPlatformTime::Seconds() + 10.0);
	Access::ExpireFocusUse(*Worker);
	Access::AnswerUse(*Worker, TooBusy);
	TestFalse(TEXT("given up on, the corpse still counts as unopened"), Access::HasCorpseBeenOpened(*Worker, Sixth));

	// The stick on the way breaks the walk off: that corpse is still to be opened, and A goes back to it at once.
	Now = FPlatformTime::Seconds() + 20.0;
	TestEqual(TEXT("A sets off"), Use(), Sixth);
	Access::MoveStick(*Worker, Now);
	TestFalse(TEXT("broken off, it was not opened"), Access::HasCorpseBeenOpened(*Worker, Sixth));
	constexpr uint32 Seventh = 0x80002108u;
	Access::PlaceCorpse(*Worker, Seventh, 10.5f);
	const uint32 BeforeSecond = Access::ActionSequence(*Worker);
	Access::AnswerUse(*Worker, 0);
	Access::PressFocus(*Worker, EAcNativeFocusAction::Use, 0, {Hidden}, Now + 1.0);
	TestEqual(TEXT("the next A goes for the same one"), Access::Selection(*Worker), Sixth);
	TestEqual(TEXT("with a new use"), Access::ActionSequence(*Worker), BeforeSecond + 1);
	Access::StartFocusUse(*Worker, FPlatformTime::Seconds());
	Access::AnswerUse(*Worker, TooBusy);
	Access::MoveStick(*Worker, FPlatformTime::Seconds());
	Access::PumpDeferredUse(*Worker, FPlatformTime::Seconds() + 1.0);
	TestEqual(TEXT("and a use that waits for a busy server is not sent once the player moves"),
		Access::ActionSequence(*Worker), BeforeSecond + 1);
	Access::PressFocus(*Worker, EAcNativeFocusAction::Use, 0, {Hidden}, Now + 3.0);
	TestEqual(TEXT("until the next press"), Access::ActionSequence(*Worker), BeforeSecond + 2);

	// The same for what is no container: a townsperson.
	constexpr uint32 Townsperson = 0x80002301u;
	Access::AnswerUse(*Worker, 0);
	Access::PlaceTownsperson(*Worker, Townsperson, 10.4f);
	for (const bool bHeldBack : {true, false})
	{
		Now += 10.0;
		Worker->SetSelection(Townsperson);
		const uint32 BeforeTalk = Access::ActionSequence(*Worker);
		Access::PressFocus(*Worker, EAcNativeFocusAction::Use, 0, {Hidden}, Now);
		TestEqual(TEXT("A goes to the townsperson"), Access::Selection(*Worker), Townsperson);
		TestEqual(TEXT("with one use"), Access::ActionSequence(*Worker), BeforeTalk + 1);
		Access::StartFocusUse(*Worker, FPlatformTime::Seconds());
		if (bHeldBack)
		{
			Access::AnswerUse(*Worker, TooBusy);
		}
		Access::MoveStick(*Worker, FPlatformTime::Seconds());
		if (!bHeldBack)
		{
			Access::AnswerUse(*Worker, TooBusy);
		}
		Access::PumpDeferredUse(*Worker, Now + 5.0);
		TestEqual(bHeldBack ? TEXT("the busy server is not asked again after a step") :
			TEXT("nor when it answers after the step"), Access::ActionSequence(*Worker), BeforeTalk + 1);
	}
	// A new press before the broken off use is answered: that answer is not the new use's.
	Now += 10.0;
	Worker->SetSelection(Townsperson);
	Access::PressFocus(*Worker, EAcNativeFocusAction::Use, 0, {Hidden}, Now);
	Access::MoveStick(*Worker, Now + 0.5);
	Worker->SetSelection(Sixth);
	const uint32 BeforeOther = Access::ActionSequence(*Worker);
	Access::PressFocus(*Worker, EAcNativeFocusAction::Use, 0, {Hidden}, Now + 1.0);
	TestEqual(TEXT("the new press goes out"), Access::ActionSequence(*Worker), BeforeOther + 1);
	Access::StartFocusUse(*Worker, FPlatformTime::Seconds());
	Access::AnswerUse(*Worker, TooBusy);
	Access::PumpDeferredUse(*Worker, Now + 5.0);
	TestEqual(TEXT("and only once"), Access::ActionSequence(*Worker), BeforeOther + 1);
	Access::AnswerUse(*Worker, 0);

	// However long the first one takes: its answer comes after the second use, and the second's after the third.
	Now += 20.0;
	const auto UseChosen = [&Worker, Hidden](uint32 Id, double At)
	{
		Worker->SetSelection(Id);
		Access::PressFocus(*Worker, EAcNativeFocusAction::Use, 0, {Hidden}, At);
	};
	UseChosen(Townsperson, Now);
	Access::MoveStick(*Worker, Now + 0.5);
	UseChosen(Sixth, Now + 6.0);
	Access::AnswerUse(*Worker, 0);
	UseChosen(Townsperson, Now + 6.5);
	TestEqual(TEXT("the third goes to the townsperson"), Access::Selection(*Worker), Townsperson);
	const uint32 AllThree = Access::ActionSequence(*Worker);
	Access::StartFocusUse(*Worker, FPlatformTime::Seconds());
	Access::AnswerUse(*Worker, TooBusy);
	Access::PumpDeferredUse(*Worker, Now + 9.0);
	TestEqual(TEXT("the third is not sent for the second's answer"), Access::ActionSequence(*Worker), AllThree);
	Access::AnswerUse(*Worker, 0);
	Now += 20.0;
	Worker->SetSelection(Sixth);
	Access::PressFocus(*Worker, EAcNativeFocusAction::Use, 0, {Hidden}, Now);
	const uint32 BeforePlugin = Access::ActionSequence(*Worker);

	// A plugin uses the same corpse just after the player: its use is its own.
	Access::StartFocusUse(*Worker, FPlatformTime::Seconds());
	Access::AnswerUse(*Worker, 0);
	Access::PluginUse(*Worker, Sixth, Now + 4.0);
	const uint32 PluginSent = Access::ActionSequence(*Worker);
	TestEqual(TEXT("the plugin's use goes out"), PluginSent, BeforePlugin + 1);
	Access::AnswerUse(*Worker, TooBusy);
	Access::PumpDeferredUse(*Worker, Now + 6.0);
	TestEqual(TEXT("refused by a busy server, it is not sent again"), Access::ActionSequence(*Worker), PluginSent);

	// No answer at all: the corpse was never opened, unless it had been before.
	constexpr uint32 Eighth = 0x80002109u;
	Access::PlaceCorpse(*Worker, Eighth, 10.2f);
	Worker->SetSelection(Eighth);
	Now += 20.0;
	TestEqual(TEXT("A sets off for another"), Use(), Eighth);
	TestTrue(TEXT("done with while on the way"), Access::HasCorpseBeenOpened(*Worker, Eighth));
	Access::Expire(*Worker, Now + 60.0);
	TestFalse(TEXT("timed out, it is still to be opened"), Access::HasCorpseBeenOpened(*Worker, Eighth));
	Now += 80.0;
	TestEqual(TEXT("so A goes for it again"), Use(), Eighth);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 3, 0x196, Eighth, 0});
	Access::AnswerUse(*Worker, 0);
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 4, 0x52, Eighth});
	Worker->SetSelection(0);
	Worker->SetSelection(Eighth);
	TestEqual(TEXT("and once more after it was open"), Use(), Eighth);
	Access::Expire(*Worker, Now + 60.0);
	TestTrue(TEXT("a time-out then changes nothing"), Access::HasCorpseBeenOpened(*Worker, Eighth));
	return true;
}

// The way back into a corpse closed by accident: LB, then A.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeGamepadReopensTest,
	"Mattekar.NativeCore.Selection.GamepadReopensTheClosed", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeGamepadReopensTest::RunTest(const FString&)
{
	using Access = FAcNativeSelectionKeyTestAccess;
	constexpr uint32 First = 0x80002101u;
	constexpr uint32 Second = 0x80002102u;
	constexpr uint32 Third = 0x80002103u;
	constexpr uint32 Item = 0x80002200u;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	FUniqueSocket Peer;
	TSharedRef<FInternetAddr> Destination = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	if (!TestTrue(TEXT("loopback transport connects"), Access::ConnectLoopback(*Worker, Peer, Destination)))
	{
		return false;
	}
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	Access::Deliver(*Worker, {AcCore::CreatePlayerMessageType, Access::Player});
	Access::Deliver(*Worker, {0xF7B0, Access::Player, 1, 0x13, 0, 1, 0, Access::Player, 0, 0, 0, 0, 0});
	Access::PlaceCreature(*Worker, Access::Player, 10.0f, 0x8u);
	Access::PlaceCorpse(*Worker, First, 11.0f);
	Access::PlaceCorpse(*Worker, Second, 12.0f);
	Access::PlaceCorpse(*Worker, Third, 13.0f);
	double Now = FPlatformTime::Seconds();
	uint32 Sequence = 2;
	const auto Press = [&Worker, &Now](EAcNativeFocusAction Action)
	{
		Now += 6.0;
		Access::PressFocus(*Worker, Action, 0, {}, Now);
		return Access::Selection(*Worker);
	};
	const auto Open = [&Worker, &Sequence](uint32 Corpse, bool bWithItem = true)
	{
		if (bWithItem)
		{
			Access::Deliver(*Worker, {0xF7B0, Access::Player, Sequence++, 0x196, Corpse, 1, Item + (Corpse & 0xFu), 0});
		}
		else
		{
			Access::Deliver(*Worker, {0xF7B0, Access::Player, Sequence++, 0x196, Corpse, 0});
		}
		Access::AnswerUse(*Worker, 0);
	};
	const auto Close = [&Worker, &Sequence](uint32 Corpse)
	{
		Access::Deliver(*Worker, {0xF7B0, Access::Player, Sequence++, 0x52, Corpse});
	};
	constexpr EAcNativeFocusAction A = EAcNativeFocusAction::Use;
	constexpr EAcNativeFocusAction LB = EAcNativeFocusAction::PreviousTarget;

	TestEqual(TEXT("A opens the first"), Press(A), First);
	Open(First);
	Close(First);
	TestEqual(TEXT("closed, LB goes back to it"), Press(LB), First);
	const uint32 Sent = Access::ActionSequence(*Worker);
	TestEqual(TEXT("and A opens it again"), Press(A), First);
	TestEqual(TEXT("with a use"), Access::ActionSequence(*Worker), Sent + 1);
	Open(First);
	Close(First);
	TestEqual(TEXT("without LB, A goes to the next"), Press(A), Second);
	TestEqual(TEXT("and on the way there LB still means the one closed"), Press(LB), First);
	TestNotEqual(TEXT("pressed again it steps on"), Press(LB), First);
	Worker->SetSelection(Second);
	TestEqual(TEXT("the second is opened"), Press(A), Second);
	Open(Second);
	Close(Second);
	constexpr uint32 Hostile = 0x80002300u;
	Access::PlaceCreature(*Worker, Hostile, 20.0f, 0x10u);
	Access::SetCombatMode(*Worker, AcCore::ECombatMode::Melee, 1);
	TestEqual(TEXT("a fight comes first"), Press(LB), Hostile);
	TestEqual(TEXT("for every LB"), Press(LB), Hostile);
	Access::Deliver(*Worker, {0xF747, Hostile, 0});
	TestEqual(TEXT("the fight over, LB means the one closed last"), Press(LB), Second);
	Worker->SetSelection(Third);
	TestEqual(TEXT("the third is opened"), Press(A), Third);
	Open(Third, false);
	Close(Third);
	Worker->SetSelection(0);
	TestNotEqual(TEXT("one with nothing left in it is not gone back to"), Press(LB), Third);
	return true;
}

#endif
