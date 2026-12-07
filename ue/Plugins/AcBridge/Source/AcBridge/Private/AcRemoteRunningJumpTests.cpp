#if WITH_DEV_AUTOMATION_TESTS

#include "AcRemoteRunningJump.h"

#include "AcCore/AcMotionInterpreter.h"
#include "AcNativeOriginalViewFrame.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRemoteRunningJumpTest, "Mattekar.Mirror.RemoteRunningJump",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A remote player seen at 60 fps: it runs along +X, jumps, and lands in Ready while the simulation stands where it
// landed (retail's stall) unless a test moves it.
struct FRemoteJumpScene
{
	static constexpr double Step = 1.0 / 60.0;

	FAcRemoteRunningJump Jump;
	FAcNativeRemoteLandingSample Motion;
	AcObject Object{};
	FVector Body{FVector::ZeroVector};
	FVector Drawn{FVector::ZeroVector};
	double Now = 0.0;
	// The terrain height under X, Y; none loaded unless a test lays some.
	TFunction<TOptional<double>(double, double)> Ground = [](double, double) { return TOptional<double>(); };

	FRemoteJumpScene()
	{
		Object.playback_anim_id = 0x03000042;
		Object.playback_flags = AC_PLAYBACK_VALID | AC_PLAYBACK_CYCLIC;
		Object.playback_high_frame = 20;
		Object.playback_framerate = 30.0f;
		Motion.Instance = 1;
		Motion.Style = 0x8000003D;
	}

	const FVector& Frame()
	{
		Drawn = Jump.Apply(Body, Body, Object, Motion, Now, Ground);
		Now += Step;
		return Drawn;
	}

	/** MotionSpeed: the run motion's own speed when the simulation runs slower (charging a jump), else Speed. */
	void Run(double Speed, double Seconds, double MotionSpeed = 0.0)
	{
		Motion.ForwardCommand = AcCore::MotionCommand::RunForward;
		Motion.ForwardSpeed = MotionSpeed > 0.0 ? MotionSpeed : Speed;
		Motion.bGrounded = true;
		Motion.Velocity = FVector::ZeroVector;
		for (double Elapsed = 0.0; Elapsed < Seconds; Elapsed += Step)
		{
			Frame();
			Body.X += Speed * Step;
		}
	}

	/** Leaves the ground at VerticalSpeed and flies Frames frames, returning whether the drawn body followed the
	 *  simulation exactly with no borrowed pose. */
	bool Leave(double Speed, double VerticalSpeed, int32 Frames)
	{
		Motion.ForwardCommand = VerticalSpeed > 0.0 ? AcCore::MotionCommand::Ready : AcCore::MotionCommand::RunForward;
		Motion.MotionStamp += VerticalSpeed > 0.0 ? 1 : 0;
		Motion.ForwardSpeed = VerticalSpeed > 0.0 ? 0.0 : Speed;
		Motion.bGrounded = false;
		Motion.Velocity.Z = VerticalSpeed;
		bool bFollowed = true;
		for (int32 Index = 0; Index < Frames; ++Index)
		{
			const FVector Simulated = Body;
			bFollowed &= Frame().Equals(Simulated) && !Jump.GetRunPose().IsSet();
			Body += FVector(Speed * Step, 0.0, VerticalSpeed > 0.0 ? 1.0 : -1.0);
		}
		Body.Z = 0.0;
		Motion.bGrounded = true;
		Motion.Velocity = FVector::ZeroVector;
		return bFollowed;
	}

	void Wait(double Seconds)
	{
		for (double Elapsed = 0.0; Elapsed < Seconds; Elapsed += Step)
		{
			Frame();
		}
	}
};

bool FAcRemoteRunningJumpTest::RunTest(const FString&)
{
	constexpr double Speed = 600.0;
	{
		// A sample at the apex can carry no vertical speed and no contact: that is not a landing.
		FRemoteJumpScene Scene;
		Scene.Run(Speed, 0.5);
		Scene.Leave(Speed, 350.0, 18);
		Scene.Motion.bGrounded = false;
		Scene.Motion.Velocity.Z = 0.0;
		Scene.Body.Z = 18.0;
		const FVector Apex = Scene.Body;
		TestTrue(TEXT("A still apex follows the simulation"), Scene.Frame().Equals(Apex));
		Scene.Motion.Velocity.Z = -350.0;
		for (int32 Index = 0; Index < 18; ++Index)
		{
			Scene.Body += FVector(Speed * FRemoteJumpScene::Step, 0.0, -1.0);
			const FVector Simulated = Scene.Body;
			TestTrue(TEXT("The descent follows the simulation"), Scene.Frame().Equals(Simulated));
		}
		Scene.Body.Z = 0.0;
		Scene.Motion.Velocity.Z = 0.0;
		const FVector Landed = Scene.Body;
		Scene.Frame();
		Scene.Wait(0.3);
		TestTrue(TEXT("A still sample after the descent lands and runs on"), Scene.Drawn.X - Landed.X > 0.5 * Speed * 0.3);
	}
	{
		FRemoteJumpScene Scene;
		Scene.Run(Speed, 0.5);
		TestTrue(TEXT("The arc is the simulation's"), Scene.Leave(Speed, 350.0, 36));
		const FVector Landed = Scene.Body;
		Scene.Frame();
		Scene.Wait(0.4);
		TestTrue(TEXT("The body keeps running at the pre-jump speed while the simulation stands"),
			FMath::IsNearlyEqual(Scene.Drawn.X - Landed.X, Speed * (0.4 + FRemoteJumpScene::Step), 2.0 * Speed * FRemoteJumpScene::Step));
		const TOptional<FAcAnimationCursorSampler::FSample> Pose = Scene.Jump.GetRunPose();
		TestTrue(TEXT("The pre-jump run cycle poses the advancing body"),
			Pose && Pose->Node.AnimationId == Scene.Object.playback_anim_id);

		// The next grounded server position, a little ahead of the guess and to the side.
		const FVector Before = Scene.Drawn;
		const FVector Server(Before.X + 50.0, 12.0, 0.0);
		Scene.Motion.GroundPositionStamp = 1;
		Scene.Motion.GroundServerOffset = Server - Scene.Body;
		Scene.Frame();
		TestTrue(TEXT("A new server position does not jump the body"),
			FVector::Dist(Scene.Drawn, Before) <= 1.5 * Speed * FRemoteJumpScene::Step);
		const double Applied = Scene.Now - FRemoteJumpScene::Step;
		Scene.Wait(1.1);
		const double Age = Scene.Now - FRemoteJumpScene::Step - Applied;
		TestTrue(TEXT("The body runs on from the server position once its correction has eased out"),
			Scene.Drawn.Equals(FVector(Server.X + Speed * Age, Server.Y, 0.0), 4.0));

		// The stop: a new Ready motion. The simulation still closes in on its last server position.
		++Scene.Motion.MotionStamp;
		double Last = Scene.Frame().X;
		bool bNeverBack = true;
		const double Final = Server.X + 100.0;
		while (Scene.Body.X < Final)
		{
			Scene.Body.X = FMath::Min(Final, Scene.Body.X + 1200.0 * FRemoteJumpScene::Step);
			bNeverBack &= Scene.Frame().X >= Last - 0.01;
			Last = Scene.Drawn.X;
		}
		TestTrue(TEXT("Handing back waits for the simulation instead of sliding toward it"), bNeverBack);
		Scene.Wait(3.0);
		TestTrue(TEXT("Handing back ends on the simulation"), Scene.Drawn.Equals(Scene.Body, 0.01));
		TestTrue(TEXT("Handing back ends the borrowed pose and offset"),
			!Scene.Jump.GetRunPose().IsSet() && Scene.Jump.GetOffset().IsNearlyZero());
	}

	{
		// #7283 owner capture: a player at 11 m/s holds forward through a long jump. The first grounded position arrives
		// 0.41 s after the landing but reports where the player was 0.4 s later (arrival jitter); the next ones follow
		// about a second apart, as far ahead. The simulation closes in on each position at about 20 m/s and stands.
		// Charging the jump slows the simulated run to 70% (w680 live take), but the player runs on at full speed. Then the
		// ground falls away at a 0.5 slope (w680 live take: 8 m down between two positions).
		constexpr double FastSpeed = 1100.0;
		constexpr double Lead = 0.4;
		FRemoteJumpScene Scene;
		Scene.Run(FastSpeed, 0.5);
		Scene.Run(0.7 * FastSpeed, 0.4, FastSpeed);
		Scene.Leave(0.7 * FastSpeed, 350.0, 36);
		const double LandedX = Scene.Body.X;
		const double LandedAt = Scene.Now;
		const double SlopeStart = LandedX + 1.5 * FastSpeed;
		const auto Terrain = [SlopeStart](double X) { return X < SlopeStart ? 0.0 : -0.5 * (X - SlopeStart); };
		Scene.Ground = [Terrain](double X, double) { return TOptional<double>(Terrain(X)); };
		double Floating = 0.0;
		double ServerX = LandedX;
		double ServerAt = LandedAt;
		double NextUpdate = 0.41;
		bool bRunning = false;
		double Slowest = TNumericLimits<double>::Max();
		double Fastest = 0.0;
		bool bPosed = true;
		double Last = Scene.Frame().X;
		auto Advance = [&](double Seconds)
		{
			for (double Elapsed = 0.0; Elapsed < Seconds; Elapsed += FRemoteJumpScene::Step)
			{
				const double SinceLanding = Scene.Now - LandedAt;
				if (SinceLanding >= NextUpdate)
				{
					ServerX = LandedX + FastSpeed * (SinceLanding + Lead);
					ServerAt = Scene.Now;
					++Scene.Motion.GroundPositionStamp;
					NextUpdate += 1.0;
				}
				const double Target = ServerX + (bRunning ? FastSpeed * (Scene.Now - ServerAt) : 0.0);
				Scene.Body.X = FMath::Min(Target, Scene.Body.X + FMath::Max(2000.0, FastSpeed) * FRemoteJumpScene::Step);
				Scene.Body.Z = Terrain(Scene.Body.X);
				Scene.Motion.GroundServerOffset = FVector(ServerX, 0.0, Terrain(ServerX)) - Scene.Body;
				const double Moved = Scene.Frame().X - Last;
				if (!bRunning)
				{
					Floating = FMath::Max(Floating, FMath::Abs(Scene.Drawn.Z - Terrain(Scene.Drawn.X)));
				}
				Last = Scene.Drawn.X;
				Slowest = FMath::Min(Slowest, Moved / FRemoteJumpScene::Step);
				Fastest = FMath::Max(Fastest, Moved / FRemoteJumpScene::Step);
			}
		};
		for (int32 Second = 0; Second < 3; ++Second)
		{
			Advance(1.0);
			bPosed &= Scene.Jump.GetRunPose().IsSet();
		}
		TestTrue(TEXT("Holding forward through a fast jump keeps the body running between positions"),
			Slowest > 0.5 * FastSpeed);
		TestTrue(TEXT("An early position eases in without lunging"), Fastest < (1.0 + 0.5 + 0.1) * FastSpeed);
		TestTrue(TEXT("The run cycle poses the body the whole way"), bPosed);
		TestTrue(TEXT("The body runs on the ground, down the slope too"), Floating < 1.0);
		TestTrue(TEXT("The body stays near the player's real run"),
			FMath::Abs(Scene.Drawn.X - (LandedX + FastSpeed * (Scene.Now - FRemoteJumpScene::Step - LandedAt + Lead))) < 150.0);

		// The run motion resumes: the simulation runs again from behind the body. The body never stops or backs up, and
		// it rejoins the running simulation, so a following jump is seen.
		Scene.Motion.ForwardCommand = AcCore::MotionCommand::RunForward;
		Scene.Motion.ForwardSpeed = FastSpeed;
		++Scene.Motion.MotionStamp;
		bRunning = true;
		Slowest = TNumericLimits<double>::Max();
		Advance(3.0);
		TestTrue(TEXT("A resumed run never holds or backs up the body"), Slowest > 0.3 * FastSpeed);
		TestTrue(TEXT("A resumed run rejoins the simulation"),
			Scene.Drawn.Equals(Scene.Body, 0.01) && Scene.Jump.GetOffset().IsNearlyZero());
		TestTrue(TEXT("The next running jump is seen"), Scene.Leave(FastSpeed, 350.0, 2) &&
			Scene.Jump.GetTrace().Phase == 2);
	}

	{
		// The stop's own grounded position arrives in the same frame as the stop motion, a little ahead of the body: the
		// hand-back waits while the simulation closes in on it, never backing the body up, and ends on it.
		FRemoteJumpScene Scene;
		Scene.Run(Speed, 0.5);
		Scene.Leave(Speed, 350.0, 36);
		Scene.Frame();
		Scene.Wait(0.5);
		const double StopX = Scene.Drawn.X + 60.0;
		++Scene.Motion.MotionStamp;
		++Scene.Motion.GroundPositionStamp;
		Scene.Motion.GroundServerOffset = FVector(StopX - Scene.Body.X, 0.0, 0.0);
		double Last = Scene.Frame().X;
		bool bNeverBack = true;
		for (double Elapsed = 0.0; Elapsed < 3.0; Elapsed += FRemoteJumpScene::Step)
		{
			Scene.Body.X = FMath::Min(StopX, Scene.Body.X + 1200.0 * FRemoteJumpScene::Step);
			Scene.Motion.GroundServerOffset = FVector(StopX - Scene.Body.X, 0.0, 0.0);
			bNeverBack &= Scene.Frame().X >= Last - 0.01;
			Last = Scene.Drawn.X;
		}
		TestTrue(TEXT("A stop whose position came with it never backs the body up"), bNeverBack);
		TestTrue(TEXT("That hand-back ends on the simulation"), Scene.Drawn.Equals(Scene.Body, 0.01));
	}

	for (const double FrameGap : {FRemoteJumpScene::Step, 0.4})
	{
		// Landing on the terrain, then running onto a bridge: the bank falls 3 m away under the deck. The body stays on
		// the deck's height instead of dropping to the riverbed, also when one long frame crosses the bank.
		FRemoteJumpScene Scene;
		Scene.Run(Speed, 0.5);
		Scene.Leave(Speed, 350.0, 36);
		const double BankX = Scene.Body.X + 200.0;
		Scene.Ground = [BankX](double X, double) { return TOptional<double>(X < BankX ? 0.0 : -300.0); };
		Scene.Frame();
		Scene.Wait(0.1);
		Scene.Now += FrameGap - FRemoteJumpScene::Step;
		double Lowest = 0.0;
		double Farthest = 0.0;
		for (double Elapsed = 0.0; Elapsed < 0.6; Elapsed += FRemoteJumpScene::Step)
		{
			Lowest = FMath::Min(Lowest, Scene.Frame().Z);
			Farthest = FMath::Max(Farthest, Scene.Drawn.X);
		}
		TestTrue(TEXT("The run reaches the bridge"), Farthest > BankX + 100.0);
		TestTrue(TEXT("Running off the bank onto a bridge keeps the body's height"), Lowest > -1.0);
	}

	for (const double RunSpeed : {Speed, 1000.0})
	{
		FRemoteJumpScene Scene;
		Scene.Run(RunSpeed, 0.5);
		Scene.Leave(RunSpeed, 350.0, 36);
		const FVector Landed = Scene.Body;
		double Farthest = 0.0;
		for (double Elapsed = 0.0; Elapsed < 5.0; Elapsed += FRemoteJumpScene::Step)
		{
			Farthest = FMath::Max(Farthest, Scene.Frame().X - Landed.X);
		}
		TestTrue(TEXT("The time or distance limit bounds a missing update"),
			FMath::IsNearlyEqual(Farthest, FMath::Min(RunSpeed * 1.6, 2000.0), 0.5));
		TestTrue(TEXT("With no update at all the body returns to the simulation"),
			Scene.Drawn.Equals(Scene.Body, 0.01) && Scene.Jump.GetOffset().IsNearlyZero());
	}

	{
		FRemoteJumpScene Scene;
		Scene.Run(Speed, 0.5);
		TestTrue(TEXT("Running off a ledge cannot seed a running jump"), Scene.Leave(Speed, -85.0, 20));
		Scene.Motion.ForwardCommand = AcCore::MotionCommand::Ready;
		const FVector Landed = Scene.Body;
		TestTrue(TEXT("Nor is anything predicted after it"), Scene.Frame().Equals(Landed));
	}

	{
		FRemoteJumpScene Scene;
		Scene.Run(Speed, 0.5);
		Scene.Leave(Speed, 350.0, 36);
		Scene.Wait(0.3);
		++Scene.Motion.TeleportStamp;
		Scene.Body = FVector(5000.0, 0.0, 0.0);
		TestTrue(TEXT("A remote teleport drops the prediction and the borrowed pose"),
			Scene.Frame().Equals(Scene.Body) && !Scene.Jump.GetRunPose().IsSet());
	}
	return true;
}

#endif
