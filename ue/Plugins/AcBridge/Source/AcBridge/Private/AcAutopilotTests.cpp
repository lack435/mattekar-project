#include "AcAutopilotAttack.h"
#include "AcAutopilotPath.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAutopilotPathTest,
	"Mattekar.Camera.Autopilot.Path",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAutopilotPathTest::RunTest(const FString&)
{
	FAcAutopilotPath Path;
	FString Error;
	TestTrue(TEXT("A world path parses"), FAcAutopilotPath::Parse(TEXT(R"({"version": 1, "gait": "walk", "arrive_cm": 80,
		"anchor": {"kind": "world"},
		"waypoints": [{"absolute_cm": [1000, 0, 50]}, {"absolute_cm": [1000, 1000, 60]}]})"), Path, Error));
	TestEqual(TEXT("Gait"), Path.Gait, EAcAutopilotGait::Walk);
	TestEqual(TEXT("Arrive radius"), Path.ArriveCm, 80.0);
	TestEqual(TEXT("Waypoints"), Path.Waypoints.Num(), 2);

	// The recorder's output reads back as the same walk.
	FAcAutopilotPath Recorded;
	const TArray<FVector> Track = {FVector(10, 20, 30), FVector(410, 20, 31), FVector(410, 420, 32)};
	TestTrue(TEXT("A recorded path parses"), FAcAutopilotPath::Parse(FAcAutopilotPath::ToJson(Track, EAcAutopilotGait::Run),
		Recorded, Error));
	TestEqual(TEXT("A recorded path keeps its points"), Recorded.Waypoints.Num(), 3);
	TestTrue(TEXT("A recorded path keeps their places"), Recorded.Waypoints[2].Equals(Track[2], 0.5));
	TestEqual(TEXT("A recorded path runs"), Recorded.Gait, EAcAutopilotGait::Run);

	// A player anchor resolves in the character frame at Play: x its front.
	FAcAutopilotPath Relative;
	TestTrue(TEXT("A player path parses"), FAcAutopilotPath::Parse(TEXT(R"({"version": 1, "anchor": {"kind": "player"},
		"waypoints": [{"offset_cm": [500, 0, 0]}]})"), Relative, Error));
	const TArray<FVector> Resolved = Relative.Resolve(FTransform(FRotator(0, 90, 0), FVector(100, 200, 0)));
	TestTrue(TEXT("Player offsets follow the character's facing"), Resolved[0].Equals(FVector(100, 700, 0), 0.01));

	const TCHAR* const Refused[] = {
		TEXT(R"({"version": 2, "waypoints": [{"absolute_cm": [0, 0, 0]}]})"),
		TEXT(R"({"version": 1, "waypoints": []})"),
		TEXT(R"({"version": 1, "gait": "sprint", "waypoints": [{"absolute_cm": [0, 0, 0]}]})"),
		TEXT(R"({"version": 1, "arrive_cm": 0, "waypoints": [{"absolute_cm": [0, 0, 0]}]})"),
		TEXT(R"({"version": 1, "speed": 3, "waypoints": [{"absolute_cm": [0, 0, 0]}]})"),
		TEXT(R"({"version": 1, "waypoints": [{"offset_cm": [0, 0, 0]}]})"),
		TEXT(R"({"version": 1, "waypoints": [{"absolute_cm": [0, 0, 0]}, {"absolute_cm": [90000, 0, 0]}]})"),
	};
	for (const TCHAR* Json : Refused)
	{
		FAcAutopilotPath Ignored;
		TestFalse(FString::Printf(TEXT("Refused: %s"), Json), FAcAutopilotPath::Parse(Json, Ignored, Error));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAutopilotSteerTest,
	"Mattekar.Camera.Autopilot.Steer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAutopilotSteerTest::RunTest(const FString&)
{
	// The bridge heading is UE yaw + 90: travel along +X (yaw 0) is heading 90.
	TestEqual(TEXT("+X"), AcAutopilotHeadingForDirection(FVector(1, 0, 0)), 90.0f);
	TestEqual(TEXT("+Y"), AcAutopilotHeadingForDirection(FVector(0, 1, 0)), 180.0f);
	TestEqual(TEXT("-X"), AcAutopilotHeadingForDirection(FVector(-1, 0, 0)), 270.0f);
	TestTrue(TEXT("-Y"), FMath::IsNearlyZero(AcAutopilotHeadingForDirection(FVector(0, -1, 0)), 1.0e-4f));

	// An L: 1000 cm along +X, then 1000 cm along +Y.
	const FVector Start(0, 0, 0);
	const TArray<FVector> Points = {FVector(1000, 0, 0), FVector(1000, 1000, 0)};
	FAcAutopilotStep Step = AcAutopilotSteer(Start, Points, 0, Start, 100.0);
	TestEqual(TEXT("Starts toward the first waypoint"), Step.WaypointIndex, 0);
	TestEqual(TEXT("Heads along +X"), Step.HeadingDeg, 90.0f);
	TestTrue(TEXT("No progress at the start"), FMath::IsNearlyZero(Step.Progress));

	Step = AcAutopilotSteer(Start, Points, 0, FVector(500, 0, 0), 100.0);
	TestTrue(TEXT("Halfway along the first leg is a quarter of the path"), FMath::IsNearlyEqual(Step.Progress, 0.25, 1.0e-6));

	Step = AcAutopilotSteer(Start, Points, 0, FVector(1000, 30, 0), 100.0);
	TestEqual(TEXT("Within the arrive radius moves on"), Step.WaypointIndex, 1);
	TestEqual(TEXT("And heads up the second leg"), FMath::RoundToInt(Step.HeadingDeg), 180);

	Step = AcAutopilotSteer(Start, Points, 0, FVector(1150, -300, 0), 100.0);
	TestEqual(TEXT("Overshooting a waypoint moves on rather than circling back"), Step.WaypointIndex, 1);

	Step = AcAutopilotSteer(Start, Points, 1, FVector(1000, 960, 0), 100.0);
	TestTrue(TEXT("The last waypoint arrives"), Step.bArrived);
	TestEqual(TEXT("Arrival is the whole path"), Step.Progress, 1.0);

	Step = AcAutopilotSteer(Start, Points, 1, FVector(1000, 500, 4000), 100.0);
	TestTrue(TEXT("Height does not count"), FMath::IsNearlyEqual(Step.Progress, 0.75, 1.0e-6));

	// The recorder keeps a point once the character is far enough from the last one.
	TArray<FVector> Recorded;
	TestTrue(TEXT("The first sample is kept"), AcAutopilotShouldRecord(Recorded, FVector::ZeroVector, 200.0));
	Recorded.Add(FVector::ZeroVector);
	TestFalse(TEXT("A nearby sample is not"), AcAutopilotShouldRecord(Recorded, FVector(150, 0, 0), 200.0));
	TestTrue(TEXT("A far one is"), AcAutopilotShouldRecord(Recorded, FVector(150, 150, 0), 200.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcAutopilotAttackTest,
	"Mattekar.Camera.Autopilot.Attack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcAutopilotAttackTest::RunTest(const FString&)
{
	FAcAutopilotAttackSettings Settings;
	FString Error;
	TestTrue(TEXT("Arguments parse"), Settings.ParseArguments({TEXT("height=high"), TEXT("power=0.5"),
		TEXT("seconds=12"), TEXT("gait=walk")}, Error));
	TestEqual(TEXT("Height"), Settings.Height, static_cast<uint32>(AC_ATK_HEIGHT_HIGH));
	TestEqual(TEXT("Power"), Settings.Power, 0.5f);
	TestFalse(TEXT("Walks"), Settings.bRun);
	for (const TCHAR* Bad : {TEXT("power=2"), TEXT("height=up"), TEXT("speed=3"), TEXT("seconds"), TEXT("reach_cm=-5")})
	{
		FAcAutopilotAttackSettings Ignored;
		TestFalse(FString::Printf(TEXT("Refused: %s"), Bad), Ignored.ParseArguments({Bad}, Error));
	}

	// At peace, far from an unselected creature: select it, draw, and run in facing it (+X is heading 90).
	FAcAutopilotAttack Attack;
	Attack.Start(FAcAutopilotAttackSettings(), 0.0);
	FAcAutopilotAttackView View;
	View.bTargetPresent = View.bTargetLocated = true;
	View.Target = FVector(1000, 0, 0);
	FAcAutopilotAttackCommand Command = Attack.Tick(View);
	TestTrue(TEXT("Selects the creature"), Command.bSelect);
	TestTrue(TEXT("Draws the weapon"), Command.bToggleStance);
	TestEqual(TEXT("Runs in"), Command.Buttons, static_cast<uint32>(AC_IN_FORWARD | AC_IN_RUN));
	TestTrue(TEXT("Facing it"), Command.bSteer && FMath::IsNearlyEqual(Command.HeadingDeg, 90.0f));
	View.NowSeconds = 0.5;
	View.Player = FVector(400, 0, 0);
	Command = Attack.Tick(View);
	TestFalse(TEXT("Draws once"), Command.bToggleStance);
	TestFalse(TEXT("Re-selects at most once a second"), Command.bSelect);

	// In reach, selected and drawn: press, hold while a full bar charges (0.8 s), release, wait out the swing.
	View.Player = FVector(900, 0, 0);
	View.bTargetSelected = true;
	View.Stance = EAcAutopilotStance::Melee;
	View.NowSeconds = 1.0;
	TestEqual(TEXT("Presses"), Attack.Tick(View).Buttons, static_cast<uint32>(AC_IN_ATTACK));
	View.NowSeconds = 1.5;
	View.bBarBusy = true;
	TestEqual(TEXT("Holds while it charges"), Attack.Tick(View).Buttons, static_cast<uint32>(AC_IN_ATTACK));
	View.NowSeconds = 1.8;
	TestEqual(TEXT("Releases once a full bar has charged"), Attack.Tick(View).Buttons, 0u);
	TestEqual(TEXT("One swing"), Attack.GetSwings(), 1);
	View.NowSeconds = 3.0;
	TestEqual(TEXT("Waits while the swing is under way"), Attack.Tick(View).Buttons, 0u);
	View.bBarBusy = false;
	TestEqual(TEXT("Presses again once the bar is idle"), Attack.Tick(View).Buttons, static_cast<uint32>(AC_IN_ATTACK));

	// How it ends.
	FAcAutopilotAttackView Dead = View;
	Dead.bTargetHealthValid = true;
	Dead.TargetHealth = 0.0f;
	Command = Attack.Tick(Dead);
	TestTrue(TEXT("A dead creature finishes it"), Command.bFinished && Command.Reason == TEXT("target_dead"));
	FAcAutopilotAttackView Gone = View;
	Gone.bTargetPresent = false;
	Command = Attack.Tick(Gone);
	TestTrue(TEXT("A creature gone from the world finishes it"), Command.bFinished && Command.Reason == TEXT("target_gone"));
	FAcAutopilotAttack Timed;
	FAcAutopilotAttackSettings TenSeconds;
	TenSeconds.Seconds = 10.0;
	Timed.Start(TenSeconds, 0.0);
	View.NowSeconds = 10.0;
	Command = Timed.Tick(View);
	TestTrue(TEXT("Its seconds finish it"), Command.bFinished && Command.Reason == TEXT("time"));

	// How it fails.
	FAcAutopilotAttack Unarmed;
	Unarmed.Start(FAcAutopilotAttackSettings(), 0.0);
	FAcAutopilotAttackView Peace = View;
	Peace.Stance = EAcAutopilotStance::None;
	Peace.NowSeconds = 0.0;
	Unarmed.Tick(Peace);
	Peace.NowSeconds = 6.0;
	Command = Unarmed.Tick(Peace);
	TestTrue(TEXT("A stance that never settles fails"), Command.bFailed && Command.Reason == TEXT("no_combat_stance"));
	FAcAutopilotAttack Refused;
	Refused.Start(FAcAutopilotAttackSettings(), 0.0);
	Peace.NowSeconds = 0.0;
	TestTrue(TEXT("Draws"), Refused.Tick(Peace).bToggleStance);
	Refused.RetryStanceToggle();
	Peace.NowSeconds = 0.1;
	TestTrue(TEXT("A refused toggle is asked for again"), Refused.Tick(Peace).bToggleStance);
	FAcAutopilotAttack Caster;
	Caster.Start(FAcAutopilotAttackSettings(), 0.0);
	FAcAutopilotAttackView Magic = View;
	Magic.Stance = EAcAutopilotStance::Magic;
	Magic.NowSeconds = 0.0;
	TestTrue(TEXT("A caster has nothing to swing"), Caster.Tick(Magic).bFailed);
	FAcAutopilotAttack Blocked;
	Blocked.Start(FAcAutopilotAttackSettings(), 0.0);
	FAcAutopilotAttackView Wall = View;
	Wall.Player = FVector::ZeroVector;
	Wall.NowSeconds = 0.0;
	Blocked.Tick(Wall);
	Wall.NowSeconds = 5.0;
	Command = Blocked.Tick(Wall);
	TestTrue(TEXT("A run-in that stops closing fails"), Command.bFailed && Command.Reason == TEXT("stuck_approaching"));

	// A big creature is in reach from further off; one that holds the character off past its bounds
	// is as close as it gets, and the swinging starts there.
	FAcAutopilotAttack Big;
	Big.Start(FAcAutopilotAttackSettings(), 0.0);
	FAcAutopilotAttackView Tusker = View;
	Tusker.Player = FVector(700, 0, 0);
	Tusker.TargetRadiusCm = 200.0;
	Tusker.NowSeconds = 0.0;
	TestEqual(TEXT("A big creature's reach covers its size"), Big.Tick(Tusker).Buttons, static_cast<uint32>(AC_IN_ATTACK));
	FAcAutopilotAttack Held;
	Held.Start(FAcAutopilotAttackSettings(), 0.0);
	FAcAutopilotAttackView Body = View;
	Body.Player = FVector(750, 0, 0);
	Body.NowSeconds = 0.0;
	TestEqual(TEXT("Runs in"), Held.Tick(Body).Buttons, static_cast<uint32>(AC_IN_FORWARD | AC_IN_RUN));
	Body.NowSeconds = 5.0;
	TestEqual(TEXT("Held off near the creature, it swings"), Held.Tick(Body).Buttons, static_cast<uint32>(AC_IN_ATTACK));
	Body.NowSeconds = 5.2;
	TestEqual(TEXT("And does not run in again"), Held.Tick(Body).Buttons, static_cast<uint32>(AC_IN_ATTACK));

	// steer=off presses from where it stands without turning, so a server approach is not cancelled; out of
	// reach it still steers its own run-in.
	FAcAutopilotAttackSettings Still;
	TestTrue(TEXT("steer parses"), Still.ParseArguments({TEXT("steer=off"), TEXT("reach_cm=3000")}, Error));
	TestFalse(TEXT("steer=bad refused"), FAcAutopilotAttackSettings().ParseArguments({TEXT("steer=maybe")}, Error));
	FAcAutopilotAttack Hands;
	Hands.Start(Still, 0.0);
	FAcAutopilotAttackView Far = View;
	Far.Player = FVector::ZeroVector;
	Far.NowSeconds = 0.0;
	Command = Hands.Tick(Far);
	TestTrue(TEXT("Presses without turning"), Command.Buttons == AC_IN_ATTACK && !Command.bSteer);
	FAcAutopilotAttackSettings StillShort = Still;
	StillShort.ReachCm = 0.0;
	FAcAutopilotAttack Runner;
	Runner.Start(StillShort, 0.0);
	Command = Runner.Tick(Far);
	TestTrue(TEXT("Out of reach it still steers its run-in"), Command.bSteer && (Command.Buttons & AC_IN_FORWARD) != 0u);
	return true;
}

#endif
