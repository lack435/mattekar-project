#include "AcBridgeInput.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputTestAccess.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #4014: in Original View a movement key is held on the semantic lane, not typed into the client. While
// retail's focus is in one of its own text fields (the chat entry, a book page) no key is claimed, so every
// letter reaches the field; a movement key already held stops when focus enters it, and its release goes to
// the field too, but a charged jump stays armed until Space-up (releasing it early would fire it). Leaving
// the field claims movement keys again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLegacyViewTextModeTest,
	"Mattekar.Input.OriginalViewTextField",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLegacyViewTextModeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("move.forward"), EKeys::W);
	FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("move.jump"), EKeys::SpaceBar);
	const FModifierKeysState NoModifiers;
	const auto Key = [Input, &NoModifiers](const FKey& Pressed, bool bDown, bool bRepeat = false)
	{
		return Input->NotifyLegacyViewPhysicalKey(Pressed, bDown, NoModifiers, bRepeat);
	};
	const auto Movement = [Input]()
	{
		return FAcBridgeInputTestAccess::GetLegacyViewMovementButtons(*Input);
	};
	Input->SetLegacyViewInputBlocked(true);

	TestTrue(TEXT("outside a text field W is held as movement"), Key(EKeys::W, true));
	TestTrue(TEXT("and Space charges a jump"), Key(EKeys::SpaceBar, true));
	TestEqual(TEXT("forward and jump"), Movement(), static_cast<uint32>(AC_IN_FORWARD | AC_IN_JUMP));

	Input->SetLegacyViewClientTextMode(true);
	TestEqual(TEXT("focus entering a field stops the held W, the charged jump stays armed"), Movement(),
		static_cast<uint32>(AC_IN_JUMP));
	TestFalse(TEXT("W's release goes to the field"), Key(EKeys::W, false));
	TestTrue(TEXT("Space-up releases the jump"), Key(EKeys::SpaceBar, false));
	TestEqual(TEXT("then nothing is held"), Movement(), 0u);

	TestFalse(TEXT("in the field W is typed"), Key(EKeys::W, true));
	TestFalse(TEXT("and so is Space"), Key(EKeys::SpaceBar, true));
	TestEqual(TEXT("with no movement or jump"), Movement(), 0u);
	TestFalse(TEXT("their releases are typed too"), Key(EKeys::W, false) || Key(EKeys::SpaceBar, false));

	Input->SetLegacyViewClientTextMode(false);
	TestTrue(TEXT("leaving the field, W moves again"), Key(EKeys::W, true));
	TestEqual(TEXT("forward again"), Movement(), static_cast<uint32>(AC_IN_FORWARD));
	TestTrue(TEXT("and its release stops it"), Key(EKeys::W, false));
	TestEqual(TEXT("stopped"), Movement(), 0u);

	// #10564: the free camera's keys never reach the client, only the view key does.
	FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("original_view.toggle"), EKeys::G);
	Key(EKeys::W, true);
	Input->SetCinematicInputBlocked(true);
	TestEqual(TEXT("a take-off stops the held W"), Movement(), 0u);
	TestTrue(TEXT("flying, W is kept from the client"), Key(EKeys::W, true));
	TestTrue(TEXT("and so is any other key"), Key(EKeys::K, true));
	TestEqual(TEXT("with no movement"), Movement(), 0u);
	TestFalse(TEXT("the view key goes through"), Key(EKeys::G, true));
	Input->SetCinematicInputBlocked(false);
	TestEqual(TEXT("landing resumes no movement"), Movement(), 0u);
	TestTrue(TEXT("a W still held repeats"), Key(EKeys::W, true, true));
	TestTrue(TEXT("as does the other key"), Key(EKeys::K, true, true));
	TestEqual(TEXT("and neither moves the character"), Movement(), 0u);
	Input->SetCinematicInputBlocked(true);
	Input->SetCinematicInputBlocked(false);
	TestTrue(TEXT("a second short flight changes nothing for the held W"), Key(EKeys::W, true, true));
	TestEqual(TEXT("which still moves nothing"), Movement(), 0u);
	Key(EKeys::W, false);
	TestTrue(TEXT("pressed again, W moves"), Key(EKeys::W, true));
	TestEqual(TEXT("forward after the flight"), Movement(), static_cast<uint32>(AC_IN_FORWARD));
	return true;
}

#endif
