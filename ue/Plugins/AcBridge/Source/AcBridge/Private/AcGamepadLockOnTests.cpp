#include "AcGamepadLockOn.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputTestAccess.h"
#include "AcGamepadLockOnDomain.h"
#include "AcGamepadTestSwitch.h"
#include "AcLobbyDomain.h"
#include "AcNameplateRoster.h"

#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

// #9506: circling a target the gamepad is locked on to.

namespace AcGamepadLockOnTests
{
	static constexpr float Frame = 1.0f / 60.0f;
	static constexpr uint32 Right = AC_IN_STRAFE_RIGHT;

	/** A target three meters off along UE yaw 0 (AC heading 90), in sight, in a fight. */
	struct FLockScene
	{
		FLockScene()
		{
			Facts.bCanLock = Facts.bPadInUse = Facts.bInCombat = Facts.bInSight = true;
			Facts.TargetId = 7;
			Facts.Offset = FVector(300.0, 0.0, 0.0);
		}
		void Run(float Seconds)
		{
			for (float Time = 0.0f; Time < Seconds; Time += Frame)
			{
				Lock.Follow(Facts, Frame);
				const float Turn = Lock.TurnCamera(Camera, Frame);
				MostTurn = FMath::Max(MostTurn, FMath::Abs(Turn));
				MostChange = FMath::Max(MostChange, FMath::Abs(Turn - LastTurn));
				LastTurn = Turn;
				Camera = FRotator3f::NormalizeAxis(Camera + Turn);
			}
		}

		FAcGamepadLockOn Lock;
		FAcGamepadLockOn::FFacts Facts;
		float Camera = 0.0f;
		float LastTurn = 0.0f;
		float MostTurn = 0.0f;
		float MostChange = 0.0f;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadLockOnCameraTest, "Mattekar.Input.Gamepad.LockOn.Camera",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadLockOnCameraTest::RunTest(const FString&)
{
	using namespace AcGamepadLockOnTests;
	FLockScene Scene;
	Scene.Camera = 170.0f;
	Scene.Lock.Follow(Scene.Facts, Frame);
	TestEqual(TEXT("unlocked, the camera is left alone"), Scene.Lock.TurnCamera(170.0f, Frame), 0.0f);
	TestFalse(TEXT("and there is nothing to face"), Scene.Lock.GetTargetHeading().IsSet());
	Scene.Lock.Toggle();
	TestEqual(TEXT("locked, the character faces the target"), Scene.Lock.GetTargetHeading().Get(0.0f), 90.0f, 0.1f);
	Scene.Run(1.5f);
	TestEqual(TEXT("locked, it comes round to the target"), Scene.Camera, 0.0f, 2.5f);
	TestTrue(TEXT("quickly but not at once"), Scene.MostTurn < 310.0f * Frame);
	const float Settled = Scene.Camera;
	Scene.Facts.Offset = FVector(300.0, 5.0, 0.0);
	Scene.Run(0.5f);
	TestEqual(TEXT("a target that shuffles does not sway it"), Scene.Camera, Settled, 1.0f);

	Scene.MostChange = 0.0f;
	Scene.Facts.TargetId = 8;
	Scene.Facts.Offset = FVector(0.0, 300.0, 0.0);
	Scene.Run(1.0f);
	TestEqual(TEXT("another target takes it over"), Scene.Camera, 90.0f, 2.5f);
	TestTrue(TEXT("without a jerk"), Scene.MostChange < 1.5f);

	Scene.Facts.Offset = FVector(-10.0, -5.0, 0.0);
	Scene.Run(0.5f);
	TestEqual(TEXT("one right on top of the character turns nothing"), Scene.Camera, 90.0f, 2.5f);
	TestFalse(TEXT("the character neither"), Scene.Lock.GetTargetHeading().IsSet());
	Scene.Facts.Offset = FVector(-300.0, 0.0, 0.0);
	Scene.Run(0.1f);
	Scene.Lock.Pause();
	TestTrue(TEXT("after a window had the sticks it starts gently again"),
		FMath::Abs(Scene.Lock.TurnCamera(Scene.Camera, Frame)) < 1.0f);
	Scene.Run(1.0f);
	const float Before = Scene.Camera;
	Scene.Facts.TargetId = 0;
	Scene.Run(3.0f);
	TestFalse(TEXT("gone, it lets go"), Scene.Lock.IsLocked());
	TestEqual(TEXT("and the camera stays"), Scene.Camera, Before, 0.1f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadLockOnEndsTest, "Mattekar.Input.Gamepad.LockOn.WhatStartsAndEndsIt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadLockOnEndsTest::RunTest(const FString&)
{
	using namespace AcGamepadLockOnTests;
	FLockScene Scene;
	const FAcGamepadLockOn::FFacts Good = Scene.Facts;
	const auto Relock = [&]()
	{
		Scene.Facts = Good;
		Scene.Lock.Follow(Scene.Facts, Frame);
		if (!Scene.Lock.IsLocked())
		{
			Scene.Lock.Toggle();
		}
		return Scene.Lock.IsLocked();
	};
	Scene.Facts.bInSight = false;
	Scene.Lock.Follow(Scene.Facts, Frame);
	TestFalse(TEXT("a target behind a wall is not locked on: the button is the camera's"), Scene.Lock.Toggle());
	TestTrue(TEXT("one in sight is"), Relock());
	TestTrue(TEXT("the button lets go"), Scene.Lock.Toggle() && !Scene.Lock.IsLocked());

	Relock();
	Scene.Facts.TargetId = 0;
	Scene.Run(0.5f);
	TestTrue(TEXT("a death waits for the game's next target"), Scene.Lock.IsLocked());
	Scene.Facts.TargetId = 9;
	Scene.Lock.Follow(Scene.Facts, Frame);
	TestEqual(TEXT("and goes to it"), Scene.Lock.GetTargetId(), 9u);
	Relock();
	Scene.Facts.TargetId = 0;
	Scene.Facts.SelectedId = Good.TargetId;
	Scene.Run(0.5f);
	TestTrue(TEXT("also while its body is still selected"), Scene.Lock.IsLocked());
	Scene.Facts.SelectedId = 10;
	Scene.Lock.Follow(Scene.Facts, Frame);
	TestFalse(TEXT("picking something that can't be locked on ends it at once"), Scene.Lock.IsLocked());
	Relock();
	Scene.Facts.TargetId = 0;
	Scene.Facts.SelectedId = Good.TargetId;
	Scene.Facts.bRefused = true;
	Scene.Lock.Follow(Scene.Facts, Frame);
	TestFalse(TEXT("and so does the target itself no longer being one"), Scene.Lock.IsLocked());
	Relock();
	Scene.Facts.bInSight = false;
	Scene.Run(2.0f);
	TestTrue(TEXT("a pillar between is waited out"), Scene.Lock.IsLocked());
	Scene.Run(1.5f);
	TestFalse(TEXT("a wall is not"), Scene.Lock.IsLocked());
	Relock();
	Scene.Facts.Offset = FVector(4500.0, 0.0, 0.0);
	Scene.Lock.Follow(Scene.Facts, Frame);
	TestFalse(TEXT("too far ends it"), Scene.Lock.IsLocked());
	Relock();
	Scene.Facts.bPadInUse = false;
	Scene.Lock.Follow(Scene.Facts, Frame);
	TestFalse(TEXT("so does the mouse"), Scene.Lock.IsLocked());
	Relock();
	Scene.Facts.bCanLock = false;
	Scene.Lock.Follow(Scene.Facts, Frame);
	TestFalse(TEXT("and a portal"), Scene.Lock.IsLocked());

	// #10029: a friend is helped in the middle of the fight.
	const auto TurnToFriend = [&]()
	{
		Relock();
		Scene.Facts.TargetId = 0;
		Scene.Facts.SelectedId = 10;
		Scene.Facts.bRefused = true;
		Scene.Run(5.0f);
		return !Scene.Lock.IsLocked();
	};
	const auto Pick = [&](uint32 TargetId)
	{
		Scene.Facts = Good;
		Scene.Facts.TargetId = Scene.Facts.SelectedId = TargetId;
		Scene.Lock.Follow(Scene.Facts, Frame);
		return Scene.Lock.IsLocked();
	};
	TestTrue(TEXT("back on the same enemy the lock is back"), TurnToFriend() && Pick(Good.TargetId));
	Relock();
	for (const uint32 Passed : {11u, 12u})
	{
		Scene.Facts.bHelping = true;
		Scene.Facts.TargetId = Scene.Facts.SelectedId = Passed;
		Scene.Lock.Follow(Scene.Facts, Frame);
		TestFalse(TEXT("nor does the lock move on to one passed straight from the enemy"), Scene.Lock.IsLocked());
	}
	TestTrue(TEXT("back on that enemy it is there again"), Pick(Good.TargetId));
	TurnToFriend();
	for (const uint32 Passed : {Good.TargetId, 11u})
	{
		Scene.Facts.bHelping = true;
		Scene.Facts.TargetId = Scene.Facts.SelectedId = Passed;
		Scene.Facts.bRefused = false;
		Scene.Lock.Follow(Scene.Facts, Frame);
		TestFalse(TEXT("enemies passed on the way to a friend are not locked on"), Scene.Lock.IsLocked());
	}
	TestFalse(TEXT("one still selected as the fight goes on is not locked on"), Pick(11));
	TestTrue(TEXT("and leaves the lock to the enemy of the fight"), Pick(Good.TargetId));
	TestFalse(TEXT("another enemy is not locked on"), !TurnToFriend() || Pick(11));
	TestFalse(TEXT("nor the first one after that"), Pick(Good.TargetId));
	TurnToFriend();
	Scene.Facts.bInCombat = false;
	Scene.Lock.Follow(Scene.Facts, Frame);
	TestFalse(TEXT("nor after the fight"), Pick(Good.TargetId));
	TurnToFriend();
	Scene.Lock.LetGo();
	TestFalse(TEXT("nor once cancelled"), Pick(Good.TargetId));

	FLockScene Automatic;
	Automatic.Facts.bAutomatic = true;
	Automatic.Facts.bInCombat = false;
	Automatic.Lock.Follow(Automatic.Facts, Frame);
	TestFalse(TEXT("the setting does nothing in peace"), Automatic.Lock.IsLocked());
	Automatic.Facts.bInCombat = true;
	Automatic.Lock.Follow(Automatic.Facts, Frame);
	TestTrue(TEXT("and locks on in a fight"), Automatic.Lock.IsLocked());
	Automatic.Lock.Toggle();
	Automatic.Run(1.0f);
	TestFalse(TEXT("let go, it stays so"), Automatic.Lock.IsLocked());
	Automatic.Facts.bInCombat = false;
	Automatic.Lock.Follow(Automatic.Facts, Frame);
	Automatic.Facts.bInCombat = true;
	Automatic.Lock.Follow(Automatic.Facts, Frame);
	TestTrue(TEXT("until the next one"), Automatic.Lock.IsLocked());
	Automatic.Lock.LetGo();
	Automatic.Run(1.0f);
	TestFalse(TEXT("cancel drops the lock and keeps auto lock-on off for the fight"), Automatic.Lock.IsLocked());
	Automatic.Facts.bInCombat = false;
	Automatic.Lock.Follow(Automatic.Facts, Frame);
	Automatic.Lock.LetGo();
	Automatic.Facts.bInCombat = true;
	Automatic.Lock.Follow(Automatic.Facts, Frame);
	TestTrue(TEXT("cancel while unlocked does not suppress the next fight's auto lock-on"), Automatic.Lock.IsLocked());

	const auto May = [](EAcNameplateRelation Relation, bool bPlayer, bool bInCombat)
	{
		FAcNameplate Plate;
		Plate.Relation = Relation;
		Plate.bPlayer = bPlayer;
		return UAcGamepadLockOnDomain::MayLockOn(Plate, bInCombat);
	};
	using EKind = EAcNameplateRelation;
	TestTrue(TEXT("in a fight, whatever can be attacked"), May(EKind::Hostile, false, true) && May(EKind::Hostile, true, true));
	TestFalse(TEXT("and nobody else"), May(EKind::Npc, false, true) || May(EKind::Player, true, true));
	TestTrue(TEXT("in peace, any creature"), May(EKind::Hostile, false, false) && May(EKind::Npc, false, false));
	TestFalse(TEXT("and no player"), May(EKind::Hostile, true, false) || May(EKind::Player, true, false));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadLockOnPlayTest, "Mattekar.Input.Gamepad.LockOn.Play",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadLockOnPlayTest::RunTest(const FString&)
{
	using namespace AcGamepadLockOnTests;
	using Access = FAcBridgeInputTestAccess;
	FScopedGamepadSwitch Switch(true);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	Input->SetCharacterHeadingDeg(90.0f);
	Input->SetCameraYawDeg(90.0f);
	const int32 Move = Access::AddStickBinding(*Input, TEXT("gamepad.move"), EKeys::Gamepad_Left2D);
	const int32 Look = Access::AddStickBinding(*Input, TEXT("gamepad.look"), EKeys::Gamepad_Right2D);
	const int32 LockKey = Access::AddBinding(*Input, TEXT("camera.recenter"), EKeys::Gamepad_RightThumbstick);
	const auto Press = [&]()
	{
		Access::Press(*Input, LockKey);
		Access::Release(*Input, LockKey);
	};
	float Yaw = 0.0f;
	TestTrue(TEXT("the pad may lock on"), Input->CanUseGamepadLockOn());
	Press();
	TestTrue(TEXT("with no target the button recenters"), Input->ConsumeCameraRecenter() && !Input->GetGamepadLockOn().IsLocked());

	const FAcGamepadLockOn::FFacts Facts = FLockScene().Facts;
	Input->GetGamepadLockOn().Follow(Facts, Frame);
	Press();
	TestTrue(TEXT("with one it locks on, and does not"), Input->GetGamepadLockOn().IsLocked() && !Input->ConsumeCameraRecenter());
	Access::PushStick(*Input, Move, FVector2D(1.0, 0.0));
	uint32 Buttons = AC_IN_JUMP;
	const TOptional<float> Heading = Access::TickMoveStick(*Input, Buttons, 0.1f);
	TestTrue(TEXT("the stick circles, a jump with it, facing the target"), Heading && FMath::IsNearlyEqual(*Heading, 90.0f, 0.1f) &&
		Buttons == (Right | AC_IN_RUN | AC_IN_JUMP));
	const float Pitch = Input->GetCameraPitchDeg();
	Access::PushStick(*Input, Look, FVector2D(0.7, 0.7));
	Access::TickLookStick(*Input, 0.1f);
	TestTrue(TEXT("the camera goes to the target, whatever the right stick says"), Input->ConsumeCameraOrbitRotation(Yaw) && Yaw < 0.0f);
	TestTrue(TEXT("and still tilts up with it"), Input->GetCameraPitchDeg() > Pitch);
	const int32 Window = 0;
	Input->GetGamepadCursor().Follow(true, true, {&Window});
	Access::TickLookStick(*Input, 0.1f);
	Buttons = 0;
	TestTrue(TEXT("and waits while a window has the pad"), !Input->ConsumeCameraOrbitRotation(Yaw) &&
		!Access::TickMoveStick(*Input, Buttons, 0.1f) && Input->GetGamepadLockOn().IsLocked());
	Input->GetGamepadCursor().Dismiss();

	Switch.Set(false);
	Access::FollowGamepadSwitch(*Input);
	Access::TickLookStick(*Input, 0.1f);
	TestTrue(TEXT("switched off while locked on, it is gone before the sticks are read, and stays gone"),
		!Input->GetGamepadLockOn().IsLocked() && !Input->ConsumeCameraOrbitRotation(Yaw) &&
		!Input->GetGamepadLockOn().Toggle());
	UAcBridgeInput* Off = NewObject<UAcBridgeInput>(GetTransientPackage());
	Access::SetNativeLobby(*Off, *Lobby);
	Access::SetInWorld(*Off, true);
	Off->SetCharacterHeadingDeg(90.0f);
	Off->SetCameraYawDeg(90.0f);
	const int32 OffKey = Access::AddBinding(*Off, TEXT("camera.recenter"), EKeys::Home);
	TestFalse(TEXT("switched off, nothing may lock on"), Off->CanUseGamepadLockOn());
	FAcGamepadLockOn::FFacts Refused = Facts;
	Refused.bCanLock = false;
	Off->GetGamepadLockOn().Follow(Refused, Frame);
	Access::Press(*Off, OffKey);
	TestTrue(TEXT("a key that recenters still recenters"), Off->ConsumeCameraRecenter() && !Off->GetGamepadLockOn().IsLocked());
	Buttons = AC_IN_RUN | Right;
	Access::TickLookStick(*Off, 0.1f);
	TestTrue(TEXT("and movement and camera are as without it"), !Access::TickMoveStick(*Off, Buttons, 0.1f) &&
		Buttons == (AC_IN_RUN | Right) && !Off->ConsumeCameraOrbitRotation(Yaw));
	return true;
}

#endif
