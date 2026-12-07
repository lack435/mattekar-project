#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcMotionInterpreter.h"
#include "AcCore/AcMotionSequence.h"

#include <optional>

namespace AcCore
{
	/**
	 * #7283 option A: how a remote creature moves on screen, in its drawn facing frame. Metres per second, forward
	 * and to its right; degrees per second, positive turning right.
	 */
	struct FPresentationDrawnMotion
	{
		float Forward = 0.0f;
		float Side = 0.0f;
		float TurnRate = 0.0f;
	};

	/**
	 * #7283: how the legs' locomotion is chosen. The defaults are the tuned values; ac.Crowd.Locomotion.* sets them live
	 * (AcCrowdTuning).
	 */
	struct FPresentationTuning
	{
		/** Seconds a new locomotion choice must hold before it plays, and a stop (to Ready, or a lane ending). */
		double DwellSeconds = 0.15;
		double StopDwellSeconds = 0.1;
		/** A walk-run switch while already moving forward. */
		double GaitDwellSeconds = 0.05;
		/** Setting off while an action plays over a moving body (an attack's lunge is over before a full dwell). */
		double ActionDwellSeconds = 0.05;
		/** A rate change smaller than this fraction keeps the playing rate. */
		float RateTolerance = 0.15f;
		/** Drawn speed (m/s) that starts moving, and the one under which it stops. */
		float StartSpeed = 0.6f;
		float StopSpeed = 0.4f;
		/**
		 * The same, as shares of the walk clip's own ground speed at rate 1, when that is lower: a creature whose walk is
		 * slow starts and stops at its own pace.
		 */
		float StartWalkShare = 0.6f;
		float StopWalkShare = 0.4f;
		/**
		 * The walk-run crossover, as shares of the run clip's own ground speed at rate 1: a run starts past the first and
		 * drops back to a walk under the second. A cycle played far below its own rate is a slow-motion run, so a creature
		 * slowing to arrive walks, then stops.
		 */
		float RunFromRunShare = 0.65f;
		float WalkFromRunShare = 0.55f;
		/** Rate clamps: the cadence follows the drawn speed within these, so the feet match the ground. */
		float MinWalkRate = 0.4f;
		float MaxWalkRate = 2.2f;
		float MinRunRate = 0.55f;
		float MaxRunRate = 4.0f;
		/** Turn rate (deg/s) that plays the turn clip while standing. */
		float TurnStartRate = 45.0f;
	};

	/** #7283 diagnostics: while the simulation plays an action, whether the legs split off it, or why not. */
	enum class EPresentationSplit : uint8_t
	{
		/** The simulation plays no action. */
		None,
		/** The legs keep the locomotion under the action. */
		Engaged,
		/** Carrying, but the legs' locomotion stands (Ready): the body is not moving on screen. */
		Standing,
		/** The action began while the presentation followed the simulation, so nothing carries on. */
		NotPresenting,
		/** The creature is not drawn along the server's path (no drawn motion). */
		NoDrawn,
		/** The simulation changed stance. */
		StyleChange,
	};
	AC_CORE_API const char* GetPresentationSplitName(EPresentationSplit Split);

	/**
	 * #7283 option A: a second, presentation-only motion sequence that plays the retail locomotion clip matching how a
	 * creature is drawn (walk, run, back-pedal, sidestep, turn or Ready, at the drawn speed) rather than how the
	 * simulation moves it. While the simulation plays anything else (an attack, an emote, a death, a stance change)
	 * it follows the simulation's own sequence, so actions look as retail plays them; an action while the body still
	 * moves on screen keeps the locomotion running underneath for the legs (GetLowerBodyCursor).
	 *
	 * Nothing here feeds the simulation: its hooks are dropped, it adds no physics, and the sim's sequence and
	 * collision keep their own cursor. Its cursor only chooses the clip the renderer poses.
	 */
	class FPresentationLocomotion final
	{
	public:
		void Reset();

		/**
		 * Advance by the time since the last update and choose the clip. Drawn is the creature's drawn motion, or
		 * nothing when it is not drawn along the server's path; then this follows the simulation. Scale is the body's
		 * (its clips' strides grow with it).
		 */
		void Update(const FDatMotionTable& Table, const FAnimationFrameCount& FindFrameCount,
			const FAnimationLookup& FindAnimation, const FMotionSequence& Simulation, const FMotionMovement& SimulationMovement,
			const std::optional<FPresentationDrawnMotion>& Drawn, double Time, float Scale = 1.0f,
			const FPresentationTuning& Tuning = FPresentationTuning{});

		/** The cursor to draw, or nothing to draw the simulation's. */
		std::optional<FMotionCursor> GetCursor() const;
		/**
		 * While the simulation plays an action on a body still moving on screen, the locomotion its legs keep playing
		 * underneath (the renderer poses the lower body from it); nothing otherwise.
		 */
		std::optional<FMotionCursor> GetLowerBodyCursor() const;
		bool IsPresenting() const { return bPresenting; }
		EPresentationSplit GetSplit() const { return Split; }
		const FMotionMovement& GetMovement() const { return Movement; }
		/** The drawn motion the last update chose from (diagnostics). */
		const FPresentationDrawnMotion& GetLastDrawn() const { return LastDrawn; }
		/** The ground speed (m/s, forward) the playing forward clip's cadence covers (diagnostics). */
		float GetClipForwardSpeed() const { return ClipForwardSpeed; }

	private:
		static bool IsLocomotion(uint32_t Command);
		/** The ground speed (m/s) one unit of rate gives a cycle or modifier: its feet's cadence. */
		float MetresPerRate(const FDatMotionTable& Table, const FAnimationLookup& FindAnimation, uint32_t Command,
			bool bModifier, float Fallback) const;
		FMotionMovement Choose(const FDatMotionTable& Table, const FAnimationLookup& FindAnimation,
			const FPresentationDrawnMotion& Drawn) const;
		void Apply(const FDatMotionTable& Table, const FAnimationFrameCount& FindFrameCount,
			const FAnimationLookup& FindAnimation, const FMotionMovement& Next);
		/** Advance the locomotion and choose its clip from the drawn motion. */
		void Step(const FDatMotionTable& Table, const FAnimationFrameCount& FindFrameCount,
			const FAnimationLookup& FindAnimation, const FMotionMovement& SimulationMovement,
			const FPresentationDrawnMotion& Drawn, double Elapsed, double Time);

		std::optional<FMotionSequence> Sequence;
		FMotionMovement Movement;
		FPresentationDrawnMotion LastDrawn;
		/** The simulation runs this update (a chase). */
		bool bChasing = false;
		float ClipForwardSpeed = 0.0f;
		float Scale = 1.0f;
		FPresentationTuning Tuning;
		/**
		 * A lane's newest different choice, since when it has been wanted and when it last was; it plays once wanted for
		 * a dwell, and lapses once a dwell passes without it (a brief dip back does not restart it).
		 */
		struct FPendingLane
		{
			std::optional<FMotionCommandRate> Lane;
			double Since = 0.0;
			double LastWanted = 0.0;
		};
		FMotionCommandRate Settle(const FMotionCommandRate& Playing, const FMotionCommandRate& Desired,
			FPendingLane& Pending, double Time) const;

		FPendingLane PendingForward;
		FPendingLane PendingSidestep;
		FPendingLane PendingTurn;
		double LastTime = 0.0;
		bool bHasTime = false;
		bool bPresenting = false;
		/** The locomotion carries on under an action; and it moves, so the legs are posed from it. */
		bool bCarrying = false;
		bool bLowerBody = false;
		EPresentationSplit Split = EPresentationSplit::None;
	};
}
