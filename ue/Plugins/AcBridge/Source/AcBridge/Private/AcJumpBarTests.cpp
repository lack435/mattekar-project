#include "AcJumpBar.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJumpBarChargeTest,
	"Mattekar.UI.JumpBar.ChargeMechanics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJumpBarChargeTest::RunTest(const FString&)
{
	TestTrue(TEXT("Retail PBM_JUMP selects the jump bar"),
		AcJumpBar::IsClientJumpPowerBar(3u));
	TestFalse(TEXT("Combat power mode does not select the jump bar"),
		AcJumpBar::IsClientJumpPowerBar(1u));
	TestEqual(TEXT("Client charge is presented verbatim"),
		AcJumpBar::ClientChargePercent(0.7f), 0.7f);
	TestEqual(TEXT("Malformed high charge is clamped"),
		AcJumpBar::ClientChargePercent(2.0f), 1.0f);
	TestEqual(TEXT("Malformed negative charge is clamped"),
		AcJumpBar::ClientChargePercent(-0.1f), 0.0f);
	TestTrue(TEXT("Jump accepts the client's pre-combat undefined attack height"),
		AcBridge_IsValidCombatAttackHeight(AC_ATK_HEIGHT_UNDEF, AC_POWER_BAR_JUMP) != 0);
	TestFalse(TEXT("Combat still rejects an undefined attack height"),
		AcBridge_IsValidCombatAttackHeight(AC_ATK_HEIGHT_UNDEF, AC_POWER_BAR_COMBAT) != 0);
	return true;
}

#endif
