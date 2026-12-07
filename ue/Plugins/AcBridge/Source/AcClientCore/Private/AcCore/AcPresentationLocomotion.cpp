#include "AcCore/AcPresentationLocomotion.h"

#include "AcCore/AcDatAnimation.h"

#include <algorithm>
#include <cmath>

namespace AcCore
{
	// Retail's ground speeds per unit rate, for a table that gives its cycle no velocity.
	static constexpr float FallbackWalkMetresPerRate = 3.12f;
	static constexpr float FallbackRunMetresPerRate = 4.0f;
	static constexpr float FallbackSidestepMetresPerRate = 1.25f;
	static constexpr float TurnDegreesPerRate = 90.0f;

	/**
	 * How far (m) a clip's root moves per second at its own frame rate, or 0 without root motion. A cycle's root
	 * frames are the ground its planted feet cover (a drudge's run covers 2.6 m/s, its walk 0.9: well short of the
	 * 4.0 and 3.12 retail moves it at per rate, which played its walk at a quarter of the cadence its feet need).
	 */
	static float RootMetresPerSecond(const FDatMotionClip& Clip, const FAnimationLookup& FindAnimation)
	{
		const FDatAnimation* Animation = FindAnimation ? FindAnimation(Clip.AnimationId) : nullptr;
		if (!Animation || Animation->RootFrames.empty())
		{
			return 0.0f;
		}
		const int32_t Last = static_cast<int32_t>(Animation->RootFrames.size()) - 1;
		const int32_t High = Clip.HighFrame < 0 ? Last : std::min(Clip.HighFrame, Last);
		const int32_t Low = std::clamp(Clip.LowFrame, 0, High);
		double X = 0.0;
		double Y = 0.0;
		for (int32_t Frame = Low; Frame <= High; ++Frame)
		{
			X += Animation->RootFrames[static_cast<size_t>(Frame)].Origin.X;
			Y += Animation->RootFrames[static_cast<size_t>(Frame)].Origin.Y;
		}
		return static_cast<float>(std::hypot(X, Y) / (High - Low + 1) * std::abs(Clip.FrameRate));
	}

	float FPresentationLocomotion::MetresPerRate(const FDatMotionTable& Table, const FAnimationLookup& FindAnimation,
		uint32_t Command, bool bModifier, float Fallback) const
	{
		const FDatMotionMap& Motions = bModifier ? Table.Modifiers : Table.Cycles;
		for (const uint32_t Key : {(Movement.Style << 16) | (Command & 0xFFFFFFu), Command & 0xFFFFFFu})
		{
			const auto Found = Motions.find(Key);
			if (Found != Motions.end())
			{
				// The clip's own stride first: the table's velocity is how fast retail moves the body, not its feet.
				if (!Found->second.Clips.empty())
				{
					if (const float Root = RootMetresPerSecond(Found->second.Clips.back(), FindAnimation); Root > 0.1f)
					{
						return Root * Scale;
					}
				}
				const float Speed = std::hypot(Found->second.Velocity.X, Found->second.Velocity.Y);
				if (Speed > 0.1f)
				{
					return Speed * Scale;
				}
			}
			if (!bModifier)
			{
				break;
			}
		}
		return Fallback;
	}

	static float ClampMagnitude(float Rate, float Low, float High)
	{
		const float Magnitude = std::clamp(std::abs(Rate), Low, High);
		return Rate < 0.0f ? -Magnitude : Magnitude;
	}

	static bool SameLane(const FMotionCommandRate& Left, const FMotionCommandRate& Right)
	{
		// A walk and a back-pedal share WalkForward; the rate's sign tells them apart.
		return Left.Command == Right.Command && (Left.Rate < 0.0f) == (Right.Rate < 0.0f);
	}

	static FMotionCommandRate KeepCloseRate(const FMotionCommandRate& Playing, const FMotionCommandRate& Desired,
		float RateTolerance)
	{
		if (Playing.Command && std::abs(Desired.Rate - Playing.Rate) <= RateTolerance * std::abs(Playing.Rate))
		{
			return Playing;
		}
		return Desired;
	}

	const char* GetPresentationSplitName(EPresentationSplit Split)
	{
		switch (Split)
		{
		case EPresentationSplit::Engaged:
			return "engaged";
		case EPresentationSplit::Standing:
			return "standing";
		case EPresentationSplit::NotPresenting:
			return "not_presenting";
		case EPresentationSplit::NoDrawn:
			return "no_drawn";
		case EPresentationSplit::StyleChange:
			return "style_change";
		default:
			return "";
		}
	}

	void FPresentationLocomotion::Reset()
	{
		*this = FPresentationLocomotion{};
	}

	bool FPresentationLocomotion::IsLocomotion(uint32_t Command)
	{
		switch (Command)
		{
		case MotionCommand::Ready:
		case MotionCommand::WalkForward:
		case MotionCommand::WalkBackwards:
		case MotionCommand::RunForward:
		case MotionCommand::SidestepRight:
		case MotionCommand::SidestepLeft:
		case MotionCommand::TurnRight:
		case MotionCommand::TurnLeft:
			return true;
		default:
			return false;
		}
	}

	FMotionMovement FPresentationLocomotion::Choose(const FDatMotionTable& Table, const FAnimationLookup& FindAnimation,
		const FPresentationDrawnMotion& Drawn) const
	{
		const float WalkPerRate = MetresPerRate(Table, FindAnimation, MotionCommand::WalkForward, false,
			FallbackWalkMetresPerRate);
		const float RunPerRate = MetresPerRate(Table, FindAnimation, MotionCommand::RunForward, false,
			FallbackRunMetresPerRate);
		const float SidestepPerRate = MetresPerRate(Table, FindAnimation, MotionCommand::SidestepRight, true,
			FallbackSidestepMetresPerRate);
		FMotionMovement Next;
		Next.Style = Movement.Style;
		Next.Forward = {MotionCommand::Ready, 1.0f};
		const bool bWasStepping = Movement.Sidestep.Command != 0;
		const bool bWasMoving = Movement.Forward.Command != MotionCommand::Ready || bWasStepping;
		const float Threshold = bWasMoving ? std::min(Tuning.StopSpeed, Tuning.StopWalkShare * WalkPerRate)
			: std::min(Tuning.StartSpeed, Tuning.StartWalkShare * WalkPerRate);
		const float Forward = Drawn.Forward;
		const float Side = Drawn.Side;
		const bool bForward = std::abs(Forward) >= Threshold && std::abs(Forward) >= 0.5f * std::abs(Side);
		const bool bSide = std::abs(Side) >= (bWasStepping ? Tuning.StopSpeed : Tuning.StartSpeed) &&
			std::abs(Side) > 0.5f * std::abs(Forward);
		if (bForward)
		{
			if (Forward > 0.0f)
			{
				// Run once the body is fast enough for the run clip near its own rate; slower, walk (never a slow-motion run).
				const bool bWasRunning = Movement.Forward.Command == MotionCommand::RunForward;
				const float Crossover = bWasRunning ? Tuning.WalkFromRunShare : Tuning.RunFromRunShare;
				if (Forward >= RunPerRate * Crossover)
				{
					Next.Forward = {MotionCommand::RunForward,
						std::clamp(Forward / RunPerRate, Tuning.MinRunRate, Tuning.MaxRunRate)};
				}
				else
				{
					Next.Forward = {MotionCommand::WalkForward,
						std::clamp(Forward / WalkPerRate, Tuning.MinWalkRate, Tuning.MaxWalkRate)};
				}
			}
			else
			{
				// Retail draws a back-pedal as WalkForward played backwards.
				Next.Forward = {MotionCommand::WalkForward,
					ClampMagnitude(Forward / WalkPerRate, Tuning.MinWalkRate, Tuning.MaxWalkRate)};
			}
		}
		if (bSide)
		{
			Next.Sidestep = {MotionCommand::SidestepRight, ClampMagnitude(Side / SidestepPerRate, 0.3f, 3.0f)};
		}
		if (!bForward && !bSide)
		{
			const bool bWasTurning = Movement.Turn.Command != 0;
			if (std::abs(Drawn.TurnRate) >= (bWasTurning ? 0.5f * Tuning.TurnStartRate : Tuning.TurnStartRate))
			{
				Next.Turn = {MotionCommand::TurnRight, ClampMagnitude(Drawn.TurnRate / TurnDegreesPerRate, 0.3f, 1.5f)};
			}
		}
		return Next;
	}

	void FPresentationLocomotion::Apply(const FDatMotionTable& Table, const FAnimationFrameCount& FindFrameCount,
		const FAnimationLookup& FindAnimation, const FMotionMovement& Next)
	{
		const auto Select = [&](const FMotionCommandRate& Previous, const FMotionCommandRate& Desired)
		{
			if (Desired.Command && (Previous.Command != Desired.Command || Previous.Rate != Desired.Rate))
			{
				Sequence->Select(Table, Desired.Command, Desired.Rate, FindFrameCount);
			}
			else if (Previous.Command && !Desired.Command)
			{
				Sequence->Stop(Table, Previous.Command, FindFrameCount);
			}
		};
		Select(Movement.Forward, Next.Forward);
		Select(Movement.Sidestep, Next.Sidestep);
		Select(Movement.Turn, Next.Turn);
		Movement = Next;
		const float PerRate = Next.Forward.Command == MotionCommand::RunForward
			? MetresPerRate(Table, FindAnimation, MotionCommand::RunForward, false, FallbackRunMetresPerRate)
			: MetresPerRate(Table, FindAnimation, MotionCommand::WalkForward, false, FallbackWalkMetresPerRate);
		ClipForwardSpeed = Next.Forward.Command == MotionCommand::Ready ? 0.0f : Next.Forward.Rate * PerRate;
	}

	void FPresentationLocomotion::Update(const FDatMotionTable& Table, const FAnimationFrameCount& FindFrameCount,
		const FAnimationLookup& FindAnimation, const FMotionSequence& Simulation, const FMotionMovement& SimulationMovement,
		const std::optional<FPresentationDrawnMotion>& Drawn, double Time, float InScale, const FPresentationTuning& InTuning)
	{
		Scale = InScale > 0.0f ? InScale : 1.0f;
		Tuning = InTuning;
		const double Elapsed = bHasTime ? std::max(0.0, Time - LastTime) : 0.0;
		LastTime = Time;
		bHasTime = true;
		const std::optional<FMotionCursor> SimulationCursor = Simulation.GetCursor();
		const bool bSimulationActs = SimulationCursor && (!IsLocomotion(SimulationCursor->Command) ||
			!IsLocomotion(SimulationMovement.Forward.Command) || Simulation.GetPendingActionCount() != 0);
		const bool bSameStyle = !Sequence || Sequence->GetStyle() == Simulation.GetStyle();
		// An action over a body still moving on screen: the action is drawn as the simulation plays it, and the legs keep
		// this locomotion going underneath (the renderer poses the lower body from it), so an attack on the move does not
		// skate. Only a locomotion this already plays carries on; it never starts from an action.
		bLowerBody = false;
		if (bSimulationActs && Drawn && bSameStyle && Sequence && (bPresenting || bCarrying))
		{
			bPresenting = false;
			bCarrying = true;
			Step(Table, FindFrameCount, FindAnimation, SimulationMovement, *Drawn, Elapsed, Time);
			bLowerBody = Movement.Forward.Command != MotionCommand::Ready || Movement.Sidestep.Command != 0;
			Split = bLowerBody ? EPresentationSplit::Engaged : EPresentationSplit::Standing;
			return;
		}
		Split = !bSimulationActs ? EPresentationSplit::None
			: !Drawn ? EPresentationSplit::NoDrawn
			: !bSameStyle ? EPresentationSplit::StyleChange
			: EPresentationSplit::NotPresenting;
		bCarrying = false;
		const bool bFollowSimulation = !Drawn || !SimulationCursor || bSimulationActs || !bSameStyle;
		if (bFollowSimulation)
		{
			// Hand back from the very clip and frame the simulation plays, so leaving an action does not jump.
			Sequence = Simulation;
			Movement = SimulationMovement;
			PendingForward = {};
			PendingSidestep = {};
			PendingTurn = {};
			bPresenting = false;
			return;
		}
		if (!Sequence)
		{
			Sequence = Simulation;
			Movement = SimulationMovement;
		}
		bPresenting = true;
		Step(Table, FindFrameCount, FindAnimation, SimulationMovement, *Drawn, Elapsed, Time);
	}

	void FPresentationLocomotion::Step(const FDatMotionTable& Table, const FAnimationFrameCount& FindFrameCount,
		const FAnimationLookup& FindAnimation, const FMotionMovement& SimulationMovement, const FPresentationDrawnMotion& Drawn,
		double Elapsed, double Time)
	{
		// Gait changes go straight to the new cycle: retail's transition links are in-place clips (UE cross-fades).
		Sequence->SetCycleLinks(false);
		LastDrawn = Drawn;
		bChasing = SimulationMovement.Forward.Command == MotionCommand::RunForward;
		Sequence->Advance(Elapsed, FindAnimation);
		const FMotionMovement Desired = Choose(Table, FindAnimation, Drawn);
		FMotionMovement Next = Movement;
		Next.Forward = Settle(Movement.Forward, Desired.Forward, PendingForward, Time);
		Next.Sidestep = Settle(Movement.Sidestep, Desired.Sidestep, PendingSidestep, Time);
		Next.Turn = Settle(Movement.Turn, Desired.Turn, PendingTurn, Time);
		Apply(Table, FindFrameCount, FindAnimation, Next);
	}

	FMotionCommandRate FPresentationLocomotion::Settle(const FMotionCommandRate& Playing, const FMotionCommandRate& Desired,
		FPendingLane& Pending, double Time) const
	{
		if (SameLane(Playing, Desired))
		{
			if (Pending.Lane && Time - Pending.LastWanted > Tuning.DwellSeconds)
			{
				Pending = {};
			}
			return KeepCloseRate(Playing, Desired, Tuning.RateTolerance);
		}
		if (!Pending.Lane || !SameLane(*Pending.Lane, Desired))
		{
			Pending = {Desired, Time, Time};
			return Playing;
		}
		Pending.LastWanted = Time;
		const bool bStopping = !Desired.Command || Desired.Command == MotionCommand::Ready;
		// Walk to run and back while moving forward: the body is already moving, so the feet follow its speed at once.
		const auto IsForwardGait = [](const FMotionCommandRate& Lane)
		{
			return (Lane.Command == MotionCommand::WalkForward || Lane.Command == MotionCommand::RunForward) && Lane.Rate > 0.0f;
		};
		// Setting off after a chasing simulation is no flicker either: it is already running. Nor is setting off under an
		// action: the legs only show while the body moves, and an attack's lunge is over before a full dwell.
		const double Dwell = bStopping ? Tuning.StopDwellSeconds
			: bCarrying ? Tuning.ActionDwellSeconds
			: IsForwardGait(Desired) && (IsForwardGait(Playing) || bChasing) ? Tuning.GaitDwellSeconds
			: Tuning.DwellSeconds;
		if (Time - Pending.Since >= Dwell - 1.0e-6)
		{
			Pending = {};
			return Desired;
		}
		return Playing;
	}

	std::optional<FMotionCursor> FPresentationLocomotion::GetCursor() const
	{
		if (!bPresenting || !Sequence)
		{
			return {};
		}
		return Sequence->GetCursor();
	}

	std::optional<FMotionCursor> FPresentationLocomotion::GetLowerBodyCursor() const
	{
		if (!bLowerBody || !Sequence)
		{
			return {};
		}
		return Sequence->GetCursor();
	}
}
