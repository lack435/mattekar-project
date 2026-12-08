#include "AcServerPathFollower.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerPathFollowerTest,
	"Mattekar.Mirror.ServerPathFollower",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerPathFollowerTest::RunTest(const FString&)
{
	FAcServerPathTuning Tuning;
	Tuning.BufferSeconds = 0.3;
	Tuning.MaxExtrapolateSeconds = 0.1;

	FAcServerPathFollower Path;
	TestFalse(TEXT("No path before any position"), Path.Sample(1.0, FVector::ZeroVector, Tuning).IsSet());
	Path.Observe(FVector(0.0, 0.0, 0.0), FQuat::Identity, 1, 10.0, Tuning);
	TestFalse(TEXT("One position is not a path"), Path.Sample(10.5, FVector::ZeroVector, Tuning).IsSet());

	// The server reports a run at 5 m/s, a position every 0.2 s.
	Path.Observe(FVector(100.0, 0.0, 0.0), FQuat::Identity, 2, 10.2, Tuning);
	Path.Observe(FVector(100.0, 0.0, 0.0), FQuat::Identity, 2, 10.25, Tuning); // a repeat of the same update is ignored
	Path.Observe(FVector(200.0, 0.0, 0.0), FQuat::Identity, 3, 10.4, Tuning);
	const FVector Near(150.0, 0.0, 0.0);
	TOptional<FAcServerPathPose> Drawn = Path.Sample(10.6, Near, Tuning);
	TestTrue(TEXT("Drawn between the two positions around the buffered time"),
		Drawn.IsSet() && Drawn->Location.Equals(FVector(150.0, 0.0, 0.0), 0.01));
	Drawn = Path.Sample(10.75, Near, Tuning);
	TestTrue(TEXT("Past the newest position it keeps going along the last leg"),
		Drawn.IsSet() && Drawn->Location.Equals(FVector(225.0, 0.0, 0.0), 0.01));
	Drawn = Path.Sample(12.0, Near, Tuning);
	TestTrue(TEXT("Then holds, no more than the extrapolation limit past it"),
		Drawn.IsSet() && Drawn->Location.Equals(FVector(250.0, 0.0, 0.0), 0.01));

	// It stood at 200 for five seconds, then the server reports it 100 cm on.
	Path.Observe(FVector(300.0, 0.0, 0.0), FQuat::Identity, 4, 15.4, Tuning);
	Drawn = Path.Sample(15.4, Near, Tuning);
	TestTrue(TEXT("Setting off after standing still starts its leg shortly before the new position"),
		Drawn.IsSet() && Drawn->Location.Equals(FVector(270.0, 0.0, 0.0), 0.01));

	// The server leaps 3 m in one update: drawn no faster than the limit.
	FAcServerPathFollower Leap;
	Leap.Observe(FVector(0.0, 0.0, 0.0), FQuat::Identity, 1, 20.0, Tuning);
	Leap.Observe(FVector(0.0, 0.0, 0.0), FQuat::Identity, 2, 20.2, Tuning);
	TestTrue(TEXT("Standing at the start"), Leap.Sample(20.6, FVector::ZeroVector, Tuning).IsSet());
	Leap.Observe(FVector(300.0, 0.0, 0.0), FQuat::Identity, 3, 20.4, Tuning);
	Drawn = Leap.Sample(20.7, FVector::ZeroVector, Tuning);
	TestTrue(TEXT("Setting off from a stand, a leap gathers speed"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, Tuning.MaxAcceleration * 0.1 * 0.1, 0.01));
	double LeapX = 0.0;
	for (const double Now : {20.8, 20.9, 21.0})
	{
		LeapX = Drawn.IsSet() ? Drawn->Location.X : 0.0;
		Drawn = Leap.Sample(Now, FVector::ZeroVector, Tuning);
	}
	TestTrue(TEXT("Then glides across it at the speed limit"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X - LeapX, Tuning.MaxDrawSpeed * 0.1, 0.01));

	// Facing follows the server's orientation, interpolated with the position.
	FAcServerPathFollower Turn;
	const FQuat East = FRotator(0.0, 0.0, 0.0).Quaternion();
	const FQuat North = FRotator(0.0, 90.0, 0.0).Quaternion();
	Turn.Observe(FVector::ZeroVector, East, 1, 30.0, Tuning);
	Turn.Observe(FVector::ZeroVector, North, 2, 30.2, Tuning);
	Drawn = Turn.Sample(30.4, FVector::ZeroVector, Tuning);
	TestTrue(TEXT("Halfway between two server headings"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Rotation.Rotator().Yaw, 45.0, 0.01));

	// A target that moves behind it: it turns, no faster than the turn rate.
	FAcServerPathFollower Spin;
	Spin.Observe(FVector::ZeroVector, FQuat::Identity, 1, 35.0, Tuning);
	Spin.Observe(FVector::ZeroVector, FQuat::Identity, 2, 35.2, Tuning);
	Spin.SetSticky(true, FVector(500.0, 0.0, 0.0));
	Spin.Sample(35.5, FVector::ZeroVector, Tuning);
	Spin.SetSticky(true, FVector(0.0, 150.0, 0.0));
	Drawn = Spin.Sample(35.55, FVector::ZeroVector, Tuning);
	TestTrue(TEXT("A heading change turns no faster than the turn rate"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Rotation.Rotator().Yaw, 90.0 + Tuning.MaxTurnRate * 0.05, 0.01));

	// The leans and holds below, before ACE's silence makes its point stale.
	FAcServerPathTuning Fresh = Tuning;
	Fresh.StaleSeconds = 100.0;
	// Stuck to a target (an attack) while ACE is quiet: stay on the server's path, lean only a little toward the
	// client's sticky pull, and face the target; the next server position starts its leg from where the body is drawn.
	FAcServerPathFollower Stuck;
	Stuck.Observe(FVector(0.0, 0.0, 0.0), FQuat::Identity, 1, 40.0, Fresh);
	Stuck.Observe(FVector(0.0, 0.0, 0.0), FQuat::Identity, 2, 40.2, Fresh);
	Stuck.SetSticky(true, FVector(150.0, 0.0, 0.0));
	const FVector Pulled(300.0, 0.0, 0.0);
	Drawn = Stuck.Sample(40.6, Pulled, Fresh);
	TestTrue(TEXT("In reach of its target: stays on the server's point, whatever the client's pull"),
		Drawn.IsSet() && Drawn->Location.Equals(FVector::ZeroVector, 0.01));
	Stuck.SetSticky(true, FVector(500.0, 0.0, 0.0));
	Drawn = Stuck.Sample(40.7, Pulled, Fresh);
	TestTrue(TEXT("Out of reach: eases toward the target, facing it"),
		Drawn.IsSet() && Drawn->Location.X > 50.0 && Drawn->Location.X < Tuning.StickyReach &&
		FMath::IsNearlyEqual(Drawn->Rotation.Rotator().Yaw, 90.0, 0.01) &&
		Stuck.GetLastState() == EAcServerPathState::Sticky);
	Stuck.Sample(41.0, Pulled, Fresh);
	Drawn = Stuck.Sample(41.45, Pulled, Fresh);
	TestTrue(TEXT("Leans no further than the sticky reach, never out of the pack after the pull"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, Tuning.StickyReach, 0.01));
	Stuck.SetSticky(false);
	Drawn = Stuck.Sample(41.9, Pulled, Fresh);
	TestTrue(TEXT("The lean holds through the pause between attacks"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, Tuning.StickyReach, 0.01));
	Stuck.Observe(FVector(320.0, 0.0, 0.0), FQuat::Identity, 3, 42.0, Fresh);
	Drawn = Stuck.Sample(42.0, Pulled, Fresh);
	TestTrue(TEXT("The next leg starts where the body is drawn, not at the stale point"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, Tuning.StickyReach, 0.01));
	Drawn = Stuck.Sample(42.1, Pulled, Fresh);
	TestTrue(TEXT("After the attack it faces along its motion, not the server's stale heading"),
		Drawn.IsSet() && Drawn->Location.X > Tuning.StickyReach &&
		FMath::IsNearlyEqual(Drawn->Rotation.Rotator().Yaw, 90.0, 0.01));
	// After an attack the server backs it off a metre: it back-pedals facing its target, never turning away.
	FAcServerPathFollower Back;
	Back.Observe(FVector::ZeroVector, FQuat::Identity, 1, 80.0, Tuning);
	Back.Observe(FVector::ZeroVector, FQuat::Identity, 2, 80.2, Tuning);
	Back.SetSticky(true, FVector(150.0, 0.0, 0.0));
	Back.Sample(80.5, FVector::ZeroVector, Tuning);
	Back.SetSticky(false);
	Back.Observe(FVector(-100.0, 0.0, 0.0), FQuat::Identity, 3, 80.6, Tuning);
	bool bAlwaysFacing = true;
	for (double Now = 80.6; Now < 81.2; Now += 0.05)
	{
		Drawn = Back.Sample(Now, FVector(-100.0, 0.0, 0.0), Tuning);
		bAlwaysFacing &= Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Rotation.Rotator().Yaw, 90.0, 0.01);
	}
	TestTrue(TEXT("Backing off after an attack keeps facing the target"),
		bAlwaysFacing && Drawn->Location.X < -90.0);

	FAcServerPathFollower Paused;
	Paused.Observe(FVector::ZeroVector, FQuat::Identity, 1, 50.0, Fresh);
	Paused.Observe(FVector::ZeroVector, FQuat::Identity, 2, 50.2, Fresh);
	Paused.SetSticky(true, FVector(500.0, 0.0, 0.0));
	Paused.Sample(50.6, FVector::ZeroVector, Fresh);
	Paused.Sample(51.1, FVector::ZeroVector, Fresh);
	Paused.SetSticky(false);
	Paused.Sample(51.2, FVector::ZeroVector, Fresh);
	Drawn = Paused.Sample(53.0, FVector::ZeroVector, Fresh);
	TestTrue(TEXT("With no new position, the lean eases back once the attacks stop"),
		Drawn.IsSet() && Drawn->Location.X < Tuning.StickyReach);

	// Caught by an attack mid-stride (5 m/s), in reach of its target: no further along the stride than any other hold.
	FAcServerPathFollower Caught;
	Caught.Observe(FVector::ZeroVector, FQuat::Identity, 1, 60.0, Fresh);
	Caught.Observe(FVector(100.0, 0.0, 0.0), FQuat::Identity, 2, 60.2, Fresh);
	Caught.SetSticky(true, FVector(250.0, 0.0, 0.0));
	Caught.Sample(60.5, FVector::ZeroVector, Fresh);
	Drawn = Caught.Sample(61.5, FVector::ZeroVector, Fresh);
	TestTrue(TEXT("Not thrown past its target along the stride"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, 150.0, 0.01));

	// ACE sends no position while it fights from where it stands: past StaleSeconds the body eases onto the simulation
	// and stays there between swings, until the server sends a position again.
	FAcServerPathFollower Quiet;
	Quiet.Observe(FVector::ZeroVector, FQuat::Identity, 1, 70.0, Tuning);
	Quiet.Observe(FVector::ZeroVector, FQuat::Identity, 2, 70.2, Tuning);
	Quiet.SetSticky(true, FVector(150.0, 0.0, 0.0));
	const FVector Behind(-100.0, 0.0, 0.0);
	Drawn = Quiet.Sample(70.6, Behind, Tuning);
	TestTrue(TEXT("A fresh server position holds"), Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, 0.0, 0.01));
	Quiet.Sample(71.0, Behind, Tuning);
	Drawn = Quiet.Sample(71.4, Behind, Tuning);
	TestTrue(TEXT("A stale one gives way to the simulation"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, -100.0, 0.01) &&
		Quiet.GetLastState() == EAcServerPathState::OnSimulation);
	Quiet.SetSticky(false);
	Drawn = Quiet.Sample(73.0, Behind, Tuning);
	TestTrue(TEXT("Between swings it stays on the simulation"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, -100.0, 0.01));
	Quiet.Observe(FVector::ZeroVector, FQuat::Identity, 3, 73.0, Tuning);
	Drawn = Quiet.Sample(73.0, Behind, Tuning);
	TestTrue(TEXT("A new server position takes over from where the body is"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, -100.0, 0.01) &&
		Quiet.GetLastState() != EAcServerPathState::OnSimulation);

	// #7283: ACE goes quiet through an attack while the player walks on, and the sticky pull keeps the simulation at
	// its target 4 m from the stale point. Once the attack ends the body must be where the simulation is, not parked at
	// the stale point; and it gets there quickly, a run or not.
	FAcServerPathFollower Chased;
	Chased.NoteRunSpeed(500.0);
	Chased.Observe(FVector::ZeroVector, FQuat::Identity, 1, 110.0, Tuning);
	Chased.Observe(FVector::ZeroVector, FQuat::Identity, 2, 110.2, Tuning);
	double ChaseNow = 110.3;
	Chased.SetSticky(true, FVector(150.0, 0.0, 0.0));
	for (; ChaseNow < 111.3; ChaseNow += 1.0 / 60.0)
	{
		const double Pull = FMath::Min(400.0, 400.0 * (ChaseNow - 110.3) / 0.4); // the sticky pull, faster than a run
		Chased.SetSticky(true, FVector(Pull + 150.0, 0.0, 0.0));
		Chased.Sample(ChaseNow, FVector(Pull, 0.0, 0.0), Tuning);
	}
	Chased.SetSticky(false);
	for (; ChaseNow < 111.5; ChaseNow += 1.0 / 60.0)
	{
		Drawn = Chased.Sample(ChaseNow, FVector(400.0, 0.0, 0.0), Tuning);
	}
	TestTrue(TEXT("After a quiet attack the body is on the simulation, not at the stale point"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, 400.0, 5.0));
	FAcServerPathFollower Lunge;
	Lunge.NoteRunSpeed(500.0);
	Lunge.Observe(FVector::ZeroVector, FQuat::Identity, 1, 120.0, Tuning);
	Lunge.Observe(FVector::ZeroVector, FQuat::Identity, 2, 120.2, Tuning);
	Lunge.Sample(120.4, FVector::ZeroVector, Tuning);
	Lunge.Observe(FVector(1000.0, 0.0, 0.0), FQuat::Identity, 3, 120.45, Tuning); // ACE leaps it onto its target
	Lunge.SetSticky(true, FVector(1100.0, 0.0, 0.0));
	// #7283: closing that 10 m by e every AttackSnapSeconds drew a slide across the room in an attack pose. It closes
	// at a run instead (the legs run under the swing), and only the last stride snaps.
	const double AttackRun = 500.0 * Tuning.AttackRunMargin;
	double LungeFastest = 0.0;
	double LungeLastX = 0.0;
	for (ChaseNow = 120.45; ChaseNow < 122.5; ChaseNow += 1.0 / 60.0)
	{
		Drawn = Lunge.Sample(ChaseNow, FVector(1000.0, 0.0, 0.0), Tuning);
		if (Drawn.IsSet() && Drawn->Location.X > Tuning.AttackRunDistance &&
			1000.0 - Drawn->Location.X > Tuning.AttackRunDistance)
		{
			LungeFastest = FMath::Max(LungeFastest, (Drawn->Location.X - LungeLastX) * 60.0);
		}
		LungeLastX = Drawn.IsSet() ? Drawn->Location.X : LungeLastX;
	}
	TestTrue(TEXT("An attack's leap of metres is drawn at a run, never faster"),
		LungeFastest > 0.9 * AttackRun && LungeFastest < 1.01 * AttackRun);
	TestTrue(TEXT("And the leap is closed once the run gets there"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, 1000.0, 5.0));

	// #7283: ACE moves a monster that waited to swing in one burst when the swing fires, from a stale view of its target,
	// and the burst can land metres past a target that has moved on. The client's sticky pull has it in reach: the body
	// goes to the simulation at once instead of following the burst out and coming back.
	FAcServerPathFollower Overshot;
	Overshot.NoteRunSpeed(500.0);
	Overshot.Observe(FVector::ZeroVector, FQuat::Identity, 1, 140.0, Tuning);
	Overshot.Observe(FVector::ZeroVector, FQuat::Identity, 2, 140.2, Tuning);
	Overshot.Sample(140.4, FVector::ZeroVector, Tuning);
	Overshot.Observe(FVector(1100.0, 0.0, 0.0), FQuat::Identity, 3, 140.45, Tuning);
	Overshot.SetSticky(true, FVector(600.0, 0.0, 0.0), 7);
	const FVector InReach(450.0, 0.0, 0.0);
	double OvershotFurthest = 0.0;
	bool bOvershotOnSimulation = true;
	for (double Now = 140.45; Now < 141.5; Now += 1.0 / 60.0)
	{
		Drawn = Overshot.Sample(Now, InReach, Tuning);
		OvershotFurthest = FMath::Max(OvershotFurthest, Drawn.IsSet() ? Drawn->Location.X : 0.0);
		bOvershotOnSimulation &= Overshot.GetLastState() == EAcServerPathState::OnSimulation;
	}
	TestTrue(TEXT("A burst past its target hands the body to the simulation at once"), bOvershotOnSimulation);
	TestTrue(TEXT("Never drawn out past the simulation, and ends on it"), OvershotFurthest < 460.0 &&
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, 450.0, 5.0));
	FAcServerPathFollower Short;
	Short.Observe(FVector::ZeroVector, FQuat::Identity, 1, 150.0, Tuning);
	Short.Observe(FVector::ZeroVector, FQuat::Identity, 2, 150.2, Tuning);
	Short.Sample(150.4, FVector::ZeroVector, Tuning);
	Short.Observe(FVector(200.0, 0.0, 0.0), FQuat::Identity, 3, 150.45, Tuning);
	Short.SetSticky(true, FVector(600.0, 0.0, 0.0), 7);
	Short.Sample(150.5, InReach, Tuning);
	TestEqual(TEXT("A burst still short of its target stays on the server's path"), Short.GetLastState(),
		EAcServerPathState::Sticky);

	// #7283: the player runs off from a stuck creature. The client's sticky pull ends after a second and its simulation
	// stands. With the chase on (off by default: ACE holds a monster still while it waits to swing, so the guess often
	// ran the wrong way), it runs after the target rather than standing, then sliding on the next swing's pull.
	FAcServerPathTuning ChaseTuning = Tuning;
	ChaseTuning.bChaseQuietTarget = true;
	FAcServerPathFollower Pursuer;
	Pursuer.NoteRunSpeed(500.0);
	Pursuer.Observe(FVector::ZeroVector, FQuat::Identity, 1, 130.0, ChaseTuning);
	Pursuer.Observe(FVector::ZeroVector, FQuat::Identity, 2, 130.2, ChaseTuning);
	double PursuitNow = 130.3;
	for (; PursuitNow < 131.0; PursuitNow += 1.0 / 60.0)
	{
		Pursuer.SetSticky(true, FVector(150.0, 0.0, 0.0), 7);
		Pursuer.Sample(PursuitNow, FVector::ZeroVector, ChaseTuning);
	}
	TestEqual(TEXT("The target it was stuck to is remembered"), Pursuer.GetRecentTargetId(), 7u);
	double PursuitFastest = 0.0;
	double PursuitLastX = 0.0;
	bool bFacedTarget = true;
	bool bChased = false;
	for (; PursuitNow < 133.5; PursuitNow += 1.0 / 60.0)
	{
		// The target runs off along +X at 4 m/s; the simulation stands where the swing left it.
		const double TargetX = 150.0 + 400.0 * FMath::Min(PursuitNow - 131.0, 1.5);
		Pursuer.SetSticky(false, FVector(TargetX, 0.0, 0.0));
		Drawn = Pursuer.Sample(PursuitNow, FVector::ZeroVector, ChaseTuning);
		if (Pursuer.GetLastState() == EAcServerPathState::Chasing)
		{
			bChased = true;
			PursuitFastest = FMath::Max(PursuitFastest, (Drawn->Location.X - PursuitLastX) * 60.0);
			bFacedTarget &= Drawn->Location.X < 100.0 ||FMath::IsNearlyEqual(Drawn->Rotation.Rotator().Yaw, 90.0, 1.0);
		}
		PursuitLastX = Drawn.IsSet() ? Drawn->Location.X : PursuitLastX;
	}
	TestTrue(TEXT("It runs after its target, no faster than a run, facing it"),
		bChased && bFacedTarget && PursuitFastest < 1.01 * AttackRun);
	TestTrue(TEXT("And stops in reach of it"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, 750.0 - ChaseTuning.StickyAttackDistance, 10.0));

	// Once its run speed is known, a leap is drawn no faster than a run.
	FAcServerPathFollower Runs;
	Runs.NoteRunSpeed(500.0);
	Runs.Observe(FVector::ZeroVector, FQuat::Identity, 1, 95.0, Tuning);
	Runs.Observe(FVector::ZeroVector, FQuat::Identity, 2, 95.2, Tuning);
	Runs.Sample(95.6, FVector::ZeroVector, Tuning);
	Runs.Observe(FVector(400.0, 0.0, 0.0), FQuat::Identity, 3, 95.4, Tuning);
	double RunsX = 0.0;
	for (const double Now : {95.7, 95.8, 95.9, 96.0})
	{
		RunsX = Drawn.IsSet() ? Drawn->Location.X : 0.0;
		Drawn = Runs.Sample(Now, FVector::ZeroVector, Tuning);
	}
	TestTrue(TEXT("A leap is drawn at the creature's run speed"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X - RunsX, 500.0 * Tuning.RunSpeedMargin * 0.1, 0.01));

	TestFalse(TEXT("A path far from the simulation (a teleport) draws the simulation"),
		Path.Sample(15.4, FVector(50000.0, 0.0, 0.0), Tuning).IsSet());
	TestEqual(TEXT("The newest arrival is reported"), Path.GetNewestArrival(), 15.4);

	// A run along +X at 5 m/s, facing along it (a mesh faces its yaw less 90), drawn at only 10 frames a second.
	FAcServerPathFollower Gait;
	const FQuat AlongX = FRotator(0.0, 90.0, 0.0).Quaternion();
	TestFalse(TEXT("No drawn motion before it is drawn"), Gait.GetDrawnMotion(100.0).IsSet());
	for (int32 Step = 0; Step <= 15; ++Step)
	{
		Gait.Observe(FVector(100.0 * Step, 0.0, 0.0), AlongX, Step + 1, 100.0 + 0.2 * Step, Tuning);
	}
	for (double Now = 100.6; Now < 103.0; Now += 0.1)
	{
		Gait.Sample(Now, FVector(500.0 * (Now - 100.3), 0.0, 0.0), Tuning);
	}
	const TOptional<FAcServerPathDrawnMotion> Motion = Gait.GetDrawnMotion(102.95);
	TestTrue(TEXT("The drawn motion is a forward run even at a low frame rate"),
		Motion.IsSet() && FMath::IsNearlyEqual(Motion->Forward, 500.0, 1.0) && FMath::Abs(Motion->Side) < 1.0 &&
		FMath::Abs(Motion->TurnRate) < 1.0);
	TestFalse(TEXT("No drawn motion once it has not been drawn for a while"), Gait.GetDrawnMotion(104.0).IsSet());

	// The same run stopping at 500 cm: the legs read the path ahead, so they slow before the body arrives.
	FAcServerPathFollower Stops;
	for (int32 Step = 0; Step <= 7; ++Step)
	{
		Stops.Observe(FVector(100.0 * FMath::Min(Step, 5), 0.0, 0.0), AlongX, Step + 1, 110.0 + 0.2 * Step, Tuning);
	}
	for (double Now = 110.6; Now < 111.36; Now += 0.1)
	{
		Stops.Sample(Now, FVector(500.0 * (Now - 110.3), 0.0, 0.0), Tuning);
	}
	const TOptional<FAcServerPathDrawnMotion> Slowing = Stops.GetDrawnMotion(111.35);
	TestTrue(TEXT("The drawn motion slows ahead of a stop on the server's path"),
		Slowing.IsSet() && Slowing->Forward < 300.0 && Slowing->Forward > 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcServerPathRejoinHoldTest,
	"Mattekar.Mirror.ServerPathRejoinHold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcServerPathRejoinHoldTest::RunTest(const FString&)
{
	FAcServerPathTuning Tuning;
	TOptional<FAcServerPathPose> Drawn;
	// #7412 rejoin hold. ACE holds a creature still at 0 while it waits to swing; the client's sticky pull carries the
	// simulation on to 600 with the player, and the body is drawn there. Then the server speaks again from behind it.
	const FVector Pulled600(600.0, 0.0, 0.0);
	const auto MakeQuietAttack = [&](FAcServerPathFollower& Follower, double& OutNow)
	{
		Follower.NoteRunSpeed(500.0);
		Follower.Observe(FVector::ZeroVector, FQuat::Identity, 1, 200.0, Tuning);
		Follower.Observe(FVector::ZeroVector, FQuat::Identity, 2, 200.2, Tuning);
		for (OutNow = 200.3; OutNow < 203.0; OutNow += 1.0 / 60.0)
		{
			Follower.SetSticky(true, FVector(750.0, 0.0, 0.0), 7);
			Follower.Sample(OutNow, Pulled600, Tuning);
		}
		Follower.SetSticky(false);
	};
	FAcServerPathFollower Rejoin;
	double RejoinNow = 0.0;
	MakeQuietAttack(Rejoin, RejoinNow);
	Drawn = Rejoin.Sample(RejoinNow, Pulled600, Tuning);
	TestTrue(TEXT("Rejoin: through the quiet attack the body is on the simulation"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, 600.0, 1.0) &&
		Rejoin.GetLastState() == EAcServerPathState::OnSimulation);
	// The server's burst lands at 200, then runs on at 10 m/s: it reaches the body on its third position.
	const double Resumed = RejoinNow;
	double RejoinLowest = Drawn->Location.X;
	double RejoinX = Drawn->Location.X;
	bool bHeld = true;
	int32 Count = 3;
	for (const double ServerX : {200.0, 400.0, 700.0, 900.0})
	{
		const double Arrival = Resumed + 0.2 * (Count - 3);
		Rejoin.Observe(FVector(ServerX, 0.0, 0.0), FQuat::Identity, Count++, Arrival, Tuning);
		for (double Now = Arrival; Now < Arrival + 0.2 - 1.0e-6; Now += 1.0 / 60.0)
		{
			Drawn = Rejoin.Sample(Now, Pulled600, Tuning);
			if (ServerX < 600.0)
			{
				bHeld &= Rejoin.GetLastState() == EAcServerPathState::RejoinHold;
			}
			if (Drawn.IsSet())
			{
				// Measured backward along +X since the last frame: a step back of any size is the artifact.
				RejoinLowest = FMath::Min(RejoinLowest, Drawn->Location.X - RejoinX);
				RejoinX = Drawn->Location.X;
			}
		}
	}
	TestTrue(TEXT("Rejoin: it stands while the server's path is still behind it"), bHeld);
	TestTrue(TEXT("Rejoin: it never steps back"), RejoinLowest > -0.01);
	// It stops there, still reporting its position (a quiet server just after an attack hands back to the simulation).
	for (double Now = Resumed + 0.8; Now < Resumed + 1.6; Now += 1.0 / 60.0)
	{
		if (Now >= Resumed + 0.2 * (Count - 3) - 1.0e-6)
		{
			Rejoin.Observe(FVector(900.0, 0.0, 0.0), FQuat::Identity, Count, Now, Tuning);
			++Count;
		}
		Drawn = Rejoin.Sample(Now, Pulled600, Tuning);
	}
	TestTrue(TEXT("Rejoin: once the path passes it, it follows the path on"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, 900.0, 1.0) &&
		Rejoin.GetLastState() != EAcServerPathState::RejoinHold);

	// Swinging again at a target just behind the held body (550): judged from the held pose, the resumed point at 200
	// read as past that target and handed the body back to the simulation. The hold keeps it standing.
	FAcServerPathFollower Swinging;
	double SwingingNow = 0.0;
	MakeQuietAttack(Swinging, SwingingNow);
	Swinging.SetSticky(true, FVector(550.0, 0.0, 0.0), 7);
	Swinging.Observe(FVector(200.0, 0.0, 0.0), FQuat::Identity, 3, SwingingNow, Tuning);
	bool bSwingingHeld = true;
	for (double Now = SwingingNow; Now < SwingingNow + 0.15; Now += 1.0 / 60.0)
	{
		Drawn = Swinging.Sample(Now, Pulled600, Tuning);
		bSwingingHeld &= Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, 600.0, 1.0) &&
			Swinging.GetLastState() == EAcServerPathState::RejoinHold;
	}
	TestTrue(TEXT("Rejoin: a swing at a target behind the held body keeps the hold"), bSwingingHeld);

	// The server speaks again already past the body: it follows at once, from where it stands.
	FAcServerPathFollower Passed;
	double PassedNow = 0.0;
	MakeQuietAttack(Passed, PassedNow);
	Passed.Observe(FVector(800.0, 0.0, 0.0), FQuat::Identity, 3, PassedNow, Tuning);
	Drawn = Passed.Sample(PassedNow, Pulled600, Tuning);
	TestTrue(TEXT("Rejoin: a path already past the body is followed at once"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, 600.0, 1.0) &&
		Passed.GetLastState() != EAcServerPathState::RejoinHold);
	Drawn = Passed.Sample(PassedNow + 0.2, Pulled600, Tuning);
	TestTrue(TEXT("Rejoin: and the body goes on toward it"), Drawn.IsSet() && Drawn->Location.X > 610.0);

	// The server's path stops short of the body and stands there: after the hold times out it goes to the server.
	FAcServerPathFollower Short400;
	double ShortNow = 0.0;
	MakeQuietAttack(Short400, ShortNow);
	int32 ShortCount = 3;
	double NextArrival = ShortNow;
	bool bHeldToTimeout = true;
	for (double Now = ShortNow; Now < ShortNow + 3.0; Now += 1.0 / 60.0)
	{
		if (Now >= NextArrival - 1.0e-6)
		{
			Short400.Observe(FVector(400.0, 0.0, 0.0), FQuat::Identity, ShortCount++, Now, Tuning);
			NextArrival += 0.2;
		}
		Drawn = Short400.Sample(Now, Pulled600, Tuning);
		if (Now < ShortNow + Tuning.RejoinHoldSeconds - 0.02)
		{
			bHeldToTimeout &= Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, 600.0, 1.0) &&
				Short400.GetLastState() == EAcServerPathState::RejoinHold;
		}
	}
	TestTrue(TEXT("Rejoin: it holds until the timeout"), bHeldToTimeout);
	TestTrue(TEXT("Rejoin: then follows the server's path as before"),
		Drawn.IsSet() && FMath::IsNearlyEqual(Drawn->Location.X, 400.0, 1.0) &&
		Short400.GetLastState() != EAcServerPathState::RejoinHold);

	// Off (RejoinHoldMs 0), the body steps back onto the server's path as before.
	FAcServerPathTuning NoHold = Tuning;
	NoHold.RejoinHoldSeconds = 0.0;
	FAcServerPathFollower Unheld;
	double UnheldNow = 0.0;
	MakeQuietAttack(Unheld, UnheldNow);
	Unheld.Observe(FVector(200.0, 0.0, 0.0), FQuat::Identity, 3, UnheldNow, NoHold);
	for (double Now = UnheldNow; Now < UnheldNow + 0.5; Now += 1.0 / 60.0)
	{
		Drawn = Unheld.Sample(Now, Pulled600, NoHold);
	}
	TestTrue(TEXT("Rejoin off: it steps back toward the server"), Drawn.IsSet() && Drawn->Location.X < 500.0);
	return true;
}
#endif
