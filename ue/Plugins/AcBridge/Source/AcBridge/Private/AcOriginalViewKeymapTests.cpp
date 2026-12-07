#include "AcOriginalViewKeymap.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

struct FAcOriginalViewKeymapTestAccess
{
	static FAcOriginalViewKeymap RoundTrip(const FAcOriginalViewKeymap& Keymap)
	{
		FAcOriginalViewKeymap Reloaded;
		Reloaded.ApplySavedOverrides(Keymap.SerializeOverrides());
		return Reloaded;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewKeyboardEditTest,
	"Mattekar.UI.OriginalView.RetailUiHost.KeyboardKeymap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewKeyboardEditTest::RunTest(const FString&)
{
	using EAssignment = FAcOriginalViewKeymap::EAssignment;
	const FName Forward(TEXT("move.forward"));
	const FName Sit(TEXT("combat.sit"));
	FAcOriginalViewKeymap Draft;
	const FAcOriginalViewKeymap Original = Draft;
	FName Conflict;
	FAcInputChord Chord;
	Chord.Key = EKeys::V;
	TestTrue(TEXT("taking V requires confirmation"), Draft.TryAssign(Forward, 0, Chord, false, Conflict) == EAssignment::Conflict);
	TestEqual(TEXT("V's conflicting action is Sit"), Conflict, Sit);
	TestTrue(TEXT("a declined conflict preserves both slots"), Draft.Equals(Original));
	TestTrue(TEXT("accepting the conflict moves V"), Draft.TryAssign(Forward, 0, Chord, true, Conflict) == EAssignment::Applied);
	TestTrue(TEXT("the displaced Sit slot is clear"), !Draft.Find(Sit, 0)->IsValid());
	TestEqual(TEXT("the unedited Up mapping remains"), Draft.Find(Forward, 1)->Key, EKeys::Up);

	Chord.Key = EKeys::NumPadSeven;
	TestTrue(TEXT("the third slot accepts a keyboard chord"), Draft.TryAssign(Forward, 2, Chord, false, Conflict) == EAssignment::Applied);
	Chord.Key = EKeys::G;
	TestTrue(TEXT("G stays reserved"), Draft.TryAssign(Sit, 0, Chord, true, Conflict) == EAssignment::Invalid);
	Chord.Key = EKeys::F7;
	TestTrue(TEXT("F7 stays reserved"), Draft.TryAssign(Sit, 0, Chord, true, Conflict) == EAssignment::Invalid);

	FAcOriginalViewKeymap Reloaded = FAcOriginalViewKeymapTestAccess::RoundTrip(Draft);
	TestTrue(TEXT("replacement, explicit clear and third slot survive storage"), Reloaded.Equals(Draft));
	constexpr EAcInputBindingDevice Keyboard = EAcInputBindingDevice::KeyboardMouse;
	constexpr EAcInputBindingSlot Primary = EAcInputBindingSlot::Primary;
	FAcInputBindingSet Playing;
	Playing.ResetToPreset(EAcInputPreset::Modern);
	FAcInputBindingSet Projection;
	Projection.ResetToOriginalView(Playing);
	Reloaded.ApplyKeyboard(Projection);
	TestEqual(TEXT("the active Original View projection uses the edit"), Projection.Find(Forward, Keyboard, Primary)->Key, EKeys::V);
	TestEqual(TEXT("the Remastered set still owns W"), Playing.Find(Forward, Keyboard, Primary)->Key, EKeys::W);

	const FName ZoomIn(TEXT("camera.move_toward"));
	const FName ZoomOut(TEXT("camera.move_away"));
	TestFalse(TEXT("the factory keyboard does not bind wheel zoom"), Draft.HasWheelZoomBinding(true));
	// #7207: retail captures the wheel into each command's first binding, keeping the rest.
	Chord.Key = EKeys::NumPadNine;
	TestTrue(TEXT("the fixture adds a secondary zoom key"), Draft.TryAssign(ZoomIn, 1, Chord, true, Conflict) == EAssignment::Applied);
	TestTrue(TEXT("the fixture clears the first zoom-out slot"), Draft.TryAssign(ZoomOut, 0, FAcInputChord{}, true, Conflict) == EAssignment::Applied);
	Chord.Key = EKeys::Add;
	TestTrue(TEXT("and binds Num + in the second"), Draft.TryAssign(ZoomOut, 1, Chord, true, Conflict) == EAssignment::Applied);
	Draft.ApplyMouseTurningPreset();
	Reloaded = FAcOriginalViewKeymapTestAccess::RoundTrip(Draft);
	TestTrue(TEXT("both wheel directions survive reload"), Reloaded.HasWheelZoomBinding(true) && Reloaded.HasWheelZoomBinding(false));
	TestEqual(TEXT("wheel up replaces Num - in the first slot"), Reloaded.Find(ZoomIn, 0)->Key, EKeys::MouseScrollUp);
	TestEqual(TEXT("the secondary zoom key stays"), Reloaded.Find(ZoomIn, 1)->Key, EKeys::NumPadNine);
	TestEqual(TEXT("wheel down replaces the first bound zoom-out chord"), Reloaded.Find(ZoomOut, 1)->Key, EKeys::MouseScrollDown);
	TestFalse(TEXT("the empty slot before it stays empty"), Reloaded.Find(ZoomOut, 0)->IsValid());
	const FAcOriginalViewKeymap Applied = Draft;
	Draft.ApplyMouseTurningPreset();
	TestTrue(TEXT("a command that already has its wheel direction is unchanged"), Draft.Equals(Applied));
	TestEqual(TEXT("the movement edit survives the preset"), Reloaded.Find(Forward, 0)->Key, EKeys::V);
	TestEqual(TEXT("the Remastered zoom binding stays on the keypad"), Playing.Find(ZoomIn, Keyboard, Primary)->Key, EKeys::Subtract);
	return true;
}

#endif
