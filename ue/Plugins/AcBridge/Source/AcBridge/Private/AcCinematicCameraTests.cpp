#include "AcCinematicPath.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcBridgeInput.h"
#include "AcCinematicCameraDomain.h"
#include "Util/AcConsoleVariableOverride.h"

#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#include <limits>

static FAcCinematicPath ParseCinematicPathForTest(FAutomationTestBase& Test, const TCHAR* Json)
{
	FAcCinematicPath Path;
	FString Error;
	const bool bParsed = FAcCinematicPath::Parse(Json, Path, Error);
	Test.TestTrue(FString::Printf(TEXT("Valid path parses (%s)"), *Error), bParsed);
	return Path;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCinematicPathTest,
	"Mattekar.Camera.Cinematic.Path",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCinematicPathTest::RunTest(const FString&)
{
	// Keyframes pass through their positions at their times (world anchor: absolute cm).
	const FAcCinematicPath Keyframes = ParseCinematicPathForTest(*this, TEXT(R"({
		"version": 1, "move": "keyframes", "ease": "linear", "fov_deg": 50,
		"keyframes": [
			{"t": 0, "camera_absolute_cm": [1000, 2000, 300], "rotation_pitch_yaw_roll": [-10, 0, 0]},
			{"t": 2, "camera_absolute_cm": [1400, 2600, 340], "rotation_pitch_yaw_roll": [-20, 90, 0], "fov_degrees": 40},
			{"t": 5, "camera_absolute_cm": [900, 3100, 500], "rotation_pitch_yaw_roll": [-5, 180, 0]}
		]})"));
	TestEqual(TEXT("Duration defaults to the last keyframe"), Keyframes.DurationSeconds, 5.0);
	const FTransform Identity = FTransform::Identity;
	TestTrue(TEXT("First keyframe position at t=0"),
		AcEvaluateCinematicPath(Keyframes, 0.0, Identity, nullptr).Location.Equals(FVector(1000, 2000, 300), 0.01));
	const FAcCinematicPose Middle = AcEvaluateCinematicPath(Keyframes, 2.0, Identity, nullptr);
	TestTrue(TEXT("Middle keyframe position at its t"), Middle.Location.Equals(FVector(1400, 2600, 340), 0.01));
	TestTrue(TEXT("Middle keyframe rotation at its t"), Middle.Rotation.Equals(FRotator(-20, 90, 0), 0.01));
	TestEqual(TEXT("Keyframe FOV at its t"), Middle.FovDeg, 40.0f);
	TestEqual(TEXT("Keyframe FOV defaults to the path FOV"),
		AcEvaluateCinematicPath(Keyframes, 0.0, Identity, nullptr).FovDeg, 50.0f);
	TestTrue(TEXT("Last keyframe position at its t"),
		AcEvaluateCinematicPath(Keyframes, 5.0, Identity, nullptr).Location.Equals(FVector(900, 3100, 500), 0.01));
	TestTrue(TEXT("The end holds the last pose"),
		AcEvaluateCinematicPath(Keyframes, 30.0, Identity, nullptr).Location.Equals(FVector(900, 3100, 500), 0.01));
	TestTrue(TEXT("The path is finished at its end"), Keyframes.IsFinishedAt(5.0) && !Keyframes.IsFinishedAt(4.9));
	const FVector Between = AcEvaluateCinematicPath(Keyframes, 1.0, Identity, nullptr).Location;
	TestTrue(TEXT("Between keyframes the spline moves off both ends"),
		!Between.Equals(FVector(1000, 2000, 300), 1.0) && !Between.Equals(FVector(1400, 2600, 340), 1.0));
	// The keys are 2 s then 3 s apart: the camera keeps its speed through the shared key.
	const double Step = 0.001;
	const FVector Before = (AcEvaluateCinematicPath(Keyframes, 2.0, Identity, nullptr).Location -
		AcEvaluateCinematicPath(Keyframes, 2.0 - Step, Identity, nullptr).Location) / Step;
	const FVector After = (AcEvaluateCinematicPath(Keyframes, 2.0 + Step, Identity, nullptr).Location -
		AcEvaluateCinematicPath(Keyframes, 2.0, Identity, nullptr).Location) / Step;
	TestTrue(TEXT("Velocity is continuous through a key between unequal spans"),
		Before.Equals(After, Before.Size() * 0.01));
	const FVector Look(1200, 2400, 100);
	const FAcCinematicPose Aimed = AcEvaluateCinematicPath(Keyframes, 1.0, Identity, &Look);
	TestTrue(TEXT("A look-at overrides keyframe rotation"),
		Aimed.Rotation.Vector().Equals((Look - Aimed.Location).GetSafeNormal(), 0.001));

	// One keyframe is a static framing that is finished immediately.
	const FAcCinematicPath Still = ParseCinematicPathForTest(*this, TEXT(R"({"version": 1, "move": "keyframes",
		"keyframes": [{"t": 0, "camera_absolute_cm": [1, 2, 3], "rotation_pitch_yaw_roll": [0, 45, 0]}]})"));
	TestTrue(TEXT("One keyframe holds its pose"),
		AcEvaluateCinematicPath(Still, 3.0, Identity, nullptr).Location.Equals(FVector(1, 2, 3), 0.01));
	TestTrue(TEXT("One keyframe is finished at once"), Still.IsFinishedAt(0.0));

	// Ease.
	TestEqual(TEXT("in_out starts at 0"), AcCinematicEase(EAcCinematicEase::InOut, 0.0), 0.0);
	TestEqual(TEXT("in_out is 0.5 at the middle"), AcCinematicEase(EAcCinematicEase::InOut, 0.5), 0.5);
	TestEqual(TEXT("in_out ends at 1"), AcCinematicEase(EAcCinematicEase::InOut, 1.0), 1.0);
	TestTrue(TEXT("in starts slow and out starts fast"),
		AcCinematicEase(EAcCinematicEase::In, 0.25) < 0.25 && AcCinematicEase(EAcCinematicEase::Out, 0.25) > 0.25);

	// The same character-relative orbit under two anchor yaws is the same shot rotated by the yaw delta.
	const FAcCinematicPath Orbit = ParseCinematicPathForTest(*this, TEXT(R"({"version": 1, "move": "orbit",
		"duration_s": 10, "ease": "in_out", "anchor": {"kind": "player"},
		"orbit": {"radius_cm": 400, "height_cm": 160, "start_yaw_deg": 30, "sweep_deg": 90,
			"look_at_offset_cm": [0, 0, 150]}})"));
	const FVector Root(5000, -2000, 100);
	const FTransform FacingA(FRotator(0, 10, 0), Root);
	const FTransform FacingB(FRotator(0, 100, 0), Root);
	for (double Elapsed = 0.0; Elapsed <= 10.0; Elapsed += 2.5)
	{
		const FAcCinematicPose PoseA = AcEvaluateCinematicPath(Orbit, Elapsed, FacingA, nullptr);
		const FAcCinematicPose PoseB = AcEvaluateCinematicPath(Orbit, Elapsed, FacingB, nullptr);
		const FVector LocalA = PoseA.Location - Root;
		const FVector LocalB = PoseB.Location - Root;
		TestTrue(TEXT("Orbit position rotates with the anchor yaw"),
			FRotator(0, 90, 0).RotateVector(LocalA).Equals(LocalB, 0.01));
		TestTrue(TEXT("Orbit keeps its radius"), FMath::IsNearlyEqual(LocalA.Size2D(), 400.0, 0.01));
		TestTrue(TEXT("Orbit keeps its height"), FMath::IsNearlyEqual(LocalA.Z, 160.0, 0.01));
		TestTrue(TEXT("Orbit aims at the look-at offset"),
			PoseA.Rotation.Vector().Equals((Root + FVector(0, 0, 150) - PoseA.Location).GetSafeNormal(), 0.001));
	}
	TestTrue(TEXT("Orbit yaw 0 is the character's front"),
		(AcEvaluateCinematicPath(ParseCinematicPathForTest(*this, TEXT(R"({"version": 1, "move": "orbit",
			"duration_s": 1, "orbit": {"start_yaw_deg": 0, "sweep_deg": 0}})")), 0.0, FacingA, nullptr).Location - Root)
			.GetSafeNormal2D().Equals(FacingA.GetRotation().GetForwardVector(), 0.001));

	// Follow lag converges on its target without overshoot, at any frame rate.
	const FVector Target(1000, 0, 0);
	FVector Current{FVector::ZeroVector};
	double Previous = 0.0;
	bool bMonotonic = true;
	for (int32 Frame = 0; Frame < 300; ++Frame)
	{
		Current = AcCinematicFollowSmooth(Current, Target, 0.6, 1.0 / 60.0);
		bMonotonic &= Current.X >= Previous && Current.X <= Target.X;
		Previous = Current.X;
	}
	TestTrue(TEXT("Follow lag never overshoots"), bMonotonic);
	TestTrue(TEXT("Follow lag converges"), Current.Equals(Target, 1.0));
	const FVector OneStep = AcCinematicFollowSmooth(FVector::ZeroVector, Target, 0.6, 0.1);
	const FVector TwoSteps = AcCinematicFollowSmooth(
		AcCinematicFollowSmooth(FVector::ZeroVector, Target, 0.6, 0.05), Target, 0.6, 0.05);
	TestTrue(TEXT("Follow lag is frame-rate independent"), OneStep.Equals(TwoSteps, 0.001));
	TestTrue(TEXT("Zero lag snaps"), AcCinematicFollowSmooth(FVector::ZeroVector, Target, 0.0, 0.016).Equals(Target));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCinematicParseTest,
	"Mattekar.Camera.Cinematic.Parse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCinematicParseTest::RunTest(const FString&)
{
	struct FRejectCase
	{
		const TCHAR* Name;
		const TCHAR* Json;
	};
	const FRejectCase Cases[] = {
		{TEXT("wrong version"), TEXT(R"({"version": 2, "move": "keyframes",
			"keyframes": [{"t": 0, "camera_absolute_cm": [0, 0, 0]}]})")},
		{TEXT("missing version"), TEXT(R"({"move": "keyframes", "keyframes": [{"t": 0, "camera_absolute_cm": [0, 0, 0]}]})")},
		{TEXT("unknown move"), TEXT(R"({"version": 1, "move": "dolly", "duration_s": 2})")},
		{TEXT("unknown ease"), TEXT(R"({"version": 1, "move": "orbit", "duration_s": 2, "ease": "bounce"})")},
		{TEXT("non-increasing keyframe t"), TEXT(R"({"version": 1, "move": "keyframes", "keyframes": [
			{"t": 0, "camera_absolute_cm": [0, 0, 0]}, {"t": 2, "camera_absolute_cm": [1, 0, 0]},
			{"t": 2, "camera_absolute_cm": [2, 0, 0]}]})")},
		{TEXT("empty keyframes"), TEXT(R"({"version": 1, "move": "keyframes", "keyframes": []})")},
		{TEXT("no keyframes"), TEXT(R"({"version": 1, "move": "keyframes"})")},
		{TEXT("non-finite number"), TEXT(R"({"version": 1, "move": "keyframes",
			"keyframes": [{"t": 0, "camera_absolute_cm": [1e999, 0, 0]}]})")},
		{TEXT("short vector"), TEXT(R"({"version": 1, "move": "keyframes", "keyframes": [{"t": 0, "camera_absolute_cm": [0, 0]}]})")},
		{TEXT("world keyframe without camera_absolute_cm"), TEXT(R"({"version": 1, "move": "keyframes",
			"keyframes": [{"t": 0, "offset_cm": [0, 0, 0]}]})")},
		{TEXT("keyframes past duration"), TEXT(R"({"version": 1, "move": "keyframes", "duration_s": 1,
			"keyframes": [{"t": 0, "camera_absolute_cm": [0, 0, 0]}, {"t": 2, "camera_absolute_cm": [1, 0, 0]}]})")},
		{TEXT("orbit without duration"), TEXT(R"({"version": 1, "move": "orbit"})")},
		{TEXT("orbit around the world origin"), TEXT(R"({"version": 1, "move": "orbit", "duration_s": 2,
			"anchor": {"kind": "world"}})")},
		{TEXT("unknown anchor"), TEXT(R"({"version": 1, "move": "orbit", "duration_s": 2, "anchor": {"kind": "moon"}})")},
		{TEXT("not JSON"), TEXT("version 1")},
	};
	for (const FRejectCase& Case : Cases)
	{
		FAcCinematicPath Path;
		FString Error;
		TestFalse(FString::Printf(TEXT("Rejects %s"), Case.Name), FAcCinematicPath::Parse(Case.Json, Path, Error));
		TestFalse(FString::Printf(TEXT("Explains %s"), Case.Name), Error.IsEmpty());
	}

	// A player-anchored keyframe takes the bookmark's player_local fields.
	FAcCinematicPath Player;
	FString Error;
	TestTrue(TEXT("Player keyframes parse"), FAcCinematicPath::Parse(TEXT(R"({"version": 1, "move": "keyframes",
		"anchor": {"kind": "player"}, "look_at": null,
		"keyframes": [{"t": 0, "offset_cm": [300, 0, 160], "yaw_deg": 180, "pitch_deg": -10}]})"), Player, Error));
	const FTransform Facing(FRotator(0, 90, 0), FVector(100, 200, 0));
	const FAcCinematicPose Front = AcEvaluateCinematicPath(Player, 0.0, Facing, nullptr);
	TestTrue(TEXT("Player offset is in the character frame"), Front.Location.Equals(FVector(100, 500, 160), 0.01));
	TestTrue(TEXT("Player yaw is relative to the character's facing"),
		FMath::IsNearlyEqual(FRotator::NormalizeAxis(Front.Rotation.Yaw), -90.0, 0.01) &&
		FMath::IsNearlyEqual(Front.Rotation.Pitch, -10.0, 0.01));

	FAcCinematicPath Follow;
	TestTrue(TEXT("Follow parses with defaults"),
		FAcCinematicPath::Parse(TEXT(R"({"version": 1, "move": "follow", "follow": {"lag_s": 0.3}})"), Follow, Error));
	TestTrue(TEXT("Follow without a duration runs until Stop"), !Follow.IsFinishedAt(1000.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCinematicFreeFlyTest,
	"Mattekar.Camera.Cinematic.FreeFly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCinematicFreeFlyTest::RunTest(const FString&)
{
	const FVector Start(100.0, 200.0, 300.0);
	TestTrue(TEXT("Forward follows the view yaw"),
		AcCinematicFreeFlyStep(Start, FRotator(0, 90, 0), FVector(1, 0, 0), 100.0, 0.05)
			.Equals(Start + FVector(0, 5, 0), 0.001));
	TestTrue(TEXT("Forward follows the view pitch"),
		AcCinematicFreeFlyStep(FVector::ZeroVector, FRotator(-90, 0, 0), FVector(1, 0, 0), 100.0, 0.05)
			.Equals(FVector(0, 0, -5), 0.001));
	TestTrue(TEXT("Up is world up whatever the view"),
		AcCinematicFreeFlyStep(Start, FRotator(-45, 30, 0), FVector(0, 0, 1), 100.0, 0.05)
			.Equals(Start + FVector(0, 0, 5), 0.001));
	TestTrue(TEXT("A diagonal is no faster than one axis"),
		FMath::IsNearlyEqual((AcCinematicFreeFlyStep(Start, FRotator::ZeroRotator, FVector(1, 1, 1), 100.0, 0.05)
			- Start).Size(), 5.0, 0.001));
	TestTrue(TEXT("A hitch moves at most 0.1 s worth"),
		AcCinematicFreeFlyStep(Start, FRotator::ZeroRotator, FVector(1, 0, 0), 100.0, 5.0).Equals(Start + FVector(10, 0, 0), 0.001));
	TestTrue(TEXT("No keys, no motion"),
		AcCinematicFreeFlyStep(Start, FRotator(10, 20, 0), FVector::ZeroVector, 100.0, 0.05).Equals(Start));

	const FRotator Looked = AcCinematicFreeLook(FRotator(10, 170, 5), FVector2D(100, 50), 0.2);
	TestEqual(TEXT("Mouse x turns yaw (normalized)"), Looked.Yaw, -170.0, 0.001);
	TestEqual(TEXT("Mouse y up raises pitch"), Looked.Pitch, 20.0, 0.001);
	TestEqual(TEXT("Look clears roll"), Looked.Roll, 0.0);
	TestEqual(TEXT("Pitch stops short of straight up"),
		AcCinematicFreeLook(FRotator(80, 0, 0), FVector2D(0, 1000), 0.2).Pitch, 89.0, 0.001);
	TestEqual(TEXT("An unnormalized start pitch looks from its real angle"),
		AcCinematicFreeLook(FRotator(350, 0, 0), FVector2D(0, 0), 0.2).Pitch, -10.0, 0.001);

	TestEqual(TEXT("A wheel notch up flies faster"), AcCinematicFreeSpeedScale(1.0, 1), 1.5, 0.001);
	TestEqual(TEXT("Up then down returns to the start"),
		AcCinematicFreeSpeedScale(AcCinematicFreeSpeedScale(1.0, 2), -2), 1.0, 0.001);
	TestEqual(TEXT("Speed stops at 16x"), AcCinematicFreeSpeedScale(1.0, 100), 16.0, 0.001);
	TestEqual(TEXT("Speed stops at 1/16x"), AcCinematicFreeSpeedScale(1.0, -100), 1.0 / 16.0, 0.001);
	TestEqual(TEXT("A bad scale restarts at 1x"), AcCinematicFreeSpeedScale(std::numeric_limits<double>::quiet_NaN(), 0), 1.0, 0.001);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcConsoleVariableOverrideTest,
	"Mattekar.Camera.Cinematic.ConsoleVariableOverride",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static uint32 CineSetByForTest(const IConsoleVariable& Variable)
{
	return static_cast<uint32>(Variable.GetFlags()) & static_cast<uint32>(ECVF_SetByMask);
}

bool FAcConsoleVariableOverrideTest::RunTest(const FString&)
{
	const TCHAR* Name = TEXT("ac.Test.ConsoleVariableOverride");
	IConsoleVariable* Variable = IConsoleManager::Get().RegisterConsoleVariable(Name, 5,
		TEXT("Automation-only variable for Mattekar.Camera.Cinematic.ConsoleVariableOverride."), ECVF_Default);
	if (!TestNotNull(TEXT("Test variable registers"), Variable))
	{
		return false;
	}
	{
		FAcConsoleVariableOverride Override;
		TestFalse(TEXT("A missing variable is refused"), Override.Apply(TEXT("ac.Test.NoSuchVariable"), TEXT("1")));
		TestFalse(TEXT("A refused apply holds nothing"), Override.IsActive());

		TestTrue(TEXT("Apply finds the variable"), Override.Apply(Name, TEXT("7")));
		TestEqual(TEXT("Apply sets the value"), Variable->GetInt(), 7);
		TestEqual(TEXT("Apply sets at console priority"), CineSetByForTest(*Variable), static_cast<uint32>(ECVF_SetByConsole));
		Override.Apply(Name, TEXT("9"));
		Override.Set(TEXT("11"));
		TestEqual(TEXT("A second apply and a set change the value"), Variable->GetInt(), 11);
		Override.Restore();
		TestEqual(TEXT("Restore puts back the first original value"), Variable->GetInt(), 5);
		TestEqual(TEXT("Restore puts back the constructor set-by"), CineSetByForTest(*Variable),
			static_cast<uint32>(ECVF_SetByConstructor));
		Override.Restore();
		TestEqual(TEXT("A second restore is harmless"), Variable->GetInt(), 5);

		// Restore leaves no console history entry behind: unsetting the original priority afterwards falls back
		// to the constructor default, not to a stale entry at the override's priority.
		Variable->Set(TEXT("4"), ECVF_SetByScalability);
		Override.Apply(Name, TEXT("8"));
		Override.Restore();
		TestEqual(TEXT("A scalability-set value comes back"), Variable->GetInt(), 4);
		TestEqual(TEXT("A scalability-set variable stays scalability-set"), CineSetByForTest(*Variable),
			static_cast<uint32>(ECVF_SetByScalability));
		Variable->Unset(ECVF_SetByScalability);
		TestEqual(TEXT("Unsetting the original falls back to the constructor value"), Variable->GetInt(), 5);
		TestEqual(TEXT("Unsetting the original falls back to the constructor set-by"), CineSetByForTest(*Variable),
			static_cast<uint32>(ECVF_SetByConstructor));

		Variable->Set(TEXT("6"), ECVF_SetByConsole);
		Override.Apply(Name, TEXT("8"));
		Override.Restore();
		TestEqual(TEXT("A console-set value comes back"), Variable->GetInt(), 6);
		TestEqual(TEXT("A console-set variable stays console-set"), CineSetByForTest(*Variable),
			static_cast<uint32>(ECVF_SetByConsole));
	}
	IConsoleManager::Get().UnregisterConsoleObject(Name, false);

	// A scalability group restores the same way, and its change callbacks (which apply the group's levels to
	// its dependent variables) see the restored value even though the engine unsets a group silently.
	const TCHAR* GroupName = TEXT("ac.Test.ConsoleVariableOverrideGroup");
	IConsoleVariable* Group = IConsoleManager::Get().RegisterConsoleVariable(GroupName, 3,
		TEXT("Automation-only scalability group for Mattekar.Camera.Cinematic.ConsoleVariableOverride."),
		ECVF_ScalabilityGroup);
	if (!TestNotNull(TEXT("Test group registers"), Group))
	{
		return false;
	}
	{
		int32 LastCallbackValue = -1;
		const FDelegateHandle CallbackHandle = Group->OnChangedDelegate().AddLambda(
			[&LastCallbackValue](IConsoleVariable* Changed)
			{
				LastCallbackValue = Changed->GetInt();
			});
		Group->Set(TEXT("2"), ECVF_SetByScalability);
		FAcConsoleVariableOverride Override;
		Override.Apply(GroupName, TEXT("0"));
		TestEqual(TEXT("The group callback sees the override"), LastCallbackValue, 0);
		Override.Restore();
		TestEqual(TEXT("A scalability group's value comes back"), Group->GetInt(), 2);
		TestEqual(TEXT("A scalability group stays scalability-set"), CineSetByForTest(*Group),
			static_cast<uint32>(ECVF_SetByScalability));
		TestEqual(TEXT("The group callback sees the restored value"), LastCallbackValue, 2);
		Group->Unset(ECVF_SetByScalability);
		TestEqual(TEXT("A restored group leaves no stale console entry"), Group->GetInt(), 3);
		Group->OnChangedDelegate().Remove(CallbackHandle);
	}
	IConsoleManager::Get().UnregisterConsoleObject(GroupName, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCinematicInputBlockTest,
	"Mattekar.Camera.Cinematic.InputBlock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCinematicInputBlockTest::RunTest(const FString&)
{
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	TestFalse(TEXT("Unblocked: the keyboard is the game's"), Input->IsKeyboardOwnedElsewhere());
	Input->SetCinematicInputBlocked(true);
	TestTrue(TEXT("Flying: gameplay input is suppressed"), Input->IsGameplayInputSuppressed());
	TestTrue(TEXT("Flying: the keyboard is the free camera's"), Input->IsKeyboardOwnedElsewhere());
	// Independent of the review panel's block: releasing one leaves the other in force.
	Input->SetReviewInputBlocked(true);
	Input->SetCinematicInputBlocked(false);
	TestTrue(TEXT("Review still holds the keyboard after the free camera lands"), Input->IsKeyboardOwnedElsewhere());
	Input->SetCinematicInputBlocked(true);
	Input->SetReviewInputBlocked(false);
	TestTrue(TEXT("The free camera still holds the keyboard after review closes"), Input->IsKeyboardOwnedElsewhere());
	Input->SetCinematicInputBlocked(false);
	TestFalse(TEXT("Both released: the keyboard is the game's"), Input->IsKeyboardOwnedElsewhere());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCinematicCleanFeedTest,
	"Mattekar.Camera.Cinematic.CleanFeedRestores",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCinematicCleanFeedTest::RunTest(const FString&)
{
	const TCHAR* Names[] = {TEXT("ac.Nameplates"), TEXT("ac.SelectionIndicator"), TEXT("ac.FloatingCombatText")};
	IConsoleVariable* Variables[3] = {};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Variables[Index] = IConsoleManager::Get().FindConsoleVariable(Names[Index]);
		if (!TestNotNull(FString::Printf(TEXT("%s exists"), Names[Index]), Variables[Index]))
		{
			return false;
		}
	}
	// The player's own non-default values, at console priority; put back as they were at the end.
	FAcConsoleVariableOverride Presets[3];
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Presets[Index].Apply(Names[Index], TEXT("3"));
	}
	auto ExpectPlayerValue = [this, &Variables, &Names](int32 Index, const TCHAR* When)
	{
		TestEqual(FString::Printf(TEXT("%s: %s keeps the player's value"), When, Names[Index]), Variables[Index]->GetInt(), 3);
		TestEqual(FString::Printf(TEXT("%s: %s keeps its console set-by"), When, Names[Index]),
			CineSetByForTest(*Variables[Index]), static_cast<uint32>(ECVF_SetByConsole));
	};
	auto ExpectHidden = [this, &Variables, &Names](int32 Index, const TCHAR* When)
	{
		TestEqual(FString::Printf(TEXT("%s: %s is off"), When, Names[Index]), Variables[Index]->GetInt(), 0);
	};

	UAcCinematicCameraDomain* Cinematic = NewObject<UAcCinematicCameraDomain>(GetTransientPackage());
	FString Error;
	TestFalse(TEXT("Clean feed is refused out of world"), Cinematic->SetCleanFeed(1, Error));
	ExpectPlayerValue(0, TEXT("refused"));
	Cinematic->bInWorld = true;
	TestFalse(TEXT("An unknown mode is refused"), Cinematic->SetCleanFeed(3, Error));

	const bool bScreenMessagesWereEnabled = GAreScreenMessagesEnabled;
	GAreScreenMessagesEnabled = true;
	TestTrue(TEXT("Clean feed 1 starts"), Cinematic->SetCleanFeed(1, Error));
	TestTrue(TEXT("Status reports clean_feed=1"), Cinematic->DescribeStatus().Contains(TEXT("clean_feed=1")));
	TestFalse(TEXT("Clean feed hides engine screen messages"), GAreScreenMessagesEnabled);
	for (int32 Index = 0; Index < 3; ++Index)
	{
		ExpectHidden(Index, TEXT("mode 1"));
	}
	TestTrue(TEXT("Clean feed 0 ends"), Cinematic->SetCleanFeed(0, Error));
	TestTrue(TEXT("Status reports clean_feed=0"), Cinematic->DescribeStatus().Contains(TEXT("clean_feed=0")));
	TestTrue(TEXT("Clean feed restores enabled screen messages"), GAreScreenMessagesEnabled);
	for (int32 Index = 0; Index < 3; ++Index)
	{
		ExpectPlayerValue(Index, TEXT("mode 1 off"));
	}

	// Mode 2 keeps damage numbers, also when it follows mode 1.
	Cinematic->SetCleanFeed(2, Error);
	ExpectHidden(0, TEXT("mode 2"));
	ExpectHidden(1, TEXT("mode 2"));
	ExpectPlayerValue(2, TEXT("mode 2"));
	Cinematic->SetCleanFeed(1, Error);
	ExpectHidden(2, TEXT("mode 2 then 1"));
	Cinematic->SetCleanFeed(2, Error);
	ExpectPlayerValue(2, TEXT("mode 1 then 2"));
	Cinematic->SetCleanFeed(0, Error);
	Cinematic->SetCleanFeed(0, Error);
	for (int32 Index = 0; Index < 3; ++Index)
	{
		ExpectPlayerValue(Index, TEXT("second off"));
	}

	// Losing the bridge ends it too.
	GAreScreenMessagesEnabled = false;
	Cinematic->SetCleanFeed(1, Error);
	Cinematic->OnBridgeLost();
	TestFalse(TEXT("Clean feed preserves disabled screen messages on disconnect"), GAreScreenMessagesEnabled);
	GAreScreenMessagesEnabled = bScreenMessagesWereEnabled;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		ExpectPlayerValue(Index, TEXT("bridge lost"));
	}

	for (FAcConsoleVariableOverride& Preset : Presets)
	{
		Preset.Restore();
	}
	return true;
}
#endif
