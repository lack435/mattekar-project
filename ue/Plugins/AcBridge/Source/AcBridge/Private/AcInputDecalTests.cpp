#include "AcBridgeInput.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "AcBridgeInputTestAccess.h"
#include "AcOriginalViewKeymap.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "ac_bridge_protocol.h"
#include "ac_decal_overlay.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDecalGameplayKeysTest,
	"Mattekar.Input.Decal.GameplayKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDecalGameplayKeysTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	FAcOriginalViewKeymap Keymap;
	Access::SetDecalKeymap(*Input, Keymap);
	Input->ApplyDecalKey(0x100, 0x25, 0x014B0001);
	TestTrue(TEXT("plugin Left holds retail character turning"), (Access::DecalMovement(*Input) & AC_IN_TURN_LEFT) != 0);
	const uint64 Serial = Input->GetActionActivationSerialForDiagnostics();
	Input->ApplyDecalKey(0x100, 0x25, 0x414B0001);
	TestEqual(TEXT("a repeat does not dispatch the action twice"), Input->GetActionActivationSerialForDiagnostics(), Serial);
	const int32 PhysicalLeft = Access::AddBinding(*Input, TEXT("move.turn_left"), EKeys::Left);
	Access::Press(*Input, PhysicalLeft);
	Input->ApplyDecalKey(0x101, 0x25, 0xC14B0001);
	TestEqual(TEXT("plugin release clears its turn"), Access::DecalMovement(*Input), 0u);
	TestTrue(TEXT("plugin release preserves the player's turn"),
		(Input->GetHeldButtonMaskForDiagnostics() & AC_IN_TURN_LEFT) != 0);
	Input->ApplyDecalKey(0x100, 0x26, 0x01480001);
	Access::ReleasePhysical(*Input);
	TestTrue(TEXT("physical release preserves plugin forward"), (Access::DecalMovement(*Input) & AC_IN_FORWARD) != 0);
	Input->ReleaseDecalKeys();
	TestEqual(TEXT("lost producer clears held movement"), Access::DecalMovement(*Input), 0u);
	FName Conflict;
	for (int32 Slot = 0; Slot < FAcOriginalViewKeymap::SlotCount; ++Slot)
	{
		Keymap.TryAssign(TEXT("move.turn_left"), Slot, {}, true, Conflict);
	}
	FAcInputChord CustomTurn;
	CustomTurn.Key = EKeys::F10;
	Keymap.TryAssign(TEXT("move.turn_left"), 0, CustomTurn, true, Conflict);
	Access::SetDecalKeymap(*Input, Keymap);
	Input->ApplyDecalKey(0x100, 0x79, 1);
	TestTrue(TEXT("plugin keys honor the retail keymap's customized chord"),
		(Access::DecalMovement(*Input) & AC_IN_TURN_LEFT) != 0);
	Input->ReleaseDecalKeys();
	Access::SetDecalKeymap(*Input, FAcOriginalViewKeymap{});

	// Both modifier sides remain independent; the retail third chord is Alt+Left -> strafe.
	Input->ApplyDecalKey(0x104, 0x12, 0x00380001);
	Input->ApplyDecalKey(0x104, 0x12, 0x01380001);
	Input->ApplyDecalKey(0x105, 0x12, 0xC0380001);
	Input->ApplyDecalKey(0x100, 0x25, 0x014B0001);
	TestTrue(TEXT("right Alt survives left Alt release and selects strafe"),
		(Access::DecalMovement(*Input) & AC_IN_STRAFE_LEFT) != 0);
	TestFalse(TEXT("Alt arrow does not turn the character too"), (Access::DecalMovement(*Input) & AC_IN_TURN_LEFT) != 0);
	Input->ReleaseDecalKeys();

	// #7090: a panel key reports its UI action, which the UI domains take later in the frame; movement reports none.
	const FName FellowshipAction(TEXT("ui.fellowship"));
	const int32 PhysicalFellowship = Access::AddBinding(*Input, FellowshipAction, EKeys::F4);
	Access::Press(*Input, PhysicalFellowship);
	TestFalse(TEXT("a text-focused consumer leaves the player's physical press alone"),
		Input->ConsumeActionPressed(FellowshipAction, nullptr, false));
	TestTrue(TEXT("plugin F4 asks for the fellowship panel"),
		Input->ApplyDecalKey(0x100, 0x73, 0x003E0001));
	Access::SetApplicationActive(*Input, false);
	TestTrue(TEXT("physical focus loss retains the plugin's queued panel action"),
		Input->ConsumeActionPressed(FellowshipAction, nullptr, false));
	TestFalse(TEXT("its release asks for no UI action"), Input->ApplyDecalKey(0x101, 0x73, 0xC03E0001));
	TestFalse(TEXT("a movement key asks for no UI action"), Input->ApplyDecalKey(0x100, 0x25, 0x014B0001));
	Access::SetApplicationActive(*Input, true);
	Input->ReleaseDecalKeys();

	Input->SetCombatMode(EAcInputCombatModes::Melee);
	const int32 PhysicalAttack = Access::AddBinding(*Input, TEXT("combat.attack_low"), EKeys::Delete);
	for (const uint32 Key : {0x2Eu, 0x23u, 0x22u}) // Delete, End, PageDown.
	{
		Input->ApplyDecalKey(0x100, Key, 1);
		TestTrue(TEXT("retail attack keys hold the plugin attack source"), Access::DecalAttack(*Input));
		Access::Press(*Input, PhysicalAttack);
		Input->ApplyDecalKey(0x101, Key, 0xC0000001);
		TestFalse(TEXT("plugin attack source releases"), Access::DecalAttack(*Input));
		TestTrue(TEXT("physical attack survives plugin release"), Access::PhysicalAttack(*Input));
		Access::Release(*Input, PhysicalAttack);
	}
	Input->ApplyDecalKey(0x100, 0x2E, 1);
	Access::ReleasePhysical(*Input);
	TestTrue(TEXT("plugin attack survives physical flush"), Access::DecalAttack(*Input));
	Input->ReleaseDecalKeys();
	TestFalse(TEXT("lost producer releases plugin attack"), Access::DecalAttack(*Input));
	TestEqual(TEXT("numpad Enter stays distinct from main Enter"),
		AcDecal::NormalizePostedVirtualKey(0x0D, 0x011C0001), 0x10Du);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDecalCameraKeysTest,
	"Mattekar.Input.Decal.CameraKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDecalCameraKeysTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetDecalKeymap(*Input, FAcOriginalViewKeymap{});
	const float Pitch = Input->GetCameraPitchDeg();
	Input->ApplyDecalKey(0x100, 0x68, 1); // Numpad 8: camera up.
	Access::TickHeldCameraKeys(*Input, 0.1f);
	TestTrue(TEXT("posted Num 8 raises the camera and aims down"), Input->GetCameraPitchDeg() < Pitch);
	Input->ApplyDecalKey(0x101, 0x68, 0xC0000001);
	const float Released = Input->GetCameraPitchDeg();
	Access::TickHeldCameraKeys(*Input, 0.1f);
	TestEqual(TEXT("released camera key stops"), Input->GetCameraPitchDeg(), Released);
	Input->ApplyDecalKey(0x100, 0x60, 1); // Numpad 0: default camera.
	TestEqual(TEXT("posted default camera reaches the same presentation action"), Input->GetCameraPitchDeg(), Pitch);
	Input->ReleaseDecalKeys();
	FAcOriginalViewKeymap Keymap;
	FAcInputChord Shoulder;
	Shoulder.Key = EKeys::F10;
	FName Conflict;
	TestTrue(TEXT("Original View accepts a configured shoulder key"),
		Keymap.TryAssign(TEXT("camera.shoulder"), 0, Shoulder, true, Conflict) == FAcOriginalViewKeymap::EAssignment::Applied);
	Access::SetDecalKeymap(*Input, Keymap);
	Input->ApplyDecalKey(0x100, 0x79, 1);
	TestEqual(TEXT("posted shoulder key reaches the ordinary shoulder handler"), Input->GetCameraShoulderSide(), 1);
	Input->ApplyDecalKey(0x100, 0x79, 0x40000001);
	TestEqual(TEXT("repeated shoulder down does not cycle twice"), Input->GetCameraShoulderSide(), 1);
	Input->ApplyDecalKey(0x101, 0x79, 0xC0000001);
	Input->ApplyDecalKey(0x100, 0x79, 1);
	TestEqual(TEXT("a fresh shoulder press cycles to the other side"), Input->GetCameraShoulderSide(), -1);
	Input->ReleaseDecalKeys();

	Input->SetOriginalViewBindingsActive(true, true);
	const FAcOriginalViewKeymap CameraKeys;
	Access::SetDecalKeymap(*Input, CameraKeys);
	const double PreviousDeltaTime = FApp::GetDeltaTime();
	FApp::SetDeltaTime(1.0 / 60.0);
	Input->ApplyDecalKey(0x100, 0x66, 1); // Numpad 6: rotate right.
	FApp::SetDeltaTime(PreviousDeltaTime);
	const FVector Turned = Input->GetOriginalViewCamera().GetOffset();
	TestTrue(TEXT("A posted rotate press steps the native target immediately"), Turned.Y > 0.0);
	Input->ReleaseDecalKeys();
	Access::TickHeldCameraKeys(*Input, 0.05f);
	TestEqual(TEXT("A posted producer reset releases held native rotation"), Input->GetOriginalViewCamera().GetOffset(), Turned);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDecalMovementEdgesTest,
	"Mattekar.Input.Decal.MovementEdges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDecalMovementEdgesTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetDecalKeymap(*Input, FAcOriginalViewKeymap{});
	// The entire batch arrives before the next input publication. Opposed taps must not cancel each other.
	Input->ApplyDecalKey(0x100, 0x25, 1);
	Input->ApplyDecalKey(0x101, 0x25, 0xC0000001);
	Input->ApplyDecalKey(0x100, 0x27, 1);
	Input->ApplyDecalKey(0x101, 0x27, 0xC0000001);
	TestEqual(TEXT("the current held state is already idle"), Access::DecalMovement(*Input), 0u);
	Access::ReleasePhysical(*Input);
	TestEqual(TEXT("the first publication retains the short Left press"), Access::PublishDecalMovement(*Input), uint32{AC_IN_TURN_LEFT});
	TestEqual(TEXT("the next publication releases Left"), Access::PublishDecalMovement(*Input), 0u);
	TestEqual(TEXT("Right follows Left's release"), Access::PublishDecalMovement(*Input), uint32{AC_IN_TURN_RIGHT});
	TestEqual(TEXT("Right releases in order"), Access::PublishDecalMovement(*Input), 0u);
	Input->ApplyDecalKey(0x100, 0x26, 1);
	TestEqual(TEXT("a held key publishes its press"), Access::PublishDecalMovement(*Input), uint32{AC_IN_FORWARD});
	TestEqual(TEXT("its hold repeats without another edge"), Access::PublishDecalMovement(*Input), uint32{AC_IN_FORWARD});
	Input->ApplyDecalKey(0x101, 0x26, 0xC0000001);
	TestEqual(TEXT("normal key-up is the next publication"), Access::PublishDecalMovement(*Input), 0u);
	Input->ApplyDecalKey(0x100, 0x26, 1);
	Input->ApplyDecalKey(0x101, 0x26, 0xC0000001);
	Input->ReleaseDecalKeys();
	TestEqual(TEXT("producer loss cancels unconsumed presses"), Access::PublishDecalMovement(*Input), 0u);

	// #9102: Virindi Tank re-presses a held turn key as key-up then key-down in one batch. Retail never stops turning.
	Input->ApplyDecalKey(0x100, 0x27, 1);
	TestEqual(TEXT("a steering turn starts"), Access::PublishDecalMovement(*Input), uint32{AC_IN_TURN_RIGHT});
	Input->ApplyDecalKey(0x101, 0x27, 0xC0000001);
	Input->ApplyDecalKey(0x100, 0x27, 1);
	TestEqual(TEXT("a re-press of the held turn publishes no stop"), Access::PublishDecalMovement(*Input), uint32{AC_IN_TURN_RIGHT});
	TestEqual(TEXT("the turn stays held"), Access::PublishDecalMovement(*Input), uint32{AC_IN_TURN_RIGHT});
	Input->ApplyDecalKey(0x101, 0x27, 0xC0000001);
	Input->ApplyDecalKey(0x100, 0x25, 1);
	TestEqual(TEXT("a reversal still publishes the release first"), Access::PublishDecalMovement(*Input), 0u);
	TestEqual(TEXT("then the opposite turn"), Access::PublishDecalMovement(*Input), uint32{AC_IN_TURN_LEFT});
	Input->ApplyDecalKey(0x101, 0x25, 0xC0000001);
	TestEqual(TEXT("a lone release stops the turn"), Access::PublishDecalMovement(*Input), 0u);
	Input->ApplyDecalKey(0x100, 0x25, 1);
	Input->ApplyDecalKey(0x101, 0x25, 0xC0000001);
	TestEqual(TEXT("a tap from rest still publishes its press"), Access::PublishDecalMovement(*Input), uint32{AC_IN_TURN_LEFT});
	TestEqual(TEXT("and then its release"), Access::PublishDecalMovement(*Input), 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDecalZoomResetTest, "Mattekar.Input.Decal.OriginalViewZoomReset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDecalZoomResetTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Input->SetOriginalViewBindingsActive(true, true);
	Access::SetDecalKeymap(*Input, FAcOriginalViewKeymap{});

	Input->ApplyDecalKey(0x100, 0x6B, 1); // Numpad plus.
	TestTrue(TEXT("The posted press keeps zooming while held"), Access::MeasureHeldZoomStep(*Input) > 1.1);
	Input->ReleaseDecalKeys();
	TestEqual(TEXT("Producer reset releases posted zoom"), Access::MeasureHeldZoomStep(*Input), 1.0);

	const int32 PhysicalFarther = Access::AddBinding(*Input, TEXT("camera.move_away"), EKeys::Add);
	Access::Press(*Input, PhysicalFarther);
	Input->ApplyDecalKey(0x100, 0x6B, 1);
	Input->ReleaseDecalKeys();
	TestTrue(TEXT("Producer reset preserves a physical hold on the same action"),
		Access::MeasureHeldZoomStep(*Input) > 1.1);
	Access::Release(*Input, PhysicalFarther);
	TestEqual(TEXT("Releasing the last binding stops zoom"), Access::MeasureHeldZoomStep(*Input), 1.0);
	return true;
}

#endif
