#include "AcBridgeInput.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputPreprocessor.h"
#include "AcBridgeInputTestAccess.h"
#include "AcOriginalViewCamera.h"
#include "AcOriginalViewKeymap.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformProcess.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #3698: retail's keyboard camera. A held key turns the camera around the character (a camera-only orbit), tilts
// it or moves it in, at a steady rate and within the mouse's limits, and stops when let go; the default view puts
// tilt, distance and shoulder back and recenters the orbit; look down tilts as far down as the camera goes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputCameraKeysTest,
	"Mattekar.Input.CameraKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputCameraKeysTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	const int32 Up = FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("camera.rotate_up"), EKeys::NumPadEight);
	const int32 Right = FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("camera.rotate_right"), EKeys::NumPadSix);
	const int32 Away = FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("camera.move_away"), EKeys::Add);
	const int32 Default = FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("camera.view_default"), EKeys::NumPadZero);
	const int32 Down = FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("camera.look_down"), EKeys::NumPadFive);
	const int32 FirstPerson = FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("camera.first_person"), EKeys::Decimal);
	const float StartPitch = Input->GetCameraPitchDeg();
	const float StartArm = Input->GetCameraArmLengthCm();

	FAcBridgeInputTestAccess::Press(*Input, Up);
	FAcBridgeInputTestAccess::TickHeldCameraKeys(*Input, 0.1f);
	TestTrue(TEXT("Num 8 raises the camera and aims it down toward the player"), Input->GetCameraPitchDeg() < StartPitch);
	FAcBridgeInputTestAccess::TickHeldCameraKeys(*Input, 10.0f);
	const float Steepest = Input->GetCameraPitchDeg();
	FAcBridgeInputTestAccess::TickHeldCameraKeys(*Input, 1.0f);
	TestEqual(TEXT("as far as the mouse can"), Input->GetCameraPitchDeg(), Steepest);
	FAcBridgeInputTestAccess::Release(*Input, Up);
	FAcBridgeInputTestAccess::TickHeldCameraKeys(*Input, 1.0f);
	TestEqual(TEXT("and stops when let go"), Input->GetCameraPitchDeg(), Steepest);

	FAcBridgeInputTestAccess::Press(*Input, Right);
	FAcBridgeInputTestAccess::TickHeldCameraKeys(*Input, 0.5f);
	FAcBridgeInputTestAccess::Release(*Input, Right);
	float OrbitYaw = 0.0f;
	TestTrue(TEXT("Num 6 orbits right and aims left"), Input->ConsumeCameraOrbitRotation(OrbitYaw) && OrbitYaw < 0.0f);
	FAcBridgeInputTestAccess::Press(*Input, FirstPerson);
	FAcBridgeInputTestAccess::Release(*Input, FirstPerson);
	FAcBridgeInputTestAccess::Press(*Input, Right);
	FAcBridgeInputTestAccess::TickHeldCameraKeys(*Input, 0.5f);
	FAcBridgeInputTestAccess::Release(*Input, Right);
	TestTrue(TEXT("in first person Num 6 aims right"), Input->ConsumeCameraOrbitRotation(OrbitYaw) && OrbitYaw > 0.0f);
	FAcBridgeInputTestAccess::Press(*Input, FirstPerson);
	FAcBridgeInputTestAccess::Release(*Input, FirstPerson);

	FAcBridgeInputTestAccess::Press(*Input, Away);
	FAcBridgeInputTestAccess::TickHeldCameraKeys(*Input, 0.5f);
	FAcBridgeInputTestAccess::Release(*Input, Away);
	TestTrue(TEXT("moving away lengthens the arm"), Input->GetCameraArmLengthCm() > StartArm);

	FAcBridgeInputTestAccess::Press(*Input, Default);
	FAcBridgeInputTestAccess::Release(*Input, Default);
	TestEqual(TEXT("the default view's tilt"), Input->GetCameraPitchDeg(), StartPitch);
	TestEqual(TEXT("and distance"), Input->GetCameraArmLengthCm(), StartArm);
	TestTrue(TEXT("and the orbit recenters, once"), Input->ConsumeCameraRecenter() && !Input->ConsumeCameraRecenter());

	FAcBridgeInputTestAccess::Press(*Input, Down);
	FAcBridgeInputTestAccess::Release(*Input, Down);
	TestTrue(TEXT("look down tilts below the default"), Input->GetCameraPitchDeg() < StartPitch);
	return true;
}

// #7159: the Remastered mouse-look pitch sign. Mouse2D Y is positive up; the invert reverses it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputRemasteredLookPitchSignTest,
	"Mattekar.Input.RemasteredLookPitchSign",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputRemasteredLookPitchSignTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	Access::SetMouseLookActive(*Input, true);
	const auto PitchAfterMouseUp = [Input](bool bInvert)
	{
		Input->SetLookSettings(1.0f, 1.0f, bInvert);
		const float Start = Input->GetCameraPitchDeg();
		Access::MoveMouseLook(*Input, FVector2D(0.0, 0.2));
		return Input->GetCameraPitchDeg() - Start;
	};
	TestTrue(TEXT("mouse up tilts the camera up"), PitchAfterMouseUp(false) > 0.0f);
	TestTrue(TEXT("inverted, mouse up tilts it down"), PitchAfterMouseUp(true) < 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewCameraMouseLookRepeatTest,
	"Mattekar.Input.OriginalViewCameraMouseLookRepeat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewCameraMouseLookRepeatTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	Input->SetOriginalViewBindingsActive(true, true);
	const int32 Rotate = Access::AddBinding(*Input, TEXT("camera.rotate_right"), EKeys::NumPadSix);
	const int32 Zoom = Access::AddBinding(*Input, TEXT("camera.move_away"), EKeys::Add);
	const int32 Elevate = Access::AddBinding(*Input, TEXT("camera.rotate_up"), EKeys::NumPadEight);
	const double PreviousDeltaTime = FApp::GetDeltaTime();
	constexpr float FrameSeconds = 1.0f / 60.0f;
	FApp::SetDeltaTime(FrameSeconds);
	ON_SCOPE_EXIT { FApp::SetDeltaTime(PreviousDeltaTime); };
	Access::SetMouseLookActive(*Input, true);
	Access::Press(*Input, Rotate);
	const FVector Rotated = Input->GetOriginalViewCamera().GetOffset();
	Access::Press(*Input, Zoom);
	const FVector Zoomed = Input->GetOriginalViewCamera().GetOffset();
	Access::Press(*Input, Elevate);
	const FVector Pressed = Input->GetOriginalViewCamera().GetOffset();
	TestTrue(TEXT("Presses still rotate, zoom and elevate during mouse-look"),
		Rotated.Y > 0.0 && Zoomed.Size() > Rotated.Size() && Pressed.Z > Zoomed.Z);

	// Advance past the minimum repeat interval without moving the desktop cursor.
	FPlatformProcess::SleepNoStats(0.005f);
	Access::TickHeldCameraKeys(*Input, FrameSeconds);
	TestEqual(TEXT("Mouse-look pauses every held camera update"), Input->GetOriginalViewCamera().GetOffset(), Pressed);

	Access::Release(*Input, Rotate);
	Access::SetMouseLookActive(*Input, false);
	Access::TickHeldCameraKeys(*Input, FrameSeconds);
	const FVector Resumed = Input->GetOriginalViewCamera().GetOffset();
	TestTrue(TEXT("Keys still held resume after mouse-look"),
		Resumed.Size() > Pressed.Size() && Resumed.Z > Pressed.Z);
	TestTrue(TEXT("A rotation released during mouse-look stays released"),
		FMath::IsNearlyEqual(FMath::Atan2(Resumed.Y, Resumed.X), FMath::Atan2(Pressed.Y, Pressed.X), 0.0001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewCameraKeyCurveTest,
	"Mattekar.Input.OriginalViewCameraKeyCurve", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewCameraKeyCurveTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	// Captured in Rithwic. The initial edge uses the measured previous-frame rate.
	constexpr double FrameSeconds = 1.0 / 15.070024490356445;
	constexpr float Speed = 50.0f;
	constexpr double RotatePress = 310462661.28973764181;
	constexpr double RaisePress = 310462664.14348840714;
	FAcOriginalViewCameraControls Camera;
	const auto CheckOffset = [this, &Camera](const TCHAR* Description, const FVector& Expected)
	{
		TestTrue(Description, Camera.GetOffset().Equals(Expected, 0.001));
	};
	Camera.PressRotation(EAcCameraRotation::Right, RotatePress, FrameSeconds, Speed, 1);
	CheckOffset(TEXT("Right press moves the target immediately"), FVector(-246.0153103, 122.8880286, 82.5000048));
	Camera.UpdateRotation(RotatePress + 0.004497289658, FrameSeconds, Speed, 1);
	CheckOffset(TEXT("First held rotation uses the sampled clock"), FVector(-242.0363903, 130.5503368, 82.5000048));
	Camera.ReleaseRotation();
	const FVector Released = Camera.GetOffset();
	Camera.UpdateRotation(RotatePress + 0.5, FrameSeconds, Speed, 2);
	CheckOffset(TEXT("Rotation release stops the target"), Released);

	Camera.SetDefaultView();
	Camera.SetElevation(EAcCameraElevation::Raise, RaisePress, FrameSeconds, Speed, true);
	CheckOffset(TEXT("Raise press uses the steering quarter rate"), FVector(-263.6244059, -0.0000230, 113.7252092));
	Camera.UpdateElevation(RaisePress + 0.004130423069, FrameSeconds, Speed, true);
	CheckOffset(TEXT("The first held elevation has its own clock"), FVector(-262.7977133, -0.0000230, 115.6226873));
	Camera.ReleaseElevation(EAcCameraElevation::Raise);

	Camera.SetDefaultView();
	Camera.ToggleLookDown();
	Camera.SetElevation(EAcCameraElevation::Raise, RaisePress, FrameSeconds, Speed, true);
	CheckOffset(TEXT("Raise adjusts temporary distance by one step"), FVector(-220.0000048, 0.0, 75.0));
	Camera.PressRotation(EAcCameraRotation::Right, RaisePress + 0.1, FrameSeconds, Speed, 3);
	TestTrue(TEXT("Rotating exits look-down"), Camera.GetView() == EAcCameraView::Follow);
	CheckOffset(TEXT("Rotation starts from the saved follow offset"), FVector(-246.0153103, 122.8880286, 82.5000048));
	Camera.CancelCameraKeys();

	Camera.SetInHeadView();
	Camera.SetElevation(EAcCameraElevation::Raise, RaisePress, FrameSeconds, Speed, true);
	TestTrue(TEXT("Raise changes in-head aim by the stock direction step"),
		FMath::IsNearlyEqual(Camera.GetAimPitch(), -11.309932f, 0.001f));
	TestTrue(TEXT("In-head rotation requests the player's heading step"),
		Camera.PressRotation(EAcCameraRotation::Right, RaisePress, FrameSeconds, Speed, 4));
	CheckOffset(TEXT("The in-head eye offset stays fixed"), FVector(18.0000007, 0.0, 0.0));

	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	Input->SetOriginalViewBindingsActive(true, true);
	const FVector DefaultOffset = Input->GetOriginalViewCamera().GetOffset();
	const int32 Right = Access::AddBinding(*Input, TEXT("camera.rotate_right"), EKeys::NumPadSix);
	const int32 Reset = Access::AddBinding(*Input, TEXT("camera.view_default"), EKeys::NumPadZero);
	const double PreviousDeltaTime = FApp::GetDeltaTime();
	FApp::SetDeltaTime(FrameSeconds);
	Access::Press(*Input, Right);
	FApp::SetDeltaTime(PreviousDeltaTime);
	TestTrue(TEXT("Normal input dispatches the press"), Input->GetOriginalViewCamera().GetOffset().Y > 0.0);
	Access::Release(*Input, Right);
	Access::Press(*Input, Reset);
	Access::Release(*Input, Reset);
	Access::TickHeldCameraKeys(*Input, 0.5f);
	TestEqual(TEXT("The released binding leaves the recentered target fixed"),
		Input->GetOriginalViewCamera().GetOffset(), DefaultOffset);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewWheelBindingTest,
	"Mattekar.Input.OriginalViewWheelBinding", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewWheelBindingTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	const int32 WheelAxis = Access::AddZoomBinding(*Input);
	Access::Trigger(*Input, WheelAxis, -1.0f);
	const float RemasteredArm = Input->GetCameraArmLengthCm();
	TestEqual(TEXT("Remastered keeps the 80 cm arm step"), RemasteredArm, UAcBridgeInput::DefaultArmLengthCm + 80.0f);

	Input->SetOriginalViewBindingsActive(true, true);
	const TSharedRef<FAcOriginalViewKeymap> Keymap = MakeShared<FAcOriginalViewKeymap>();
	Access::SetOriginalViewKeymap(*Input, Keymap);
	const FAcOriginalViewCameraControls& Camera = Input->GetOriginalViewCamera();
	const FVector Default = Camera.GetOffset();
	TestTrue(TEXT("The stock wheel event is handled by Original View"), Input->HandleOriginalViewWheel(EKeys::MouseScrollDown));
	TestEqual(TEXT("The retail factory keymap leaves the wheel unbound"), Camera.GetOffset(), Default);

	const double PreviousDeltaTime = FApp::GetDeltaTime();
	FApp::SetDeltaTime(1.0 / 60.0);
	Keymap->ApplyMouseTurningPreset();
	Input->HandleOriginalViewWheel(EKeys::MouseScrollDown);
	FApp::SetDeltaTime(PreviousDeltaTime);
	const FVector Farther = Camera.GetOffset();
	TestTrue(TEXT("A bound wheel message applies one whole-offset step"), Farther.Equals(Default * (1.0 + 8.0 / 60.0), 0.001));
	Access::Trigger(*Input, WheelAxis, -1.0f);
	Access::TickHeldCameraKeys(*Input, 0.05f);
	TestEqual(TEXT("The paired axis event cannot repeat or hold the wheel message"), Camera.GetOffset(), Farther);

	Input->SetOriginalViewBindingsActive(false, false);
	TestEqual(TEXT("Switching back restores the Remastered distance"), Input->GetCameraArmLengthCm(), RemasteredArm);
	Input->SetOriginalViewBindingsActive(true, true);
	TestEqual(TEXT("Original View retains its own zoom"), Camera.GetOffset(), Farther);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewInHeadZoomTest, "Mattekar.Input.OriginalViewInHeadZoom",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewInHeadZoomTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	Input->SetOriginalViewBindingsActive(true, true);
	const int32 Toward = Access::AddBinding(*Input, TEXT("camera.move_toward"), EKeys::Subtract);
	const int32 Away = Access::AddBinding(*Input, TEXT("camera.move_away"), EKeys::Add);
	const FAcOriginalViewCameraControls& Camera = Input->GetOriginalViewCamera();

	Input->RestoreCameraPose(EAcCameraView::FirstPerson, 26.565f, UAcBridgeInput::DefaultArmLengthCm, 0);
	const FVector Eye = Camera.GetOffset();
	const double PreviousDeltaTime = FApp::GetDeltaTime();
	FApp::SetDeltaTime(1.0 / 60.0);
	Access::Press(*Input, Toward);
	Access::Release(*Input, Toward);
	TestEqual(TEXT("Inward zoom keeps the tilted in-head pose"), Camera.GetOffset(), Eye);
	Access::Press(*Input, Away);
	Access::Release(*Input, Away);
	FApp::SetDeltaTime(PreviousDeltaTime);
	TestTrue(TEXT("A press and release without a tick leaves in-head"), Camera.GetOffset().Equals(FVector(-60.0, 0.0, 50.0), 0.001));
	TestTrue(TEXT("First outward step retains the in-head aim"), FMath::IsNearlyEqual(Camera.GetAimPitch(), 26.565f, 0.001f));
	const FVector Close = Camera.GetOffset();
	Access::TickHeldCameraKeys(*Input, 0.05f);
	TestEqual(TEXT("The release ends the adjustment"), Camera.GetOffset(), Close);
	return true;
}

#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewMouseButtonsTest,
	"Mattekar.Input.OriginalViewMouseButtons", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewMouseButtonsTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	FAcInputBindingSet Classic;
	Classic.ResetToPreset(EAcInputPreset::Classic);
	Input->ApplyCommittedBindings(Classic);
	Input->SetOriginalViewBindingsActive(true, true);
	TestFalse(TEXT("stock right button does not look with steering off"),
		Access::IsMouseLookButton(*Input, EKeys::RightMouseButton));
	TestTrue(TEXT("stock middle button looks"), Access::IsMouseLookButton(*Input, EKeys::MiddleMouseButton));

	// The stock left drag crosses the click threshold without turning the camera.
	const float InitialPitch = Input->GetCameraPitchDeg();
	const FVector2D Start(400.0, 300.0);
	Access::StartWorldDrag(*Input, Start);
	TSet<FKey> Pressed;
	Pressed.Add(EKeys::LeftMouseButton);
	FVector2D Previous = Start;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		const FVector2D Next = Previous + FVector2D(8.0, 2.0);
		const FPointerEvent Move(0, Next, Previous, Pressed, EKeys::Invalid, 0.0f, FModifierKeysState());
		Input->NotifyViewportPointerMove(Move);
		Previous = Next;
	}
	float Yaw = 0.0f;
	TestFalse(TEXT("a left drag leaves the camera yaw fixed"), Input->ConsumeCameraOrbitRotation(Yaw));
	TestFalse(TEXT("a left drag never claims the camera"), Input->IsCameraOrbitDragging());
	TestEqual(TEXT("a left drag leaves the camera pitch fixed"), Input->GetCameraPitchDeg(), InitialPitch);

	const int32 Right = Access::AddBinding(*Input, TEXT("camera.look"), EKeys::RightMouseButton);
	Input->SetCharacterHeadingDeg(0.0f);
	Access::SetOriginalViewMouseTurning(*Input, false);
	Access::Press(*Input, Right);
	TestFalse(TEXT("right press does not engage mouse-look with steering off"), Input->IsMouseLook());
	Access::Release(*Input, Right);
	TestTrue(TEXT("logical playback can enter the unsteered camera without taking capture"),
		Input->SetDiagnosticOriginalViewMouseLook(true));
	const FVector2f LogicalSample(96.0f, 24.0f);
	for (int32 Index = 0; Index < 5; ++Index)
	{
		Input->QueueDiagnosticOriginalViewMouse(LogicalSample);
		Access::PollOriginalViewMouse(*Input);
	}
	TestTrue(TEXT("the first five nonzero polls leave the camera fixed"),
		Input->GetOriginalViewCamera().GetOffset().Equals(FVector(-275.0, 0.0, 82.5), 0.001));
	for (int32 Index = 5; Index < 12; ++Index)
	{
		Input->QueueDiagnosticOriginalViewMouse(LogicalSample);
		Access::PollOriginalViewMouse(*Input);
	}
	TestEqual(TEXT("Turning disabled leaves character heading unchanged"), Input->GetHeadingDeg(), 0.0f);
	const FVector Rotated = Input->GetOriginalViewCamera().GetOffset();
	TestTrue(TEXT("the twelve-poll stock logical orbit reaches the same three-dimensional offset"),
		Rotated.Equals(FVector(-1.9943, 285.6815, -28.5193), 0.005));
	Access::MoveMouseLook(*Input, FVector2D(48.0 * 0.07, 0.0));
	TestEqual(TEXT("the viewport's enhanced-input delta cannot apply the same motion again"),
		Input->GetOriginalViewCamera().GetOffset(), Rotated);
	TestTrue(TEXT("logical release ends playback"), Input->SetDiagnosticOriginalViewMouseLook(false));
	TestFalse(TEXT("released playback rejects later input"), Input->QueueDiagnosticOriginalViewMouse(LogicalSample));
	TestEqual(TEXT("release preserves the accumulated offset"),
		Input->GetOriginalViewCamera().GetOffset(), Rotated);

	Access::SetOriginalViewMouseTurning(*Input, true);
	TestTrue(TEXT("stock right button looks with steering on"), Access::IsMouseLookButton(*Input, EKeys::RightMouseButton));
	Access::Press(*Input, Right);
	for (int32 Index = 0; Index < 6; ++Index)
	{
		Access::MoveOriginalViewMouse(*Input, FVector2D(8.0, 2.0));
	}
	TestEqual(TEXT("steering leaves motion heading to the native interpreter"), Input->GetHeadingDeg(), 0.0f);
	float TurnSpeed = 0.0f;
	TestEqual(TEXT("positive pointer X steers left with stock inversion off"),
		Access::ReadOriginalViewMouseTurn(*Input, TurnSpeed), static_cast<uint32>(AC_IN_TURN_LEFT));
	TestTrue(TEXT("the qualified pointer samples also supply the raw turn rate"),
		FMath::IsNearlyEqual(TurnSpeed, 2.0f * 8.0f * 0.25f / 15.0f));
	Access::Release(*Input, Right);
	Access::SetOriginalViewMouseInversion(*Input, true);
	Access::Press(*Input, Right);
	for (int32 Index = 0; Index < 6; ++Index)
	{
		Access::MoveOriginalViewMouse(*Input, FVector2D(8.0, 0.0));
	}
	TestEqual(TEXT("stock inversion reverses the positive pointer X turn lane"),
		Access::ReadOriginalViewMouseTurn(*Input, TurnSpeed), static_cast<uint32>(AC_IN_TURN_RIGHT));
	Access::Release(*Input, Right);
	TestFalse(TEXT("releasing the right button ends character input"), Input->IsMouseLook());
	TestEqual(TEXT("release clears the mouse turn lane"),
		Access::ReadOriginalViewMouseTurn(*Input, TurnSpeed), static_cast<uint32>(AC_IN_NONE));

	Input->SetOriginalViewBindingsActive(false, false);
	TestFalse(TEXT("Classic Remastered restores the right button's examine path"),
		Access::IsMouseLookButton(*Input, EKeys::RightMouseButton));
	return true;
}
#endif

// #5943: retail's alternate camera key is a hold (re/wire/original-view-camera.md). While it is down the arrows turn and
// tilt the camera and their own bindings do not fire; it takes an arrow already turning the character; let go, the
// arrows are the character's again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputAlternateCameraTest,
	"Mattekar.Input.AlternateCamera",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputAlternateCameraTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using Access = FAcBridgeInputTestAccess;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	const int32 Alternate = Access::AddBinding(*Input, TEXT("camera.alternate_mode"), EKeys::F2);
	const int32 TurnLeft = Access::AddBinding(*Input, TEXT("move.turn_left"), EKeys::Left);
	const float StartPitch = Input->GetCameraPitchDeg();
	float OrbitYaw = 0.0f;

	Input->NotifyPhysicalKeyPressed(EKeys::Left);
	Access::Press(*Input, TurnLeft);
	TestTrue(TEXT("without it, Left turns the character"), Access::IsBindingActive(*Input, TurnLeft));
	Access::TickHeldCameraKeys(*Input, 0.5f);
	TestFalse(TEXT("and not the camera"), Input->ConsumeCameraOrbitRotation(OrbitYaw));

	Access::Press(*Input, Alternate);
	TestFalse(TEXT("holding it takes Left from the turn"), Access::IsBindingActive(*Input, TurnLeft));
	Access::TickHeldCameraKeys(*Input, 0.5f);
	TestTrue(TEXT("Left orbits the camera left and aims right"), Input->ConsumeCameraOrbitRotation(OrbitYaw) && OrbitYaw > 0.0f);
	Input->NotifyPhysicalKeyReleased(EKeys::Left);
	Input->NotifyPhysicalKeyPressed(EKeys::Left);
	Access::Press(*Input, TurnLeft);
	TestFalse(TEXT("a new Left press does not turn the character"), Access::IsBindingActive(*Input, TurnLeft));
	Input->NotifyPhysicalKeyReleased(EKeys::Left);
	Input->NotifyPhysicalKeyPressed(EKeys::Up);
	Access::TickHeldCameraKeys(*Input, 0.5f);
	TestTrue(TEXT("Up raises the camera and aims down"), Input->GetCameraPitchDeg() < StartPitch);
	Input->NotifyPhysicalKeyReleased(EKeys::Up);

	Input->NotifyPhysicalKeyPressed(EKeys::Left);
	Access::Release(*Input, Alternate);
	TestTrue(TEXT("let go with Left still down, Left turns the character again"),
		Access::IsBindingActive(*Input, TurnLeft));
	Access::TickHeldCameraKeys(*Input, 0.5f);
	TestFalse(TEXT("and not the camera"), Input->ConsumeCameraOrbitRotation(OrbitYaw));
	Input->NotifyPhysicalKeyReleased(EKeys::Left);

	const int32 OnArrow = Access::AddBinding(*Input, TEXT("camera.alternate_mode"), EKeys::Down);
	Input->NotifyPhysicalKeyPressed(EKeys::Down);
	Access::Press(*Input, OnArrow);
	TestTrue(TEXT("bound to an arrow, the alternate camera key keeps itself"), Access::IsBindingActive(*Input, OnArrow));

	UAcBridgeInput* NativeInput = NewObject<UAcBridgeInput>();
	NativeInput->SetOriginalViewBindingsActive(true, true);
	const int32 NativeAlternate = Access::AddBinding(*NativeInput, TEXT("camera.alternate_mode"), EKeys::F2);
	Access::Press(*NativeInput, NativeAlternate);
	const double PreviousDeltaTime = FApp::GetDeltaTime();
	FApp::SetDeltaTime(1.0 / 60.0);
	NativeInput->NotifyPhysicalKeyPressed(EKeys::Right);
	FApp::SetDeltaTime(PreviousDeltaTime);
	const FVector NativeTurn = NativeInput->GetOriginalViewCamera().GetOffset();
	TestTrue(TEXT("The alternate Right edge moves the native camera target immediately"), NativeTurn.Y > 0.0);
	Access::Release(*NativeInput, NativeAlternate);
	Access::TickHeldCameraKeys(*NativeInput, 0.5f);
	TestEqual(TEXT("Releasing the alternate binding stops its camera turn while Right is still held"),
		NativeInput->GetOriginalViewCamera().GetOffset(), NativeTurn);
	NativeInput->NotifyPhysicalKeyReleased(EKeys::Right);
	return true;
}

// #3713: retail's first-person and map views. Each key enters its view facing the way the character does and, pressed
// again, leaves it at the follow view's tilt and distance; first person looks further up than the follow view; the
// wheel out of first person leaves it at the closest view, and any zoom or look down leaves map mode.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputCameraViewsTest,
	"Mattekar.Input.CameraViews",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputCameraViewsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	const int32 FirstPerson = FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("camera.first_person"), EKeys::Decimal);
	const int32 Map = FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("camera.map_view"), AcInputKeys::NumPadEnter);
	const int32 Tilt = FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("camera.rotate_down"), EKeys::NumPadTwo);
	const int32 Down = FAcBridgeInputTestAccess::AddBinding(*Input, TEXT("camera.look_down"), EKeys::NumPadFive);
	const int32 Wheel = FAcBridgeInputTestAccess::AddZoomBinding(*Input);
	const auto Tap = [Input](int32 Binding)
	{
		FAcBridgeInputTestAccess::Press(*Input, Binding);
		FAcBridgeInputTestAccess::Release(*Input, Binding);
	};
	const auto IsView = [Input](EAcCameraView View)
	{
		return Input->GetCameraView() == View;
	};

	FAcBridgeInputTestAccess::Trigger(*Input, Wheel, 100.0f);
	const float ClosestArm = Input->GetCameraArmLengthCm();
	FAcBridgeInputTestAccess::Trigger(*Input, Wheel, -3.0f);
	Tap(Down);
	const float FollowPitch = Input->GetCameraPitchDeg();
	const float FollowArm = Input->GetCameraArmLengthCm();
	TestTrue(TEXT("the follow view to start"), IsView(EAcCameraView::Follow) && !Input->ConsumeCameraRecenter());

	Tap(FirstPerson);
	TestTrue(TEXT("first person"), IsView(EAcCameraView::FirstPerson));
	TestEqual(TEXT("looking level"), Input->GetCameraPitchDeg(), 0.0f);
	TestTrue(TEXT("the way the character faces"), Input->ConsumeCameraRecenter());
	FAcBridgeInputTestAccess::Press(*Input, Tilt);
	FAcBridgeInputTestAccess::TickHeldCameraKeys(*Input, 10.0f);
	FAcBridgeInputTestAccess::Release(*Input, Tilt);
	TestTrue(TEXT("Num 2 in first person can look further up than the follow view"), Input->GetCameraPitchDeg() > 25.0f);
	FAcBridgeInputTestAccess::Trigger(*Input, Wheel, 1.0f);
	TestTrue(TEXT("the wheel in stays there"), IsView(EAcCameraView::FirstPerson));
	Tap(FirstPerson);
	TestTrue(TEXT("pressed again, the follow view as it was"), IsView(EAcCameraView::Follow) &&
		Input->GetCameraPitchDeg() == FollowPitch && Input->GetCameraArmLengthCm() == FollowArm);

	Tap(Map);
	TestTrue(TEXT("map mode"), IsView(EAcCameraView::Map) && Input->ConsumeCameraRecenter());
	Tap(FirstPerson);
	TestTrue(TEXT("first person from map mode"), IsView(EAcCameraView::FirstPerson));
	Tap(Map);
	Tap(Map);
	TestTrue(TEXT("and back from either to the follow view"), IsView(EAcCameraView::Follow) &&
		Input->GetCameraPitchDeg() == FollowPitch && Input->GetCameraArmLengthCm() == FollowArm);

	Tap(FirstPerson);
	FAcBridgeInputTestAccess::Trigger(*Input, Wheel, -1.0f);
	TestTrue(TEXT("the wheel out of first person: the closest follow view"), IsView(EAcCameraView::Follow) &&
		Input->GetCameraPitchDeg() == FollowPitch && Input->GetCameraArmLengthCm() == ClosestArm);

	Tap(Map);
	FAcBridgeInputTestAccess::Trigger(*Input, Wheel, -1.0f);
	TestTrue(TEXT("a zoom leaves map mode and zooms the follow view"), IsView(EAcCameraView::Follow) &&
		Input->GetCameraArmLengthCm() > ClosestArm);
	Tap(Map);
	Tap(Down);
	TestTrue(TEXT("and so does look down"), IsView(EAcCameraView::Follow));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewInHeadModeTest,
	"Mattekar.Input.OriginalViewInHeadMode", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewInHeadModeTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	Input->SetOriginalViewBindingsActive(true, true);
	const int32 InHead = Access::AddBinding(*Input, TEXT("camera.first_person"), EKeys::Decimal);
	const int32 Tilt = Access::AddBinding(*Input, TEXT("camera.rotate_up"), EKeys::NumPadEight);
	const int32 Default = Access::AddBinding(*Input, TEXT("camera.view_default"), EKeys::NumPadZero);
	Access::Press(*Input, InHead);
	Access::Release(*Input, InHead);
	TestTrue(TEXT("Num Decimal enters first person"), Input->GetCameraView() == EAcCameraView::FirstPerson);
	TestTrue(TEXT("the first press recenters"), Input->ConsumeCameraRecenter());
	Access::Press(*Input, Tilt);
	Access::TickHeldCameraKeys(*Input, 0.5f);
	Access::Release(*Input, Tilt);
	TestTrue(TEXT("the raise binding aims down in-head"), Input->GetCameraPitchDeg() < 0.0f);

	Access::Press(*Input, InHead);
	Access::Release(*Input, InHead);
	TestTrue(TEXT("a new press keeps the in-head view"), Input->GetCameraView() == EAcCameraView::FirstPerson);
	TestEqual(TEXT("a new press restores level pitch"), Input->GetCameraPitchDeg(), 0.0f);
	TestTrue(TEXT("a new press recenters"), Input->ConsumeCameraRecenter());

	const int32 Look = Access::AddBinding(*Input, TEXT("camera.look"), EKeys::RightMouseButton);
	Input->SetCharacterHeadingDeg(0.0f);
	Access::SetOriginalViewMouseTurning(*Input, true);
	Access::Press(*Input, Look);
	for (int32 Index = 0; Index < 5; ++Index)
	{
		Access::MoveOriginalViewMouse(*Input, FVector2D(8.0, 2.0));
	}
	float TurnSpeed = 0.0f;
	TestEqual(TEXT("in-head withholds the turn before the sixth sample"),
		Access::ReadOriginalViewMouseTurn(*Input, TurnSpeed), static_cast<uint32>(AC_IN_NONE));
	TestEqual(TEXT("in-head withholds the pitch before the sixth sample"), Input->GetCameraPitchDeg(), 0.0f);
	Access::MoveOriginalViewMouse(*Input, FVector2D(8.0, 2.0));
	TestEqual(TEXT("positive in-head X steers right"),
		Access::ReadOriginalViewMouseTurn(*Input, TurnSpeed), static_cast<uint32>(AC_IN_TURN_RIGHT));
	TestTrue(TEXT("the first qualified Y sample raises aim by 11.31 degrees"),
		FMath::IsNearlyEqual(Input->GetCameraPitchDeg(), 11.31f, 0.01f));
	Access::Release(*Input, Look);
	Access::SetOriginalViewMouseInversion(*Input, true);
	Access::Press(*Input, InHead);
	Access::Release(*Input, InHead);
	Access::Press(*Input, Look);
	for (int32 Index = 0; Index < 8; ++Index)
	{
		Access::MoveOriginalViewMouse(*Input, FVector2D(8.0, 16.0));
	}
	TestEqual(TEXT("inversion turns positive in-head X into a left turn"),
		Access::ReadOriginalViewMouseTurn(*Input, TurnSpeed), static_cast<uint32>(AC_IN_TURN_LEFT));
	TestTrue(TEXT("three inverted samples reach the same three pitch steps at larger magnitude"),
		FMath::IsNearlyEqual(Input->GetCameraPitchDeg(), -31.785f, 0.01f));
	Access::Release(*Input, Look);

	Access::Press(*Input, Default);
	Access::Release(*Input, Default);
	TestTrue(TEXT("Num Zero restores follow"), Input->GetCameraView() == EAcCameraView::Follow);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewLookModeTest,
	"Mattekar.Input.OriginalViewLookModes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewLookModeTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	Input->SetOriginalViewBindingsActive(true, true);
	const int32 LookDown = Access::AddBinding(*Input, TEXT("camera.look_down"), EKeys::NumPadFive);
	const int32 Map = Access::AddBinding(*Input, TEXT("camera.map_view"), AcInputKeys::NumPadEnter);
	const int32 Default = Access::AddBinding(*Input, TEXT("camera.view_default"), EKeys::NumPadZero);
	const int32 InHead = Access::AddBinding(*Input, TEXT("camera.first_person"), EKeys::Decimal);
	const int32 Toward = Access::AddBinding(*Input, TEXT("camera.move_toward"), EKeys::Subtract);
	const int32 Right = Access::AddBinding(*Input, TEXT("camera.rotate_right"), EKeys::NumPadSix);
	const auto Tap = [Input](int32 Binding)
	{
		Access::Press(*Input, Binding);
		Access::Release(*Input, Binding);
	};
	Input->RestoreCameraPose(EAcCameraView::Follow, -21.0f, 820.0f, 0);
	Input->ConsumeCameraRecenter();
	Tap(LookDown);
	TestTrue(TEXT("Num Five enters look-down"), Input->GetCameraView() == EAcCameraView::LookDown);
	Tap(Map);
	TestTrue(TEXT("Num Enter can extend look-down into map mode"), Input->GetCameraView() == EAcCameraView::Map);
	Tap(Map);
	TestTrue(TEXT("Map resumes the original follow view"), Input->GetCameraView() == EAcCameraView::Follow);
	TestTrue(TEXT("Follow pitch is retained"), FMath::IsNearlyEqual(Input->GetCameraPitchDeg(), -21.0f, 0.001f));
	TestTrue(TEXT("Follow arm length is retained"), FMath::IsNearlyEqual(Input->GetCameraArmLengthCm(), 820.0f, 0.001f));
	TestFalse(TEXT("The temporary modes leave the saved orbit intact"), Input->ConsumeCameraRecenter());

	Tap(InHead);
	Tap(LookDown);
	Tap(LookDown);
	TestTrue(TEXT("Num Five restores the in-head camera"), Input->GetCameraView() == EAcCameraView::FirstPerson);
	Tap(Map);
	Access::Press(*Input, Toward);
	Access::TickHeldCameraKeys(*Input, 0.05f);
	Access::Release(*Input, Toward);
	TestTrue(TEXT("Zooming in dismisses map but keeps the in-head camera"), Input->GetCameraView() == EAcCameraView::FirstPerson);

	Tap(Default);
	Tap(LookDown);
	Access::Press(*Input, Right);
	Access::TickHeldCameraKeys(*Input, 0.05f);
	Access::Release(*Input, Right);
	TestTrue(TEXT("Orbit resumes follow"), Input->GetCameraView() == EAcCameraView::Follow);
	TestTrue(TEXT("The same orbit press turns the saved camera"), Input->GetOriginalViewCamera().GetOffset().Y > 0.0);
	return true;
}

// #3713: Num Enter, which UE reads as Enter. The Windows messages' notes say which Enter was the numpad's, in order: its
// press and release go on as Num Enter (the map view's key) and the Enter events are swallowed; the main Enter passes,
// and so does one after a Num Enter whose events never came through (swallowed elsewhere): its notes are stale.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputNumPadEnterTest,
	"Mattekar.Input.NumPadEnter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputNumPadEnterTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcNumPadEnterQueue Queue;
	Queue.Note(true, true, 10);
	Queue.Note(false, true, 10);
	Queue.Note(true, false, 10);
	TestTrue(TEXT("the notes in order: Num Enter down"), Queue.Take(true, 10));
	TestTrue(TEXT("and up, a frame later"), Queue.Take(false, 11));
	TestFalse(TEXT("then the main Enter"), Queue.Take(true, 11));
	TestFalse(TEXT("nothing noted is the main Enter"), Queue.Take(false, 11));
	Queue.Note(false, true, 12);
	Queue.Note(true, false, 12);
	TestFalse(TEXT("a release no event took is passed over for the next press"), Queue.Take(true, 12));
	Queue.Note(true, true, 20);
	Queue.Note(false, true, 20);
	Queue.Note(true, false, 25);
	TestFalse(TEXT("a Num Enter whose events never came is not a later main Enter"), Queue.Take(true, 25));

	if (!FSlateApplication::IsInitialized())
	{
		AddError(TEXT("Slate is not initialized"));
		return false;
	}
	// What reaches the preprocessors after the translator: the event it sends on.
	class FKeyRecorder final : public IInputProcessor
	{
	public:
		virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
		virtual bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& Event) override
		{
			Keys.Add(Event.GetKey());
			return true;
		}
		virtual bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& Event) override
		{
			Keys.Add(Event.GetKey());
			return true;
		}
		TArray<FKey> Keys;
	};
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedRef<FKeyRecorder> Recorder = MakeShared<FKeyRecorder>();
	Slate.RegisterInputPreProcessor(Recorder, 0);
	ON_SCOPE_EXIT { Slate.UnregisterInputPreProcessor(Recorder); };

	FAcNumPadEnterTranslator Translator;
	const FKeyEvent Enter(EKeys::Enter, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 13, 13);
	Translator.GetQueue().Note(true, true, GFrameCounter);
	TestTrue(TEXT("Num Enter's Enter press is swallowed"), Translator.HandleKeyDownEvent(Slate, Enter));
	Translator.GetQueue().Note(false, true, GFrameCounter);
	TestTrue(TEXT("and its release"), Translator.HandleKeyUpEvent(Slate, Enter));
	TestTrue(TEXT("both go on as Num Enter"), Recorder->Keys.Num() == 2 &&
		Recorder->Keys[0] == AcInputKeys::NumPadEnter && Recorder->Keys[1] == AcInputKeys::NumPadEnter);
	Translator.GetQueue().Note(true, false, GFrameCounter);
	TestFalse(TEXT("the main Enter passes"), Translator.HandleKeyDownEvent(Slate, Enter));
	Translator.GetQueue().Note(false, false, GFrameCounter);
	TestFalse(TEXT("both ways"), Translator.HandleKeyUpEvent(Slate, Enter));
	TestEqual(TEXT("and sends nothing"), Recorder->Keys.Num(), 2);
	TestEqual(TEXT("Num Enter shows as itself"), AcInputKeys::NumPadEnter.GetDisplayName().ToString(),
		FString(TEXT("Num Enter")));
	return true;
}

// Mouse-look accepts an unmodified right, middle or side button. Right remains reserved for mouse-look;
// other actions can claim middle and side buttons through normal conflict handling (#3699, #7634).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputMouseLookButtonsTest,
	"Mattekar.Input.MouseLookButtons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputMouseLookButtonsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const auto Button = [](const FKey& Key, bool bShift = false)
	{
		FAcInputChord Chord;
		Chord.Key = Key;
		Chord.bShift = bShift;
		return Chord;
	};
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	FName Conflict;
	EAcInputBindingDevice ConflictDevice = EAcInputBindingDevice::KeyboardMouse;
	EAcInputBindingSlot ConflictSlot = EAcInputBindingSlot::Primary;
	const auto Assign = [&](const TCHAR* ActionId, const FAcInputChord& Chord)
	{
		return Bindings.TryAssign(ActionId, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary, Chord,
			Conflict, ConflictDevice, ConflictSlot);
	};
	TestTrue(TEXT("mouse-look moves to the middle button"), Assign(TEXT("camera.look"), Button(EKeys::MiddleMouseButton)));
	TestTrue(TEXT("or a side button"), Assign(TEXT("camera.look"), Button(EKeys::ThumbMouseButton)));
	TestFalse(TEXT("but not to a key"), Assign(TEXT("camera.look"), Button(EKeys::K)));
	TestFalse(TEXT("nor a modified button"), Assign(TEXT("camera.look"), Button(EKeys::MiddleMouseButton, true)));
	TestFalse(TEXT("the right button, off mouse-look, is still not another action's"),
		Assign(TEXT("ui.inventory"), Button(EKeys::RightMouseButton)));
	TestTrue(TEXT("the middle button binds when free"), Assign(TEXT("ui.inventory"), Button(EKeys::MiddleMouseButton)));
	TestTrue(TEXT("the left button still binds"), Assign(TEXT("ui.inventory"), Button(EKeys::LeftMouseButton)));

	FAcInputBindingSet Saved;
	Saved.ResetToDefaults();
	*Saved.FindMutable(TEXT("camera.look"), EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary) =
		Button(EKeys::K);
	*Saved.FindMutable(TEXT("ui.map"), EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary) =
		Button(EKeys::ThumbMouseButton2);
	TestTrue(TEXT("a saved profile that breaks the rules is repaired"), Saved.ValidateAndRepair());
	TestTrue(TEXT("back to the right button for mouse-look"), Saved.Find(TEXT("camera.look"),
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary)->Key == EKeys::RightMouseButton);
	TestTrue(TEXT("the World Map keeps its valid side button"), Saved.Find(TEXT("ui.map"),
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary)->Key == EKeys::ThumbMouseButton2);

	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcInputBindingSet Classic;
	Classic.ResetToDefaults();
	*Classic.FindMutable(TEXT("camera.look"), EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary) =
		Button(EKeys::MiddleMouseButton);
	Input->ApplyCommittedBindings(Classic);
	TestTrue(TEXT("the input layer looks on the middle button"),
		FAcBridgeInputTestAccess::IsMouseLookButton(*Input, EKeys::MiddleMouseButton));
	TestFalse(TEXT("and not the right one, which then only examines"),
		FAcBridgeInputTestAccess::IsMouseLookButton(*Input, EKeys::RightMouseButton));
	return true;
}

#endif
