#include "AcInputActionCatalog.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"

// #3718: a chord has two sets of words: in full for status messages and tooltips, and short for a label with a key
// cap's room (a Settings binding button, a slot's key label).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputChordShortDisplayTest,
	"Mattekar.Input.ChordShortDisplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputChordShortDisplayTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const auto Make = [](const FKey& Key, bool bControl = false, bool bShift = false, bool bAlt = false,
		bool bCommand = false)
	{
		FAcInputChord Chord;
		Chord.Key = Key;
		Chord.bControl = bControl;
		Chord.bShift = bShift;
		Chord.bAlt = bAlt;
		Chord.bCommand = bCommand;
		return Chord;
	};
	const auto Short = [&Make](const FKey& Key) { return Make(Key).ToShortDisplayString(); };

	// The long mouse names Mattekar shortens, and the engine's own short names.
	TestEqual(TEXT("the middle button"), Short(EKeys::MiddleMouseButton), FString(TEXT("MMB")));
	TestEqual(TEXT("the side buttons"), Short(EKeys::ThumbMouseButton) + TEXT("|") + Short(EKeys::ThumbMouseButton2),
		FString(TEXT("Mouse 4|Mouse 5")));
	TestEqual(TEXT("the wheel"), Short(EKeys::MouseWheelAxis), FString(TEXT("Wheel")));
	TestEqual(TEXT("the right button, by the engine's short name"), Short(EKeys::RightMouseButton), FString(TEXT("RMB")));
	TestEqual(TEXT("Page Down, by the engine's short name"), Short(EKeys::PageDown), FString(TEXT("PgDn")));
	// A key with no short name keeps its own.
	TestEqual(TEXT("a letter"), Short(EKeys::V), FString(TEXT("V")));
	TestEqual(TEXT("a numpad key"), Short(EKeys::NumPadFour), FString(TEXT("Num 4")));
	TestEqual(TEXT("Mattekar's Num Enter"), Short(AcInputKeys::NumPadEnter), FString(TEXT("Num Enter")));
	// A face button is told from a keyboard letter on a slot's corner.
	TestEqual(TEXT("a gamepad face button"), Short(EKeys::Gamepad_FaceButton_Bottom), FString(TEXT("Pad A")));
	TestEqual(TEXT("the gamepad's menu button"), Short(EKeys::Gamepad_Special_Right), FString(TEXT("Start")));

	// Modifiers in their short words, in the full form's order.
	TestEqual(TEXT("every modifier"), Make(EKeys::MiddleMouseButton, true, true, true, true).ToShortDisplayString(),
		FString(TEXT("Ctrl+Shift+Alt+Cmd+MMB")));
	TestEqual(TEXT("an unbound chord"), FAcInputChord().ToShortDisplayString(), FString(TEXT("None")));

	// The full words are unchanged: status messages name the key unambiguously.
	TestEqual(TEXT("in full, the middle button"), Make(EKeys::MiddleMouseButton, true).ToDisplayString(),
		FString(TEXT("Ctrl+Middle Mouse Button")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
