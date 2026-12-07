#include "AcRemoteRunningJump.h"

#include "AcCore/AcMotionInterpreter.h"
#include "AcNativeOriginalViewFrame.h"
#include "Math/UnrealMathUtility.h"

// Measured live (#7283): the server's grounded positions arrive about once a second (up to ~1.5 s), and a running
// player covers 6-11 m in that time. Predict one late update's worth, bound the distance for very fast runners,
// and wait a little longer for the next position before handing back to the simulation.
static constexpr double PredictionSeconds = 1.6;
static constexpr double PredictionCentimeters = 2000.0;
static constexpr double HoldSeconds = 1.0;
// Each new server position's correction decays by e in this time, but eases out no faster than this share of the run
// speed on top of the run, so a position that arrives early never lunges the body.
static constexpr double CorrectionSeconds = 0.4;
static constexpr double CatchUpShare = 0.5;
static constexpr double MinCatchUpSpeed = 100.0;
// A position's arrival jitters by about 0.3 s (#7283 owner capture: 8.9 m in 0.54 s at 11 m/s), so a fast runner's
// correction can pass 3 m; a larger one than this hands back instead.
static constexpr double MinMaxCorrection = 300.0;
static constexpr double MaxCorrectionSeconds = 0.6;
// A server position short of half the predicted advance, or this far off the line, means the player stopped or turned.
static constexpr double StopProgress = 0.5;
static constexpr double TurnTolerance = 150.0;
static constexpr double MinTestedAdvance = 100.0;
// Handing back: hold while the simulation closes the gap, else decay toward it at a bounded speed.
static constexpr double ConvergeSeconds = 0.15;
static constexpr double ConvergeHoldSeconds = 1.2;
// A run that resumed during the prediction hands back once the running simulation is this close to the body.
static constexpr double RejoinCentimeters = 50.0;
// The simulation steps at ~30 Hz, so it counts as closing in for this long after its last step toward the body.
static constexpr double ApproachSeconds = 0.25;
static constexpr double MinConvergeSpeed = 600.0;
static constexpr double MinForwardSpeed = 30.0;
static constexpr double MinRunSpeed = 100.0;
static constexpr double MaxRunSpeed = 1500.0;
static constexpr double MaxSlope = 0.6;
// The jump's Ready motion can arrive just before the launch, and a jump needs a little run to measure.
static constexpr double RunToJumpSeconds = 0.25;
static constexpr double MinRunSeconds = 0.15;
static constexpr double VelocitySeconds = 0.3;
static constexpr double MaxObservationGap = 0.5;
// A position within this of the terrain stands on it (not on a floor, bridge or roof).
static constexpr double TerrainTolerance = 50.0;
// Ground under the predicted body that changes height faster than this per frame is not ground it runs on.
static constexpr double MaxTerrainSlope = 1.2;
static constexpr double TerrainStepAllowance = 15.0;
static constexpr double TerrainSampleSpacing = 50.0;

FVector FAcRemoteRunningJump::Apply(const FVector& Drawn, const FVector& Simulated, const AcObject& Object,
	const FAcNativeRemoteLandingSample& Motion, double Now, FGroundHeight GroundHeight)
{
	using namespace AcCore::MotionCommand;
	const double Delta = LastTime ? Now - *LastTime : 0.0;
	if (!LastTime || Delta < 0.0 || Delta > MaxObservationGap ||
		Instance != Motion.Instance || TeleportStamp != Motion.TeleportStamp)
	{
		*this = {};
		Instance = Motion.Instance;
		TeleportStamp = Motion.TeleportStamp;
		PreviousDrawn = Drawn;
		Previous = Drawn;
	}
	LastTime = Now;
	const bool bForward = Motion.ForwardCommand == RunForward || Motion.ForwardCommand == WalkForward;
	const bool bReady = Motion.ForwardCommand == Ready;
	const bool bSameStyle = Motion.Style == RunStyle;
	// Retail zeroes the vertical velocity on landing, which covers a contact the shadow has not reported yet.
	const bool bGrounded = Motion.bGrounded || FMath::IsNearlyZero(Motion.Velocity.Z, 1.0e-3);
	const bool bLaunching = !bGrounded && Motion.Velocity.Z > MinForwardSpeed;

	if ((Phase == EPhase::Idle || Phase == EPhase::Running) && bGrounded && bForward)
	{
		if (Phase != EPhase::Running || !bSameStyle)
		{
			Phase = EPhase::Running;
			RunSince = Now;
			RunSamples.Reset();
			RunMotionSpeed = 0.0;
		}
		if (Motion.ForwardSpeed > 0.0)
		{
			RunMotionSpeed = Motion.ForwardSpeed;
		}
		// The run's speed and slope over the last VelocitySeconds of drawn positions.
		RunSamples.Add({Now, Drawn});
		int32 Expired = 0;
		while (Expired + 1 < RunSamples.Num() && RunSamples[Expired + 1].Key <= Now - VelocitySeconds)
		{
			++Expired;
		}
		RunSamples.RemoveAt(0, Expired, EAllowShrinking::No);
		const double Span = Now - RunSamples[0].Key;
		if (Span > 0.0)
		{
			const FVector Moved = Drawn - RunSamples[0].Value;
			Velocity = FVector2D(Moved) / Span;
			VerticalRate = Moved.Z / Span;
		}
		RunSeen = Now;
		RunStyle = Motion.Style;
		MotionStamp = Motion.MotionStamp;
		RunClip = {};
		constexpr uint32 Cycle = AC_PLAYBACK_VALID | AC_PLAYBACK_CYCLIC;
		if ((Object.playback_flags & Cycle) == Cycle && Object.playback_anim_id != 0 &&
			Object.playback_high_frame > Object.playback_low_frame && Object.playback_framerate > 0.0f)
		{
			RunClip.AnimationId = Object.playback_anim_id;
			RunClip.Generation = Object.playback_seq;
			RunClip.LowFrame = Object.playback_low_frame;
			RunClip.HighFrame = Object.playback_high_frame;
			RunClip.SignedFps = Object.playback_framerate;
			RunClip.Flags = Object.playback_flags;
			RunClip.Cursor = Object.playback_frame;
		}
		AnimationTime = Now;
	}
	else if (Phase == EPhase::Running)
	{
		// A rising launch tells a jump from running over a ledge.
		if (bLaunching && (bReady || bForward) && bSameStyle && Now - RunSeen <= RunToJumpSeconds &&
			Now - RunSince >= MinRunSeconds && Velocity.Size() >= MinRunSpeed)
		{
			Phase = EPhase::Airborne;
			bSawDescent = false;
			// Charging the jump slows the run it measured; the player runs on at the run motion's own speed.
			if (RunMotionSpeed > 0.0)
			{
				Velocity = Velocity.GetSafeNormal() * RunMotionSpeed;
			}
			Velocity = Velocity.GetClampedToMaxSize(MaxRunSpeed);
			VerticalRate = FMath::Clamp(VerticalRate, -MaxSlope * Velocity.Size(), MaxSlope * Velocity.Size());
			MotionStamp = Motion.MotionStamp;
			bSawAirborneReady = bReady;
		}
		else if (!bGrounded || Now - RunSeen > RunToJumpSeconds || (!bReady && !bForward) || !bSameStyle)
		{
			Phase = EPhase::Idle;
		}
	}
	else if (Phase == EPhase::Airborne)
	{
		if (bReady && !bSawAirborneReady)
		{
			// The jump's Ready motion can be published on either side of the launch vector.
			bSawAirborneReady = true;
			MotionStamp = Motion.MotionStamp;
		}
		bSawDescent = bSawDescent || Motion.Velocity.Z < -MinForwardSpeed;
		if (!bSameStyle || MotionStamp != Motion.MotionStamp || (!bReady && !bForward))
		{
			Phase = EPhase::Idle;
		}
		else if (Motion.bGrounded || (bGrounded && bSawDescent))
		{
			// A zero vertical speed lands only on the way down, never at the apex.
			if (bReady)
			{
				StartPredicting(Drawn, Now);
				bOnTerrain = IsOnTerrain(Drawn, GroundHeight);
				GroundPositionStamp = Motion.GroundPositionStamp;
			}
			else
			{
				Phase = EPhase::Idle;
			}
		}
	}
	else if (Phase == EPhase::Predicting)
	{
		const double CatchUpSpeed = FMath::Max(CatchUpShare * Velocity.Size(), MinCatchUpSpeed);
		const double Decay = 1.0 - FMath::Exp(-Delta / CorrectionSeconds);
		const FVector2D CatchUp = (FVector2D(Correction) * Decay).GetClampedToMaxSize(CatchUpSpeed * Delta);
		Correction -= FVector(CatchUp.X, CatchUp.Y, Correction.Z * Decay);
		if (!bGrounded && !bAirborne)
		{
			// A chained jump or a drop: keep the ground track and follow the simulation's height change on top of it.
			bAirborne = true;
			bSawAirborneReady = false;
			bSawDescent = false;
			AirborneHeightOffset = Previous.Z - Correction.Z - Drawn.Z;
		}
		else if (bAirborne)
		{
			bSawDescent = bSawDescent || Motion.Velocity.Z < -MinForwardSpeed;
		}
		if (bAirborne && (Motion.bGrounded || (bGrounded && bSawDescent)))
		{
			// As on the first landing, a zero vertical speed lands only on the way down.
			bAirborne = false;
			Reference.Z = Drawn.Z - VerticalRate * FMath::Min(Now - ReferenceTime, PredictionSeconds);
			Correction.Z = Previous.Z - Drawn.Z;
			// The landing may be on a bridge or roof, or back on the terrain: judge it again.
			bOnTerrain = IsOnTerrain(Drawn, GroundHeight);
		}
		if (bAirborne && bReady && !bSawAirborneReady)
		{
			bSawAirborneReady = true;
			MotionStamp = Motion.MotionStamp;
		}
		if (bForward && bSameStyle && !bAirborne)
		{
			// The run resumed: the simulation runs again from behind the body, so keep drawing the run until it is close.
			MotionStamp = Motion.MotionStamp;
		}
		if ((!bReady && !bForward) || !bSameStyle || MotionStamp != Motion.MotionStamp)
		{
			// A stop's own position comes with the next server update, unless it came this frame: then the simulation
			// is already closing in on it, which the hand-back waits for.
			const bool bFreshPosition = Motion.GroundServerOffset && Motion.GroundPositionStamp != GroundPositionStamp;
			GroundPositionStamp = Motion.GroundPositionStamp;
			StartConverging(Now, !bFreshPosition);
		}
		else if (Motion.GroundServerOffset && Motion.GroundPositionStamp != GroundPositionStamp)
		{
			GroundPositionStamp = Motion.GroundPositionStamp;
			const FVector Server = Simulated + *Motion.GroundServerOffset;
			const double Elapsed = FMath::Max(Now - ReferenceTime, 1.0e-3);
			const FVector2D Direction = Velocity.GetSafeNormal();
			const FVector2D Advance(Server - Reference);
			const double Expected = FMath::Min(Velocity.Size() * FMath::Min(Elapsed, PredictionSeconds),
				PredictionCentimeters);
			const bool bStoppedOrTurned = Expected > MinTestedAdvance &&
				(FVector2D::DotProduct(Advance, Direction) < StopProgress * Expected ||
					FMath::Abs(FVector2D::CrossProduct(Advance, Direction)) > TurnTolerance + 0.25 * Expected);
			if (bStoppedOrTurned)
			{
				StartConverging(Now, false);
			}
			else
			{
				// Keep this frame where the old track puts it, so the body neither stalls nor jumps on the update.
				const FVector OldTrack = Predict(Drawn, Now) + Correction;
				const double MaxRate = MaxSlope * Velocity.Size();
				VerticalRate = FMath::Clamp((Server.Z - Reference.Z) / Elapsed, -MaxRate, MaxRate);
				Reference = Server;
				ReferenceTime = Now;
				bOnTerrain = IsOnTerrain(Server, GroundHeight);
				Correction = OldTrack - Predict(Drawn, Now);
				// Height is the terrain's or a guess between positions; only a horizontal miss means the run went wrong.
				if (FVector2D(Correction).Size() > FMath::Max(MinMaxCorrection, MaxCorrectionSeconds * Velocity.Size()))
				{
					StartConverging(Now, false);
				}
			}
		}
		else if (Now - ReferenceTime > PredictionSeconds + HoldSeconds)
		{
			StartConverging(Now, false);
		}
	}
	else if (Phase == EPhase::Converging && bLaunching && bReady && bSameStyle && Now - PhaseStart <= RunToJumpSeconds)
	{
		// The chained jump's motion arrived before its launch and looked like a stop: carry on from here.
		Phase = EPhase::Predicting;
		MotionStamp = Motion.MotionStamp;
		bSawAirborneReady = true;
		bAirborne = true;
		bSawDescent = false;
		AirborneHeightOffset = Previous.Z - Drawn.Z;
		Reference = Previous;
		ReferenceTime = Now;
		Correction = FVector::ZeroVector;
	}

	FVector Next = Drawn;
	if (Phase == EPhase::Predicting)
	{
		Next = Predict(Drawn, Now) + Correction;
		if (!bAirborne && bOnTerrain)
		{
			// Between positions the body is drawn far ahead of the simulation: put it on the ground it runs over.
			const TOptional<double> Ground = GroundHeight(Next.X, Next.Y);
			if (Ground && LeavesTerrain(Previous, Next, GroundHeight))
			{
				// The terrain falls away or rises steeper than anyone runs (a bridge leaving its bank, a wall): the
				// body has left it, so keep its height until the next position says where it is.
				bOnTerrain = false;
				Correction.Z += Previous.Z - Next.Z;
				Next.Z = Previous.Z;
			}
			else if (Ground)
			{
				Next.Z = *Ground;
			}
		}
		if (bForward && FVector2D(Next - Drawn).Size() < RejoinCentimeters)
		{
			StartConverging(Now, false);
		}
	}
	else if (Phase == EPhase::Converging)
	{
		const FVector Gap = Previous - Drawn;
		if (FVector2D::DotProduct(FVector2D(Drawn - PreviousDrawn), FVector2D(Gap)) > 0.0)
		{
			LastApproach = Now;
		}
		// A running simulation is never waited for: holding the body would read as a stop.
		const bool bSettling = !bForward && (Now - LastApproach < ApproachSeconds ||
			(bAwaitServer && Motion.GroundPositionStamp == GroundPositionStamp));
		// Decay last frame's offset from the simulation, so the body rejoins it even while it moves.
		const FVector Remaining = Offset * FMath::Exp(-Delta / ConvergeSeconds);
		if (Remaining.Size() < 2.0)
		{
			Phase = EPhase::Idle;
		}
		else if (bSettling && Now - PhaseStart < ConvergeHoldSeconds)
		{
			// The simulation is still closing in on the player's newest position, or that position is still on its
			// way: wait for it rather than slide back and forth.
			Next = FVector(Previous.X, Previous.Y, Drawn.Z + Gap.Z * FMath::Exp(-Delta / ConvergeSeconds));
		}
		else
		{
			const double MaxStep = FMath::Max(2.0 * Velocity.Size(), MinConvergeSpeed) * Delta;
			Next = Previous + (Drawn + Remaining - Previous).GetClampedToMaxSize(MaxStep);
		}
	}

	const double Speed = Velocity.Size();
	bPosingRun = (Phase == EPhase::Predicting || Phase == EPhase::Converging) && !bAirborne && Delta > 0.0 &&
		FVector2D::DotProduct(FVector2D(Next - Previous), Velocity.GetSafeNormal()) > 0.3 * Speed * Delta;
	Previous = Next;
	PreviousDrawn = Drawn;
	Offset = Next - Drawn;
	Trace = {static_cast<uint8>(Phase), bPosingRun && RunClip.AnimationId != 0, bGrounded, Motion.ForwardCommand,
		Motion.MotionStamp, Motion.GroundPositionStamp, Motion.Velocity.Z, Speed};
	return Next;
}

void FAcRemoteRunningJump::StartPredicting(const FVector& Drawn, double Now)
{
	Phase = EPhase::Predicting;
	PhaseStart = Now;
	Reference = Drawn;
	ReferenceTime = Now;
	Correction = Previous - Drawn;
	bAirborne = false;
}

bool FAcRemoteRunningJump::LeavesTerrain(const FVector& From, const FVector& To, FGroundHeight GroundHeight)
{
	// Walk the step in short pieces, so a long frame cannot hide a bank inside one gentle-looking average.
	const double Step = FVector2D(To - From).Size();
	const int32 Pieces = FMath::Max(1, FMath::CeilToInt32(Step / TerrainSampleSpacing));
	const double PieceLength = Step / Pieces;
	TOptional<double> Behind = GroundHeight(From.X, From.Y);
	for (int32 Piece = 1; Piece <= Pieces; ++Piece)
	{
		const FVector Point = FMath::Lerp(From, To, static_cast<double>(Piece) / Pieces);
		const TOptional<double> Ahead = GroundHeight(Point.X, Point.Y);
		if (Behind && Ahead && FMath::Abs(*Ahead - *Behind) > TerrainStepAllowance + MaxTerrainSlope * PieceLength)
		{
			return true;
		}
		Behind = Ahead;
	}
	return false;
}

bool FAcRemoteRunningJump::IsOnTerrain(const FVector& Location, FGroundHeight GroundHeight)
{
	const TOptional<double> Ground = GroundHeight(Location.X, Location.Y);
	return Ground && FMath::Abs(Location.Z - *Ground) < TerrainTolerance;
}

void FAcRemoteRunningJump::StartConverging(double Now, bool bAwaitNextServerPosition)
{
	Phase = EPhase::Converging;
	PhaseStart = Now;
	LastApproach = Now;
	bAwaitServer = bAwaitNextServerPosition;
	bAirborne = false;
}

FVector FAcRemoteRunningJump::Predict(const FVector& Drawn, double Now) const
{
	const double Age = FMath::Min(Now - ReferenceTime, PredictionSeconds);
	const FVector2D Travel = (Velocity * Age).GetClampedToMaxSize(PredictionCentimeters);
	const double Height = bAirborne ? Drawn.Z + AirborneHeightOffset : Reference.Z + VerticalRate * Age;
	return FVector(Reference.X + Travel.X, Reference.Y + Travel.Y, Height);
}

TOptional<FAcAnimationCursorSampler::FSample> FAcRemoteRunningJump::GetRunPose() const
{
	if (!bPosingRun || RunClip.AnimationId == 0 || !LastTime)
	{
		return {};
	}
	const double Length = RunClip.HighFrame - RunClip.LowFrame + 1.0;
	const double PhaseFrame = FMath::Fmod(RunClip.Cursor - RunClip.LowFrame +
		(*LastTime - AnimationTime) * RunClip.SignedFps, Length);
	const double Frame = RunClip.LowFrame + PhaseFrame;
	return FAcAnimationCursorSampler::FSample{FAcAnimationCursorSampler::EMode::Predicted, RunClip, Frame,
		FMath::Clamp(Frame, static_cast<double>(RunClip.LowFrame), static_cast<double>(RunClip.HighFrame))};
}
