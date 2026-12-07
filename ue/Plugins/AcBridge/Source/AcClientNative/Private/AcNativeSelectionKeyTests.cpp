#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcMagicCombatEvents.h"
#include "AcNativeGameplay.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"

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
	static EAcNativeGameplayResult Press(FAcNativeSessionWorker& Worker, uint32 RetailAction)
	{
		const EAcNativeGameplayResult Result = Worker.RequestSelectionKey(RetailAction);
		FAcNativeGameplayCommand Command;
		if (Worker.GameplayCommands.Dequeue(Command))
		{
			if (const FAcNativeSelectionKeyCommand* Key = std::get_if<FAcNativeSelectionKeyCommand>(&Command))
			{
				Worker.ApplySelectionKey(Key->RetailAction);
			}
		}
		return Result;
	}

	static uint32 Selection(const FAcNativeSessionWorker& Worker)
	{
		return Worker.SelectedObjectId;
	}

	static void Deliver(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words, double Now = 0.0)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, Now);
	}

	static void PlaceCreature(FAcNativeSessionWorker& Worker, uint32 Id, float East, uint32 Flags)
	{
		uint32 EastWord = 0;
		FMemory::Memcpy(&EastWord, &East, sizeof(EastWord));
		constexpr uint32 HasPosition = 1u << 15;
		constexpr uint32 HasRadar = 1u << 23;
		constexpr uint32 Ten = 0x41200000u;
		constexpr uint32 One = 0x3F800000u;
		Deliver(Worker, {0xF745, Id, 0x11, HasPosition, 0, 0xDA55001D, EastWord, Ten, 0, One, 0, 0, 0,
			0, 0, 0, 0, 0, HasRadar, 0, 0x03450321, 0x10, Flags, 4});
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

#endif
