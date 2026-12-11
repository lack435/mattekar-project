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

	const FName Toggle(TEXT("original_view.toggle"));
	FAcInputBindingSet Custom;
	Custom.ResetToPreset(EAcInputPreset::Classic);
	Chord.Key = EKeys::V;
	Chord.bControl = true;
	TestTrue(TEXT("the player binds a modified retail key"),
		Custom.ReplaceConflictAndAssign(Toggle, Keyboard, Primary, Chord));
	Chord.Key = EKeys::NumPadSeven;
	Chord.bControl = false;
	constexpr EAcInputBindingSlot Secondary = EAcInputBindingSlot::Secondary;
	TestTrue(TEXT("the player binds a saved third-slot key"),
		Custom.ReplaceConflictAndAssign(Toggle, Keyboard, Secondary, Chord));
	Projection.ResetToOriginalView(Custom, &Reloaded);
	TestEqual(TEXT("the saved retail action keeps its key"), Projection.Find(Forward, Keyboard, Primary)->Key, EKeys::V);
	TestEqual(TEXT("F7 is available when neither custom toggle fits"), Projection.Find(Toggle, Keyboard, Primary)->Key, EKeys::F7);
	TestFalse(TEXT("the saved third slot blocks the conflicting toggle"), Projection.Find(Toggle, Keyboard, Secondary)->IsValid());

	const FName RotateLeft(TEXT("camera.rotate_left"));
	const FName RotateRight(TEXT("camera.rotate_right"));
	Chord.Key = EKeys::NumPadFour;
	TestTrue(TEXT("the keypad camera binding can be moved"), Draft.TryAssign(RotateRight, 0, Chord, true, Conflict) == EAssignment::Applied);
	Reloaded = FAcOriginalViewKeymapTestAccess::RoundTrip(Draft);
	Reloaded.ApplyKeyboard(Projection);
	TestEqual(TEXT("the new camera binding is restored on load"), Projection.Find(RotateRight, Keyboard, Primary)->Key, EKeys::NumPadFour);
	TestFalse(TEXT("the old camera binding stays cleared"), Projection.Find(RotateLeft, Keyboard, Primary)->IsValid());

	const FName Autorun(TEXT("move.autorun"));
	const FName MouseLook(TEXT("camera.look"));
	Chord.Key = EKeys::ThumbMouseButton;
	TestTrue(TEXT("Mouse 4 can be added to Autorun"), Draft.TryAssign(Autorun, 1, Chord, false, Conflict) == EAssignment::Applied);
	Chord.Key = EKeys::MiddleMouseButton;
	TestTrue(TEXT("middle button asks before replacing Mouse Look"), Draft.TryAssign(Autorun, 0, Chord, false, Conflict) == EAssignment::Conflict);
	TestEqual(TEXT("the conflict names Mouse Look"), Conflict, MouseLook);
	TestTrue(TEXT("middle button can take over Autorun"), Draft.TryAssign(Autorun, 0, Chord, true, Conflict) == EAssignment::Applied);
	Reloaded = FAcOriginalViewKeymapTestAccess::RoundTrip(Draft);
	Reloaded.ApplyKeyboard(Projection);
	TestEqual(TEXT("the middle button survives reload"), Projection.Find(Autorun, Keyboard, Primary)->Key, EKeys::MiddleMouseButton);
	TestEqual(TEXT("the Mouse 4 mapping survives reload"),
		Projection.Find(Autorun, Keyboard, EAcInputBindingSlot::Secondary)->Key, EKeys::ThumbMouseButton);
	TestFalse(TEXT("the displaced Mouse Look slot stays clear"), Projection.Find(MouseLook, Keyboard, Primary)->IsValid());
	Chord.Key = EKeys::ThumbMouseButton2;
	TestTrue(TEXT("the configurable mouse-look button can be restored to another button"),
		Draft.TryAssign(MouseLook, 0, Chord, false, Conflict) == EAssignment::Applied);
	TestTrue(TEXT("the separate right-button steering slot cannot be cleared"),
		Draft.TryAssign(MouseLook, 1, {}, false, Conflict) == EAssignment::Invalid);
	TestTrue(TEXT("mouse look has one editable slot"),
		Draft.TryAssign(MouseLook, 2, Chord, true, Conflict) == EAssignment::Invalid);
	Reloaded = FAcOriginalViewKeymapTestAccess::RoundTrip(Draft);
	TestEqual(TEXT("mouse-look's new button survives reload"), Reloaded.Find(MouseLook, 0)->Key, EKeys::ThumbMouseButton2);
	TestEqual(TEXT("right-button steering remains available"), Reloaded.Find(MouseLook, 1)->Key, EKeys::RightMouseButton);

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
