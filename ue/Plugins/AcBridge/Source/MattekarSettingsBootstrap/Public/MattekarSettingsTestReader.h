#pragma once

#if WITH_DEV_AUTOMATION_TESTS

class FAutomationTestBase;

/**
 * A test that compares the saved settings files calls this first. The log line lets tools/ue_content_gate.py run it in
 * the editor whose tests save them: the files are the checkout's, so a save in another editor would fail it (#10093).
 */
class MATTEKARSETTINGSBOOTSTRAP_API FMattekarSettingsTestReader final
{
public:
	static void Announce(const FAutomationTestBase& Test);
};

#endif
