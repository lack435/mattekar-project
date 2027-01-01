#include "AcGamepadZoom.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputTestAccess.h"
#include "AcGamepad.h"
#include "AcGamepadTestSwitch.h"
#include "AcInputActionCatalog.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

// #10644: the look stick zooms while the Previous Target button is held.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadZoomTest, "Mattekar.Input.Gamepad.HoldToZoom",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadZoomTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	const FScopedGamepadSwitch Switch(true);
	const FName PreviousTarget(TEXT("gamepad.target_previous"));
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	const int32 Look = Access::AddStickBinding(*Input, TEXT("gamepad.look"), EKeys::Gamepad_Right2D);
	const int32 Previous = Access::AddBinding(*Input, PreviousTarget, EKeys::Gamepad_LeftShoulder);
	const int32 Next = Access::AddBinding(*Input, TEXT("gamepad.target_next"), EKeys::Gamepad_RightShoulder);
	int32 Picks = 0;
	int32 NextPicks = 0;
	Access::SetGamepadAction(*Input, [&Picks, &NextPicks, PreviousTarget](FName ActionId)
	{
		++(ActionId == PreviousTarget ? Picks : NextPicks);
		return true;
	});
	const auto TakePicks = [&Picks] { const int32 Count = Picks; Picks = 0; return Count; };
	const auto Hold = [Input, Look](const FVector2D& OnPad, float Seconds)
	{
		constexpr float StepSeconds = 0.02f;
		for (int32 Frame = FMath::RoundToInt32(Seconds / StepSeconds); Frame > 0; --Frame)
		{
			Access::NextStickFrame(*Input);
			if (!OnPad.IsZero())
			{
				Access::PushStick(*Input, Look, OnPad);
			}
			Access::TickLookStick(*Input, StepSeconds);
		}
	};
	const auto Turned = [Input]
	{
		float Yaw = 0.0f;
		return Input->ConsumeCameraOrbitRotation(Yaw) && Yaw != 0.0f;
	};
	const FVector2D Rest(FVector2D::ZeroVector);
	const FVector2D Up(0.0, 1.0);
	const FVector2D Down(0.0, -1.0);

	Access::Press(*Input, Previous);
	TestEqual(TEXT("the press picks nothing yet"), TakePicks(), 0);
	Hold(Rest, 0.1f);
	Access::Release(*Input, Previous);
	TestEqual(TEXT("a tap picks as it is let go"), TakePicks(), 1);
	Access::Press(*Input, Previous);
	Hold(Rest, 1.0f);
	Access::Release(*Input, Previous);
	TestEqual(TEXT("so does a hold that zoomed nothing"), TakePicks(), 1);
	Access::Press(*Input, Next);
	TestEqual(TEXT("the next target is picked at the press"), NextPicks, 1);
	Access::Release(*Input, Next);

	const float Pitch = Input->GetCameraPitchDeg();
	float Arm = Input->GetCameraArmLengthCm();
	Access::Press(*Input, Previous);
	Hold(Rest, 0.02f);
	Hold(Up, 0.2f);
	const float Full = Arm - Input->GetCameraArmLengthCm();
	TestTrue(TEXT("up comes closer"), Full > 0.0f);
	Arm = Input->GetCameraArmLengthCm();
	Hold(Down * 0.5, 0.2f);
	const float Half = Input->GetCameraArmLengthCm() - Arm;
	TestTrue(TEXT("down goes farther, and half a push slower"), Half > 0.0f && Half < Full);
	Hold(Down, 10.0f);
	TestEqual(TEXT("no farther than the wheel"), Input->GetCameraArmLengthCm(), UAcBridgeInput::MaxArmLengthCm);
	Hold(Up, 10.0f);
	TestEqual(TEXT("no closer"), Input->GetCameraArmLengthCm(), UAcBridgeInput::MinArmLengthCm);
	Hold(FVector2D(1.0, 0.2), 0.2f);
	TestTrue(TEXT("nothing tilts or turns meanwhile"), !Turned() && Input->GetCameraPitchDeg() == Pitch);
	Hold(Up, 0.1f);
	Access::Release(*Input, Previous);
	TestEqual(TEXT("a hold that zoomed picks nothing"), TakePicks(), 0);
	Hold(Up, 0.5f);
	TestEqual(TEXT("let go with the stick still pushed, the camera keeps still"), Input->GetCameraPitchDeg(), Pitch);
	Arm = Input->GetCameraArmLengthCm();
	Access::Press(*Input, Previous);
	Hold(Down, 0.1f);
	Access::Release(*Input, Previous);
	TestEqual(TEXT("a tap then still picks"), TakePicks(), 1);
	TestTrue(TEXT("and neither zooms nor tilts"),
		Input->GetCameraArmLengthCm() == Arm && Input->GetCameraPitchDeg() == Pitch);
	Hold(Rest, 0.02f);
	Hold(Up, 0.1f);
	TestTrue(TEXT("until the stick was back in the middle"), Input->GetCameraPitchDeg() > Pitch);

	Hold(FVector2D(1.0, 0.0), 0.1f);
	Turned();
	Arm = Input->GetCameraArmLengthCm();
	Access::Press(*Input, Previous);
	Hold(FVector2D(1.0, 0.0), 0.1f);
	TestTrue(TEXT("a tap while looking around goes on turning"), Turned());
	Access::Release(*Input, Previous);
	TestEqual(TEXT("and picks"), TakePicks(), 1);
	Access::Press(*Input, Previous);
	Hold(Down, 0.5f);
	TestTrue(TEXT("held on, it zooms"), Input->GetCameraArmLengthCm() > Arm);

	Access::ReleasePhysical(*Input);
	Hold(Rest, 0.02f);
	Access::Release(*Input, Previous);
	TestEqual(TEXT("a hold whose binding went picks nothing"), TakePicks(), 0);
	Access::Press(*Input, Previous);
	Access::SetInWorld(*Input, false);
	Access::ReleaseGamepadBindingsHeldByUi(*Input);
	Access::SetInWorld(*Input, true);
	Access::Release(*Input, Previous);
	TestEqual(TEXT("nor does one that lost the world"), TakePicks(), 0);

	Input->GetGamepadCursor().Toggle();
	Input->GetGamepadCursor().Follow(true, true, {});
	Access::Press(*Input, Previous);
	TestEqual(TEXT("with the free cursor on, a press that comes through picks"), TakePicks(), 1);
	Access::Release(*Input, Previous);
	TestEqual(TEXT("once"), TakePicks(), 0);
	Input->GetGamepadCursor().Toggle();

	const int32 Rebound = Access::AddBinding(*Input, PreviousTarget, EKeys::Gamepad_RightThumbstick);
	Hold(Rest, 0.02f);
	Arm = Input->GetCameraArmLengthCm();
	Access::Press(*Input, Rebound);
	Hold(Rest, 0.02f);
	Hold(Down, 0.1f);
	TestTrue(TEXT("another button for it zooms as well"), Input->GetCameraArmLengthCm() > Arm);
	Access::Release(*Input, Rebound);
	TestEqual(TEXT("and then picks nothing"), TakePicks(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadZoomSharedButtonTest, "Mattekar.Input.Gamepad.ZoomLeavesTheTriggers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** Over a held trigger the button does what it did. */
bool FAcGamepadZoomSharedButtonTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	const FScopedGamepadSwitch Switch(true);
	FAcInputBindingSet Player;
	Player.ResetToDefaults();
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	Input->ApplyCommittedBindings(Player);
	const int32 Look = Access::AddStickBinding(*Input, TEXT("gamepad.look"), EKeys::Gamepad_Right2D);
	const int32 Previous = Access::AddBinding(*Input, TEXT("gamepad.target_previous"), EKeys::Gamepad_LeftShoulder);
	int32 Picks = 0;
	Access::SetGamepadAction(*Input, [&Picks](FName) { ++Picks; return true; });
	Access::PressForCross(*Input, EKeys::Gamepad_LeftTrigger, false, true);
	Access::Press(*Input, Previous);
	TestEqual(TEXT("with a trigger held first, the press picks"), Picks, 1);
	const float Arm = Input->GetCameraArmLengthCm();
	Access::TickLookStick(*Input, 1.0f);
	Access::PushStick(*Input, Look, FVector2D(0.0, 1.0));
	Access::TickLookStick(*Input, 0.1f);
	float Yaw = 0.0f;
	TestTrue(TEXT("and the stick looks around"),
		Input->ConsumeCameraOrbitRotation(Yaw) && Input->GetCameraArmLengthCm() == Arm);
	Access::Release(*Input, Previous);
	TestEqual(TEXT("letting go picks no second one"), Picks, 1);
	return true;
}

#endif
