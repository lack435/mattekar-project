#include "AcBridgeInput.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputTestAccess.h"
#include "Input/Events.h"
#include "Misc/AutomationTest.h"

#include "ac_bridge_protocol.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputMovementTapTest, "Mattekar.Input.PhysicalMovementTaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputMovementTapTest::RunTest(const FString& Parameters)
{
	using Access = FAcBridgeInputTestAccess;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	const int32 Forward = Access::AddBinding(*Input, TEXT("move.forward"), EKeys::W);
	Access::AddBinding(*Input, TEXT("move.turn_left"), EKeys::A);
	Access::AddBinding(*Input, TEXT("move.strafe_left"), EKeys::Z);
	Access::AddBinding(*Input, TEXT("move.jump"), EKeys::SpaceBar);
	Access::AddBinding(*Input, TEXT("move.run"), EKeys::LeftShift);
	Access::AddBinding(*Input, TEXT("move.turn_left"), EKeys::Left);
	Access::AddBinding(*Input, TEXT("camera.alternate_mode"), EKeys::F2);
	Access::AddBinding(*Input, TEXT("move.forward"), EKeys::NumPadEight);

	// The viewport saw both edges before Enhanced Input could publish a hold.
	for (const FKey& Key : {EKeys::W, EKeys::A, EKeys::Z, EKeys::SpaceBar})
	{
		Access::RecordNativeMovementKey(*Input, Key, IE_Pressed);
		Access::RecordNativeMovementKey(*Input, Key, IE_Released);
	}
	TestEqual(TEXT("only movement directions are recovered"), Access::TakeNativeMovementTaps(*Input),
		uint32{AC_IN_FORWARD | AC_IN_TURN_LEFT | AC_IN_STRAFE_LEFT});
	TestEqual(TEXT("a tap is published once"), Access::TakeNativeMovementTaps(*Input), 0u);

	Access::RecordNativeMovementKey(*Input, EKeys::LeftShift, IE_Pressed);
	Access::RecordNativeMovementKey(*Input, EKeys::W, IE_Pressed);
	Access::RecordNativeMovementKey(*Input, EKeys::LeftShift, IE_Released);
	Access::RecordNativeMovementKey(*Input, EKeys::W, IE_Released);
	bool bRunModifier = false;
	TestEqual(TEXT("a modified tap keeps its direction"), Access::TakeNativeMovementTaps(*Input, &bRunModifier),
		uint32{AC_IN_FORWARD});
	TestTrue(TEXT("the tap keeps the gait modifier from its press"), bRunModifier);

	Access::RecordNativeMovementKey(*Input, EKeys::F2, IE_Pressed);
	Access::RecordNativeMovementKey(*Input, EKeys::Left, IE_Pressed);
	Access::RecordNativeMovementKey(*Input, EKeys::Left, IE_Released);
	Access::RecordNativeMovementKey(*Input, EKeys::F2, IE_Released);
	TestEqual(TEXT("alternate camera owns a quick arrow tap before Enhanced Input publishes"),
		Access::TakeNativeMovementTaps(*Input), 0u);

	Access::SetBoundForKeyMatching(*Input, true);
	const FKeyEvent NumericForward(EKeys::NumPadEight, FModifierKeysState(), 0, false, 0, 0);
	TestTrue(TEXT("the preprocessor dispatches a bound numeric keypad direction"),
		Access::HandleNumPadKeyDown(*Input, NumericForward));
	Input->NotifyPhysicalKeyReleased(EKeys::NumPadEight);
	TestEqual(TEXT("the consumed numeric keypad tap still reaches movement"),
		Access::TakeNativeMovementTaps(*Input), uint32{AC_IN_FORWARD});

	Access::RecordNativeMovementKey(*Input, EKeys::W, IE_Pressed);
	Access::Press(*Input, Forward);
	TestEqual(TEXT("a held key is published as ordinary movement"), Access::TakeNativeMovementTaps(*Input), 0u);
	Access::RecordNativeMovementKey(*Input, EKeys::W, IE_Released);
	Input->NotifyPhysicalKeyReleased(EKeys::W);
	TestEqual(TEXT("releasing a published hold adds no step"), Access::TakeNativeMovementTaps(*Input), 0u);

	Access::RecordNativeMovementKey(*Input, EKeys::W, IE_Repeat);
	Access::RecordNativeMovementKey(*Input, EKeys::W, IE_Released);
	TestEqual(TEXT("a repeat alone cannot create a tap"), Access::TakeNativeMovementTaps(*Input), 0u);
	Access::RecordNativeMovementKey(*Input, EKeys::W, IE_Pressed);
	Access::RecordNativeMovementKey(*Input, EKeys::W, IE_Released, false);
	TestEqual(TEXT("a release outside the gameplay viewport drops the tap"), Access::TakeNativeMovementTaps(*Input), 0u);
	Access::RecordNativeMovementKey(*Input, EKeys::W, IE_Pressed);
	Access::RecordNativeMovementKey(*Input, EKeys::W, IE_Released);
	Access::ReleasePhysical(*Input);
	TestEqual(TEXT("suppression clears queued movement"), Access::TakeNativeMovementTaps(*Input), 0u);
	return true;
}

#endif
