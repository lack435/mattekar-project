#include "AcNativeCombat.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeJumpPowerBarTest,
	"Mattekar.NativeCore.Gameplay.JumpPowerBar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeJumpPowerBarTest::RunTest(const FString&)
{
	const FAcNativeCombat Combat;
	for (const AcCore::ECombatMode Mode : {AcCore::ECombatMode::NonCombat, AcCore::ECombatMode::Melee,
		AcCore::ECombatMode::Missile, AcCore::ECombatMode::Magic})
	{
		for (const float Charge : {0.001f, 0.5f, 1.0f})
		{
			const AcCombatBar Bar = Combat.MakeBar(Mode, 20.0, 0, Charge);
			TestEqual(TEXT("A held jump owns the power bar in every stance"), Bar.power_bar_mode, uint32(AC_POWER_BAR_JUMP));
			TestEqual(TEXT("The movement owner's charge is published verbatim"), Bar.charge_power, Charge);
			TestEqual(TEXT("The jump is held without inventing an attack"), Bar.flags,
				uint32(AC_COMBAT_BAR_BUILDING | AC_COMBAT_BAR_REQUEST_HELD));
		}
		const AcCombatBar Released = Combat.MakeBar(Mode, 21.0, 0, std::nullopt);
		const bool bPhysical = Mode == AcCore::ECombatMode::Melee || Mode == AcCore::ECombatMode::Missile;
		TestEqual(TEXT("Release or refusal restores the stance's normal bar"), Released.power_bar_mode,
			uint32(bPhysical ? AC_POWER_BAR_COMBAT : AC_POWER_BAR_UNDEFINED));
	}
	return true;
}

#endif
