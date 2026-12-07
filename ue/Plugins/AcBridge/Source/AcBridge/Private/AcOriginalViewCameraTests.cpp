#include "AcOriginalViewCamera.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCameraOrbit.h"
#include "AcOriginalViewCameraControls.h"
#include "Camera/CameraComponent.h"
#include "Misc/AutomationTest.h"
#include "Util/AcRetailCameraMath.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewCameraTest, "Mattekar.Camera.OriginalView.NativePoseAndLens",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewCameraTest::RunTest(const FString&)
{
	const FVector Player(500.0, -1000.0, 25.0);
	FAcOriginalViewCameraControls Controls;
	const auto GetEye = [&Player, &Controls](double Yaw)
	{
		return AcOriginalView::MakeEyeTarget(Player, FRotator(Controls.GetAimPitch(), Yaw, 0.0),
			Controls.GetOffset(), Controls.GetView());
	};
	const FAcOriginalViewEyeTarget Follow = GetEye(-90.0);
	TestTrue(TEXT("Default chase offset, no shoulder"),
		(Follow.Sought.GetLocation() - Player).Equals(FVector(0.0, 275.0, 232.5), 0.1));
	TestTrue(TEXT("Default chase looks at the stock eye pivot"),
		Follow.Sought.GetRotation().GetForwardVector().Equals((Follow.Pivot - Follow.Sought.GetLocation()).GetSafeNormal(), 0.001));

	Controls.SetInHeadView();
	const FTransform First = GetEye(180.0).Sought;
	TestTrue(TEXT("In-head camera stays just ahead of the eyes after turning"),
		(First.GetLocation() - Player).Equals(FVector(-18.0, 0.0, 150.0), 0.1));
	Controls.SetAimPitch(26.565f);
	const FTransform TiltedFirst = GetEye(180.0).Sought;
	TestTrue(TEXT("In-head offset follows the full pitched aim"),
		(TiltedFirst.GetLocation() - Player).Equals(FVector(-16.10, 0.0, 158.05), 0.05));
	Controls.ToggleLookDown();
	const FTransform LookDown = GetEye(90.0).Sought;
	Controls.ToggleMap();
	const FTransform Map = GetEye(180.0).Sought;
	TestTrue(TEXT("Elevated viewpoint follows player heading"),
		(Map.GetLocation() - Player).Equals(FVector(11971.7, 0.0, 43528.4), 1.0));
	TestTrue(TEXT("Look-down seeks the stock near overhead pose"),
		(LookDown.GetLocation() - Player).Equals(FVector(0.0, 18.7, 362.8), 0.1));
	TestTrue(TEXT("Look-down shares the map view's pitch"),
		FMath::IsNearlyEqual(LookDown.Rotator().Pitch, Map.Rotator().Pitch, 0.001));

	UCameraComponent* Camera = NewObject<UCameraComponent>();
	Camera->SetConstraintAspectRatio(false);
	Camera->bOverrideAspectRatioAxisConstraint = true;
	Camera->AspectRatioAxisConstraint = AspectRatio_MaintainXFOV;
	for (const FIntPoint Size : {FIntPoint(1024, 768), FIntPoint(1400, 868)})
	{
		Camera->SetFieldOfView(AcOriginalView::CameraHorizontalFovDeg(Size, AcOriginalView::DefaultGameLensDegrees));
		const float Actual = AcUtil::UeRenderedVerticalFovRadians(*Camera, AspectRatio_MaintainYFOV, Size);
		const float Expected = Size.X == 1024 ? 72.97297f : 59.48827f;
		TestTrue(TEXT("Retail vertical lens survives Unreal aspect conversion"),
			FMath::IsNearlyEqual(FMath::RadiansToDegrees(Actual), Expected, 0.01f));
	}

	// Render.FieldOfView is the game lens: 70 at 1024x768 is 70 / (4/3 - 0.1) vertically.
	const FIntPoint Small(1024, 768);
	Camera->SetFieldOfView(AcOriginalView::CameraHorizontalFovDeg(Small, 70.0f));
	TestTrue(TEXT("A narrower preferred lens narrows the vertical lens"), FMath::IsNearlyEqual(FMath::RadiansToDegrees(
		AcUtil::UeRenderedVerticalFovRadians(*Camera, AspectRatio_MaintainYFOV, Small)), 56.75676f, 0.01f));
	Camera->SetFieldOfView(AcOriginalView::CameraHorizontalFovDeg(FIntPoint(600, 800), 160.0f));
	TestTrue(TEXT("A wide lens on a tall viewport holds below 179 degrees"), FMath::RadiansToDegrees(
		AcUtil::UeRenderedVerticalFovRadians(*Camera, AspectRatio_MaintainYFOV, FIntPoint(600, 800))) <= 179.01f);
	TestEqual(TEXT("The saved lens is read"), AcOriginalView::ParseGameLensDegrees(TEXT(" 75.00 ")), 75.0f);
	TestEqual(TEXT("A missing lens is the default"), AcOriginalView::ParseGameLensDegrees(FString()), 90.0f);
	TestEqual(TEXT("An unreadable lens is the default"), AcOriginalView::ParseGameLensDegrees(TEXT("wide")), 90.0f);
	TestEqual(TEXT("A lens outside the menu's range is the default"),
		AcOriginalView::ParseGameLensDegrees(TEXT("170.00")), 90.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewLocalRigCameraTest, "Mattekar.Camera.OriginalView.LocalRigVisibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewLocalRigCameraTest::RunTest(const FString&)
{
	const FVector Player(500.0, -1000.0, 25.0);
	using AcOriginalView::LocalRigCameraOpacity;
	TestEqual(TEXT("Tufa held camera hides the body"), LocalRigCameraOpacity(Player, Player + FVector(0, 0, 165)), 0.0f);
	TestEqual(TEXT("The in-head offset stays hidden"), LocalRigCameraOpacity(Player, Player + FVector(18, 0, 150)), 0.0f);
	TestTrue(TEXT("An oblique camera uses three-dimensional distance"),
		FMath::IsNearlyEqual(LocalRigCameraOpacity(Player, Player + FVector(-24, 0, 165)), 0.3321f, 0.0001f));
	TestTrue(TEXT("A camera below the eye pivot also fades the body"),
		FMath::IsNearlyEqual(LocalRigCameraOpacity(Player, Player + FVector(0, 0, 120)), 0.4f));
	TestEqual(TEXT("A camera at the outside edge shows an opaque rig"),
		LocalRigCameraOpacity(Player, Player + FVector(0, 0, 195)), 1.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewFollowTest, "Mattekar.Camera.OriginalView.FollowResponse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewFollowTest::RunTest(const FString&)
{
	FAcOriginalViewFollow Follow;
	const FAcOriginalViewStiffness Stiff{0.95f, 0.95f};
	const FTransform Initial(FRotator(0.0, 179.0, 0.0), FVector(100.0, 250.0, 0.0));
	const FTransform Turn(FRotator(0.0, -172.0, 0.0), FVector(400.0, 250.0, 0.0));
	TestTrue(TEXT("The first chase frame starts at the current target"),
		Follow.Update(Initial, 1.0, Stiff).Equals(Initial));

	Follow.SetRealizedPose(FTransform(Initial.GetRotation(), FVector(70.0, 250.0, 0.0)));
	const FTransform FirstStep = Follow.Update(Turn, 1.0 + 1.0 / 30.0, Stiff);
	TestTrue(TEXT("Translation starts at the previously realized viewer"),
		FirstStep.GetLocation().Equals(FVector(174.5, 250.0, 0.0), 0.001));
	TestTrue(TEXT("The stock blend follows the short arc across the yaw seam"),
		FMath::IsNearlyEqual(FirstStep.Rotator().Yaw, -178.15, 0.001));
	TestTrue(TEXT("Extra render frames reuse the last chase result"),
		Follow.Update(Turn, 1.0 + 1.0 / 30.0, Stiff).Equals(FirstStep));

	Follow.SetRealizedPose(FirstStep);
	const FTransform SecondStep = Follow.Update(Turn, 1.0 + 1.0 / 15.0, Stiff);
	TestTrue(TEXT("The viewer continues settling after the target stops"),
		FMath::IsNearlyEqual(SecondStep.Rotator().Yaw, -176.2025, 0.001));
	Follow.SetRealizedPose(Initial);
	const FTransform FromResolved = Follow.Update(Turn, 1.1, Stiff);
	TestTrue(TEXT("Rotation starts at the same realized pose as translation"),
		FMath::IsNearlyEqual(FromResolved.Rotator().Yaw, -178.15, 0.001));
	TestTrue(TEXT("A target change at the same clock keeps the previous result"),
		Follow.Update(Initial, 1.1, Stiff).Equals(FromResolved));
	Follow.Reset();
	TestTrue(TEXT("A cut starts with the new target instead of stale chase history"),
		Follow.Update(Initial, 2.0, Stiff).Equals(Initial));
	const float Soft = AcOriginalView::ParseCameraStiffness(TEXT("0.30"));
	TestTrue(TEXT("Softer stiffness changes the next translation step"),
		FMath::IsNearlyEqual(Follow.Update(Turn, 2.0 + 1.0 / 30.0, {Soft, Soft}).GetLocation().X, 130.0, 0.001));
	TestTrue(TEXT("Full stiffness snaps even during a short callback interval"),
		Follow.Update(Turn, 2.04, {1.0f, 1.0f}).Equals(Turn));
	Follow.Seed(Initial, 3.0);
	TestTrue(TEXT("The first look-mode frame keeps the realized view until the next physics callback"),
		Follow.Update(Turn, 3.0, {1.0f, 0.95f}).Equals(Initial));
	const FTransform InHeadStep = Follow.Update(Turn, 3.0 + 1.0 / 30.0, {1.0f, 0.95f});
	TestTrue(TEXT("Entering in-head snaps translation and blends rotation from the realized viewer"),
		InHeadStep.GetLocation().Equals(Turn.GetLocation()) && FMath::IsNearlyEqual(InHeadStep.Rotator().Yaw, -178.15, 0.001));
	TestEqual(TEXT("An unreadable camera stiffness uses the factory value"),
		AcOriginalView::ParseCameraStiffness(TEXT("stiff")), 0.45f);
	TestEqual(TEXT("Saved adjustment speed is read"), AcOriginalView::ParseCameraAdjustmentSpeed(TEXT("15.00")), 15.0f);
	TestEqual(TEXT("A missing adjustment speed uses the factory value"), AcOriginalView::ParseCameraAdjustmentSpeed(FString()), 40.0f);
	Follow.Reset();
	const TOptional<FVector> Bank(FVector(-0.5, 0.0, 1.0).GetSafeNormal());
	TestTrue(TEXT("A stationary player does not tilt the camera to the contact plane"),
		Follow.GetSlopeOffset(FVector::ZeroVector, Bank, 0.0f, 1.0).IsNearlyZero());
	Follow.Reset();
	TestTrue(TEXT("Retail skips slope alignment for travel along the X axis"),
		Follow.GetSlopeOffset(FVector(2.0, 0.0, 1.0), Bank, 0.0f, 1.0).IsNearlyZero());
	Follow.Reset();
	const TOptional<FVector> NorthBank(FVector(0.0, -0.5, 1.0).GetSafeNormal());
	TestTrue(TEXT("Retail skips slope alignment for travel along the Y axis"),
		Follow.GetSlopeOffset(FVector(0.0, 2.0, 1.0), NorthBank, 90.0f, 1.0).IsNearlyZero());
	Follow.Reset();
	Follow.Update(Initial, 1.0, {0.45f, 0.45f});
	TestTrue(TEXT("Moving on the plane raises the follow pitch toward the bank"),
		FMath::IsNearlyEqual(Follow.GetSlopeOffset(FVector(2.0, 0.1, 1.0), Bank, 0.0f, 1.04).Y, 26.565f, 0.001f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewArrivalReplayTest, "Mattekar.Camera.OriginalView.ArrivalReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewArrivalReplayTest::RunTest(const FString&)
{
	// First five distinct manager samples after the Tufa arrival, relative to
	// the last update before the position message.
	struct FSample
	{
		double Elapsed;
		double RadiusCm;
	};
	const FSample Samples[] = {{0.03791249, 99.04796}, {0.07412410, 159.57760}, {0.11013401, 199.06124},
		{0.14688349, 225.57701}, {0.18208557, 242.10610}};
	const FVector Destination(19200.0, -19200.0, 500.0);
	const FTransform Target(FRotator(-16.7, 0.0, 0.0), Destination + FVector(-275.0, 0.0, 232.5));
	const FAcOriginalViewStiffness Stiffness{0.95f, 0.95f};
	FAcOriginalViewFollow Follow;
	Follow.Seed(FTransform(FVector(400.0, 500.0, 0.0)), 1.0);
	Follow.ResetPosition(FTransform(Destination));
	for (const FSample& Sample : Samples)
	{
		const FTransform Sought = Follow.Update(Target, 1.0 + Sample.Elapsed, Stiffness);
		const double Radius = FVector::Dist2D(Destination, Sought.GetLocation());
		TestTrue(TEXT("The stock clock moves the viewer outward from the destination within one millimeter"),
			FMath::IsNearlyEqual(Radius, Sample.RadiusCm, 0.10));
		Follow.SetRealizedPose(Sought);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewModeReplayTest, "Mattekar.Camera.OriginalView.ModeReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewModeReplayTest::RunTest(const FString&)
{
	// First camera-manager update after each edge in the stationary Rithwic stock take.
	// Origins below are stock south/north and height, in metres, relative to the player.
	struct FSample
	{
		double Elapsed;
		double PriorY;
		double PriorZ;
		double PriorHalfPitchSin;
		double PriorHalfPitchCos;
		double SoughtY;
		double SoughtZ;
		double SoughtHalfPitchSin;
		double SoughtHalfPitchCos;
	};
	const auto ToPitch = [](double Sin, double Cos) { return FMath::RadiansToDegrees(2.0 * FMath::Atan2(Sin, Cos)); };
	FAcOriginalViewCameraControls Controls;
	Controls.SetStiffnessPreference(0.95f);
	const auto CheckSample = [this, &Controls, &ToPitch](const TCHAR* Description, const FSample& Sample)
	{
		FAcOriginalViewFollow Follow;
		Follow.Seed(FTransform(FRotator(ToPitch(Sample.PriorHalfPitchSin, Sample.PriorHalfPitchCos), -90.0, 0.0),
			FVector(0.0, -100.0 * Sample.PriorY, 100.0 * Sample.PriorZ)), 1.0);
		const FAcOriginalViewEyeTarget Target = AcOriginalView::MakeEyeTarget(FVector::ZeroVector,
			FRotator(Controls.GetAimPitch(), -90.0, 0.0), Controls.GetOffset(), Controls.GetView());
		const FTransform Sought = Follow.Update(Target.Sought, 1.0 + Sample.Elapsed, Controls.GetStiffness());
		const double PositionError = FVector::Distance(Sought.GetLocation(), FVector(0.0, -100.0 * Sample.SoughtY, 100.0 * Sample.SoughtZ));
		const double PitchError = FMath::Abs(Sought.Rotator().Pitch - ToPitch(Sample.SoughtHalfPitchSin, Sample.SoughtHalfPitchCos));
		TestTrue(*FString::Printf(TEXT("%s: %.4f cm and %.5f deg error"), Description, PositionError, PitchError),
			PositionError <= 0.2 && PitchError <= 0.01);
	};
	Controls.SetInHeadView();
	CheckSample(TEXT("In-head entrance"), {0.03587412834, -2.75102234, 2.32518387, -0.145213261, 0.989400387,
		0.17999268, 1.5, -0.095915943, 0.995389462});
	Controls.SetAimPitch(26.565051f);
	Controls.ToggleLookDown();
	CheckSample(TEXT("Look-down from tilted in-head"), {0.03570455313, 0.16099548, 1.58049774, 0.229601130, 0.973284781,
		0.16993713, 2.27491951, -0.067311488, 0.997731984});
	Controls.ToggleMap();
	CheckSample(TEXT("Map upgrade"), {0.03429889679, 0.18733215, 3.62687683, -0.604820490, 0.796361864,
		-119.71708679, 435.28378868, -0.605126500, 0.796129346});
	Controls.ToggleMap();
	TestTrue(TEXT("Map restores the in-head target saved before look-down"), Controls.GetView() == EAcCameraView::FirstPerson);
	CheckSample(TEXT("Map exit"), {0.03829604387, -119.72274017, 435.27966881, -0.605126500, 0.796129346,
		0.16099548, 1.58049774, 0.229752913, 0.973249018});
	Controls.SetInHeadView();
	Controls.SetDefaultView();
	CheckSample(TEXT("Restore default"), {0.03619390726, 0.17999268, 1.5, 0.0, 1.0,
		-0.82746887, 1.78367043, -0.050086636, 0.998744905});
	Controls.ToggleMap();
	TestEqual(TEXT("Entering map snaps translation"), Controls.GetStiffness().Translation, 1.0f);
	TestEqual(TEXT("Entering map snaps rotation"), Controls.GetStiffness().Rotation, 1.0f);
	Controls.SetStiffnessPreference(0.65f);
	TestEqual(TEXT("The retail preference callback applies to the current map offset"), Controls.GetStiffness().Translation, 0.65f);
	TestEqual(TEXT("The preference callback updates map rotation too"), Controls.GetStiffness().Rotation, 0.65f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewZoomReplayTest, "Mattekar.Camera.OriginalView.ZoomReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewZoomReplayTest::RunTest(const FString&)
{
	constexpr double FrameSeconds = 1.0 / 14.78672981262207;
	constexpr float Speed = 50.0f;
	FAcOriginalViewCameraControls Controls;
	Controls.SetStiffnessPreference(0.95f);
	for (int32 Frame = 0; Frame < 20; ++Frame)
	{
		Controls.ObserveFrame(0.01f);
	}
	Controls.ObserveFrame(0.10f);
	TestTrue(TEXT("A slow new frame does not yet change the 20-frame estimate"),
		FMath::IsNearlyEqual(Controls.GetZoomFrameSeconds(0.0), 0.01, 0.000001));
	Controls.ObserveFrame(0.01f);
	TestTrue(TEXT("The next estimate includes the slow frame and drops the oldest"),
		FMath::IsNearlyEqual(Controls.GetZoomFrameSeconds(0.0), 0.0145, 0.000001));
	const auto Wheel = [&Controls](EAcCameraZoom Direction, double Now)
	{
		Controls.SetZoom(Direction, true, Now, FrameSeconds, Speed);
		Controls.ReleaseZoom(Direction);
	};
	const auto CheckOffset = [this, &Controls](const TCHAR* Description, double Y, double Z)
	{
		TestTrue(Description, Controls.GetOffset().Equals(FVector(Y * 100.0, 0.0, Z * 100.0), 0.001));
	};
	Wheel(EAcCameraZoom::Farther, 310455906.0345388);
	CheckOffset(TEXT("One outward wheel message"), -4.609775543, 1.382932782);
	Wheel(EAcCameraZoom::Farther, 310455906.6879438);
	CheckOffset(TEXT("One double-magnitude message is also one stock step"), -7.727283955, 2.318185329);
	Wheel(EAcCameraZoom::Closer, 310455907.336228);
	CheckOffset(TEXT("Inward wheel message"), -2.501460552, 0.750438154);
	Controls.SetZoom(EAcCameraZoom::Closer, true, 310455907.98793358, FrameSeconds, Speed);
	CheckOffset(TEXT("The press applies its step before the first held callback"), -0.809767663, 0.242930293);
	const double HeldTimes[] = {310455907.9935739, 310455907.99944329, 310455908.00408959, 310455908.00973886,
		310455908.0142917, 310455908.0183782, 310455908.02342409, 310455908.02873331, 310455908.03345686, 310455908.03890878};
	for (const double Now : HeldTimes)
	{
		Controls.UpdateZoom(Now, FrameSeconds, Speed);
	}
	CheckOffset(TEXT("The held callback approaches the minimum"), -0.479803056, 0.143940955);
	Controls.UpdateZoom(310455908.04360169, FrameSeconds, Speed);
	CheckOffset(TEXT("The rejected next offset keeps the complete prior vector"), -0.479803056, 0.143940955);
	Controls.ReleaseZoom(EAcCameraZoom::Closer);
	Controls.SetInHeadView();
	Controls.SetAimPitch(26.565051f);
	Wheel(EAcCameraZoom::Closer, 310455911.14004767);
	TestTrue(TEXT("Wheel in leaves the camera in-head"), Controls.GetView() == EAcCameraView::FirstPerson);
	Wheel(EAcCameraZoom::Farther, 310455911.78442436);
	CheckOffset(TEXT("First outward step selects the canonical close vector"), -0.600000024, 0.5);
	const auto GetPitch = [&Controls]()
	{
		return AcOriginalView::MakeEyeTarget(FVector::ZeroVector, FRotator(Controls.GetAimPitch(), -90.0, 0.0),
			Controls.GetOffset(), Controls.GetView()).Sought.Rotator().Pitch;
	};
	Controls.SetZoom(EAcCameraZoom::Farther, false, 310455912.434619, FrameSeconds, Speed, 2.0f);
	CheckOffset(TEXT("Close zoom accepts its full vector"), -0.840000033, 0.699999988);
	TestTrue(TEXT("The close target keeps the upward aim"), FMath::IsNearlyEqual(GetPitch(), 26.565, 0.01));
	Controls.SetZoom(EAcCameraZoom::Farther, false, 310455913.0846864, FrameSeconds, Speed, 0.4f);
	CheckOffset(TEXT("The next outward step crosses the pivot-facing threshold"), -0.907200038, 0.755999982);
	TestTrue(TEXT("Above the threshold it looks back toward the pivot"), FMath::IsNearlyEqual(GetPitch(), -13.241, 0.1));
	Controls.SetZoom(EAcCameraZoom::Closer, false, 310455913.7349068, FrameSeconds, Speed, 2.5f);
	CheckOffset(TEXT("The reciprocal closer extent restores the close vector"), -0.834624052, 0.695519984);
	TestTrue(TEXT("Shrinking the vector restores the retained pitch"), FMath::IsNearlyEqual(GetPitch(), 26.565, 0.01));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewMouseInputTest, "Mattekar.Camera.OriginalView.MouseInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewMouseInputTest::RunTest(const FString&)
{
	constexpr double FrameSeconds = 0.05;
	constexpr float AdjustmentSpeed = 40.0f;
	FAcOriginalViewMouseInput Input;
	for (int32 Index = 0; Index < 5; ++Index)
	{
		TestTrue(TEXT("the first five samples are withheld"),
			Input.Accept(FVector2f(8.0f, 2.0f), 1.0 + Index * FrameSeconds, 0.70f, 0.0f, false, true,
				FrameSeconds, AdjustmentSpeed).IsNearlyZero());
	}
	Input.Queue(FVector2f(6.0f, 3.0f));
	Input.Queue(FVector2f(2.0f, -3.0f));
	const FVector2f Counts = Input.Poll(1.25).Get(FVector2f::ZeroVector);
	TestEqual(TEXT("all raw moves are coalesced into one poll"), Counts, FVector2f(8.0f, 0.0f));
	const FVector2f Sixth = Input.Accept(Counts, 1.25, 0.70f, 0.0f, false, true, FrameSeconds, AdjustmentSpeed);
	TestTrue(TEXT("a zero vertical sample does not interrupt horizontal qualification"),
		FMath::IsNearlyEqual(Sixth.X, 8.0f * 0.70f / 15.0f) && Sixth.Y == 0.0f);
	TestTrue(TEXT("the turn uses twice the signed extent as its raw motion rate"),
		FMath::IsNearlyEqual(Input.GetTurnRate(), -2.0f * Sixth.X));
	TestFalse(TEXT("a quiet poll inside the idle window has no sample"), Input.Poll(1.44).IsSet());
	const TOptional<FVector2f> Idle = Input.Poll(1.46);
	TestTrue(TEXT("a quiet poll past the idle window emits zero"), Idle.IsSet() && Idle.GetValue().IsZero());
	Input.Accept(Idle.Get(FVector2f::ZeroVector), 1.46, 0.70f, 0.0f, false, true, FrameSeconds, AdjustmentSpeed);
	TestEqual(TEXT("the zero sample stops the turn"), Input.GetTurnRate(), 0.0f);
	TestTrue(TEXT("mouse steering must qualify again after idling"),
		Input.Accept(FVector2f(96.0f, 120.0f), 1.47, 0.70f, 0.0f, true, true, FrameSeconds, AdjustmentSpeed).IsNearlyZero());
	for (int32 Index = 1; Index <= 5; ++Index)
	{
		Input.Accept(FVector2f(96.0f, 120.0f), 1.47 + Index * FrameSeconds, 0.70f, 0.0f, true, true,
			FrameSeconds, AdjustmentSpeed);
	}
	TestEqual(TEXT("a large inverted sample reaches the 1.5 rate cap in the opposite direction"),
		Input.GetTurnRate(), 1.5f);
	Input.Begin(1.73);
	TestEqual(TEXT("a new gesture starts with no lingering turn"), Input.GetTurnRate(), 0.0f);
	TestFalse(TEXT("a new press restarts the quiet time even after the prior hold went idle"), Input.Poll(1.92).IsSet());
	TestTrue(TEXT("an unmoved hold starts emitting idle samples after a new quiet window"), Input.Poll(1.94).IsSet());

	for (int32 Index = 0; Index < 6; ++Index)
	{
		Input.Accept(FVector2f(60.0f, 60.0f), 1.74 + Index * FrameSeconds, 0.25f, 0.0f, false, true,
			FrameSeconds, 5.0f);
	}
	TestTrue(TEXT("an exact unit extent uses time and adjustment speed"),
		FMath::IsNearlyEqual(Input.GetTurnRate(), -0.5f));

	FAcOriginalViewMouseInput Unsteered;
	Unsteered.Begin(3.0);
	const FVector2f Diagonal(8.0f, 2.0f);
	for (int32 Index = 0; Index < 6; ++Index)
	{
		Unsteered.Queue(Diagonal);
		const double Now = 3.0 + Index * FrameSeconds;
		const FVector2f Qualifying = Unsteered.Accept(Unsteered.Poll(Now).Get(FVector2f::ZeroVector), Now,
			0.25f, 0.0f, false, false, FrameSeconds, AdjustmentSpeed);
		TestEqual(TEXT("an unsteered drag qualifies both axes on sample six"), Qualifying.IsZero(), Index < 5);
	}
	const TOptional<FVector2f> UnsteeredIdle = Unsteered.Poll(3.47);
	TestTrue(TEXT("unsteered drag emits idle zero"), UnsteeredIdle.IsSet() && UnsteeredIdle.GetValue().IsZero());
	Unsteered.Accept(UnsteeredIdle.Get(FVector2f::ZeroVector), 3.47, 0.25f, 0.0f, false, false,
		FrameSeconds, AdjustmentSpeed);
	for (int32 Index = 0; Index < 6; ++Index)
	{
		const FVector2f Qualifying = Unsteered.Accept(Diagonal, 3.48 + Index * FrameSeconds,
			0.25f, 0.0f, false, false, FrameSeconds, AdjustmentSpeed);
		TestEqual(TEXT("unsteered axes qualify again after idle"), Qualifying.IsZero(), Index < 5);
	}

	FAcOriginalViewMouseInput Smoothed;
	for (int32 Index = 0; Index < 5; ++Index)
	{
		Smoothed.Accept(FVector2f(15.0f, 0.0f), 2.0 + Index * FrameSeconds, 1.0f, 0.8f, false, false,
			FrameSeconds, AdjustmentSpeed);
	}
	const FVector2f AfterReversal = Smoothed.Accept(FVector2f(-15.0f, 0.0f), 2.25, 1.0f, 0.8f, false, false,
		FrameSeconds, AdjustmentSpeed);
	TestTrue(TEXT("smoothing blends the recent direction into a reversal"),
		FMath::IsNearlyEqual(AfterReversal.X, -0.2f, 0.0001f));
	const FVector2f AfterGap = Smoothed.Accept(FVector2f(-30.0f, 0.0f), 2.51, 1.0f, 0.8f, false, false,
		FrameSeconds, AdjustmentSpeed);
	TestEqual(TEXT("the filter drops its old direction after a quarter second"), AfterGap.X, -2.0f);
	Smoothed.Accept(FVector2f::ZeroVector, 2.73, 1.0f, 0.8f, false, false, FrameSeconds, AdjustmentSpeed);
	const FVector2f AfterIdle = Smoothed.Accept(FVector2f(15.0f, 0.0f), 2.78, 1.0f, 0.8f, false, false,
		FrameSeconds, AdjustmentSpeed);
	TestTrue(TEXT("an unsteered idle sample refreshes and decays the smoothing history"),
		FMath::IsNearlyEqual(AfterIdle.X, 0.28f, 0.0001f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewMouseOffsetTest, "Mattekar.Camera.OriginalView.MouseOffset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewMouseOffsetTest::RunTest(const FString&)
{
	FVector Offset = FAcOriginalViewCameraControls().GetOffset();
	const FVector InitialOffset = Offset;
	TestTrue(TEXT("a 24-count steering sample lowers the default offset by the measured first step"),
		AcOriginalView::TryMouseElevation(Offset, -0.8) &&
		Offset.Equals(FVector(-276.1251, 0.0, 78.6524), 0.001));
	TestTrue(TEXT("raising over the pivot keeps the previous offset"),
		!AcOriginalView::TryMouseElevation(Offset, 90.0) && FMath::IsNearlyEqual(Offset.Z, 78.6524, 0.001));
	TestTrue(TEXT("the lower bound uses horizontal distance at negative elevation"),
		!AcOriginalView::TryMouseElevation(Offset, -85.0) && FMath::IsNearlyEqual(Offset.Z, 78.6524, 0.001));
	TestTrue(TEXT("vertical adjustment preserves the spherical radius"),
		FMath::IsNearlyEqual(Offset.Size(), InitialOffset.Size()));
	const FRotator Aim(0.0, 45.0, 0.0);
	const FVector Player = FVector::ZeroVector;
	TestTrue(TEXT("the default offset aims at the pivot"),
		AcOriginalView::MakeFollowEyeTarget(Player, Aim, InitialOffset).Sought.Rotator().Pitch < -16.0);
	AcOriginalView::TryMouseElevation(Offset, -0.8);
	TestTrue(TEXT("the next lower step uses forward aim inside the offset band"),
		AcOriginalView::MakeFollowEyeTarget(Player, Aim, Offset).Sought.Rotator().Equals(Aim));
	return true;
}
#endif
