#include "AcUiThemePickerLayer.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

// #7636: character select offers the theme picker by itself once, at a settled character list, after the keybind
// prompt, and never in the editor or an unattended run; the world's one-time line shows only while the shipped look
// is in effect.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiThemePickerGateTest,
	"Mattekar.UI.ThemePicker.Gate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiThemePickerGateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AcUiThemePicker::FGate Due;
	Due.Mode = EAcPreWorldPresentationMode::CharacterList;
	Due.bRosterReady = true;
	Due.bSettingsIdle = true;
	Due.bAutoOpenAllowed = true;
	Due.bKeybindPromptDone = true;
	TestTrue(TEXT("offered at a settled character list after the keybind prompt"), AcUiThemePicker::ShouldOffer(Due));
	const auto Without = [&Due](TFunctionRef<void(AcUiThemePicker::FGate&)> Change)
	{
		AcUiThemePicker::FGate Gate = Due;
		Change(Gate);
		return AcUiThemePicker::ShouldOffer(Gate);
	};
	TestFalse(TEXT("not once chosen"), Without([](AcUiThemePicker::FGate& Gate) { Gate.bChosen = true; }));
	TestFalse(TEXT("not before the keybind prompt"), Without([](AcUiThemePicker::FGate& Gate) { Gate.bKeybindPromptDone = false; }));
	TestFalse(TEXT("not while creating"), Without([](AcUiThemePicker::FGate& Gate) { Gate.Mode = EAcPreWorldPresentationMode::Creating; }));
	TestFalse(TEXT("not over unapplied settings"), Without([](AcUiThemePicker::FGate& Gate) { Gate.bSettingsIdle = false; }));
	TestFalse(TEXT("not in the editor"), Without([](AcUiThemePicker::FGate& Gate) { Gate.bAutoOpenAllowed = false; }));

	AcUiThemePicker::FHintGate Hint;
	Hint.bInWorld = true;
	Hint.bDefaultTheme = true;
	Hint.bSettingsIdle = true;
	Hint.bAutoOpenAllowed = true;
	TestTrue(TEXT("the line shows in the world on the shipped look"), AcUiThemePicker::ShouldShowHint(Hint));
	AcUiThemePicker::FHintGate Shown = Hint;
	Shown.bShown = true;
	TestFalse(TEXT("once"), AcUiThemePicker::ShouldShowHint(Shown));
	AcUiThemePicker::FHintGate Picked = Hint;
	Picked.bDefaultTheme = false;
	TestFalse(TEXT("not for a player who picked another theme"), AcUiThemePicker::ShouldShowHint(Picked));
	AcUiThemePicker::FHintGate Lobby = Hint;
	Lobby.bInWorld = false;
	TestFalse(TEXT("not at character select"), AcUiThemePicker::ShouldShowHint(Lobby));
	AcUiThemePicker::FHintGate Busy = Hint;
	Busy.bSettingsIdle = false;
	TestFalse(TEXT("not over unapplied settings"), AcUiThemePicker::ShouldShowHint(Busy));
	AcUiThemePicker::FHintGate Unattended = Hint;
	Unattended.bAutoOpenAllowed = false;
	TestFalse(TEXT("not in the editor or an unattended run"), AcUiThemePicker::ShouldShowHint(Unattended));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
