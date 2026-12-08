#include "AcServerPathFollower.h"

void FAcServerPathFollower::Observe(const FVector& Position, const FQuat& Rotation, uint32 Count, double ArrivalSeconds,
	const FAcServerPathTuning& Tuning)
{
	if (Count == LastCount && !Points.IsEmpty())
	{
		return;
	}
	LastCount = Count;
	if (!Points.IsEmpty() && ArrivalSeconds <= Points.Last().Seconds)
	{
		Points.Last().Position = Position;
		Points.Last().Rotation = Rotation;
		return;
	}
	if (bOnSimulation && LastDrawn && Tuning.RejoinHoldSeconds > 0.0)
	{
		// #7412: the server speaks again after a quiet attack. ACE held the creature still and now bursts it along,
		// often from behind the body the client's sticky pull carried on with the target: stand where the body is
		// until the server's path passes it, rather than step back onto it.
		bRejoinHold = true;
		RejoinAnchor = *LastDrawn;
		RejoinAnchorRotation = LastDrawnRotation;
		RejoinSinceSeconds = ArrivalSeconds;
		Lean = FVector::ZeroVector;
	}
	else if ((LastState == EAcServerPathState::Sticky || !Lean.IsNearlyZero()) && LastDrawn && !bRejoinHold)
	{
		// Drawn off the path during an attack: start the next leg from where the body is, so it does not go back
		// to the stale point first.
		Points.Reset();
		Points.Add({*LastDrawn, LastDrawnRotation, ArrivalSeconds - Tuning.BufferSeconds});
		Lean = FVector::ZeroVector;
	}
	bOnSimulation = false;
	Points.Add({Position, Rotation, ArrivalSeconds});
	if (bRejoinHold && HasPathReachedHold())
	{
		EndRejoinHold(ArrivalSeconds - Tuning.BufferSeconds, Tuning);
	}
	const double Oldest = ArrivalSeconds - Tuning.HistorySeconds;
	int32 Stale = 0;
	while (Stale < Points.Num() - 1 && Points[Stale + 1].Seconds <= Oldest)
	{
		++Stale;
	}
	Points.RemoveAt(0, Stale);
}

bool FAcServerPathFollower::HasPathReachedHold() const
{
	if (Points.Num() < 2)
	{
		return false;
	}
	// The server's heading is its newest step (from where it sat through the attack, on the first position after it).
	const FVector Newest = Points.Last().Position;
	const FVector Heading(Newest.X - Points[Points.Num() - 2].Position.X, Newest.Y - Points[Points.Num() - 2].Position.Y,
		0.0);
	if (Heading.Size() < 1.0)
	{
		return false; // standing: no heading to judge by yet
	}
	const FVector Ahead(RejoinAnchor.X - Newest.X, RejoinAnchor.Y - Newest.Y, 0.0);
	return (Ahead | Heading) <= 0.0;
}

void FAcServerPathFollower::EndRejoinHold(double AnchorSeconds, const FAcServerPathTuning& Tuning)
{
	bRejoinHold = false;
	// Drop the buffered positions behind the body: the next leg runs from where it stands to the newest position, over
	// a buffer's time (a newest position already older than that is reached a buffer from now, not extrapolated past).
	FPoint Newest = Points.Last();
	Newest.Seconds = FMath::Max(Newest.Seconds, AnchorSeconds + FMath::Max(Tuning.BufferSeconds, 0.05));
	Points.Reset();
	Points.Add({RejoinAnchor, RejoinAnchorRotation, AnchorSeconds});
	Points.Add(Newest);
}

FQuat FAcServerPathFollower::Face(const FAcServerPathPose& Pose, double NowSeconds, const FAcServerPathTuning& Tuning,
	const FQuat& SimulatedRotation)
{
	const double Elapsed = NowSeconds - LastDrawnSeconds;
	const bool bContinuing = LastDrawn.IsSet() && Elapsed > 0.0 && Elapsed < 0.5;
	// A mesh's forward is its yaw less 90 deg (the mirror's AC->UE placement), so facing a direction is its angle + 90.
	FRotator Desired = Pose.Rotation.Rotator();
	const auto FacingYaw = [](const FVector& Direction) { return FMath::RadiansToDegrees(FMath::Atan2(Direction.Y,
		Direction.X)) + 90.0; };
	// Where the body went over a recent span: a shorter or smaller move (a shuffle at the pack's edge, a collision
	// nudge) never turns it.
	const auto MovedOver = [&](double Seconds)
	{
		for (const TPair<double, FVector>& Recent : RecentDrawn)
		{
			if (Recent.Key >= NowSeconds - Seconds - 0.1)
			{
				return NowSeconds - Recent.Key >= Seconds * 0.8
					? FVector(Pose.Location.X - Recent.Value.X, Pose.Location.Y - Recent.Value.Y, 0.0)
					: FVector::ZeroVector;
			}
		}
		return FVector(FVector::ZeroVector);
	};
	const FVector Moved = MovedOver(Tuning.TurnMoveSeconds);
	const bool bMovedFar = Moved.Size() >= Tuning.TurnMoveDistance;
	if (bSticky)
	{
		if (StickyTargetLocation)
		{
			const FVector ToTarget = *StickyTargetLocation - Pose.Location;
			if (ToTarget.Size2D() > 1.0)
			{
				Desired.Yaw = FacingYaw(ToTarget);
			}
		}
		else
		{
			Desired.Yaw = SimulatedRotation.Rotator().Yaw; // the sticky pull turns the simulation to its target
		}
	}
	else if (bChasingTarget && RecentTargetLocation)
	{
		const FVector ToTarget(RecentTargetLocation->X - Pose.Location.X, RecentTargetLocation->Y - Pose.Location.Y, 0.0);
		Desired.Yaw = ToTarget.Size() > 1.0 ? FacingYaw(ToTarget) : LastDrawnRotation.Rotator().Yaw;
	}
	else if (NowSeconds < ReturnUntilSeconds && bContinuing)
	{
		// The server's heading is stale after an attack. Run forward facing the run; back up or step aside still
		// facing the target, as retail does (it has the walk-backward and sidestep motions for it); stand facing it.
		const FVector ToTarget = RecentTargetLocation
			? FVector(RecentTargetLocation->X - Pose.Location.X, RecentTargetLocation->Y - Pose.Location.Y, 0.0)
			: FVector::ZeroVector;
		const bool bTowardTarget = ToTarget.IsNearlyZero() || (Moved | ToTarget) > 0.5 * Moved.Size() * ToTarget.Size();
		if (bMovedFar && bTowardTarget)
		{
			Desired.Yaw = FacingYaw(Moved);
		}
		else if (ToTarget.Size() > 1.0)
		{
			Desired.Yaw = FacingYaw(ToTarget);
		}
		else
		{
			Desired.Yaw = LastDrawnRotation.Rotator().Yaw;
		}
	}
	else if (bOnSimulation)
	{
		Desired.Yaw = SimulatedRotation.Rotator().Yaw; // the server's heading is as stale as its position
	}
	if (bContinuing)
	{
		const double Previous = LastDrawnRotation.Rotator().Yaw;
		const double MaxTurn = Tuning.MaxTurnRate * Elapsed;
		Desired.Yaw = Previous + FMath::Clamp(FMath::FindDeltaAngleDegrees(Previous, Desired.Yaw), -MaxTurn, MaxTurn);
	}
	return Desired.Quaternion();
}

FAcServerPathPose FAcServerPathFollower::PathAt(double Time, const FAcServerPathTuning& Tuning,
	EAcServerPathState& OutState) const
{
	FAcServerPathPose Pose{Points[0].Position, Points[0].Rotation};
	OutState = EAcServerPathState::Holding;
	if (Time >= Points.Last().Seconds)
	{
		// Past the newest position: along the last leg a little, then hold, facing as the server last had it.
		const FPoint& From = Points[Points.Num() - 2];
		const FPoint& To = Points.Last();
		const double Leg = FMath::Max(To.Seconds - From.Seconds, 1.0e-3);
		// Not further while stuck: a creature caught by an attack mid-stride would be thrown past its target, and back
		// when the swing ends; the lean closes what the attack lacks.
		const double Ahead = FMath::Min(Time - To.Seconds, Tuning.MaxExtrapolateSeconds);
		Pose.Location = To.Position + (To.Position - From.Position) * (Ahead / Leg);
		Pose.Rotation = To.Rotation;
		OutState = Time - To.Seconds > Tuning.MaxExtrapolateSeconds ? EAcServerPathState::Holding
			: EAcServerPathState::Extrapolating;
	}
	else if (Time > Points[0].Seconds)
	{
		int32 Next = 1;
		while (Points[Next].Seconds < Time)
		{
			++Next;
		}
		const FPoint& From = Points[Next - 1];
		const FPoint& To = Points[Next];
		const double Start = FMath::Max(From.Seconds, To.Seconds - Tuning.MaxLegSeconds);
		const double Alpha = FMath::Clamp((Time - Start) / FMath::Max(To.Seconds - Start, 1.0e-3), 0.0, 1.0);
		Pose.Location = FMath::Lerp(From.Position, To.Position, Alpha);
		Pose.Rotation = FQuat::Slerp(From.Rotation, To.Rotation, Alpha);
		OutState = EAcServerPathState::Interpolating;
	}
	return Pose;
}

bool FAcServerPathFollower::OvershootsTarget(const FVector& Target, const FVector& Simulated, const FVector& PathLocation,
	const FAcServerPathTuning& Tuning) const
{
	const double Reach = Tuning.StickyAttackDistance + Tuning.StickyReach;
	const FVector Newest = Points.Last().Position;
	if (FVector::Dist2D(Newest, Target) <= Reach || FVector::Dist2D(Simulated, Target) > Reach)
	{
		return false;
	}
	// Past the target as the body comes at it, not short of it: a server point still on its way in is the approach.
	const FVector From = LastDrawn ? *LastDrawn : PathLocation;
	const FVector Approach(Target.X - From.X, Target.Y - From.Y, 0.0);
	const FVector Beyond(Newest.X - Target.X, Newest.Y - Target.Y, 0.0);
	return (Approach | Beyond) > 0.0;
}

TOptional<FAcServerPathPose> FAcServerPathFollower::Sample(double NowSeconds, const FVector& Simulated,
	const FAcServerPathTuning& Tuning, const FQuat& SimulatedRotation)
{
	// A creature standing still gets no new positions: it holds at the newest one for as long as that lasts.
	if (Points.Num() < 2)
	{
		LastDrawn.Reset();
		LastState = EAcServerPathState::FewPoints;
		return {};
	}
	const double Time = NowSeconds - Tuning.BufferSeconds;
	if (bRejoinHold && NowSeconds - RejoinSinceSeconds > Tuning.RejoinHoldSeconds)
	{
		// #7412: the server's path never came past the body: follow it from where the body stands, as before the hold.
		EndRejoinHold(Time, Tuning);
	}
	EAcServerPathState State = EAcServerPathState::Holding;
	FAcServerPathPose Pose = PathAt(Time, Tuning, State);
	// #7283 (b): where the path goes next, for the legs: the drawn time lags the newest position by the buffer, so the
	// path a little ahead is already known, and a gait chosen from it is ready when the body gets there.
	EAcServerPathState Unused = State;
	const double Lookahead = FMath::Max(0.01, Tuning.PathLookaheadSeconds);
	PathVelocity = (PathAt(Time + Lookahead, Tuning, Unused).Location - Pose.Location) / Lookahead;
	if (bWasSticky && !bSticky)
	{
		ReturnUntilSeconds = NowSeconds + Tuning.ReturnSeconds;
	}
	bWasSticky = bSticky;
	// Close only what an attack lacks of its reach, and only a little: never out of the pack after the client's
	// sticky pull, and not at all while the server already has it in range. The lean holds through the pause
	// between attacks and eases in and out slowly, so a pack does not shuffle on every swing.
	FVector WantedLean = NowSeconds < ReturnUntilSeconds ? Lean : FVector::ZeroVector;
	const bool bAttacking = bSticky || NowSeconds < ReturnUntilSeconds;
	if (bAttacking && NowSeconds - Points.Last().Seconds > Tuning.StaleSeconds)
	{
		bOnSimulation = true;
	}
	else if (!bRejoinHold && bSticky && StickyTargetLocation &&
		OvershootsTarget(*StickyTargetLocation, Simulated, Pose.Location, Tuning))
	{
		// Not while a rejoin holds the body: it already stands where the simulation left it, never following the burst
		// out, and judged from that ahead-of-path pose a point still behind it read as past the target (#7412).
		// #7283: ACE moves a monster waiting to swing in one burst when the swing fires, from a stale view of its target,
		// and the burst can land metres past a target that has run on. The client's sticky pull already has it in reach:
		// following the burst out for StaleSeconds and then back to the simulation drew metres out and back.
		bOnSimulation = true;
	}
	bChasingTarget = false;
	// Where the target was a buffer ago: the body is drawn that far behind the server, so a chase aimed at the target
	// now ran ahead of the path it hands back to, and backed up when the server spoke again.
	if (RecentTargetLocation)
	{
		RecentTargets.Emplace(NowSeconds, *RecentTargetLocation);
	}
	int32 ExpiredTargets = 0;
	while (ExpiredTargets + 1 < RecentTargets.Num() && RecentTargets[ExpiredTargets + 1].Key <= Time)
	{
		++ExpiredTargets;
	}
	RecentTargets.RemoveAt(0, ExpiredTargets);
	if (bOnSimulation)
	{
		bRejoinHold = false; // quiet again before the path passed: back on the simulation, held from there next time
		// Stays on the simulation between swings too: going back to the stale point on each was the shuffle.
		FVector Wanted(Simulated.X, Simulated.Y, 0.0);
		State = EAcServerPathState::OnSimulation;
		if (Tuning.bChaseQuietTarget && !RecentTargets.IsEmpty())
		{
			// #7283: the client's sticky pull lasts a second, then its simulation stands where the swing left it while
			// the target runs on; ACE keeps the creature on its target. Run after the target instead, to within reach,
			// until the server sends a position (going back to the simulation once the swings stop ran it back).
			const FVector Target(RecentTargets[0].Value.X, RecentTargets[0].Value.Y, 0.0);
			if (FVector::Dist2D(Target, Simulated) > Tuning.StickyAttackDistance + Tuning.StickyReach)
			{
				const FVector From = LastDrawn ? FVector(LastDrawn->X, LastDrawn->Y, 0.0) : FVector(Pose.Location.X,
					Pose.Location.Y, 0.0);
				const FVector ToTarget = Target - From;
				Wanted = ToTarget.Size() > Tuning.StickyAttackDistance
					? Target - ToTarget.GetSafeNormal() * Tuning.StickyAttackDistance : From;
				bChasingTarget = true;
				State = EAcServerPathState::Chasing;
			}
		}
		WantedLean = FVector(Wanted.X - Pose.Location.X, Wanted.Y - Pose.Location.Y, 0.0);
	}
	else if (bRejoinHold)
	{
		// #7412: stand where the body was when the server spoke again, until its path passes it (Observe) or the hold
		// times out (above).
		Pose.Location = RejoinAnchor;
		Pose.Rotation = RejoinAnchorRotation;
		PathVelocity = FVector::ZeroVector;
		WantedLean = FVector::ZeroVector;
		Lean = FVector::ZeroVector;
		State = EAcServerPathState::RejoinHold;
	}
	else if (bSticky)
	{
		WantedLean = FVector::ZeroVector;
		if (StickyTargetLocation)
		{
			const FVector ToTarget(StickyTargetLocation->X - Pose.Location.X, StickyTargetLocation->Y - Pose.Location.Y,
				0.0);
			const double Short = ToTarget.Size() - Tuning.StickyAttackDistance;
			if (Short > 0.0)
			{
				WantedLean = ToTarget.GetSafeNormal() * FMath::Min(Short, Tuning.StickyReach);
			}
		}
		State = EAcServerPathState::Sticky;
	}
	// Eased exponentially (no overshoot): most of the way in a few frames, the speed cap below bounding a long one.
	const double LeanElapsed = LastDrawn ? FMath::Clamp(NowSeconds - LastDrawnSeconds, 0.0, 0.5) : 0.0;
	// Where the body is headed, before the ease: the gap that decides between a run and a stride's snap below (the
	// eased steps alone are always short, and snapped a chase of metres).
	const FVector Aim = Pose.Location + WantedLean;
	Lean += (WantedLean - Lean) * (1.0 - FMath::Exp(-LeanElapsed / FMath::Max(Tuning.StickyEaseSeconds, 1.0e-3)));
	Pose.Location += Lean;
	if (FVector::Dist2D(Pose.Location, Simulated) > Tuning.SnapDistance)
	{
		LastDrawn.Reset();
		LastState = EAcServerPathState::FarFromSim;
		return {};
	}
	// The server's own path sometimes stalls and then leaps metres in one update: glide across it instead.
	const double Elapsed = NowSeconds - LastDrawnSeconds;
	if (LastDrawn && Elapsed > 0.0 && Elapsed < 0.5)
	{
		const FVector Step(Pose.Location.X - LastDrawn->X, Pose.Location.Y - LastDrawn->Y, 0.0);
		// No faster than the creature runs: ACE's own leaps (a stalled MoveTo bursting free, #7309) are drawn as a run.
		double Speed = RunSpeed > 0.0 ? FMath::Min(Tuning.MaxDrawSpeed, RunSpeed * Tuning.RunSpeedMargin)
			: Tuning.MaxDrawSpeed;
		const double Gap = FMath::Max(Step.Size(), FVector::Dist2D(Aim, *LastDrawn));
		const bool bClosingStride = (bAttacking || bOnSimulation) && Gap <= Tuning.AttackRunDistance;
		if ((bAttacking || bOnSimulation) && !bClosingStride)
		{
			// #7283: ACE's sticky pull lunges a creature metres onto its target as an attack starts. Closing that by e every
			// AttackSnapSeconds drew a slide across the room in an attack pose; at a run the legs run under the swing.
			Speed = RunSpeed > 0.0 ? RunSpeed * Tuning.AttackRunMargin : Tuning.MaxDrawSpeed;
		}
		else if (bClosingStride)
		{
			// A creature never swings from a stride off: within one the gap closes by e every AttackCatchUpSeconds, and
			// during the swing itself (the attack clip has no steps) over AttackSnapDistance almost at once, a short snap.
			const double CatchUpSeconds = bSticky && Step.Size() > Tuning.AttackSnapDistance
				? Tuning.AttackSnapSeconds : Tuning.AttackCatchUpSeconds;
			Speed = FMath::Max(Speed, Step.Size() / FMath::Max(CatchUpSeconds, 1.0e-3));
		}
		if (!bClosingStride)
		{
			// #7283: setting off from a stand, a leap at once was a glide in Ready while the legs waited out their dwell
			// (the player turns and the pack sets off after it); it gathers speed instead, the legs starting meanwhile.
			Speed = FMath::Min(Speed, LastDrawnSpeed + Tuning.MaxAcceleration * Elapsed);
		}
		const double Limit = Speed * Elapsed;
		if (Step.Size() > Limit)
		{
			const FVector Limited = *LastDrawn + Step.GetSafeNormal() * Limit;
			Pose.Location.X = Limited.X;
			Pose.Location.Y = Limited.Y;
			if (State != EAcServerPathState::Sticky && State != EAcServerPathState::OnSimulation &&
				State != EAcServerPathState::Chasing)
			{
				State = EAcServerPathState::SpeedCapped;
			}
		}
		LastDrawnSpeed = FVector::Dist2D(Pose.Location, *LastDrawn) / Elapsed;
	}
	else
	{
		LastDrawnSpeed = PathVelocity.Size2D(); // first drawn (or after a break): already moving as its path does
	}
	Pose.Rotation = Face(Pose, NowSeconds, Tuning, SimulatedRotation);
	LastDrawn = Pose.Location;
	LastDrawnRotation = Pose.Rotation;
	int32 Expired = 0;
	while (Expired < RecentDrawn.Num() && RecentDrawn[Expired].Key < NowSeconds - 1.0)
	{
		++Expired;
	}
	RecentDrawn.RemoveAt(0, Expired);
	RecentYaw.RemoveAt(0, FMath::Min(Expired, RecentYaw.Num()));
	RecentDrawn.Emplace(NowSeconds, Pose.Location);
	RecentYaw.Add(Pose.Rotation.Rotator().Yaw);
	LastDrawnSeconds = NowSeconds;
	LastState = State;
	return Pose;
}

TOptional<FAcServerPathDrawnMotion> FAcServerPathFollower::GetDrawnMotion(double NowSeconds, double WindowSeconds) const
{
	if (!LastDrawn || RecentDrawn.Num() < 2 || RecentYaw.Num() != RecentDrawn.Num() || NowSeconds - LastDrawnSeconds > 0.25)
	{
		return {};
	}
	// The oldest sample inside the window, along an unbroken run of draws (a gap means the body was drawn elsewhere).
	const int32 Newest = RecentDrawn.Num() - 1;
	int32 Oldest = Newest;
	// At least the draw before the newest, however slow the frame rate.
	while (Oldest > 0 && RecentDrawn[Oldest].Key - RecentDrawn[Oldest - 1].Key < 0.3 &&
		(Oldest == Newest || RecentDrawn[Oldest - 1].Key >= LastDrawnSeconds - WindowSeconds))
	{
		--Oldest;
	}
	const double Span = RecentDrawn[Newest].Key - RecentDrawn[Oldest].Key;
	FAcServerPathDrawnMotion Motion;
	if (Span <= 1.0e-3)
	{
		return Motion;
	}
	// The legs keep pace with the body's speed around now: what it just did, and on the plain path where the path takes
	// it next (ACE's path stalls and bursts, so either alone misjudges it). Glides, leans and the simulation have only
	// the past.
	// Held to a run or gathering speed, the path ahead still says where it goes: the legs set off with it.
	const bool bOnPlainPath = LastState == EAcServerPathState::SpeedCapped || LastState == EAcServerPathState::Interpolating ||
		LastState == EAcServerPathState::Extrapolating || LastState == EAcServerPathState::Holding;
	const FVector Recent = (RecentDrawn[Newest].Value - RecentDrawn[Oldest].Value) / Span;
	const FVector Velocity = bOnPlainPath ? (Recent + PathVelocity) * 0.5 : Recent;
	// A mesh's forward is its yaw less 90 deg, so its right is along its yaw.
	const double Yaw = FMath::DegreesToRadians(RecentYaw[Newest]);
	const FVector Right(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.0);
	const FVector Forward(FMath::Sin(Yaw), -FMath::Cos(Yaw), 0.0);
	Motion.Forward = FVector::DotProduct(Velocity, Forward);
	Motion.Side = FVector::DotProduct(Velocity, Right);
	Motion.TurnRate = FMath::FindDeltaAngleDegrees(RecentYaw[Oldest], RecentYaw[Newest]) / Span;
	return Motion;
}
