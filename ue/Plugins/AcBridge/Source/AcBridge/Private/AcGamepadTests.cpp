#include "AcGamepad.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputTestAccess.h"
#include "AcCameraOrbit.h"
#include "AcGamepadTestSwitch.h"
#include "AcInputActionCatalog.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #9506: gamepad play. What the target and use buttons pick is AcClientCoreTests/selection_cycle_test.cpp.

// On in every install and the editor; 0 is the player's way out, and the retail backend has none of it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadOnByDefaultTest, "Mattekar.Input.Gamepad.OnByDefault",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadOnByDefaultTest::RunTest(const FString&)
{
	IConsoleVariable* const Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Gamepad"));
	TestEqual(TEXT("the default"), Variable->GetDefaultValue(), FString(TEXT("1")));
	FScopedGamepadSwitch Switch(true);
	TestTrue(TEXT("on in a native session"), AcGamepad::IsEnabled());
	AcGamepad::SetSessionBackend(false);
	TestFalse(TEXT("off on the retail backend"), AcGamepad::IsEnabled());
	AcGamepad::SetSessionBackend(true);
	Switch.Set(false);
	TestFalse(TEXT("0 turns it off"), AcGamepad::IsEnabled());
	return true;
}

// Off, nothing differs: the player's set goes live as it is, none of the new actions is mapped or listed, and neither
// stick, button nor camera does anything.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadOffTest, "Mattekar.Input.Gamepad.OffChangesNothing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadOffTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	const FScopedGamepadSwitch Switch(false);
	for (const EAcInputPreset Preset : {EAcInputPreset::Modern, EAcInputPreset::Classic})
	{
		for (const bool bHandBound : {false, true})
		{
			FAcInputBindingSet Bindings;
			Bindings.ResetToPreset(Preset);
			if (bHandBound)
			{
				Bindings.FindMutable(TEXT("move.jump"), EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Primary)->Key =
					EKeys::Gamepad_FaceButton_Bottom;
			}
			Bindings.ValidateAndRepair();
			UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
			Input->ApplyCommittedBindings(Bindings);
			TestTrue(TEXT("the player's set is live as it is"),
				Input->GetCommittedBindingsForDiagnostics().Equals(Bindings));
			Access::FollowGamepadSwitch(*Input);
			TestTrue(TEXT("and stays so"), Input->GetCommittedBindingsForDiagnostics().Equals(Bindings));
		}
	}
	int32 GamepadActions = 0;
	for (const FAcInputActionDefinition& Definition : AcInputActionCatalog::Definitions())
	{
		GamepadActions += Definition.bGamepadPlay ? 1 : 0;
		TestTrue(TEXT("a gamepad action has no default of its own"), !Definition.bGamepadPlay || Definition.Defaults.IsEmpty());
		TestEqual(TEXT("only the older actions are mapped"), AcInputActionCatalog::IsMapped(Definition, false),
			Definition.bEnhancedInput && !Definition.bGamepadPlay);
		TestEqual(TEXT("and listed in Settings"), AcInputActionCatalog::IsListedInSettings(Definition),
			Definition.bRebindable && !Definition.bGamepadPlay);
	}
	TestEqual(TEXT("the new actions were checked"), GamepadActions, 15);

	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	Input->SetCharacterHeadingDeg(90.0f);
	Input->SetCameraYawDeg(0.0f);
	const float Pitch = Input->GetCameraPitchDeg();
	uint32 Buttons = AC_IN_RUN;
	TestFalse(TEXT("nothing steers"), Access::TickMoveStick(*Input, Buttons, 0.1f).IsSet());
	Access::TickLookStick(*Input, 0.1f);
	float Yaw = 0.0f;
	TestTrue(TEXT("nothing looks"), !Input->ConsumeCameraOrbitRotation(Yaw) && Input->GetCameraPitchDeg() == Pitch);
	TestEqual(TEXT("the buttons are left alone"), Buttons, uint32(AC_IN_RUN));
	Access::DeviceTracker(*Input).NoteKey(EKeys::Gamepad_FaceButton_Bottom);
	TestTrue(TEXT("a pad the player bound by hand changes no picture"),
		Input->GetLastInputDevice() == EAcInputDevice::MouseKeyboard);
	TestFalse(TEXT("and holds no camera"), Input->HoldsCameraForGamepad());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadDefaultsTest, "Mattekar.Input.Gamepad.DefaultButtons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadDefaultsTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	FScopedGamepadSwitch Switch(true);
	const auto PadKey = [](const FAcInputBindingSet& Bindings, FName ActionId)
	{
		const FAcInputChord* Chord = Bindings.Find(ActionId, EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Primary);
		return Chord ? Chord->Key : FKey();
	};
	FAcInputBindingSet Player;
	Player.ResetToPreset(EAcInputPreset::Modern);
	Player.ValidateAndRepair();
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	Input->ApplyCommittedBindings(Player);
	FAcInputBindingSet Live = Input->GetCommittedBindingsForDiagnostics();
	for (const AcGamepad::FDefaultButton& Button : AcGamepad::DefaultButtons())
	{
		const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(Button.ActionId);
		if (!TestNotNull(Button.ActionId, Definition))
		{
			continue;
		}
		TestTrue(FString::Printf(TEXT("%s has its default"), Button.ActionId), PadKey(Live, Button.ActionId) == Button.Key);
		TestTrue(TEXT("and is mapped"), AcInputActionCatalog::IsMapped(*Definition, false));
	}
	FAcInputBindingSet Repaired = Live;
	Repaired.ValidateAndRepair();
	TestTrue(TEXT("no default clashes with another"), Repaired.Equals(Live));

	// A hand binding wins, for its action and for its button.
	Player.FindMutable(TEXT("move.jump"), EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Primary)->Key =
		EKeys::Gamepad_FaceButton_Bottom;
	Input->ApplyCommittedBindings(Player);
	Live = Input->GetCommittedBindingsForDiagnostics();
	TestTrue(TEXT("jump is where the player put it"), PadKey(Live, TEXT("move.jump")) == EKeys::Gamepad_FaceButton_Bottom);
	TestFalse(TEXT("so use has no button"), PadKey(Live, TEXT("gamepad.use")).IsValid());
	TestTrue(TEXT("and the rest keep theirs"), PadKey(Live, TEXT("camera.recenter")) == EKeys::Gamepad_RightThumbstick);

	// A second button is one more.
	const auto SetSecond = [&](const FKey& Key)
	{
		Player.FindMutable(TEXT("ui.inventory"), EAcInputBindingDevice::Gamepad, EAcInputBindingSlot::Secondary)->Key = Key;
		Input->ApplyCommittedBindings(Player);
		Live = Input->GetCommittedBindingsForDiagnostics();
	};
	SetSecond(EKeys::Gamepad_RightThumbstick);
	TestTrue(TEXT("Inventory keeps its first button"), PadKey(Live, TEXT("ui.inventory")) == EKeys::Gamepad_DPad_Right);
	TestFalse(TEXT("and the second is no longer another's"), PadKey(Live, TEXT("camera.recenter")).IsValid());
	SetSecond(EKeys::Gamepad_DPad_Right);
	TestFalse(TEXT("moved to second, it is not there twice"), PadKey(Live, TEXT("ui.inventory")).IsValid());
	SetSecond(FKey());

	Switch.Set(false);
	Access::FollowGamepadSwitch(*Input);
	TestTrue(TEXT("turned off while playing, the player's own set is back"),
		Input->GetCommittedBindingsForDiagnostics().Equals(Player));
	Switch.Set(true);
	Input->ApplyCommittedBindings(Player);
	Input->SetOriginalViewBindingsActive(true, true);
	Input->SetOriginalViewBindingsActive(false, false);
	Switch.Set(false);
	Input->ApplyCommittedBindings(Player);
	TestTrue(TEXT("nor does Original View keep a default"), Input->GetCommittedBindingsForDiagnostics().Equals(Player));

	// The retail client has its own controls: this slice is the native backend's.
	ON_SCOPE_EXIT { AcGamepad::SetSessionBackend({}); };
	Switch.Set(true);
	AcGamepad::SetSessionBackend(false);
	Input->ApplyCommittedBindings(Player);
	TestTrue(TEXT("nor does the retail backend get any"), Input->GetCommittedBindingsForDiagnostics().Equals(Player));
	TestFalse(TEXT("or map the pad's own actions"),
		AcInputActionCatalog::IsMapped(*AcInputActionCatalog::Find(TEXT("gamepad.look")), false));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadStickTest, "Mattekar.Input.Gamepad.StickMaths",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadStickTest::RunTest(const FString&)
{
	constexpr float DeadZone = FAcGamepadSettings::DefaultStickDeadZone;
	TestTrue(TEXT("drift is nothing"), AcGamepad::ApplyDeadZone({0.15, -0.15}, DeadZone).IsZero());
	TestTrue(TEXT("nor is the edge of the dead zone a jump"),
		AcGamepad::ApplyDeadZone({DeadZone + 0.01, 0.0}, DeadZone).Size() < 0.05);
	const FVector2D Shallow = AcGamepad::ApplyDeadZone({0.9, 0.1}, DeadZone);
	TestEqual(TEXT("a small sideways push keeps its direction"), Shallow.Y / Shallow.X, 0.1 / 0.9, 0.001);
	TestEqual(TEXT("a worn stick still reaches the end"), AcGamepad::ApplyDeadZone({0.0, 0.96}, DeadZone).Y, 1.0, 0.001);
	TestEqual(TEXT("a corner is no further than the end"), AcGamepad::ApplyDeadZone({1.0, 1.0}, DeadZone).Size(), 1.0, 0.001);

	FAcGamepadSettings Settings;
	const double Full = AcGamepad::LookRate({1.0, 0.0}, Settings).X;
	TestTrue(TEXT("half a push turns at well under half the rate"),
		AcGamepad::LookRate({0.5, 0.0}, Settings).X < Full * 0.4);
	const FVector2D Up = AcGamepad::LookRate({0.0, 1.0}, Settings);
	Settings.bInvertVerticalLook = true;
	TestTrue(TEXT("invert turns up over"), AcGamepad::LookRate({0.0, 1.0}, Settings).Equals(-Up));
	Settings.LookSensitivity = 2.0f;
	TestEqual(TEXT("sensitivity scales it"), AcGamepad::LookRate({1.0, 0.0}, Settings).X, Full * 2.0, 0.01);
	Settings.StickDeadZone = 0.0f;
	Settings.LookSensitivity = NAN;
	TestTrue(TEXT("a hand-edited setting is repaired"),
		Settings.Validated().Equals({1.0f, true, FAcGamepadSettings::MinStickDeadZone}));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadDeviceTest, "Mattekar.Input.Gamepad.LastDevice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadDeviceTest::RunTest(const FString&)
{
	FAcInputDeviceTracker Tracker;
	const auto IsPad = [&Tracker]() { return Tracker.Get() == EAcInputDevice::Gamepad; };
	constexpr float DeadZone = FAcGamepadSettings::DefaultStickDeadZone;
	Tracker.NoteAnalog(EKeys::Gamepad_LeftX, 0.2f, DeadZone);
	Tracker.NoteAnalog(EKeys::Gamepad_RightY, 0.2f, DeadZone);
	Tracker.NoteKey(EKeys::Gamepad_LeftStick_Right);
	TestFalse(TEXT("a drifting stick is not the player"), IsPad());
	Tracker.NoteAnalog(EKeys::Gamepad_LeftX, -0.25f, DeadZone);
	Tracker.NoteAnalog(EKeys::Gamepad_LeftY, 0.25f, DeadZone);
	TestTrue(TEXT("a light push that walks is, on a diagonal too"), IsPad());
	Tracker.NoteMouseMove(FVector2D(3.0, 0.0), 1.0);
	Tracker.NoteMouseMove(FVector2D(3.0, 0.0), 5.0);
	Tracker.NoteMouseMove(FVector2D::ZeroVector, 5.1);
	TestTrue(TEXT("a nudged desk is not the mouse"), IsPad());
	Tracker.NoteMouseMove(FVector2D(8.0, 0.0), 9.0);
	Tracker.NoteMouseMove(FVector2D(8.0, 0.0), 9.02);
	TestFalse(TEXT("a moved mouse is"), IsPad());
	Tracker.NoteKey(EKeys::Gamepad_FaceButton_Bottom);
	TestTrue(TEXT("a pad button"), IsPad());
	Tracker.NoteKey(EKeys::W);
	TestFalse(TEXT("a key"), IsPad());

	// A stick stuck past its dead zone, reported every frame: the mouse and the keyboard keep what they took.
	Tracker.Reset();
	const auto Lean = [&Tracker](float Push)
	{
		Tracker.NoteAnalog(EKeys::Gamepad_LeftX, 0.2f, DeadZone);
		Tracker.NoteAnalog(EKeys::Gamepad_LeftY, Push, DeadZone);
	};
	Lean(0.45f);
	Lean(0.47f);
	TestFalse(TEXT("a stick already stuck as the game starts is not the player"), IsPad());
	Lean(0.7f);
	TestTrue(TEXT("until it moves"), IsPad());
	double Now = 20.0;
	for (int32 Frame = 0; Frame < 10; ++Frame, Now += 0.016)
	{
		Lean(0.7f + (Frame % 2) * 0.02f);
		Tracker.NoteMouseMove(FVector2D(3.0, 0.0), Now);
	}
	TestFalse(TEXT("a stuck stick lets the mouse have it back"), IsPad());
	Tracker.NoteKey(EKeys::W);
	Lean(0.7f);
	TestFalse(TEXT("and the keyboard"), IsPad());
	Lean(0.9f);
	TestTrue(TEXT("the same stick, moved, is the player"), IsPad());
	Tracker.NoteKey(EKeys::W);
	Lean(0.0f);
	Lean(0.9f);
	TestTrue(TEXT("and so is one let go and pushed as far again"), IsPad());

	// XInput does not report an axis that stays at exactly 0.
	Tracker.Reset();
	for (const float Push : {0.1f, 0.35f, 0.0f})
	{
		Tracker.NoteAnalog(EKeys::Gamepad_LeftX, Push, DeadZone);
	}
	TestTrue(TEXT("a push along one axis, the other never reported"), IsPad());
	Tracker.NoteKey(EKeys::W);
	Tracker.NoteAnalog(EKeys::Gamepad_LeftX, 0.35f, DeadZone);
	TestTrue(TEXT("and the same push again"), IsPad());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadPlayTest, "Mattekar.Input.Gamepad.Play",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadPlayTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	FScopedGamepadSwitch Switch(true);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	Input->SetCharacterHeadingDeg(0.0f);
	// AC heading 90 (east) is UE yaw 0.
	Input->SetCameraYawDeg(0.0f);
	const int32 Move = Access::AddStickBinding(*Input, TEXT("gamepad.move"), EKeys::Gamepad_Left2D);
	const int32 Look = Access::AddStickBinding(*Input, TEXT("gamepad.look"), EKeys::Gamepad_Right2D);
	const int32 Jump = Access::AddBinding(*Input, TEXT("move.jump"), EKeys::Gamepad_FaceButton_Top);

	Access::PushStick(*Input, Move, FVector2D(0.0, 1.0));
	uint32 Buttons = 0;
	const TOptional<float> Heading = Access::TickMoveStick(*Input, Buttons, 1.0f);
	TestTrue(TEXT("a push away from the camera runs where it looks"), Heading && FMath::IsNearlyEqual(*Heading, 90.0f, 0.1f));
	TestEqual(TEXT("forward, at a run"), Buttons, uint32(AC_IN_FORWARD | AC_IN_RUN));
	TestTrue(TEXT("and the camera holds"), Input->HoldsCameraForGamepad());
	Buttons = AC_IN_RUN;
	Access::TickMoveStick(*Input, Buttons, 0.1f);
	TestEqual(TEXT("with the gait modifier held it walks"), Buttons, uint32(AC_IN_FORWARD));
	Buttons = AC_IN_STRAFE_LEFT;
	TestFalse(TEXT("a held key wins over the stick"), Access::TickMoveStick(*Input, Buttons, 0.1f).IsSet());
	TestEqual(TEXT("unchanged"), Buttons, uint32(AC_IN_STRAFE_LEFT));

	const float Pitch = Input->GetCameraPitchDeg();
	Access::PushStick(*Input, Look, FVector2D(0.7, 0.7));
	Access::TickLookStick(*Input, 0.1f);
	float Yaw = 0.0f;
	TestTrue(TEXT("the right stick turns the camera right and up"),
		Input->ConsumeCameraOrbitRotation(Yaw) && Yaw > 0.0f && Input->GetCameraPitchDeg() > Pitch);
	const auto TiltsBy = [Input, Look](double OnPad)
	{
		const float Before = Input->GetCameraPitchDeg();
		Access::NextStickFrame(*Input);
		Access::PushStick(*Input, Look, FVector2D(0.0, OnPad));
		Access::TickLookStick(*Input, 0.1f);
		return Input->GetCameraPitchDeg() - Before;
	};
	TestTrue(TEXT("down looks down"), TiltsBy(-1.0) < 0.0f);
	Input->SetLookSettings(1.0f, 1.0f, true);
	TestTrue(TEXT("the mouse's own invert leaves the stick alone"), TiltsBy(1.0) > 0.0f);
	Input->SetLookSettings(1.0f, 1.0f, false);
	FAcGamepadSettings Inverted;
	Inverted.bInvertVerticalLook = true;
	Input->SetGamepadSettings(Inverted);
	TestTrue(TEXT("inverted, up looks down"), TiltsBy(1.0) < 0.0f);
	TestTrue(TEXT("and down looks up"), TiltsBy(-1.0) > 0.0f);
	Input->SetGamepadSettings({});
	const int32 MoveRight = Access::AddStickBinding(*Input, TEXT("gamepad.move"), EKeys::Gamepad_Right2D);
	Access::PushStick(*Input, MoveRight, FVector2D(0.0, 1.0));
	Buttons = 0;
	const TOptional<float> RightHeading = Access::TickMoveStick(*Input, Buttons, 1.0f);
	TestTrue(TEXT("the right stick, set to move, runs where the camera looks too"),
		RightHeading && FMath::IsNearlyEqual(*RightHeading, 90.0f, 0.1f));

	Access::Press(*Input, Jump);
	TestEqual(TEXT("jump charges while held"), Access::HeldButtons(*Input), uint32(AC_IN_JUMP));
	Access::Release(*Input, Jump);
	TestEqual(TEXT("and goes on release"), Access::HeldButtons(*Input), 0u);

	const auto Inspects = [Input](const FKey& Key)
	{
		const int32 Inspect = Access::AddBinding(*Input, TEXT("selected.examine"), Key);
		Access::Press(*Input, Inspect);
		Access::Release(*Input, Inspect);
		return Input->ConsumeGamepadInspect();
	};
	TestTrue(TEXT("a pad's Inspect opens the target's details"), Inspects(EKeys::Gamepad_FaceButton_Left));
	TestFalse(TEXT("once"), Input->ConsumeGamepadInspect());
	TestFalse(TEXT("a key's only asks for them"), Inspects(EKeys::E));

	// X attacks, and D-pad up and down choose the height while it is held.
	Input->SetCombatMode(EAcInputCombatModes::Melee);
	const int32 Attack = Access::AddBinding(*Input, TEXT("combat.attack_medium"), EKeys::Gamepad_FaceButton_Left);
	const FKey Up = EKeys::Gamepad_DPad_Up;
	const FKey Down = EKeys::Gamepad_DPad_Down;
	TestFalse(TEXT("with no attack held the D-pad keeps its own actions"), Access::PressForAttackHeight(*Input, Up));
	Access::Press(*Input, Attack);
	TestEqual(TEXT("a fight starts at medium"), Access::AttackHeight(*Input), uint32(AC_ATK_HEIGHT_MEDIUM));
	TestTrue(TEXT("up is the held attack's"), Access::PressForAttackHeight(*Input, Up));
	TestEqual(TEXT("which goes high"), Access::AttackHeight(*Input), uint32(AC_ATK_HEIGHT_HIGH));
	TestTrue(TEXT("up again too"), Access::PressForAttackHeight(*Input, Up));
	TestEqual(TEXT("and high is the end"), Access::AttackHeight(*Input), uint32(AC_ATK_HEIGHT_HIGH));
	Access::Release(*Input, Attack);
	TestFalse(TEXT("let go, down is not the attack's"), Access::PressForAttackHeight(*Input, Down));
	Access::Press(*Input, Attack);
	TestEqual(TEXT("the next attack is high as well"), Access::AttackHeight(*Input), uint32(AC_ATK_HEIGHT_HIGH));
	Switch.Set(false);
	TestFalse(TEXT("with the switch off down is its own"), Access::PressForAttackHeight(*Input, Down));
	Access::Release(*Input, Attack);
	Access::Press(*Input, Attack);
	TestEqual(TEXT("and Attack Medium is medium"), Access::AttackHeight(*Input), uint32(AC_ATK_HEIGHT_MEDIUM));
	Access::Release(*Input, Attack);
	Switch.Set(true);
	Input->SetCombatMode(EAcInputCombatModes::Peace);
	Input->SetCombatMode(EAcInputCombatModes::Melee);
	TestEqual(TEXT("a new fight starts at medium again"), Access::AttackHeight(*Input), uint32(AC_ATK_HEIGHT_MEDIUM));
	Access::Press(*Input, Attack);
	TestEqual(TEXT("and attacks there"), Access::AttackHeight(*Input), uint32(AC_ATK_HEIGHT_MEDIUM));
	Access::PressForAttackHeight(*Input, Up);
	Access::Release(*Input, Attack);
	Input->SetCombatMode(EAcInputCombatModes::Peace);
	TestEqual(TEXT("a fight that ended high"), Access::AttackHeight(*Input), uint32(AC_ATK_HEIGHT_HIGH));
	Input->SetCombatMode(EAcInputCombatModes::Melee);
	TestEqual(TEXT("is followed by one at medium"), Access::AttackHeight(*Input), uint32(AC_ATK_HEIGHT_MEDIUM));
	Access::Press(*Input, Attack);
	Access::PressForAttackHeight(*Input, Up);
	Access::Release(*Input, Attack);
	Input->SetCombatMode(EAcInputCombatModes::Peace);
	Input->SetCombatAttackHeld(AC_ATK_HEIGHT_HIGH, true);
	Input->SetCombatMode(EAcInputCombatModes::Melee);
	TestEqual(TEXT("an attack the bar holds keeps its height"), Access::AttackHeight(*Input), uint32(AC_ATK_HEIGHT_HIGH));
	Input->SetCombatAttackHeld(AC_ATK_HEIGHT_HIGH, false);
	Access::Press(*Input, Attack);
	TestEqual(TEXT("and the pad's next is medium"), Access::AttackHeight(*Input), uint32(AC_ATK_HEIGHT_MEDIUM));
	Access::Release(*Input, Attack);
	Input->SetCombatMode(EAcInputCombatModes::Peace);

	// D-pad left and right step the power meanwhile, by a sixth.
	Input->SetCombatMode(EAcInputCombatModes::Missile);
	const FKey Left = EKeys::Gamepad_DPad_Left;
	const FKey Right = EKeys::Gamepad_DPad_Right;
	const auto Tap = [Input](const FKey& Key)
	{
		const bool bTaken = Access::PressForAttackPower(*Input, Key);
		// The bar still shows the old value.
		Input->StepGamepadAttackPower(0.5f, 0.016f);
		Access::ReleaseForAttackPower(*Input, Key);
		return bTaken;
	};
	bool bAccepts = true;
	Access::SetCombat(*Input, [&bAccepts](const FAcNativeCombatInput&) { return bAccepts; });
	TestFalse(TEXT("with no attack held left keeps its own action"), Tap(Left));
	Access::Press(*Input, Attack);
	Input->StepGamepadAttackPower(0.5f, 0.016f);
	TestEqual(TEXT("the power is the slider's"), Input->GetGamepadAttackPower(), 0.5f);
	Input->RequestAttackPower(0.25f);
	Tap(Right);
	TestEqual(TEXT("the first step goes on from a slider just moved another way"), Input->GetGamepadAttackPower(), 0.25f + 1.0f / 6.0f, 0.001f);
	bAccepts = false;
	Input->RequestAttackPower(0.75f);
	Tap(Right);
	TestEqual(TEXT("what the game refused changes nothing"), Input->GetGamepadAttackPower(), 0.25f + 1.0f / 6.0f, 0.001f);
	bAccepts = true;
	Input->RequestAttackPower(0.5f);
	TestTrue(TEXT("right is the held attack's"), Tap(Right));
	TestEqual(TEXT("a sixth more"), Input->GetGamepadAttackPower(), 4.0f / 6.0f, 0.001f);
	Input->RequestAttackPower(0.25f);
	Tap(Right);
	TestEqual(TEXT("from where a key or the mouse put the slider meanwhile"), Input->GetGamepadAttackPower(), 0.25f + 1.0f / 6.0f, 0.001f);
	for (int32 Press = 0; Press < 4; ++Press)
	{
		Tap(Right);
	}
	TestTrue(TEXT("still the attack's at the end"), Tap(Right));
	TestEqual(TEXT("which is full power"), Input->GetGamepadAttackPower(), 1.0f, 0.001f);
	TestTrue(TEXT("left goes back"), Access::PressForAttackPower(*Input, Left));
	for (int32 Frame = 0; Frame < 300; ++Frame)
	{
		Input->StepGamepadAttackPower(0.5f, 0.016f);
	}
	TestEqual(TEXT("held, down to nothing"), Input->GetGamepadAttackPower(), 0.0f, 0.001f);
	Access::Release(*Input, Attack);
	TestTrue(TEXT("with the attack let go first the held button still does nothing else"),
		Access::PressForAttackPower(*Input, Left, true));
	Input->StepGamepadAttackPower(0.5f, 1.0f);
	TestEqual(TEXT("and steps no more"), Input->GetGamepadAttackPower(), 0.5f);
	Access::ReleaseForAttackPower(*Input, Left);
	Access::Press(*Input, Attack);
	Switch.Set(false);
	TestFalse(TEXT("with the switch off left is its own"), Tap(Left));
	TestEqual(TEXT("and the power stays"), Input->GetGamepadAttackPower(), 0.5f);
	Access::Release(*Input, Attack);
	Switch.Set(true);
	const int32 KeyAttack = Access::AddBinding(*Input, TEXT("combat.attack_medium"), EKeys::Delete);
	Access::Press(*Input, KeyAttack);
	TestFalse(TEXT("nor is it an attack's that a key holds"), Tap(Left));
	TestEqual(TEXT("whose power stays as well"), Input->GetGamepadAttackPower(), 0.5f);
	Access::Release(*Input, KeyAttack);
	Access::SetCombat(*Input, {});
	Input->SetCombatMode(EAcInputCombatModes::Peace);

	// Out of the world, as at the character list or when UI takes focus: held gamepad gameplay bindings and movement
	// release immediately while keyboard bindings stay untouched.
	const int32 SpaceJump = Access::AddBinding(*Input, TEXT("move.jump"), EKeys::SpaceBar);
	Access::PushStick(*Input, Move, FVector2D(0.0, 1.0));
	Buttons = 0;
	Access::TickMoveStick(*Input, Buttons, 0.1f);
	TestTrue(TEXT("stick movement active before focus leaves world"), Access::IsGamepadMoving(*Input));
	Access::Press(*Input, Jump);
	Access::Press(*Input, SpaceJump);
	TestTrue(TEXT("both bindings held in world"),
		Access::IsBindingActive(*Input, Jump) && Access::IsBindingActive(*Input, SpaceJump));
	Access::SetInWorld(*Input, false);
	Access::ReleaseGamepadBindingsHeldByUi(*Input);
	TestFalse(TEXT("gamepad gameplay binding releases when UI takes focus"), Access::IsBindingActive(*Input, Jump));
	TestTrue(TEXT("keyboard binding stays held"), Access::IsBindingActive(*Input, SpaceJump));
	TestFalse(TEXT("gamepad movement resets when leaving world"), Access::IsGamepadMoving(*Input));
	Access::Release(*Input, SpaceJump);
	TestEqual(TEXT("jump bit clears once keyboard binding also releases"), Access::HeldButtons(*Input), 0u);
	Access::SetInWorld(*Input, true);
	Access::Press(*Input, Jump);
	TestEqual(TEXT("gamepad jump held alone"), Access::HeldButtons(*Input), uint32(AC_IN_JUMP));
	Access::SetInWorld(*Input, false);
	Access::ReleaseGamepadBindingsHeldByUi(*Input);
	TestEqual(TEXT("and clears cleanly when focus moves to UI"), Access::HeldButtons(*Input), 0u);

	Access::ReleasePhysical(*Input);
	Access::SetInWorld(*Input, false);
	Access::PushStick(*Input, Move, FVector2D(0.0, 1.0));
	Access::PushStick(*Input, Look, FVector2D(1.0, 0.0));
	Access::Press(*Input, Jump);
	Buttons = 0;
	TestFalse(TEXT("the stick does not walk"), Access::TickMoveStick(*Input, Buttons, 0.1f).IsSet());
	Access::TickLookStick(*Input, 0.1f);
	TestFalse(TEXT("or look"), Input->ConsumeCameraOrbitRotation(Yaw));
	TestEqual(TEXT("and no button acts"), Access::HeldButtons(*Input), 0u);
	const int32 Zoom = Access::AddBinding(*Input, TEXT("camera.zoom"), EKeys::Gamepad_RightTriggerAxis);
	const float ArmLength = Input->GetCameraArmLengthCm();
	Access::PushTrigger(*Input, Zoom, 1.0f);
	TestEqual(TEXT("nor does a trigger bound to the zoom"), Input->GetCameraArmLengthCm(), ArmLength);
	Access::SetInWorld(*Input, true);
	Access::PushTrigger(*Input, Zoom, 1.0f);
	TestTrue(TEXT("which zooms in the world"), Input->GetCameraArmLengthCm() < ArmLength);

	// The stick turns the character under a camera that stays put, and a rest does not call it back.
	FAcCameraOrbitYaw Orbit;
	const float Start = Orbit.Update(0.0f, 0.0f, true, true, false, false, 0.0, 0.016f);
	for (int32 Frame = 1; Frame < 300; ++Frame)
	{
		Orbit.Update(120.0f, 0.0f, true, true, false, Frame < 200, Frame * 0.016, 0.016f);
	}
	TestEqual(TEXT("the camera keeps its yaw"), Orbit.Update(120.0f, 0.0f, true, true, false, false, 5.0, 0.016f), Start);
	Orbit.Recenter();
	TestEqual(TEXT("until it is recentered"), Orbit.Update(120.0f, 0.0f, false, true, false, false, 5.1, 0.016f), 120.0f);
	return true;
}

#endif
