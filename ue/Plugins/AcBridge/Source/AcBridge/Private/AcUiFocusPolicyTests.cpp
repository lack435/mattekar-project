#include "AcUiFocusPolicy.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace
{
	/** A HUD button that kept keyboard focus after a click, in-world. */
	AcUiFocusPolicy::FFocusState ClickedHudButton()
	{
		AcUiFocusPolicy::FFocusState State;
		State.bInWorld = true;
		State.bInGameViewport = true;
		return State;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiFocusPolicyTest,
	"Mattekar.UI.Focus.GameplayOwnsKeyboard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiFocusPolicyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestTrue(TEXT("a clicked HUD button hands the next key back to gameplay"),
		AcUiFocusPolicy::ShouldReturnFocusToGame(ClickedHudButton()));

	AcUiFocusPolicy::FFocusState Typing = ClickedHudButton();
	Typing.bTextEntry = true;
	TestFalse(TEXT("text entry keeps its keys"),
		AcUiFocusPolicy::ShouldReturnFocusToGame(Typing));

	AcUiFocusPolicy::FFocusState KeyboardPanel = ClickedHudButton();
	KeyboardPanel.bPanelKeepsKeyboard = true;
	TestFalse(TEXT("focus inside the window holding the keyboard claim keeps its keys"),
		AcUiFocusPolicy::ShouldReturnFocusToGame(KeyboardPanel));

	AcUiFocusPolicy::FFocusState Shell = ClickedHudButton();
	Shell.bShellOpen = true;
	TestFalse(TEXT("the System Menu and Settings own the keyboard"),
		AcUiFocusPolicy::ShouldReturnFocusToGame(Shell));

	AcUiFocusPolicy::FFocusState PreWorld = ClickedHudButton();
	PreWorld.bInWorld = false;
	TestFalse(TEXT("the pre-world screens own the keyboard"),
		AcUiFocusPolicy::ShouldReturnFocusToGame(PreWorld));

	AcUiFocusPolicy::FFocusState OnViewport = ClickedHudButton();
	OnViewport.bOnViewport = true;
	TestFalse(TEXT("focus already on the game viewport is left alone"),
		AcUiFocusPolicy::ShouldReturnFocusToGame(OnViewport));

	AcUiFocusPolicy::FFocusState EditorChrome;
	EditorChrome.bInWorld = true;
	TestFalse(TEXT("editor chrome around a PIE session is never touched"),
		AcUiFocusPolicy::ShouldReturnFocusToGame(EditorChrome));

	// Regression: an empty chat commit cleared keyboard focus and left keys reaching nobody.
	AcUiFocusPolicy::FFocusState Unfocused;
	Unfocused.bInWorld = true;
	Unfocused.bNoFocus = true;
	TestFalse(TEXT("focus cleared from editor chrome stays with the editor"),
		AcUiFocusPolicy::ShouldReturnFocusToGame(Unfocused));
	Unfocused.bFocusClearedInGame = true;
	TestTrue(TEXT("focus cleared from the game returns to gameplay on the next key"),
		AcUiFocusPolicy::ShouldReturnFocusToGame(Unfocused));
	Unfocused.bShellOpen = true;
	TestFalse(TEXT("an unfocused key is left alone while the shell owns the keyboard"),
		AcUiFocusPolicy::ShouldReturnFocusToGame(Unfocused));

	TestFalse(TEXT("Tab never navigates UI focus inside the game"),
		AcUiFocusPolicy::AllowsTabNavigation(ClickedHudButton()));
	TestFalse(TEXT("Tab stays reserved even from the game viewport itself"),
		AcUiFocusPolicy::AllowsTabNavigation(OnViewport));
	TestTrue(TEXT("editor chrome keeps Tab navigation"),
		AcUiFocusPolicy::AllowsTabNavigation(EditorChrome));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
