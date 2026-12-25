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
	static constexpr uint32 Toward = AC_IN_FORWARD;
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
		/** The buttons of a full push Degrees clockwise from up. */
		uint32 Push(double Degrees)
		{
			const double Radians = FMath::DegreesToRadians(Degrees);
			return Lock.Move({FMath::Sin(Radians), FMath::Cos(Radians)}, 90.0f, Frame).Get({}).Buttons & ~AC_IN_RUN;
		}

		FAcGamepadLockOn Lock;
		FAcGamepadLockOn::FFacts Facts;
		float Camera = 0.0f;
		float LastTurn = 0.0f;
		float MostTurn = 0.0f;
		float MostChange = 0.0f;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadLockOnStickTest, "Mattekar.Input.Gamepad.LockOn.Stick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadLockOnStickTest::RunTest(const FString&)
{
	using namespace AcGamepadLockOnTests;
	FLockScene Scene;
	Scene.Lock.Follow(Scene.Facts, Frame);
	TestFalse(TEXT("nothing locked, the stick is the camera's"), Scene.Lock.Move({1.0, 0.0}, 0.0f, Frame).IsSet());
	TestTrue(TEXT("locked"), Scene.Lock.Toggle());
	TestFalse(TEXT("a resting stick sends nothing"), Scene.Lock.Move(FVector2D::ZeroVector, 0.0f, Frame).IsSet());
	const auto Rest = [&Scene]() { Scene.Lock.Move(FVector2D::ZeroVector, 0.0f, Frame); };

	TestEqual(TEXT("up walks to it"), Scene.Push(0.0), Toward);
	Rest();
	TestEqual(TEXT("down backs away"), Scene.Push(180.0), uint32(AC_IN_BACKWARD));
	Rest();
	TestEqual(TEXT("left circles"), Scene.Push(-90.0), uint32(AC_IN_STRAFE_LEFT));
	Rest();
	TestEqual(TEXT("and between does both"), Scene.Push(45.0), Toward | Right);
	Rest();
	TestEqual(TEXT("back too"), Scene.Push(-135.0), uint32(AC_IN_BACKWARD | AC_IN_STRAFE_LEFT));

	Rest();
	TestEqual(TEXT("a thumb a little high still only circles"), Scene.Push(66.0), Right);
	int32 Changes = 0;
	uint32 Last = Right;
	for (int32 Step = 0; Step < 60; ++Step)
	{
		const uint32 Now = Scene.Push(Step % 2 ? 50.0 : 62.0);
		Changes += Now != Last;
		Last = Now;
	}
	TestEqual(TEXT("and drifting over the edge does not flicker"), Changes, 0);
	TestEqual(TEXT("a clear turn toward the target does go to it"), Scene.Push(40.0), Toward | Right);
	TestEqual(TEXT("and takes as clear a one back"), Scene.Push(58.0), Toward | Right);
	TestEqual(TEXT("to circle again"), Scene.Push(70.0), Right);

	TestEqual(TEXT("a stick springing back keeps its way"),
		Scene.Lock.Move({0.02, 0.2}, 0.0f, Frame).Get({}).Buttons & ~AC_IN_RUN, Right);
	Rest();
	TestFalse(TEXT("and one just leaving its middle waits to be sure"), Scene.Lock.Move({0.05, 0.1}, 0.0f, Frame).IsSet());
	Rest();
	TOptional<FAcGamepadLockOn::FMove> Move;
	for (int32 Step = 0; Step < 30; ++Step)
	{
		Move = Scene.Lock.Move({0.4, 0.0}, Move ? Move->HeadingDeg : 0.0f, Frame);
	}
	TestTrue(TEXT("a light push walks"), Move && Move->Buttons == Right);
	TestEqual(TEXT("facing the target"), Move.Get({}).HeadingDeg, 90.0f, 0.1f);
	Move = Scene.Lock.Move({1.0, 0.0}, 90.0f, Frame);
	TestTrue(TEXT("a full one runs"), Move && (Move->Buttons & AC_IN_RUN));
	Scene.Lock.Pause();
	const TOptional<FAcGamepadLockOn::FMove> Again = Scene.Lock.Move({0.55, 0.0}, 90.0f, Frame);
	TestTrue(TEXT("a run does not outlast a window that had the sticks"), Again && !(Again->Buttons & AC_IN_RUN));
	Scene.Facts.Offset = FVector(0.0, 300.0, 0.0);
	Scene.Lock.Follow(Scene.Facts, Frame);
	Move = Scene.Lock.Move({1.0, 0.0}, 90.0f, Frame);
	TestTrue(TEXT("the heading goes after the target, no faster than the stick turns the character"),
		Move && Move->HeadingDeg > 90.0f && Move->HeadingDeg <= 90.0f + 720.0f * Frame + 0.1f);
	return true;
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
	Scene.Lock.Toggle();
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
	Access::PushStick(*Input, Look, FVector2D(1.0, 0.0));
	Access::TickLookStick(*Input, 0.1f);
	TestTrue(TEXT("the camera goes to the target, whatever the right stick says"), Input->ConsumeCameraOrbitRotation(Yaw) && Yaw < 0.0f);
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
