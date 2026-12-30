#include "AcNativeCasting.h"
#include "AcNativeCombat.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcPlayerStateActions.h"
#include "AcCore/AcShadowState.h"
#include "Misc/AutomationTest.h"

#include <initializer_list>

namespace
{
	struct FStanceAttackFixture
	{
		static constexpr uint32 Player = 0x50001234u;
		static constexpr uint32 Target = 0x80004322u;
		static constexpr uint32 Sequence = 4u;
		AcCore::FShadowState World;
		FAcNativeCombat Combat;
		AcCore::FCombatMotionState Motion{0x8000003Du, true, false, true, 0, true};
		uint32 Selection = Target;

		bool Apply(std::initializer_list<uint32> Words)
		{
			AcCore::FInboundMessage Message;
			return World.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), Message) ==
				AcCore::EInboundDecode::Decoded;
		}

		bool Initialize(AcCore::ECombatMode InitialWeaponMode = AcCore::ECombatMode::Melee)
		{
			if (!Apply({0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0}) ||
				!Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 8}) ||
				!Apply({0xF745, Target, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x14}))
			{
				return false;
			}
			if (InitialWeaponMode == AcCore::ECombatMode::Missile)
			{
				constexpr uint32 Bow = 0x80004321u;
				return Apply({0xF745, Bow, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x100, 0}) &&
					Apply({0xF7B0, Player, 2, 0x23, Bow, 1u << 22});
			}
			return true;
		}

		bool Confirm(AcCore::ECombatMode Mode)
		{
			const uint8 Bytes[] = {0xCD, 0x02, 0, 0, 1, 0x28, 0, 0, 0, static_cast<uint8>(Mode), 0, 0, 0};
			AcCore::FInboundMessage Message;
			if (World.Consume(Bytes, sizeof(Bytes), Message) != AcCore::EInboundDecode::Decoded)
			{
				return false;
			}
			Motion.Style = Mode == AcCore::ECombatMode::Missile ? 0x8000003Fu : 0x8000003Eu;
			Motion.PendingActionCount = 1;
			return AcCore::GetPlayerCombatMode(World) == Mode;
		}

		const TCHAR* Input(EAcNativeCombatInputKind Kind, double Now)
		{
			return Combat.ApplyInput({Kind, AC_ATK_HEIGHT_LOW}, World, Motion, Selection, Now);
		}

		AcCore::FClientRuleProfile Rules;

		FAcNativeCombatStep Advance(double Now, uint64 Options = 0)
		{
			return Combat.Advance(World, Motion, Selection, Options, Sequence, Now, Rules);
		}

		bool SendMeleeAttack()
		{
			if (!Initialize() || !Confirm(AcCore::ECombatMode::Melee))
			{
				return false;
			}
			Motion.PendingActionCount = 0;
			Advance(10.0);
			if (Input(EAcNativeCombatInputKind::Press, 10.0))
			{
				return false;
			}
			Advance(10.0);
			Input(EAcNativeCombatInputKind::Release, 10.1);
			return Advance(10.6).Bytes == AcCore::EncodeTargetedMeleeAttack(Sequence,
				{Target, AC_ATK_HEIGHT_LOW, 0.5f});
		}

		bool ObserveCombatEvent(std::initializer_list<uint32> Words)
		{
			AcCore::FInboundMessage Message;
			if (World.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), Message) !=
				AcCore::EInboundDecode::Decoded)
			{
				return false;
			}
			Combat.Observe(Message, Player);
			return true;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeStanceAttackInputTest, "Mattekar.NativeCore.Combat.StanceAttackInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeStanceAttackInputTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	for (const ECombatMode Mode : {ECombatMode::Melee, ECombatMode::Missile})
	{
		FStanceAttackFixture Fixture;
		if (!TestTrue(TEXT("combat fixture is populated"), Fixture.Initialize(Mode)))
		{
			return false;
		}
		if (Mode == ECombatMode::Melee)
		{
			TestNull(TEXT("stance key requests melee"), Fixture.Input(EInput::Toggle, 10.0));
		}
		else
		{
			TestTrue(TEXT("missile stance is requested for the wielded bow"),
				Fixture.Combat.RequestMode(Mode, Fixture.World, Fixture.Motion, 10.0) == EAcNativeStanceRequest::Accepted);
		}
		TestNull(TEXT("same-frame attack edge is retained"), Fixture.Input(EInput::Press, 10.0));
		TestTrue(TEXT("only the stance request is sent before confirmation"),
			Fixture.Advance(10.0).Bytes == AcCore::EncodeChangeCombatMode(Fixture.Sequence, static_cast<uint32>(Mode)));
		TestNull(TEXT("release before the stance confirms is accepted"), Fixture.Input(EInput::Release, 10.02));
		TestTrue(TEXT("the charge deadline cannot send before confirmation"), Fixture.Advance(10.6).Bytes.empty());
		if (!TestTrue(TEXT("server confirms the physical stance"), Fixture.Confirm(Mode)))
		{
			return false;
		}
		const AcCore::FTargetedAttack Attack{Fixture.Target, AC_ATK_HEIGHT_LOW, 0.5f};
		const std::vector<uint8> Expected = Mode == ECombatMode::Melee
			? AcCore::EncodeTargetedMeleeAttack(Fixture.Sequence, Attack)
			: AcCore::EncodeTargetedMissileAttack(Fixture.Sequence, Attack);
		if (Mode == ECombatMode::Missile)
		{
			Fixture.Motion.bForwardReady = false;
			TestTrue(TEXT("the missile attack waits for forward readiness"), Fixture.Advance(10.605).Bytes.empty());
			Fixture.Motion.bForwardReady = true;
		}
		TestTrue(TEXT("confirmation sends the mature attack once, with the original target and height"),
			Fixture.Advance(10.61).Bytes == Expected);
		TestTrue(TEXT("the released attack does not send twice"), Fixture.Advance(10.7).Bytes.empty());
	}

	FStanceAttackFixture BeforeCharge;
	if (!TestTrue(TEXT("early confirmation fixture is populated"), BeforeCharge.Initialize()))
	{
		return false;
	}
	BeforeCharge.Input(EInput::Toggle, 10.0);
	BeforeCharge.Advance(10.0);
	TestTrue(TEXT("server confirms before the charge is mature"), BeforeCharge.Confirm(ECombatMode::Melee));
	BeforeCharge.Advance(10.1);
	TestNull(TEXT("an already sampled early press can arrive after the mode confirmation"),
		BeforeCharge.Combat.ApplyInput({EInput::Press, AC_ATK_HEIGHT_LOW, 0.0f, 10.04},
			BeforeCharge.World, BeforeCharge.Motion, BeforeCharge.Selection, 10.11));
	BeforeCharge.Input(EInput::Release, 10.12);
	TestTrue(TEXT("confirmation does not bypass the normal charge time"), BeforeCharge.Advance(10.2).Bytes.empty());
	TestTrue(TEXT("charge is still short before the original press deadline"), BeforeCharge.Advance(10.53).Bytes.empty());
	TestTrue(TEXT("charge matures from the press rather than stance confirmation"),
		BeforeCharge.Advance(10.55).Bytes == AcCore::EncodeTargetedMeleeAttack(BeforeCharge.Sequence,
			{BeforeCharge.Target, AC_ATK_HEIGHT_LOW, 0.5f}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeStanceTurnedBackTest, "Mattekar.NativeCore.Combat.StanceTurnedBack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeStanceTurnedBackTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	FStanceAttackFixture Unsent;
	if (!TestTrue(TEXT("combat fixture is populated"), Unsent.Initialize()))
	{
		return false;
	}
	Unsent.Motion.PendingActionCount = 1;
	Unsent.Input(EInput::Toggle, 10.0);
	TestTrue(TEXT("the change waits for the stance to be ready"), Unsent.Advance(10.0).Bytes.empty());
	TestNull(TEXT("the key again while it waits is taken"), Unsent.Input(EInput::Toggle, 10.2));
	Unsent.Motion.PendingActionCount = 0;
	TestTrue(TEXT("and the change still goes"), Unsent.Advance(10.3).Bytes ==
		AcCore::EncodeChangeCombatMode(Unsent.Sequence, static_cast<uint32>(ECombatMode::Melee)));

	FStanceAttackFixture Sent;
	if (!TestTrue(TEXT("combat fixture is populated"), Sent.Initialize()))
	{
		return false;
	}
	Sent.Input(EInput::Toggle, 10.0);
	TestTrue(TEXT("the change is sent"), Sent.Advance(10.0).SentMode == ECombatMode::Melee &&
		AcCore::SetSentPlayerCombatMode(Sent.World, ECombatMode::Melee));
	TestNull(TEXT("the key again is taken before the server answers"), Sent.Input(EInput::Toggle, 10.05));
	TestTrue(TEXT("and asks for peace"), Sent.Combat.GetRequestedMode() == ECombatMode::NonCombat);
	Sent.Motion.Style = 0x8000003Eu;
	TestTrue(TEXT("which goes once the stance is ready"), Sent.Advance(10.1).Bytes ==
		AcCore::EncodeChangeCombatMode(Sent.Sequence, static_cast<uint32>(ECombatMode::NonCombat)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSentStanceWithoutQualityTest, "Mattekar.NativeCore.Combat.SentStanceWithoutQuality",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSentStanceWithoutQualityTest::RunTest(const FString&)
{
	// GDLE answers a stance change with the stance motion alone, never the CombatMode quality ACE sends; retail keeps
	// the mode it sent, so the attack must go out on the motion without a quality update.
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	FStanceAttackFixture Fixture;
	if (!TestTrue(TEXT("combat fixture is populated"), Fixture.Initialize()))
	{
		return false;
	}
	Fixture.Input(EInput::Toggle, 10.0);
	Fixture.Input(EInput::Press, 10.0);
	const FAcNativeCombatStep Sent = Fixture.Advance(10.0);
	TestTrue(TEXT("the stance request names the mode it sent"), Sent.SentMode == ECombatMode::Melee);
	TestTrue(TEXT("the sent mode is kept as the player's mode"), AcCore::SetSentPlayerCombatMode(Fixture.World, Sent.SentMode));
	TestTrue(TEXT("the player reads as in melee without a quality update"),
		AcCore::GetPlayerCombatMode(Fixture.World) == ECombatMode::Melee);
	Fixture.Motion.Style = 0x8000003Eu;
	Fixture.Motion.PendingActionCount = 1;
	Fixture.Input(EInput::Release, 10.02);
	TestTrue(TEXT("the stance motion alone lets the attack send"),
		Fixture.Advance(10.61).Bytes == AcCore::EncodeTargetedMeleeAttack(Fixture.Sequence,
			{Fixture.Target, AC_ATK_HEIGHT_LOW, 0.5f}));
	TestTrue(TEXT("an attack step names no sent mode"), Fixture.Advance(10.7).SentMode == ECombatMode::Unknown);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeStanceAttackInvalidationTest, "Mattekar.NativeCore.Combat.StanceAttackInvalidation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeStanceAttackInvalidationTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	FStanceAttackFixture LostTarget;
	if (!TestTrue(TEXT("target loss fixture is populated"), LostTarget.Initialize()))
	{
		return false;
	}
	TestNotNull(TEXT("peace without a pending physical stance still refuses attack"), LostTarget.Input(EInput::Press, 10.0));
	LostTarget.Input(EInput::Toggle, 10.0);
	LostTarget.Input(EInput::Press, 10.0);
	LostTarget.Advance(10.0);
	LostTarget.Selection = 0;
	const FAcNativeCombatStep Lost = LostTarget.Advance(10.2);
	TestTrue(TEXT("a lost target invalidates the input while stance is pending"), Lost.Bytes.empty() && Lost.Notice);
	LostTarget.Selection = LostTarget.Target;
	TestTrue(TEXT("late stance confirmation is still received"), LostTarget.Confirm(ECombatMode::Melee));
	TestTrue(TEXT("reselecting does not replay the invalidated input"), LostTarget.Advance(11.0).Bytes.empty());

	FStanceAttackFixture Unconfirmed;
	if (!TestTrue(TEXT("stance timeout fixture is populated"), Unconfirmed.Initialize()))
	{
		return false;
	}
	Unconfirmed.Input(EInput::Toggle, 20.0);
	Unconfirmed.Input(EInput::Press, 20.0);
	Unconfirmed.Input(EInput::Release, 20.02);
	Unconfirmed.Advance(20.0);
	const FAcNativeCombatStep Failed = Unconfirmed.Advance(28.0);
	TestTrue(TEXT("the stance deadline discards the buffered attack"), Failed.Bytes.empty() && Failed.Notice);
	TestTrue(TEXT("a late confirmation remains a valid server update"), Unconfirmed.Confirm(ECombatMode::Melee));
	TestTrue(TEXT("late confirmation cannot start the expired attack"), Unconfirmed.Advance(29.0).Bytes.empty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAdvancedCombatLatchTest, "Mattekar.NativeCore.Combat.AdvancedCombatLatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAdvancedCombatLatchTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	constexpr uint64 Advanced = uint64{1} << AcCore::AdvancedCombatInterfaceOptionId;
	FStanceAttackFixture Fixture;
	if (!TestTrue(TEXT("latch fixture is populated"), Fixture.Initialize()))
	{
		return false;
	}
	Fixture.Selection = 0;
	Fixture.Input(EInput::Toggle, 10.0);
	Fixture.Advance(10.0);
	if (!TestTrue(TEXT("server confirms melee"), Fixture.Confirm(ECombatMode::Melee)))
	{
		return false;
	}
	// The session observes the mode before it handles input, so a press on the tick the mode change arrives reads the
	// new stance's latch rather than the one taken in peace.
	Fixture.Combat.ObserveCombatMode(ECombatMode::Melee, Advanced);
	TestNull(TEXT("an advanced press without a target is accepted in the new stance"), Fixture.Input(EInput::Press, 10.1));
	Fixture.Input(EInput::Release, 10.2);
	Fixture.Combat.ObserveCombatMode(ECombatMode::Melee, 0);
	TestNull(TEXT("turning the option off within the stance keeps the latch until the next mode change"),
		Fixture.Input(EInput::Press, 10.3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDrawAndAttackTest, "Mattekar.NativeCore.Combat.DrawAndAttack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDrawAndAttackTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	FAcNativeCombatInput Draw{EAcNativeCombatInputKind::Press, AC_ATK_HEIGHT_LOW};
	Draw.bDrawsWeapon = true;
	for (const uint64 Options : {uint64{0}, uint64{1} << AcCore::AdvancedCombatInterfaceOptionId})
	{
		FStanceAttackFixture Fixture;
		if (!TestTrue(TEXT("the fixture is populated"), Fixture.Initialize()))
		{
			return false;
		}
		// The enemy it was pressed on, not what is selected by the time it is taken from the queue.
		Draw.TargetId = Fixture.Target;
		TestNull(TEXT("one tap at peace is accepted"),
			Fixture.Combat.ApplyInput(Draw, Fixture.World, Fixture.Motion, 0, 10.0));
		TestTrue(TEXT("it draws the weapon"), Fixture.Advance(10.0, Options).SentMode == ECombatMode::Melee);
		if (!TestTrue(TEXT("server confirms melee"), Fixture.Confirm(ECombatMode::Melee)))
		{
			return false;
		}
		if (Options)
		{
			// The advanced interface attacks what is selected as the attack goes, and this one what it was pressed on.
			Fixture.Selection = Fixture.Player;
		}
		bool bAttacked = false;
		for (double Now = 10.6; Now < 12.0; Now += 0.1)
		{
			const FAcNativeCombatStep Step = Fixture.Advance(Now, Options);
			TestTrue(TEXT("and attacks once"), Step.Bytes.empty() || !bAttacked);
			bAttacked |= Step.Attack.TargetId == Fixture.Target && !Step.Bytes.empty();
		}
		TestTrue(TEXT("with nothing more pressed"), bAttacked);
	}

	FStanceAttackFixture Caster;
	constexpr uint32 Wand = 0x80004321u;
	if (!TestTrue(TEXT("a wand is wielded"), Caster.Initialize() &&
		Caster.Apply({0xF745, Wand, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x8000, 0}) &&
		Caster.Apply({0xF7B0, Caster.Player, 2, 0x23, Wand, 1u << 24})))
	{
		return false;
	}
	TestNull(TEXT("with a caster the tap is accepted"),
		Caster.Combat.ApplyInput(Draw, Caster.World, Caster.Motion, Caster.Selection, 10.0));
	TestTrue(TEXT("and only takes the magic stance"), Caster.Combat.GetRequestedMode() == ECombatMode::Magic);
	TestTrue(TEXT("without a word about attacks"), !Caster.Advance(10.0).Notice);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeMeleeApproachReplyTest, "Mattekar.NativeCore.Combat.MeleeApproachReply",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeMeleeApproachReplyTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	FStanceAttackFixture Approach;
	FStanceAttackFixture Unanswered;
	if (!TestTrue(TEXT("the matched approach fixture sends an attack"), Approach.SendMeleeAttack()) ||
		!TestTrue(TEXT("the unmatched approach fixture sends an attack"), Unanswered.SendMeleeAttack()))
	{
		return false;
	}

	Approach.Combat.ObserveMoveToObject(Approach.Target);
	Unanswered.Combat.ObserveMoveToObject(Unanswered.Target + 1);
	TestNotNull(TEXT("movement to another target leaves the request timeout armed"), Unanswered.Advance(25.7).Notice);
	TestNull(TEXT("the unanswered request timeout releases input"), Unanswered.Input(EInput::Press, 25.8));

	TestNull(TEXT("the accepted approach is still waiting at sixty seconds"), Approach.Advance(70.6).Notice);
	const AcCombatBar Pending = Approach.Combat.MakeBar(ECombatMode::Melee, 70.6, 0, std::nullopt);
	TestTrue(TEXT("the approach holds the reply flag"), (Pending.flags & AC_COMBAT_BAR_SERVER_PENDING) != 0);
	TestFalse(TEXT("the approach does not start a swing"), Approach.Combat.IsAttacking());
	TestNotNull(TEXT("the accepted approach blocks a duplicate manual request"), Approach.Input(EInput::Press, 70.7));
	TestTrue(TEXT("server acknowledges the swing"), Approach.ObserveCombatEvent({0xF7B0, Approach.Player, 2, 0x01B8}));
	TestNull(TEXT("a commenced swing is governed by the server"), Approach.Advance(70.8).Notice);
	TestTrue(TEXT("the swing is active"), Approach.Combat.IsAttacking());
	TestTrue(TEXT("server completes the swing"),
		Approach.ObserveCombatEvent({0xF7B0, Approach.Player, 3, 0x01A7, 0}));
	TestNull(TEXT("completion allows a new attack"), Approach.Input(EInput::Press, 70.9));

	// #9623: the server starts an attack and its AttackDone never comes. Item uses are refused while it lasts.
	FStanceAttackFixture Lost;
	if (!TestTrue(TEXT("the lost attack fixture sends an attack"), Lost.SendMeleeAttack()) ||
		!TestTrue(TEXT("the server starts it"), Lost.ObserveCombatEvent({0xF7B0, Lost.Player, 2, 0x01B8})))
	{
		return false;
	}
	constexpr double Cap = FAcNativeCombat::StartedAttackSeconds;
	Lost.Advance(20.0);
	Lost.Advance(20.0 + Cap - 0.1);
	TestTrue(TEXT("a long attack is left alone"), Lost.Combat.IsAttacking());
	Lost.Combat.ObserveMoveToObject(Lost.Target);
	Lost.Advance(30.0);
	Lost.Advance(20.0 + Cap + 1.0);
	TestTrue(TEXT("the server's walk to the target starts the wait again"), Lost.Combat.IsAttacking());
	TestTrue(TEXT("one that never ends is cancelled"),
		Lost.Advance(30.0 + Cap).Bytes == AcCore::EncodeCancelAttack(Lost.Sequence));
	TestFalse(TEXT("and is over"), Lost.Combat.IsAttacking());
	TestNull(TEXT("so a new attack is allowed"), Lost.Input(EInput::Press, 30.1 + Cap));

	// The same with a stance change waiting for that attack: the count starts at the attack, not after the wait.
	FStanceAttackFixture Waiting;
	if (!TestTrue(TEXT("the waiting fixture sends an attack"), Waiting.SendMeleeAttack()) ||
		!TestTrue(TEXT("the server starts it"), Waiting.ObserveCombatEvent({0xF7B0, Waiting.Player, 2, 0x01B8})))
	{
		return false;
	}
	Waiting.Motion.PendingActionCount = 1;
	TestNull(TEXT("a stance change is accepted"), Waiting.Input(EInput::Toggle, 20.0));
	TestTrue(TEXT("it cancels the attack"), Waiting.Advance(20.0).Bytes == AcCore::EncodeCancelAttack(Waiting.Sequence));
	Waiting.Advance(20.5);
	Waiting.Advance(20.0 + Cap);
	TestFalse(TEXT("the attack is given up on time"), Waiting.Combat.IsAttacking());

	FStanceAttackFixture Cancelled;
	if (!TestTrue(TEXT("the cancelled approach fixture sends an attack"), Cancelled.SendMeleeAttack()))
	{
		return false;
	}
	Cancelled.Combat.ObserveMoveToObject(Cancelled.Target);
	constexpr uint64 Repeat = uint64{1} << AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK;
	const FAcNativeCombatStep Cancel = Cancelled.Combat.Advance(Cancelled.World, Cancelled.Motion, 0,
		Repeat, Cancelled.Sequence, 27.0);
	TestTrue(TEXT("retargeting cancels an acknowledged approach"), Cancel.Bytes == AcCore::EncodeCancelAttack(Cancelled.Sequence));
	TestTrue(TEXT("the server finishes the cancelled approach"),
		Cancelled.ObserveCombatEvent({0xF7B0, Cancelled.Player, 2, 0x01A7, 0x36}));
	TestTrue(TEXT("the cancellation does not send twice"), Cancelled.Advance(27.1).Bytes.empty());
	TestNull(TEXT("the cancelled approach releases input"), Cancelled.Input(EInput::Press, 27.2));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativePluginAttackRequestTest, "Mattekar.NativeCore.Combat.PluginAttackRequest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativePluginAttackRequestTest::RunTest(const FString&)
{
	using EInput = EAcNativeCombatInputKind;
	// A Decal plugin's melee request (#7033): requested power, press with a height, and an immediate release.
	// Begin and End are separate session requests, so a combat step may run between them or not.
	for (const bool bStepBetween : {false, true})
	{
		FStanceAttackFixture Fixture;
		if (!TestTrue(TEXT("melee fixture initializes"), Fixture.Initialize() && Fixture.Confirm(AcCore::ECombatMode::Melee)))
		{
			return false;
		}
		Fixture.Motion.PendingActionCount = 0;
		Fixture.Advance(10.0);
		const auto Apply = [&Fixture](EInput Kind, uint32 Height, float Power)
		{
			return Fixture.Combat.ApplyInput({Kind, Height, Power}, Fixture.World, Fixture.Motion, Fixture.Selection, 10.0);
		};
		Fixture.Combat.RequestPluginAttackPower(0.8f);
		TestNull(TEXT("the press is accepted"), Apply(EInput::Press, AC_ATK_HEIGHT_MEDIUM, 0.0f));
		if (bStepBetween)
		{
			TestTrue(TEXT("a step between the requests starts the build"), Fixture.Advance(10.0).Bytes.empty());
		}
		TestNull(TEXT("the immediate release is accepted"), Apply(EInput::Release, 0, 0.0f));
		TestTrue(TEXT("the step after the release sends nothing yet"), Fixture.Advance(10.0).Bytes.empty());
		TestTrue(TEXT("nothing goes before the charge reaches the requested power"), Fixture.Advance(10.7).Bytes.empty());
		TestTrue(TEXT("the attack goes once at the pressed height and requested power"),
			Fixture.Advance(10.85).Bytes == AcCore::EncodeTargetedMeleeAttack(Fixture.Sequence,
				{Fixture.Target, AC_ATK_HEIGHT_MEDIUM, 0.8f}));
		TestTrue(TEXT("it does not send twice"), Fixture.Advance(11.0).Bytes.empty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativePluginPowerKeepsSliderTest, "Mattekar.NativeCore.Combat.PluginPowerKeepsSlider",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #8316: a plugin's attack (VTank, Rynth) goes and repeats at the plugin's power, but the player's power slider stays
// where the player put it, and the player's own next attack goes at the slider's power.
bool FAcNativePluginPowerKeepsSliderTest::RunTest(const FString&)
{
	using EInput = EAcNativeCombatInputKind;
	constexpr uint64 Repeat = uint64{1} << AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK;
	FStanceAttackFixture Fixture;
	if (!TestTrue(TEXT("melee fixture initializes"), Fixture.Initialize() && Fixture.Confirm(AcCore::ECombatMode::Melee)))
	{
		return false;
	}
	Fixture.Motion.PendingActionCount = 0;
	const auto ExpectedAttack = [&Fixture](float Power)
	{
		return AcCore::EncodeTargetedMeleeAttack(Fixture.Sequence, {Fixture.Target, AC_ATK_HEIGHT_LOW, Power});
	};
	const auto Bar = [&Fixture](double Now)
	{
		return Fixture.Combat.MakeBar(AcCore::ECombatMode::Melee, Now, Repeat, std::nullopt);
	};
	Fixture.Advance(10.0, Repeat);
	Fixture.Combat.ApplyInput({EInput::Power, 0, 0.9f}, Fixture.World, Fixture.Motion, Fixture.Selection, 10.0);

	Fixture.Combat.RequestPluginAttackPower(0.5f);
	TestNull(TEXT("the plugin's press is accepted"), Fixture.Input(EInput::Press, 10.0));
	Fixture.Advance(10.0, Repeat);
	Fixture.Input(EInput::Release, 10.0);
	TestTrue(TEXT("the plugin's attack goes at the plugin's power"), Fixture.Advance(10.6, Repeat).Bytes == ExpectedAttack(0.5f));
	TestEqual(TEXT("the player's slider stays put"), Bar(10.6).desired_power, 0.9f);
	TestTrue(TEXT("the server commences the swing"), Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 2, 0x01B8}));
	TestTrue(TEXT("and completes it"), Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 3, 0x01A7, 0}));
	TestTrue(TEXT("the plugin's repeat keeps its power: nothing is resent"), Fixture.Advance(11.0, Repeat).Bytes.empty());
	TestEqual(TEXT("the slider still stays put"), Bar(11.0).desired_power, 0.9f);

	TestNull(TEXT("the player's own press is accepted"), Fixture.Input(EInput::Press, 11.0));
	Fixture.Advance(11.0, Repeat);
	Fixture.Input(EInput::Release, 11.1);
	TestTrue(TEXT("it builds to the slider"), Fixture.Advance(11.5, Repeat).Bytes.empty());
	TestTrue(TEXT("and goes at the slider's power"), Fixture.Advance(12.0, Repeat).Bytes == ExpectedAttack(0.9f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeHeldAttackPowerTest, "Mattekar.NativeCore.Combat.HeldAttackPower",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #10020: the slider set while an attack is held is that attack's power, whether its charge is past it or still short.
bool FAcNativeHeldAttackPowerTest::RunTest(const FString&)
{
	using EInput = EAcNativeCombatInputKind;
	FStanceAttackFixture Fixture;
	if (!TestTrue(TEXT("melee fixture initializes"), Fixture.Initialize() && Fixture.Confirm(AcCore::ECombatMode::Melee)))
	{
		return false;
	}
	Fixture.Motion.PendingActionCount = 0;
	const auto SetPower = [&Fixture](float Power, bool bSetsHeldAttack, double Now)
	{
		FAcNativeCombatInput Input{EInput::Power, 0, Power};
		Input.bSetsHeldAttack = bSetsHeldAttack;
		Fixture.Combat.ApplyInput(Input, Fixture.World, Fixture.Motion, Fixture.Selection, Now);
	};
	const auto Attack = [&](float Slider, float Power, double Held, double Start)
	{
		SetPower(Slider, false, Start);
		Fixture.Input(EInput::Press, Start);
		Fixture.Advance(Start, 0);
		SetPower(Power, true, Start + Held);
		Fixture.Input(EInput::Release, Start + Held);
	};
	const auto IsSentAt = [&Fixture](float Power, double Now)
	{
		return Fixture.Advance(Now, 0).Bytes ==
			AcCore::EncodeTargetedMeleeAttack(Fixture.Sequence, {Fixture.Target, AC_ATK_HEIGHT_LOW, Power});
	};
	Fixture.Advance(10.0, 0);
	Attack(0.5f, 0.25f, 0.8, 10.0);
	TestEqual(TEXT("the meter shows what the attack goes at"),
		Fixture.Combat.MakeBar(AcCore::ECombatMode::Melee, 10.8, 0, std::nullopt).charge_power, 0.25f);
	TestTrue(TEXT("charged past the new value, it goes at that value"), IsSentAt(0.25f, 10.8));
	TestTrue(TEXT("the server commences the swing"), Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 2, 0x01B8}));
	TestTrue(TEXT("and completes it"), Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 3, 0x01A7, 0}));

	Attack(0.25f, 0.75f, 0.4, 20.0);
	TestTrue(TEXT("short of the new value, it builds on"), Fixture.Advance(20.6, 0).Bytes.empty());
	TestTrue(TEXT("and goes there"), IsSentAt(0.75f, 20.8));
	TestEqual(TEXT("the slider stays"),
		Fixture.Combat.MakeBar(AcCore::ECombatMode::Melee, 20.8, 0, std::nullopt).desired_power, 0.75f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAbortAutomaticAttackTest,"Mattekar.NativeCore.Combat.AbortAutomaticAttack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAbortAutomaticAttackTest::RunTest(const FString&)
{
	using EInput = EAcNativeCombatInputKind;
	FStanceAttackFixture Idle;
	Idle.Input(EInput::Cancel, 10.0);
	TestTrue(TEXT("idle cancellation emits nothing"), Idle.Advance(10.0).Bytes.empty());
	for (const bool bBuild : {false, true})
	{
		FStanceAttackFixture Pending;
		if (!TestTrue(TEXT("pending fixture initializes"), Pending.Initialize()
			&& Pending.Confirm(AcCore::ECombatMode::Melee)))
		{
			return false;
		}
		Pending.Motion.PendingActionCount = 0;
		Pending.Input(EInput::Press, 10.0);
		if (bBuild)
		{
			Pending.Advance(10.0);
		}
		Pending.Input(EInput::Cancel, 10.1);
		Pending.Input(EInput::Cancel, 10.1);
		TestTrue(TEXT("waiting and building abort exactly once"),
			Pending.Advance(10.1).Bytes == AcCore::EncodeCancelAttack(Pending.Sequence));
		TestTrue(TEXT("aborted input cannot mature later"), Pending.Advance(11.0).Bytes.empty());
	}
	for (const bool bCommenced : {false, true})
	{
		FStanceAttackFixture Sent;
		if (!TestTrue(TEXT("sent attack fixture initializes"), Sent.SendMeleeAttack()))
		{
			return false;
		}
		if (bCommenced)
		{
			TestTrue(TEXT("server commences the attack"), Sent.ObserveCombatEvent({0xF7B0, Sent.Player, 2, 0x01B8}));
		}
		Sent.Input(EInput::Cancel, 10.7);
		TestTrue(TEXT("pending reply and active swing use ordinary cancellation"),
			Sent.Advance(10.7).Bytes == AcCore::EncodeCancelAttack(Sent.Sequence));
		TestTrue(TEXT("cancellation is not sent twice"), Sent.Advance(10.8).Bytes.empty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRepeatInterruptTest, "Mattekar.NativeCore.Combat.RepeatInterrupt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #7431: moving off during a repeat cancels it and the repeat stays paused until the next attack; leaving combat during
// a repeat cancels the attack so the stance change can go, and a stance change that never goes clears at its deadline.
bool FAcNativeRepeatInterruptTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	constexpr uint64 Repeat = uint64{1} << AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK;
	for (const ECombatMode Mode : {ECombatMode::Melee, ECombatMode::Missile})
	{
		// Starts a repeat and leaves the server's next swing under way, the stance busy with it.
		const auto StartRepeat = [this, Mode](FStanceAttackFixture& Fixture)
		{
			if (!TestTrue(TEXT("physical stance is ready"), Fixture.Initialize(Mode) && Fixture.Confirm(Mode)))
			{
				return false;
			}
			Fixture.Motion.PendingActionCount = 0;
			Fixture.Advance(10.0, Repeat);
			Fixture.Input(EInput::Press, 10.0);
			Fixture.Advance(10.0, Repeat);
			Fixture.Input(EInput::Release, 10.1);
			const bool bSent = !Fixture.Advance(10.5, Repeat).Bytes.empty();
			const bool bRepeating = Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 2, 0x01B8}) &&
				Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 3, 0x01A7, 0}) &&
				Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 4, 0x01B8});
			Fixture.Motion.PendingActionCount = 1;
			return TestTrue(TEXT("the first attack goes and the server repeats it"), bSent && bRepeating);
		};

		FStanceAttackFixture Moved;
		if (!StartRepeat(Moved))
		{
			return false;
		}
		// #7443: the bar shows a repeat running (the Repeat Attacks tick pulses) until the move pauses it.
		TestTrue(TEXT("the bar shows the repeat running"),
			(Moved.Combat.MakeBar(Mode, 10.9, Repeat, std::nullopt).flags & AC_COMBAT_BAR_REPEATING) != 0);
		Moved.Combat.AbortAutomaticAttack(TEXT("movement"));
		TestTrue(TEXT("and not once a move pauses it"),
			(Moved.Combat.MakeBar(Mode, 10.95, Repeat, std::nullopt).flags & AC_COMBAT_BAR_REPEATING) == 0);
		TestTrue(TEXT("moving off cancels the repeat"),
			Moved.Advance(11.0, Repeat).Bytes == AcCore::EncodeCancelAttack(Moved.Sequence));
		TestTrue(TEXT("the server finishes the cancelled swing"),
			Moved.ObserveCombatEvent({0xF7B0, Moved.Player, 5, 0x01A7, 0}));
		Moved.Motion.PendingActionCount = 0;
		TestTrue(TEXT("the repeat stays paused: nothing more goes"), Moved.Advance(11.5, Repeat).Bytes.empty());
		TestTrue(TEXT("no repeat meter builds while paused"),
			(Moved.Combat.MakeBar(Mode, 12.0, Repeat, std::nullopt).flags & AC_COMBAT_BAR_BUILDING) == 0);
		Moved.Combat.AbortAutomaticAttack(TEXT("movement"));
		TestTrue(TEXT("moving again with nothing under way sends nothing"), Moved.Advance(12.0, Repeat).Bytes.empty());
		TestNull(TEXT("the next attack request is accepted"), Moved.Input(EInput::Press, 12.1));

		// #9712: "You are too tired to do that!" ends the repeat; an error about something else does not.
		FStanceAttackFixture TooFar;
		if (!StartRepeat(TooFar))
		{
			return false;
		}
		TestTrue(TEXT("another error arrives"), TooFar.ObserveCombatEvent({0xF7B0, TooFar.Player, 5, 0x028A, 0x1D}));
		TestTrue(TEXT("the repeat goes on"), TooFar.Advance(11.0, Repeat).Bytes.empty());
		TestTrue(TEXT("another object's error arrives"),
			TooFar.ObserveCombatEvent({0xF7B0, TooFar.Player + 1, 6, 0x028A, 0x3E}));
		TestTrue(TEXT("and does not stop it"), TooFar.Advance(11.0, Repeat).Bytes.empty());
		TestTrue(TEXT("the exhaustion error arrives"), TooFar.ObserveCombatEvent({0xF7B0, TooFar.Player, 6, 0x028A, 0x3E}));
		TestTrue(TEXT("the error cancels the repeat"),
			TooFar.Advance(11.1, Repeat).Bytes == AcCore::EncodeCancelAttack(TooFar.Sequence));

		FStanceAttackFixture Peace;
		if (!StartRepeat(Peace))
		{
			return false;
		}
		TestNull(TEXT("leaving combat mid-repeat is accepted"), Peace.Input(EInput::Toggle, 11.0));
		TestTrue(TEXT("the stance change cancels the attack first"),
			Peace.Advance(11.0, Repeat).Bytes == AcCore::EncodeCancelAttack(Peace.Sequence));
		TestTrue(TEXT("the change waits while the swing finishes"), Peace.Advance(11.1, Repeat).Bytes.empty());
		TestTrue(TEXT("the server finishes the cancelled swing"),
			Peace.ObserveCombatEvent({0xF7B0, Peace.Player, 5, 0x01A7, 0}));
		Peace.Motion.PendingActionCount = 0;
		TestTrue(TEXT("the stance change goes once the stance is ready"), Peace.Advance(11.2, Repeat).Bytes ==
			AcCore::EncodeChangeCombatMode(Peace.Sequence, static_cast<uint32>(ECombatMode::NonCombat)));
		TestTrue(TEXT("the server answers with peace"), Peace.Confirm(ECombatMode::NonCombat));
		TestTrue(TEXT("the answer sends nothing"), Peace.Advance(11.3, Repeat).Bytes.empty());
		TestTrue(TEXT("no stance change is left pending"), Peace.Combat.GetRequestedMode() == ECombatMode::Unknown);
		TestTrue(TEXT("a further stance change is accepted"),
			Peace.Combat.RequestMode(Mode, Peace.World, Peace.Motion, 11.4) == EAcNativeStanceRequest::Accepted);
		TestTrue(TEXT("and is waiting to go"), Peace.Combat.GetRequestedMode() == Mode);

		FStanceAttackFixture Stuck;
		if (!StartRepeat(Stuck))
		{
			return false;
		}
		Stuck.Input(EInput::Toggle, 11.0);
		Stuck.Advance(11.0, Repeat);
		TestNull(TEXT("a second toggle while one waits says nothing"), Stuck.Input(EInput::Toggle, 12.0));
		// The server never finishes the swing, so the stance never readies for the change.
		const FAcNativeCombatStep Expired = Stuck.Advance(19.0, Repeat);
		TestTrue(TEXT("the stance change ends at its deadline with a notice"), Expired.Bytes.empty() && Expired.Notice);
		TestTrue(TEXT("the deadline clears the pending change"), Stuck.Combat.GetRequestedMode() == ECombatMode::Unknown);
		TestNull(TEXT("a stance change after the deadline is accepted"), Stuck.Input(EInput::Toggle, 19.1));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRepeatAttackPowerTest, "Mattekar.NativeCore.Combat.RepeatAttackPower",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRepeatAttackPowerTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	constexpr uint64 Repeat = uint64{1} << AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK;

	for (const ECombatMode Mode : {ECombatMode::Melee, ECombatMode::Missile})
	{
		FStanceAttackFixture Fixture;
		if (!TestTrue(TEXT("physical stance is ready"), Fixture.Initialize(Mode) && Fixture.Confirm(Mode)))
		{
			return false;
		}
		Fixture.Motion.PendingActionCount = 0;
		const auto ExpectedAttack = [&Fixture, Mode](float Power)
		{
			const AcCore::FTargetedAttack Attack{Fixture.Target, AC_ATK_HEIGHT_LOW, Power};
			return Mode == ECombatMode::Melee ? AcCore::EncodeTargetedMeleeAttack(Fixture.Sequence, Attack) :
				AcCore::EncodeTargetedMissileAttack(Fixture.Sequence, Attack);
		};
		const auto Bar = [&Fixture, Mode](double Now)
		{
			return Fixture.Combat.MakeBar(Mode, Now, Repeat, std::nullopt);
		};

		Fixture.Advance(10.0, Repeat);
		TestNull(TEXT("initial press is accepted"), Fixture.Input(EInput::Press, 10.0));
		Fixture.Advance(10.0, Repeat);
		Fixture.Input(EInput::Release, 10.1);
		TestTrue(TEXT("manual request uses the starting power"),
			Fixture.Advance(10.5, Repeat).Bytes == ExpectedAttack(0.5f));
		TestTrue(TEXT("initial swing commences"),
			Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 2, 0x01B8}));
		TestTrue(TEXT("initial swing completes"),
			Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 3, 0x01A7, 0}));
		TestTrue(TEXT("unchanged power needs no new request"), Fixture.Advance(11.0, Repeat).Bytes.empty());
		TestEqual(TEXT("repeat meter resets at completion"), Bar(11.0).charge_power, 0.0f);
		TestTrue(TEXT("repeat uses the standard combat meter"),
			Bar(11.25).power_bar_mode == AC_POWER_BAR_COMBAT && (Bar(11.25).flags & AC_COMBAT_BAR_BUILDING) != 0);
		TestEqual(TEXT("repeat meter builds before the next swing"), Bar(11.25).charge_power, 0.25f);

		TestTrue(TEXT("server commences its queued swing"),
			Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 4, 0x01B8}));
		Fixture.Advance(11.25, Repeat);
		TestEqual(TEXT("meter holds the level reached at commence"), Bar(11.5).charge_power, 0.25f);
		Fixture.Combat.ApplyInput({EInput::Power, 0, 0.75f}, Fixture.World, Fixture.Motion, Fixture.Selection, 11.5);
		TestTrue(TEXT("a slider edit during a swing sends nothing"), Fixture.Advance(11.5, Repeat).Bytes.empty());
		TestTrue(TEXT("queued swing completes"),
			Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 5, 0x01A7, 0}));
		Fixture.Motion.bAvailable = false;
		TestTrue(TEXT("completion waits for transient motion unavailability"), Fixture.Advance(12.0, Repeat).Bytes.empty());
		TestEqual(TEXT("repeat meter restarts while the update waits"), Bar(12.0).charge_power, 0.0f);
		Fixture.Motion.bAvailable = true;
		TestTrue(TEXT("readiness sends the pending power at the existing target, height and stance"),
			Fixture.Advance(12.25, Repeat).Bytes == ExpectedAttack(0.75f));
		TestFalse(TEXT("a power update adds no manual reply wait"), Fixture.Combat.IsAwaitingAttackReply());
		TestEqual(TEXT("retry preserves the meter build already in progress"), Bar(12.25).charge_power, 0.25f);
		TestTrue(TEXT("the same slider change sends once"), Fixture.Advance(12.5, Repeat).Bytes.empty());
		TestEqual(TEXT("updated repeat builds to the new power"), Bar(12.75).charge_power, 0.75f);

		Fixture.Combat.ApplyInput({EInput::Power, 0, 0.25f}, Fixture.World, Fixture.Motion, Fixture.Selection, 12.8);
		Fixture.Motion.bAvailable = false;
		TestTrue(TEXT("next successful completion enters the retry path"),
			Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 6, 0x01A7, 0}));
		TestTrue(TEXT("the changed power still waits"), Fixture.Advance(12.8, Repeat).Bytes.empty());
		TestTrue(TEXT("server refuses the repeat"),
			Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 7, 0x01A7, 0x36}));
		Fixture.Motion.bAvailable = true;
		TestTrue(TEXT("failed completion cancels the repeat instead of resending"),
			Fixture.Advance(12.9, Repeat).Bytes == AcCore::EncodeCancelAttack(Fixture.Sequence));
		TestEqual(TEXT("cancellation clears the repeat meter"), Bar(12.9).charge_power, 0.0f);
		TestTrue(TEXT("cancelled repeat sends nothing on later ticks"), Fixture.Advance(13.0, Repeat).Bytes.empty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeHoldChargeTest, "Mattekar.NativeCore.Combat.HoldChargesPastSlider",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A held attack goes at the charge reached on release. A melee repeat restores the slider once the swing starts.
bool FAcNativeHoldChargeTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	constexpr uint64 Repeat = uint64{1} << AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK;

	for (const ECombatMode Mode : {ECombatMode::Melee, ECombatMode::Missile})
	{
		for (const uint64 Options : {uint64{0}, Repeat})
		{
			FStanceAttackFixture Fixture;
			if (!TestTrue(TEXT("physical stance is ready"), Fixture.Initialize(Mode) && Fixture.Confirm(Mode)))
			{
				return false;
			}
			Fixture.Motion.PendingActionCount = 0;
			const auto ExpectedAttack = [&Fixture, Mode](float Power)
			{
				const AcCore::FTargetedAttack Attack{Fixture.Target, AC_ATK_HEIGHT_LOW, Power};
				return Mode == ECombatMode::Melee ? AcCore::EncodeTargetedMeleeAttack(Fixture.Sequence, Attack) :
					AcCore::EncodeTargetedMissileAttack(Fixture.Sequence, Attack);
			};
			Fixture.Combat.ApplyInput({EInput::Power, 0, 0.25f}, Fixture.World, Fixture.Motion, Fixture.Selection, 10.0);
			Fixture.Advance(10.0, Options);
			TestNull(TEXT("the press is accepted"), Fixture.Input(EInput::Press, 10.0));
			Fixture.Advance(10.0, Options);
			TestTrue(TEXT("nothing goes while the key is held past the slider"), Fixture.Advance(10.7, Options).Bytes.empty());
			TestEqual(TEXT("the meter climbs past the slider"),
				Fixture.Combat.MakeBar(Mode, 10.7, Options, std::nullopt).charge_power, 0.7f, 0.001f);
			Fixture.Input(EInput::Release, 10.7);
			TestTrue(TEXT("the release goes at the charge reached, not the slider"),
				Fixture.Advance(10.75, Options).Bytes == ExpectedAttack(0.7f));
			const FAcNativeCombatStep EarlyFollowUp = Fixture.Advance(10.8, Options);
			if (Mode == ECombatMode::Melee)
			{
				TestTrue(TEXT("the melee follow-up waits for the charged swing"), EarlyFollowUp.Bytes.empty());
				// ACE's first melee swing sends this motion before AttackDone. Player and target IDs fit the fixture.
				TestTrue(TEXT("ACE sends a forward swing with its sticky target"), Fixture.ObserveCombatEvent({
					0xF74C, Fixture.Player, 0x00070002, 3, 0x003C0100, 0x47, 0x0066003C, 0x40000000, 0x40100000,
					Fixture.Target}));
				const FAcNativeCombatStep FollowUp = Fixture.Advance(10.85, Options);
				if (Options == Repeat)
				{
					TestTrue(TEXT("the slider follows once the charged swing starts"),
						FollowUp.Bytes == ExpectedAttack(0.25f));
				}
				else
				{
					TestTrue(TEXT("a single melee swing needs no slider follow-up"), FollowUp.Bytes.empty());
				}
			}
			else
			{
				TestTrue(TEXT("the missile follow-up goes with the charged shot"), EarlyFollowUp.Bytes == ExpectedAttack(0.25f));
				TestTrue(TEXT("the swing commences"), Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 2, 0x01B8}));
			}
			TestTrue(TEXT("the follow-up goes at most once"), Fixture.Advance(10.9, Options).Bytes.empty());
			TestTrue(TEXT("the swing completes"), Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 3, 0x01A7, 0}));
			TestTrue(TEXT("the repeat needs no refresh: the server already has the slider's power"),
				Fixture.Advance(11.5, Options).Bytes.empty());
		}
	}

	// A new selection between the charged send and its follow-up cancels the attack under auto-repeat; the follow-up
	// must not then go to the old target.
	FStanceAttackFixture Fixture;
	if (!TestTrue(TEXT("melee stance is ready"), Fixture.Initialize(ECombatMode::Melee) &&
		Fixture.Confirm(ECombatMode::Melee)))
	{
		return false;
	}
	Fixture.Motion.PendingActionCount = 0;
	Fixture.Combat.ApplyInput({EInput::Power, 0, 0.25f}, Fixture.World, Fixture.Motion, Fixture.Selection, 10.0);
	Fixture.Advance(10.0, Repeat);
	TestNull(TEXT("the retarget press is accepted"), Fixture.Input(EInput::Press, 10.0));
	Fixture.Advance(10.0, Repeat);
	Fixture.Input(EInput::Release, 10.7);
	TestTrue(TEXT("the charged attack goes"), Fixture.Advance(10.75, Repeat).Bytes ==
		AcCore::EncodeTargetedMeleeAttack(Fixture.Sequence, {Fixture.Target, AC_ATK_HEIGHT_LOW, 0.7f}));
	Fixture.Selection = 0;
	TestTrue(TEXT("the new selection cancels the attack"),
		Fixture.Advance(10.8, Repeat).Bytes == AcCore::EncodeCancelAttack(Fixture.Sequence));
	TestTrue(TEXT("no follow-up goes after the cancel"), Fixture.Advance(10.85, Repeat).Bytes.empty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeClassicAttackPauseTest, "Mattekar.NativeCore.Combat.ClassicAttackPause",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Classic GDL refuses attacks for a second after each swing, and keeps one it gets at another time for its next swing.
bool FAcNativeClassicAttackPauseTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	constexpr uint64 Repeat = uint64{1} << AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK;
	for (const ECombatMode Mode : {ECombatMode::Melee, ECombatMode::Missile})
	{
		FStanceAttackFixture Fixture;
		Fixture.Rules.AttackPause = 1.1;
		if (!TestTrue(TEXT("physical stance is ready"), Fixture.Initialize(Mode) && Fixture.Confirm(Mode)))
		{
			return false;
		}
		Fixture.Motion.PendingActionCount = 0;
		uint32 EventSequence = 1;
		const auto Expected = [&Fixture, Mode](float Power)
		{
			const AcCore::FTargetedAttack Attack{Fixture.Target, AC_ATK_HEIGHT_LOW, Power};
			return Mode == ECombatMode::Melee ? AcCore::EncodeTargetedMeleeAttack(Fixture.Sequence, Attack) :
				AcCore::EncodeTargetedMissileAttack(Fixture.Sequence, Attack);
		};
		const auto Done = [&Fixture, &EventSequence](uint32 Status)
		{
			return Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, ++EventSequence, 0x01A7, Status});
		};
		const auto SetPower = [&Fixture](float Power, double Now)
		{
			Fixture.Combat.ApplyInput({EInput::Power, 0, Power}, Fixture.World, Fixture.Motion, Fixture.Selection, Now);
		};
		SetPower(0.25f, 10.0);
		Fixture.Advance(10.0, Repeat);
		TestNull(TEXT("the press is accepted"), Fixture.Input(EInput::Press, 10.0));
		Fixture.Advance(10.0, Repeat);
		Fixture.Input(EInput::Release, 10.7);
		TestTrue(TEXT("the charged attack goes first"), Fixture.Advance(10.7, Repeat).Bytes == Expected(0.7f));
		TestTrue(TEXT("the slider's follow-up waits in the server's queue"),
			Fixture.Advance(10.72, Repeat).Bytes == Expected(0.25f));

		// The slider moves during the first swing: the server hears of it once it takes attacks again.
		SetPower(0.5f, 11.0);
		TestTrue(TEXT("the first swing completes"), Done(0));
		TestTrue(TEXT("nothing goes at the completion"), Fixture.Advance(11.5, Repeat).Bytes.empty());
		TestTrue(TEXT("nothing goes during the pause"), Fixture.Advance(12.5, Repeat).Bytes.empty());
		Fixture.Motion.bForwardReady = false;
		TestTrue(TEXT("the new power goes after the pause, during a swing too"),
			Fixture.Advance(12.65, Repeat).Bytes == Expected(0.5f));
		TestTrue(TEXT("it goes once"), Fixture.Advance(12.7, Repeat).Bytes.empty());

		// Refused all the same, it goes again; the fight goes on.
		TestTrue(TEXT("the server is busy"), Done(0x1D));
		TestTrue(TEXT("a refusal cancels nothing"), Fixture.Advance(12.8, Repeat).Bytes.empty());
		TestTrue(TEXT("the repeat stays"), Fixture.Combat.IsRepeatingAttack());
		TestTrue(TEXT("the refused power goes again after a pause"), Fixture.Advance(13.95, Repeat).Bytes == Expected(0.5f));

		// A tap during the fight charges through the swing the server starts meanwhile, and waits out the pause.
		TestTrue(TEXT("the second swing completes"), Done(0));
		Fixture.Motion.bForwardReady = true;
		Fixture.Advance(15.0, Repeat);
		TestNull(TEXT("a tap in the fight is accepted"), Fixture.Input(EInput::Press, 15.1));
		Fixture.Advance(15.1, Repeat);
		Fixture.Input(EInput::Release, 15.15);
		Fixture.Motion.bForwardReady = false;
		TestTrue(TEXT("a swing starting meanwhile cancels nothing"), Fixture.Advance(15.3, Repeat).Bytes.empty());
		TestTrue(TEXT("the charged tap waits for the pause to end"), Fixture.Advance(15.7, Repeat).Bytes.empty());
		TestTrue(TEXT("then it goes"), Fixture.Advance(16.15, Repeat).Bytes == Expected(0.5f));
		TestTrue(TEXT("behind the server's own swing its follow-up waits"), Fixture.Advance(16.2, Repeat).Bytes.empty());
		TestTrue(TEXT("the server's own swing completes"), Done(0));
		TestTrue(TEXT("the follow-up waits out that pause"), Fixture.Advance(17.0, Repeat).Bytes.empty());
		TestTrue(TEXT("then the follow-up goes"), Fixture.Advance(18.15, Repeat).Bytes == Expected(0.5f));

		// A server that stays busy ends the attack as before.
		double Now = 18.2;
		std::vector<uint8> Sent;
		for (int32 Refusal = 0; Refusal < 8 && Fixture.Combat.IsRepeatingAttack(); ++Refusal, Now += 1.2)
		{
			Done(0x1D);
			Sent = Fixture.Advance(Now, Repeat).Bytes;
			Fixture.Advance(Now + 1.15, Repeat);
		}
		TestFalse(TEXT("the attack is given up"), Fixture.Combat.IsRepeatingAttack());
		TestTrue(TEXT("giving up cancels on the server"), Sent == AcCore::EncodeCancelAttack(Fixture.Sequence));

		// An attack kept for the pause is dropped by a cancel, as a sent one would be.
		Fixture.Motion.bForwardReady = true;
		TestTrue(TEXT("the cancel completes the attack"), Done(0));
		TestNull(TEXT("a new press is accepted"), Fixture.Input(EInput::Press, Now));
		Fixture.Advance(Now, Repeat);
		Fixture.Input(EInput::Release, Now + 0.1);
		TestTrue(TEXT("charged within the pause it waits"), Fixture.Advance(Now + 0.55, Repeat).Bytes.empty());
		TestTrue(TEXT("and shows as pending"), Fixture.Combat.IsAttackPending());
		Fixture.Combat.AbortAutomaticAttack(TEXT("movement"));
		TestTrue(TEXT("walking off drops it"), Fixture.Advance(Now + 2.0, Repeat).Bytes.empty());
	}

	// The advanced interface attacks what is selected when the attack goes, so a pause leaves the choice open.
	constexpr uint64 Advanced = uint64{1} << AcCore::AdvancedCombatInterfaceOptionId;
	constexpr uint32 OtherTarget = 0x80004323u;
	FStanceAttackFixture Fixture;
	Fixture.Rules.AttackPause = 1.1;
	if (!TestTrue(TEXT("a second enemy is known"), Fixture.Initialize() &&
		Fixture.Apply({0xF745, OtherTarget, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x14}) &&
		Fixture.Confirm(ECombatMode::Melee)))
	{
		return false;
	}
	Fixture.Motion.PendingActionCount = 0;
	Fixture.Advance(20.0, Advanced);
	TestNull(TEXT("an advanced press is accepted"), Fixture.Input(EInput::Press, 20.0));
	Fixture.Advance(20.0, Advanced);
	Fixture.Input(EInput::Release, 20.5);
	TestEqual(TEXT("it goes to the selected enemy"), Fixture.Advance(20.5, Advanced).Attack.TargetId, Fixture.Target);
	TestTrue(TEXT("its swing completes"), Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 2, 0x01A7, 0}));
	Fixture.Advance(21.0, Advanced);
	TestNull(TEXT("the next press is accepted"), Fixture.Input(EInput::Press, 21.1));
	Fixture.Advance(21.1, Advanced);
	Fixture.Input(EInput::Release, 21.5);
	TestTrue(TEXT("released within the pause it waits"), Fixture.Advance(21.5, Advanced).Bytes.empty());
	Fixture.Selection = OtherTarget;
	TestEqual(TEXT("it goes to the enemy selected since"), Fixture.Advance(22.2, Advanced).Attack.TargetId, OtherTarget);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeGdleHoldChargeTest, "Mattekar.NativeCore.Combat.GdleHoldChargesPastSlider",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeGdleHoldChargeTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	constexpr uint64 Repeat = uint64{1} << AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK;
	for (const bool bDuringRepeat : {false, true})
	{
		FStanceAttackFixture Fixture;
		if (!TestTrue(TEXT("melee stance is ready"), Fixture.Initialize() && Fixture.Confirm(ECombatMode::Melee)))
		{
			return false;
		}
		Fixture.Motion.PendingActionCount = 0;
		const auto ObserveGdleSwing = [&Fixture]()
		{
			// GDLE sends this swing as a one-shot action. Player and target IDs fit the fixture.
			return Fixture.ObserveCombatEvent({0xF74C, Fixture.Player, 0x00020004, 1, 0x003C0100, 0x81,
				0x0066003C, 0x07500001, 0x00004005, Fixture.Target});
		};
		const auto ObserveGdleDone = [&Fixture](uint32 EventSequence)
		{
			// Recorded GDLE AttackDone from a landed melee swing, with fixture recipient and event sequence.
			return Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, EventSequence, 0x01A7, 0});
		};
		if (bDuringRepeat)
		{
			Fixture.Advance(8.0, Repeat);
			TestNull(TEXT("the first press is accepted"), Fixture.Input(EInput::Press, 8.0));
			Fixture.Advance(8.0, Repeat);
			Fixture.Input(EInput::Release, 8.1);
			TestFalse(TEXT("the first slider attack goes"), Fixture.Advance(8.6, Repeat).Bytes.empty());
			TestTrue(TEXT("the first swing completes"), ObserveGdleDone(0x37));
			Fixture.Advance(9.0, Repeat);
			TestTrue(TEXT("GDLE starts an automatic swing without CommenceAttack"), ObserveGdleSwing());
		}
		Fixture.Advance(10.0, Repeat);
		TestNull(TEXT("the charged press is accepted"), Fixture.Input(EInput::Press, 10.0));
		Fixture.Advance(10.0, Repeat);
		Fixture.Input(EInput::Release, 10.7);
		TestTrue(TEXT("the charged attack goes first"), Fixture.Advance(10.75, Repeat).Bytes ==
			AcCore::EncodeTargetedMeleeAttack(Fixture.Sequence, {Fixture.Target, AC_ATK_HEIGHT_LOW, 0.7f}));
		if (bDuringRepeat)
		{
			TestTrue(TEXT("the automatic swing completes"), ObserveGdleDone(0x38));
			TestTrue(TEXT("the charged order still awaits its own reply"), Fixture.Combat.IsAwaitingAttackReply());
			TestTrue(TEXT("the automatic swing does not release the slider follow-up"),
				Fixture.Advance(10.76, Repeat).Bytes.empty());
		}
		TestTrue(TEXT("GDLE sends a swing action while its forward command is Ready"), ObserveGdleSwing());
		TestTrue(TEXT("a second attack cannot interrupt the charge"), Fixture.Advance(10.8, Repeat).Bytes.empty());
		TestTrue(TEXT("GDLE completes the charged swing without CommenceAttack"), ObserveGdleDone(0x39));
		TestFalse(TEXT("the completion clears the reply wait"), Fixture.Combat.IsAwaitingAttackReply());
		TestTrue(TEXT("auto-repeat returns to the slider after completion"), Fixture.Advance(11.3, Repeat).Bytes ==
			AcCore::EncodeTargetedMeleeAttack(Fixture.Sequence, {Fixture.Target, AC_ATK_HEIGHT_LOW, 0.5f}));
		TestTrue(TEXT("the slider is restored once"), Fixture.Advance(11.4, Repeat).Bytes.empty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeGdleHeldAttackRepeatTest, "Mattekar.NativeCore.Combat.GdleHeldAttackRepeats",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// GDLE starts its next swing right behind each AttackDone, and a request that arrives then ends the fight (#10255).
bool FAcNativeGdleHeldAttackRepeatTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	constexpr uint64 Repeat = uint64{1} << AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK;
	for (const ECombatMode Mode : {ECombatMode::Melee, ECombatMode::Missile})
	{
		FStanceAttackFixture Fixture;
		Fixture.Rules = AcCore::MakeGdleRules(AcCore::RetailClientRules);
		if (!TestTrue(TEXT("physical stance is ready"), Fixture.Initialize(Mode) && Fixture.Confirm(Mode)))
		{
			return false;
		}
		Fixture.Motion.PendingActionCount = 0;
		uint32 EventSequence = 2;
		const auto Expected = [&Fixture, Mode](float Power)
		{
			const AcCore::FTargetedAttack Attack{Fixture.Target, AC_ATK_HEIGHT_LOW, Power};
			return Mode == ECombatMode::Melee ? AcCore::EncodeTargetedMeleeAttack(Fixture.Sequence, Attack) :
				AcCore::EncodeTargetedMissileAttack(Fixture.Sequence, Attack);
		};
		const auto Cancel = [&Fixture]() { return AcCore::EncodeCancelAttack(Fixture.Sequence); };
		const auto Complete = [&Fixture, &EventSequence]()
		{
			return Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, ++EventSequence, 0x01A7, 0});
		};
		const auto Commence = [&Fixture, &EventSequence]()
		{
			return Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, ++EventSequence, 0x01B8});
		};
		const auto SetPower = [&Fixture](float Power, double Now)
		{
			Fixture.Combat.ApplyInput({EInput::Power, 0, Power}, Fixture.World, Fixture.Motion, Fixture.Selection, Now);
		};
		Fixture.Advance(10.0, Repeat);
		TestNull(TEXT("the press is accepted"), Fixture.Input(EInput::Press, 10.0));
		Fixture.Advance(10.0, Repeat);
		Fixture.Input(EInput::Release, 10.7);
		TestTrue(TEXT("the charged attack goes first"), Fixture.Advance(10.7, Repeat).Bytes == Expected(0.7f));
		TestTrue(TEXT("its swing starts"), Commence());
		TestTrue(TEXT("nothing interrupts it"), Fixture.Advance(10.8, Repeat).Bytes.empty());
		TestTrue(TEXT("it completes and the next one starts"), Complete() && Commence());
		TestTrue(TEXT("the server's repeat is cancelled"), Fixture.Advance(12.0, Repeat).Bytes == Cancel());
		TestTrue(TEXT("the fight still shows as going on"), Fixture.Combat.IsRepeatingAttack());
		TestTrue(TEXT("nothing goes before the cancel is answered"), Fixture.Advance(12.6, Repeat).Bytes.empty());
		TestTrue(TEXT("the cancelled swing ends"), Complete());
		TestTrue(TEXT("the slider's power goes, charged since the completion"),
			Fixture.Advance(12.65, Repeat).Bytes == Expected(0.5f));
		TestTrue(TEXT("it goes once"), Commence() && Fixture.Advance(12.7, Repeat).Bytes.empty());

		SetPower(0.25f, 13.0);
		TestTrue(TEXT("a slider moved during a swing waits"), Fixture.Advance(13.0, Repeat).Bytes.empty());
		TestTrue(TEXT("that swing completes"), Complete() && Commence());
		TestTrue(TEXT("then the repeat is cancelled"), Fixture.Advance(14.0, Repeat).Bytes == Cancel());
		TestTrue(TEXT("a cancel with no answer holds nothing back for long"), Fixture.Advance(14.9, Repeat).Bytes.empty());
		TestTrue(TEXT("the new power goes"), Fixture.Advance(15.0, Repeat).Bytes.empty() == false);
		TestTrue(TEXT("the next swing completes"), Commence() && Complete() && Commence());
		TestTrue(TEXT("an unchanged power sends nothing"), Fixture.Advance(16.0, Repeat).Bytes.empty());

		TestNull(TEXT("a press during the repeat is accepted"), Fixture.Input(EInput::Press, 16.1));
		TestTrue(TEXT("it cancels the repeat first"), Fixture.Advance(16.1, Repeat).Bytes == Cancel());
		TestTrue(TEXT("that ends the repeat's swing"), Complete());
		TestTrue(TEXT("then it charges"), Fixture.Advance(16.2, Repeat).Bytes.empty());
		Fixture.Input(EInput::Release, 16.8);
		TestTrue(TEXT("and goes at the charge held"), Fixture.Advance(16.8, Repeat).Bytes == Expected(0.6f));

		TestTrue(TEXT("its swing completes"), Commence() && Complete() && Commence());
		TestTrue(TEXT("the repeat is cancelled for the slider's power"), Fixture.Advance(18.0, Repeat).Bytes == Cancel());
		Fixture.Combat.AbortAutomaticAttack(TEXT("movement"));
		TestTrue(TEXT("moving away ends the fight"), Complete() && !Fixture.Combat.IsRepeatingAttack());
		Fixture.Advance(18.1, Repeat);
		TestTrue(TEXT("with no attack after it"), Fixture.Advance(20.0, Repeat).Bytes.empty());

		TestNull(TEXT("a new fight starts"), Fixture.Input(EInput::Press, 21.0));
		Fixture.Advance(21.0, Repeat);
		Fixture.Input(EInput::Release, 21.7);
		TestTrue(TEXT("its charged attack goes"), Fixture.Advance(21.7, Repeat).Bytes == Expected(0.7f));
		TestTrue(TEXT("its swing completes"), Commence() && Complete() && Commence());
		TestTrue(TEXT("its repeat is cancelled"), Fixture.Advance(23.0, Repeat).Bytes == Cancel());
		TestTrue(TEXT("auto-repeat turned off drops the restart"),
			Fixture.Advance(23.1).Bytes.empty() && !Fixture.Combat.IsRepeatingAttack());
		TestTrue(TEXT("the cancelled swing ends"), Complete());
		TestTrue(TEXT("and nothing follows"), Fixture.Advance(25.0).Bytes.empty());

		TestNull(TEXT("another fight starts"), Fixture.Input(EInput::Press, 26.0));
		Fixture.Advance(26.0, Repeat);
		Fixture.Input(EInput::Release, 26.1);
		TestFalse(TEXT("its attack goes"), Fixture.Advance(26.6, Repeat).Bytes.empty());
		TestTrue(TEXT("its repeat goes on"), Commence() && Complete() && Commence());
		Fixture.Advance(27.0, Repeat);
		Fixture.Advance(27.1);
		TestNull(TEXT("a press during the last swing, auto-repeat now off, is kept"), Fixture.Input(EInput::Press, 27.2));
		Fixture.Input(EInput::Release, 27.3);
		TestTrue(TEXT("it leaves that swing alone"), Fixture.Advance(28.0).Bytes.empty());
		TestTrue(TEXT("the last swing ends"), Complete());
		Fixture.Advance(28.1);
		TestFalse(TEXT("then the press goes"), Fixture.Advance(28.7).Bytes.empty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRepeatHoldChargeTest, "Mattekar.NativeCore.Combat.RepeatHoldChargesPastSlider",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #7147: a press during an auto-repeat is kept, as retail's StartAttackRequest keeps it, and charges past the slider
// until the key comes up. A shot that leaves the ready position mid-build cancels the repeat and restarts the build
// once the server is done (retail's UseTime), so a held key holds missile repeats. The release, its slider follow-up
// and the repeats after it go at the height of the key pressed, as retail's do.
bool FAcNativeRepeatHoldChargeTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	constexpr uint64 Repeat = uint64{1} << AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK;

	for (const ECombatMode Mode : {ECombatMode::Melee, ECombatMode::Missile})
	{
		FStanceAttackFixture Fixture;
		if (!TestTrue(TEXT("physical stance is ready"), Fixture.Initialize(Mode) && Fixture.Confirm(Mode)))
		{
			return false;
		}
		Fixture.Motion.PendingActionCount = 0;
		const auto ExpectedAttack = [&Fixture, Mode](float Power, uint32 Height)
		{
			const AcCore::FTargetedAttack Attack{Fixture.Target, Height, Power};
			return Mode == ECombatMode::Melee ? AcCore::EncodeTargetedMeleeAttack(Fixture.Sequence, Attack) :
				AcCore::EncodeTargetedMissileAttack(Fixture.Sequence, Attack);
		};
		const auto Press = [&Fixture](uint32 Height, double Now)
		{
			return Fixture.Combat.ApplyInput({EInput::Press, Height}, Fixture.World, Fixture.Motion, Fixture.Selection, Now);
		};
		const auto Bar = [&Fixture, Mode](double Now)
		{
			return Fixture.Combat.MakeBar(Mode, Now, Repeat, std::nullopt);
		};
		constexpr uint32 Medium = AC_ATK_HEIGHT_MEDIUM;
		constexpr uint32 Low = AC_ATK_HEIGHT_LOW;
		Fixture.Combat.ApplyInput({EInput::Power, 0, 0.25f}, Fixture.World, Fixture.Motion, Fixture.Selection, 10.0);
		Fixture.Advance(10.0, Repeat);
		TestNull(TEXT("the first press is accepted"), Press(Medium, 10.0));
		Fixture.Advance(10.0, Repeat);
		Fixture.Input(EInput::Release, 10.1);
		TestTrue(TEXT("the first attack goes at the slider"),
			Fixture.Advance(10.5, Repeat).Bytes == ExpectedAttack(0.25f, Medium));
		TestTrue(TEXT("the first swing commences"), Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 2, 0x01B8}));
		TestNull(TEXT("a press during the client's own swing is kept"), Press(Medium, 10.6));
		TestTrue(TEXT("it waits for the swing to finish"), Fixture.Advance(10.9, Repeat).Bytes.empty());
		TestEqual(TEXT("no build before the swing is done"), Bar(10.9).charge_power, 0.0f);
		Fixture.Input(EInput::Release, 10.95);
		// A walk to the target within the swing keeps it from being given up (StartedAttackSeconds).
		Fixture.Combat.ObserveMoveToObject(Fixture.Target);
		Fixture.Advance(20.0, Repeat);
		const FAcNativeCombatStep LateWait = Fixture.Advance(27.0, Repeat);
		TestTrue(TEXT("a kept press outlasts the attack deadline while the swing runs"),
			LateWait.Bytes.empty() && !LateWait.Notice);
		TestTrue(TEXT("the first swing completes late"),
			Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 3, 0x01A7, 0}));
		// Released short of the slider before it could build: it charges to the slider and goes at the slider.
		Fixture.Advance(27.0, Repeat);
		TestTrue(TEXT("the kept press goes at the slider"),
			Fixture.Advance(27.3, Repeat).Bytes == ExpectedAttack(0.25f, Medium));
		TestTrue(TEXT("its swing commences"), Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 4, 0x01B8}));
		TestTrue(TEXT("its swing completes into the repeat"),
			Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 5, 0x01A7, 0}));
		TestTrue(TEXT("the repeat sends nothing"), Fixture.Advance(27.5, Repeat).Bytes.empty());

		TestTrue(TEXT("the server commences a repeat swing"), Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 6, 0x01B8}));
		TestNull(TEXT("a low press during a medium repeat swing is accepted"), Press(Low, 27.6));
		TestTrue(TEXT("the build starts at once: the repeat is the server's"), Fixture.Advance(27.6, Repeat).Bytes.empty());
		double Start = 27.6;
		if (Mode == ECombatMode::Missile)
		{
			// The server's next shot takes the bow out of the ready position while the key is held.
			Fixture.Motion.bForwardReady = false;
			TestTrue(TEXT("a shot during the build cancels the repeat"),
				Fixture.Advance(27.8, Repeat).Bytes == AcCore::EncodeCancelAttack(Fixture.Sequence));
			Fixture.Motion.bForwardReady = true;
			TestTrue(TEXT("the rebuild waits for the cancel's completion"), Fixture.Advance(27.9, Repeat).Bytes.empty());
			TestEqual(TEXT("the meter restarts"), Bar(27.9).charge_power, 0.0f);
			TestTrue(TEXT("the server finishes the cancelled shot"),
				Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 7, 0x01A7, 0x36}));
			TestTrue(TEXT("the cancel leaves no second cancel"), Fixture.Advance(28.0, Repeat).Bytes.empty());
			Start = 28.0;
		}
		TestTrue(TEXT("nothing goes while held"), Fixture.Advance(Start + 0.7, Repeat).Bytes.empty());
		TestEqual(TEXT("the meter climbs past the slider"), Bar(Start + 0.7).charge_power, 0.7f, 0.001f);
		Fixture.Input(EInput::Release, Start + 0.7);
		TestTrue(TEXT("the release goes at the charge reached and the pressed key's height"),
			Fixture.Advance(Start + 0.75, Repeat).Bytes == ExpectedAttack(0.7f, Low));
		if (Mode == ECombatMode::Melee)
		{
			TestTrue(TEXT("the slider still waits for the charged swing"), Fixture.Advance(Start + 0.76, Repeat).Bytes.empty());
			TestTrue(TEXT("the earlier repeat completes"), Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 7, 0x01A7, 0}));
			TestTrue(TEXT("the earlier repeat sends no slider refresh"), Fixture.Advance(Start + 0.77, Repeat).Bytes.empty());
			TestTrue(TEXT("the charged swing commences"), Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 8, 0x01B8}));
		}
		TestTrue(TEXT("the slider's power follows at the new height"),
			Fixture.Advance(Start + 0.8, Repeat).Bytes == ExpectedAttack(0.25f, Low));
		TestTrue(TEXT("the follow-up goes once"), Fixture.Advance(Start + 0.85, Repeat).Bytes.empty());

		// The repeats carry on low: a slider change between them resends at the new height.
		TestTrue(TEXT("the charged swing completes"), Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 9, 0x01A7, 0}));
		Fixture.Combat.ApplyInput({EInput::Power, 0, 0.5f}, Fixture.World, Fixture.Motion, Fixture.Selection, Start + 1.0);
		TestTrue(TEXT("the repeat's slider resend keeps the new height"),
			Fixture.Advance(Start + 1.0, Repeat).Bytes == ExpectedAttack(0.5f, Low));
	}

	// A height chosen while the attack is held: in the wait for the build, in the build, and not after the release.
	for (const ECombatMode Mode : {ECombatMode::Melee, ECombatMode::Missile})
	{
		FStanceAttackFixture Held;
		if (!TestTrue(TEXT("the stance is ready"), Held.Initialize(Mode) && Held.Confirm(Mode)))
		{
			return false;
		}
		Held.Motion.PendingActionCount = 0;
		const auto Choose = [&Held](EInput Kind, uint32 Height, double Now)
		{
			return Held.Combat.ApplyInput({Kind, Height}, Held.World, Held.Motion, Held.Selection, Now);
		};
		Held.Combat.ApplyInput({EInput::Power, 0, 0.25f}, Held.World, Held.Motion, Held.Selection, 10.0);
		TestNull(TEXT("the press is accepted"), Choose(EInput::Press, AC_ATK_HEIGHT_MEDIUM, 10.0));
		Choose(EInput::Height, AC_ATK_HEIGHT_LOW, 10.0);
		TestEqual(TEXT("the bar shows the height at once"), Held.Combat.MakeBar(Mode, 10.0, 0, std::nullopt).attack_height,
			uint32(AC_ATK_HEIGHT_LOW));
		Held.Advance(10.0, 0);
		Choose(EInput::Height, AC_ATK_HEIGHT_HIGH, 10.3);
		TestTrue(TEXT("choosing sends nothing"), Held.Advance(10.4, 0).Bytes.empty());
		Held.Input(EInput::Release, 10.5);
		Choose(EInput::Height, AC_ATK_HEIGHT_LOW, 10.5);
		const AcCore::FTargetedAttack High{Held.Target, AC_ATK_HEIGHT_HIGH, 0.5f};
		TestTrue(TEXT("the attack goes at the height chosen while held"), Held.Advance(10.5, 0).Bytes ==
			(Mode == ECombatMode::Melee ? AcCore::EncodeTargetedMeleeAttack(Held.Sequence, High) :
				AcCore::EncodeTargetedMissileAttack(Held.Sequence, High)));
	}

	// A repeat cancel the server never answers holds the kept press back only until its own wait is over.
	FStanceAttackFixture Fixture;
	if (!TestTrue(TEXT("missile stance is ready"), Fixture.Initialize(ECombatMode::Missile) &&
		Fixture.Confirm(ECombatMode::Missile)))
	{
		return false;
	}
	Fixture.Motion.PendingActionCount = 0;
	Fixture.Combat.ApplyInput({EInput::Power, 0, 0.25f}, Fixture.World, Fixture.Motion, Fixture.Selection, 10.0);
	Fixture.Advance(10.0, Repeat);
	Fixture.Input(EInput::Press, 10.0);
	Fixture.Advance(10.0, Repeat);
	Fixture.Input(EInput::Release, 10.1);
	TestFalse(TEXT("the first shot goes"), Fixture.Advance(10.5, Repeat).Bytes.empty());
	TestTrue(TEXT("the first shot commences"), Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 2, 0x01B8}));
	TestTrue(TEXT("the first shot completes into the repeat"),
		Fixture.ObserveCombatEvent({0xF7B0, Fixture.Player, 3, 0x01A7, 0}));
	Fixture.Advance(10.6, Repeat);
	TestNull(TEXT("a press during the repeat is accepted"), Fixture.Input(EInput::Press, 10.7));
	Fixture.Advance(10.7, Repeat);
	Fixture.Motion.bForwardReady = false;
	TestTrue(TEXT("leaving the ready position cancels the repeat"),
		Fixture.Advance(10.8, Repeat).Bytes == AcCore::EncodeCancelAttack(Fixture.Sequence));
	Fixture.Motion.bForwardReady = true;
	const FAcNativeCombatStep Held = Fixture.Advance(20.0, Repeat);
	TestTrue(TEXT("the press waits for the cancel's answer"), Held.Bytes.empty() && !Held.Notice);
	TestEqual(TEXT("no build while the cancel is unanswered"),
		Fixture.Combat.MakeBar(ECombatMode::Missile, 20.0, Repeat, std::nullopt).charge_power, 0.0f);
	const FAcNativeCombatStep Released = Fixture.Advance(26.0, Repeat);
	TestTrue(TEXT("past the cancel's wait the press builds"), Released.Bytes.empty() && !Released.Notice);
	Fixture.Input(EInput::Release, 26.7);
	TestTrue(TEXT("and goes at the charge reached"), Fixture.Advance(26.75, Repeat).Bytes ==
		AcCore::EncodeTargetedMissileAttack(Fixture.Sequence, {Fixture.Target, AC_ATK_HEIGHT_LOW, 0.7f}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeFirstBuildLeavesReadyTest, "Mattekar.NativeCore.Combat.FirstBuildLeavesReadyRebuildsAtOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #8087: with auto-repeat on, a first build knocked out of the ready position (VTank swapping the launcher just after
// drawing) still sends retail's cancel, but with no attack of ours on the server no AttackDone answers it, so the
// rebuild must not wait for one: it starts as soon as the bow is ready again, not 15 s later.
bool FAcNativeFirstBuildLeavesReadyTest::RunTest(const FString&)
{
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	constexpr uint64 Repeat = uint64{1} << AC_PLAYER_OPTION_AUTO_REPEAT_ATTACK;
	FStanceAttackFixture Fixture;
	if (!TestTrue(TEXT("missile stance is ready"), Fixture.Initialize(ECombatMode::Missile) &&
		Fixture.Confirm(ECombatMode::Missile)))
	{
		return false;
	}
	Fixture.Motion.PendingActionCount = 0;
	Fixture.Combat.ApplyInput({EInput::Power, 0, 0.25f}, Fixture.World, Fixture.Motion, Fixture.Selection, 10.0);
	Fixture.Advance(10.0, Repeat);
	TestNull(TEXT("the first press is accepted"), Fixture.Input(EInput::Press, 10.0));
	TestTrue(TEXT("the first build starts"), Fixture.Advance(10.05, Repeat).Bytes.empty());
	Fixture.Motion.bForwardReady = false;
	TestTrue(TEXT("leaving the ready position still sends retail's cancel"),
		Fixture.Advance(10.1, Repeat).Bytes == AcCore::EncodeCancelAttack(Fixture.Sequence));
	Fixture.Motion.bForwardReady = true;
	TestTrue(TEXT("the rebuild starts once ready again"), Fixture.Advance(10.2, Repeat).Bytes.empty());
	TestTrue(TEXT("the meter climbs without an AttackDone"),
		Fixture.Combat.MakeBar(ECombatMode::Missile, 10.3, Repeat, std::nullopt).charge_power > 0.0f);
	Fixture.Input(EInput::Release, 10.3);
	TestTrue(TEXT("the attack goes at the slider within the second"), Fixture.Advance(10.5, Repeat).Bytes ==
		AcCore::EncodeTargetedMissileAttack(Fixture.Sequence, {Fixture.Target, AC_ATK_HEIGHT_LOW, 0.25f}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeServerStanceRefusalTest, "Mattekar.NativeCore.Combat.ServerStanceRefusal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeServerStanceRefusalTest::RunTest(const FString&)
{
	// #8665: the sent mode confirms the stance at once, and ACE refuses one it will not take (magic without a caster) by
	// putting the player back in peace with no words. The session must say so rather than change stance silently.
	using AcCore::ECombatMode;
	using EInput = EAcNativeCombatInputKind;
	const auto EnterMelee = [this](FStanceAttackFixture& Fixture, double Now)
	{
		if (!Fixture.Initialize())
		{
			return false;
		}
		Fixture.Input(EInput::Toggle, Now);
		const FAcNativeCombatStep Sent = Fixture.Advance(Now);
		return TestTrue(TEXT("the stance request is sent"), Sent.SentMode == ECombatMode::Melee) &&
			AcCore::SetSentPlayerCombatMode(Fixture.World, Sent.SentMode) &&
			TestNull(TEXT("the sent mode confirms the stance quietly"), Fixture.Advance(Now + 0.1).Notice);
	};

	FStanceAttackFixture Refused;
	if (!EnterMelee(Refused, 10.0) || !TestTrue(TEXT("the server answers with peace"), Refused.Confirm(ECombatMode::NonCombat)))
	{
		return false;
	}
	const TCHAR* Notice = Refused.Advance(10.5).Notice;
	TestEqual(TEXT("the server's refusal reaches chat"), FString(Notice),
		FString(TEXT("You cannot enter that combat mode with the items you are holding.")));
	TestNull(TEXT("the refusal is said once"), Refused.Advance(10.6).Notice);

	FStanceAttackFixture Left;
	if (!EnterMelee(Left, 10.0))
	{
		return false;
	}
	TestNull(TEXT("the player's own toggle back to peace is accepted"), Left.Input(EInput::Toggle, 11.0));
	const FAcNativeCombatStep Peace = Left.Advance(11.0);
	TestTrue(TEXT("the peace request is sent"), Peace.SentMode == ECombatMode::NonCombat &&
		AcCore::SetSentPlayerCombatMode(Left.World, Peace.SentMode));
	TestNull(TEXT("leaving combat by choice is not a refusal"), Left.Advance(11.1).Notice);

	FStanceAttackFixture Later;
	if (!EnterMelee(Later, 10.0) || !Later.Confirm(ECombatMode::NonCombat))
	{
		return false;
	}
	TestNull(TEXT("a server peace long after the stance settled is not a refusal"), Later.Advance(30.0).Notice);

	FStanceAttackFixture Died;
	if (!EnterMelee(Died, 10.0) ||
		!TestTrue(TEXT("the player dies"), Died.ObserveCombatEvent({0xF7B0, Died.Player, 2, 0x019E, 0})) ||
		!Died.Confirm(ECombatMode::NonCombat))
	{
		return false;
	}
	TestNull(TEXT("the peace a death brings is not a refusal"), Died.Advance(10.5).Notice);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCombatRefusalTextTest, "Mattekar.NativeCore.Combat.RefusalText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #9712: a refused stance or cast says what retail says, naming the object.
bool FAcNativeCombatRefusalTextTest::RunTest(const FString&)
{
	using EInput = EAcNativeCombatInputKind;
	constexpr uint32 Orb = 0x80004321u;
	FStanceAttackFixture Fixture;
	if (!TestTrue(TEXT("the fixture holds an orb that is no caster"), Fixture.Initialize() &&
		Fixture.Apply({0xF745, Orb, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0x724F0003, 0x62, 0, 0x80, 0}) &&
		Fixture.Apply({0xF7B0, Fixture.Player, 2, 0x23, Orb, 1u << 24})))
	{
		return false;
	}
	TestEqual(TEXT("the held item is named"), FString(Fixture.Input(EInput::Toggle, 10.0)),
		FString(TEXT("You can't enter combat mode while wielding the Orb")));

	FStanceAttackFixture Portal;
	if (!TestTrue(TEXT("the portal fixture initializes"), Portal.Initialize()))
	{
		return false;
	}
	Portal.Motion.bInPortal = true;
	TestEqual(TEXT("portal space refuses"), FString(Portal.Input(EInput::Toggle, 10.0)),
		FString(TEXT("You can't enter combat mode while in portal space")));

	using AcCore::ESpellCastOutcome;
	TestEqual(TEXT("a wrong target is named"), AcNativeCastRefusal(ESpellCastOutcome::IncompatibleTarget, TEXT("Orb")),
		FString(TEXT("This spell cannot be cast on Orb")));
	TestTrue(TEXT("a cast that goes has no refusal"),
		AcNativeCastRefusal(ESpellCastOutcome::SendTargeted, TEXT("Orb")).IsEmpty());
	return true;
}

#endif
