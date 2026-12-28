#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcShadowState.h"

#include <cassert>
#include <initializer_list>

using AcCore::ECombatMode;
using AcCore::EInboundDecode;
using AcCore::FAttackCharge;
using AcCore::FCombatMotionState;
using AcCore::FInboundMessage;
using AcCore::FShadowState;
using AcCore::GetDefaultCombatMode;
using AcCore::GetPlayerCombatMode;
using AcCore::IsCombatModeCompatible;
using AcCore::IsCombatMotionReady;
using AcCore::ResolveCombatTarget;

static void TestCombatWorldRules()
{
	constexpr uint32_t Player = 0x50001234;
	constexpr uint32_t Weapon = 0x80004321;
	constexpr uint32_t Creature = 0x80004322;
	constexpr uint32_t PlayerTarget = 0x50004323;
	FShadowState State;
	const auto Apply = [&State](std::initializer_list<uint32_t> Words)
	{
		std::vector<uint8_t> Bytes;
		for (const uint32_t Word : Words)
		{
			for (uint32_t Shift = 0; Shift < 32; Shift += 8)
			{
				Bytes.push_back(static_cast<uint8_t>(Word >> Shift));
			}
		}
		FInboundMessage Message;
		assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
	};
	Apply({0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 8});
	Apply({0xF745, Weapon, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0});
	Apply({0xF745, Creature, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x14});
	Apply({0xF745, PlayerTarget, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x18});
	assert(GetPlayerCombatMode(State) == ECombatMode::NonCombat);
	assert(GetDefaultCombatMode(State) == ECombatMode::Melee);
	assert(!IsCombatModeCompatible(State, ECombatMode::Missile));
	Apply({0xF7B0, Player, 2, 0x23, Weapon, 1u << 20});
	assert(IsCombatModeCompatible(State, ECombatMode::Melee));
	assert(ResolveCombatTarget(State, Creature) == Creature);
	assert(ResolveCombatTarget(State, PlayerTarget) == 0);
	assert(ResolveCombatTarget(State, Weapon) == 0);

	using AcCore::EPlayerKillerAction;
	using AcCore::FindPlayerKillerActionRefusal;
	const auto ApplyPlayerKillerStatus = [&State](uint8_t Stamp, uint8_t Status)
	{
		const uint8_t Bytes[] = {0xCE, 0x02, 0, 0, Stamp, 0x34, 0x12, 0, 0x50, 0x86, 0, 0, 0, Status, 0, 0, 0};
		FInboundMessage Message;
		assert(State.Consume(Bytes, sizeof(Bytes), Message) == EInboundDecode::Decoded);
	};
	assert(FindPlayerKillerActionRefusal(State, EPlayerKillerAction::EnterLite) == 0);
	assert(FindPlayerKillerActionRefusal(State, EPlayerKillerAction::TravelToLiteArena) == 0x560);
	assert(FindPlayerKillerActionRefusal(State, EPlayerKillerAction::TravelToArena) == 0x55F);
	ApplyPlayerKillerStatus(8, 64);
	assert(FindPlayerKillerActionRefusal(State, EPlayerKillerAction::EnterLite) == 0x507);
	assert(FindPlayerKillerActionRefusal(State, EPlayerKillerAction::TravelToLiteArena) == 0);
	assert(FindPlayerKillerActionRefusal(State, EPlayerKillerAction::TravelToArena) == 0x55F);
	ApplyPlayerKillerStatus(9, 4);
	ApplyPlayerKillerStatus(7, 2);
	assert(FindPlayerKillerActionRefusal(State, EPlayerKillerAction::EnterLite) == 0x507);
	assert(FindPlayerKillerActionRefusal(State, EPlayerKillerAction::TravelToLiteArena) == 0x560);
	assert(FindPlayerKillerActionRefusal(State, EPlayerKillerAction::TravelToArena) == 0);
}

static void TestManualAttackCharge()
{
	FCombatMotionState Motion;
	Motion.bAvailable = true;
	Motion.PendingActionCount = 1;
	assert(!IsCombatMotionReady(ECombatMode::NonCombat, Motion, false));
	Motion.bHasManeuverTable = true;
	assert(IsCombatMotionReady(ECombatMode::Melee, Motion, true));
	assert(!IsCombatMotionReady(ECombatMode::Melee, Motion, false));
	Motion.bForwardReady = true;
	Motion.Style = 0x8000003F;
	assert(IsCombatMotionReady(ECombatMode::Missile, Motion, true));
	// A thrown weapon with a shield (and the atlatl) is ready too, so the stance can leave missile combat.
	Motion.PendingActionCount = 0;
	for (const uint32_t Style : {0x8000013Bu, 0x8000013Cu})
	{
		Motion.Style = Style;
		assert(IsCombatMotionReady(ECombatMode::Missile, Motion, false));
	}
	Motion.Style = 0x8000003E;
	assert(!IsCombatMotionReady(ECombatMode::Missile, Motion, false));
	Motion.Style = 0x8000003F;
	Motion.bInPortal = true;
	assert(!IsCombatMotionReady(ECombatMode::Missile, Motion, true));

	FAttackCharge Charge;
	Charge.Begin(31, 2, 0x80000046, 10.0);
	assert(Charge.IsHeld() && !Charge.TakeReady(10.8, 0.5f));
	// A tap released short of the slider keeps building and goes at the slider's power when it gets there.
	Charge.Release(10.1);
	assert(!Charge.TakeReady(10.1, 0.5f));
	const auto Attack = Charge.TakeReady(10.41, 0.5f);
	assert(Attack && Attack->TargetId == 31 && Attack->AttackHeight == 2 && Attack->Power == 0.5f);
	assert(!Charge.TakeReady(11.0, 0.5f));

	// #7147: a hold past the slider goes at once at the charge reached, frozen at the release; 1 s fills the ordinary
	// build, which stops at full however long the key stays down.
	FAttackCharge Hold;
	Hold.Begin(32, 3, 0x8000003C, 50.0);
	assert(!Hold.TakeReady(50.7, 0.25f));
	Hold.Release(50.7);
	const auto Charged = Hold.TakeReady(50.95, 0.25f);
	assert(Charged && Charged->TargetId == 32 && Charged->AttackHeight == 3);
	assert(Charged->Power > 0.699f && Charged->Power < 0.701f);
	FAttackCharge Full;
	Full.Begin(33, 2, 0x8000003C, 60.0);
	Full.Release(63.0);
	auto Lowered = Full;
	const auto AtSliderPower = Lowered.TakeReady(63.0, 0.25f, true);
	assert(AtSliderPower && AtSliderPower->Power == 0.25f);
	const auto Capped = Full.TakeReady(63.0, 0.25f);
	assert(Capped && Capped->Power == 1.0f);
	// Released exactly at the slider goes at the slider's power.
	FAttackCharge AtSlider;
	AtSlider.Begin(34, 2, 0x8000003C, 70.0);
	AtSlider.Release(70.5);
	const auto Even = AtSlider.TakeReady(70.5, 0.5f);
	assert(Even && Even->Power == 0.5f);

	// Advanced combat (option 12): the build starts without a target and goes on release at the level reached.
	FAttackCharge Advanced;
	Advanced.Begin(0, 1, 0x80000046, 20.0);
	assert(Advanced.IsBuilding() && !Advanced.TakeReleased());
	Advanced.Release(20.25);
	// Taken later, it still goes at the level reached when the key came up.
	const auto Released = Advanced.TakeReleased();
	assert(Released && Released->TargetId == 0 && Released->AttackHeight == 1);
	// The dual wield build lasts 0.8 s, so a quarter second reaches 0.3125.
	assert(Released->Power > 0.312f && Released->Power < 0.313f);
	assert(!Advanced.IsBuilding() && !Advanced.TakeReleased());
}

int main()
{
	TestCombatWorldRules();
	TestManualAttackCharge();
}
