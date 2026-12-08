#pragma once

#include "Containers/Array.h"
#include "Math/Quat.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"

/** Tuning for FAcServerPathFollower, in UE units (cm, seconds). */
struct FAcServerPathTuning
{
	/** How far behind the newest server position the body is drawn: about one server interval and a margin. */
	double BufferSeconds = 0.3;
	/** Past the newest position, keep going along the last leg this long, then hold. */
	double MaxExtrapolateSeconds = 0.1;
	/** A creature that stood still and sets off again starts its leg no earlier than this before the new position. */
	double MaxLegSeconds = 1.0;
	/** Positions older than this are dropped (the newest two are always kept). */
	double HistorySeconds = 2.0;
	/**
	 * A path point this far from the simulated body is a cut (a teleport, a respawn): draw the simulation. The server
	 * is the truth, so this is only for a real teleport: the client sim can sit metres off it (a sticky pull, a move
	 * the server never made), and switching between the two at a few metres drew a teleport each way.
	 */
	double SnapDistance = 3000.0;
	/** The drawn body never moves faster than this (cm/s): a leap in the server's own path is drawn as a glide. */
	double MaxDrawSpeed = 1000.0;
	/** Once its run speed is known, nor faster than this multiple of it. */
	double RunSpeedMargin = 1.05;
	/**
	 * The drawn body gathers speed no faster than this (cm/s^2) toward those limits, outside the last stride of an
	 * attack: a creature setting off from a stand at once glided while its legs waited to start.
	 */
	double MaxAcceleration = 3000.0;
	/**
	 * How far (cm) the drawn body may lean off the server's path toward its target while stuck. The client's sticky
	 * pull holds the simulation at the target however far away, and drawing it lunged the creature out of the pack
	 * and back on every attack; ACE attacks from where its own view has the creature, so only a short lean is drawn.
	 */
	double StickyReach = 100.0;
	/** Centre to centre (cm) within which a stuck body is in reach of its target and leans not at all. */
	double StickyAttackDistance = 200.0;
	/** That lean (and the ease onto the simulation below) closes by e every this many seconds. */
	double StickyEaseSeconds = 0.07;
	/**
	 * Stuck to a target, or just after, with no server position for this long (a little over two server intervals):
	 * ACE broadcasts none while a creature fights, sometimes for the whole fight, yet still moves it with its target,
	 * so its newest position is no longer where it is. Ease onto the simulation (whose sticky pull keeps it at its
	 * target, where the radar shows it) and stay there until the server sends a position. A creature drawn at the
	 * stale point attacked from metres away.
	 */
	double StaleSeconds = 0.5;
	/**
	 * While attacking, the drawn body closes a gap to where it should be by e every this many seconds, however fast
	 * that is: a creature never swings from metres off. Elsewhere a leap is drawn at a run.
	 */
	double AttackCatchUpSeconds = 0.25;
	/** Stuck to a target (the swing itself), a gap of more than AttackSnapDistance (cm) closes by e this fast instead. */
	double AttackSnapSeconds = 0.08;
	double AttackSnapDistance = 50.0;
	/**
	 * In a fight, a gap wider than this (cm) closes at a run instead (AttackRunMargin x its run speed), the legs running
	 * under the swing: ACE's sticky pull lunges a creature across a room as an attack starts, and closing that by e
	 * every AttackSnapSeconds drew a long slide in an attack pose.
	 */
	double AttackRunDistance = 100.0;
	double AttackRunMargin = 1.2;
	/**
	 * In a fight with the server quiet, while the simulation stands out of reach of the creature's target (between the
	 * client's one-second sticky pulls), draw it running after the target, to InReach of it. Off by default: ACE holds a
	 * monster still while it waits to swing and moves it in one burst when the swing fires, so the guess often ran the
	 * wrong way (a solo capture backed up 4.8 m when the server spoke again). Kept for tuning (ac.Crowd.ServerPath.*).
	 */
	bool bChaseQuietTarget = false;
	/**
	 * #7412 rejoin hold: when the server speaks again after a quiet attack (OnSimulation) and its path comes toward a
	 * body drawn ahead of it (the client's sticky pull ran on with the target while ACE held the creature still), the
	 * body stands until the server's path passes it, then follows on from where it stands, so it never steps back. It
	 * gives up after this long and follows the path as before (seconds; 0 turns the hold off).
	 */
	double RejoinHoldSeconds = 1.5;
	/** The drawn facing turns no faster than this (deg/s), so a heading change is a turn, never a snap. */
	double MaxTurnRate = 720.0;
	/** Only a move of at least TurnMoveDistance (cm) over TurnMoveSeconds turns the body to face along it. */
	double TurnMoveSeconds = 0.5;
	double TurnMoveDistance = 50.0;
	/** After an attack, face along the drawn motion (or hold) this long: the server's heading is stale then. */
	double ReturnSeconds = 1.5;
	/** The legs judge the body's speed over this window of how it was drawn (GetDrawnMotion). */
	double DrawnWindowSeconds = 0.15;
	/** How far ahead of the drawn time the legs read the path. */
	double PathLookaheadSeconds = 0.15;
};

/** What the follower did for the last Sample: whether it drew the path, and if not, why. */
enum class EAcServerPathState : uint8
{
	None,          // not sampled (no follower, switch off)
	FewPoints,     // fewer than two server positions: the simulation is drawn
	FarFromSim,    // past SnapDistance from the simulation: the simulation is drawn
	Interpolating, // between two server positions
	Extrapolating, // past the newest, along the last leg
	Holding,       // past the extrapolation limit, held at its end
	SpeedCapped,   // on the path, but held to MaxDrawSpeed across a leap
	Sticky,        // stuck to a target: on the server's path, leaning toward the sticky pull, facing the target
	OnSimulation,  // the server went quiet through an attack: eased onto the simulation until it sends a position
	Chasing,       // the server went quiet through an attack and the simulation stands out of reach: runs at the target
	RejoinHold,    // the server spoke again behind the body: it stands until the server's path passes it (#7412)
};

/** Where and how to draw the body on the server's path. Rotation is in UE's frame. */
struct FAcServerPathPose
{
	FVector Location{FVector::ZeroVector};
	FQuat Rotation{FQuat::Identity};
};

/**
 * How the body moved as drawn just now, in its drawn facing frame: forward and to its right (cm/s), and its turn
 * (deg/s, positive turning right). The native worker picks the locomotion clip from it.
 */
struct FAcServerPathDrawnMotion
{
	double Forward = 0.0;
	double Side = 0.0;
	double TurnRate = 0.0;
};

/**
 * Modern server-path presentation (#7283 option A, ADR 0060): a remote creature is drawn along the positions the
 * server sent, a short buffer behind the newest, interpolated between them, instead of where the client's simulation
 * steers it. The server's path is smooth, so its corrections stop showing as lunges and snaps. This class only decides
 * where the body is drawn; nothing sent changes. The same switch also changes the client simulation in one place: a
 * creature whose server positions stay still through a MoveTo is held in Ready rather than run in place (#7309,
 * FPhysicsShadowRemote::ObserveServerStall). The legs follow the drawn motion through a presentation-only copy of the
 * motion sequence (AcCore::FPresentationLocomotion).
 */
class ACBRIDGE_API FAcServerPathFollower
{
public:
	/** The ADR 0060 switch that selects it (Settings > Gameplay > Modern Behaviour). */
	static inline const FName BehaviourId{TEXT("gameplay.modern.server_path")};

	/**
	 * Record a server pose (UE world cm, UE rotation) that arrived at ArrivalSeconds; Count tells a new one from a
	 * repeat.
	 */
	void Observe(const FVector& Position, const FQuat& Rotation, uint32 Count, double ArrivalSeconds,
		const FAcServerPathTuning& Tuning);
	/** Where and how to draw at NowSeconds, or nothing while there is no path to follow. Call once a frame. */
	TOptional<FAcServerPathPose> Sample(double NowSeconds, const FVector& Simulated, const FAcServerPathTuning& Tuning,
		const FQuat& SimulatedRotation = FQuat::Identity);
	EAcServerPathState GetLastState() const { return LastState; }
	/**
	 * Stuck to a target (ACE's attack motion names one), and where that target is drawn (UE cm) when it is. The body
	 * stays on the server's path, leans at most StickyReach toward the
	 * client's sticky pull, and faces the target; after the attack it faces along its motion until ReturnSeconds pass.
	 * Not stuck, InTargetLocation is where the last target it was stuck to is drawn now (GetRecentTargetId names it).
	 */
	void SetSticky(bool bInSticky, const TOptional<FVector>& InTargetLocation = {}, uint32 InTargetId = 0)
	{
		bSticky = bInSticky;
		StickyTargetLocation = bInSticky ? InTargetLocation : TOptional<FVector>();
		if (InTargetLocation)
		{
			RecentTargetLocation = InTargetLocation;
		}
		if (bInSticky && InTargetId)
		{
			RecentTargetId = InTargetId;
		}
	}
	/** The object it was last stuck to, or 0. */
	uint32 GetRecentTargetId() const { return RecentTargetId; }
	/** The creature's run speed (cm/s) as its run motion shows it (a drudge runs at rate 2.18, 8.7 m/s). */
	void NoteRunSpeed(double CmPerSecond) { RunSpeed = CmPerSecond; }
	/** How the body moved as drawn over the last WindowSeconds, or nothing unless it was drawn on the path just now. */
	TOptional<FAcServerPathDrawnMotion> GetDrawnMotion(double NowSeconds, double WindowSeconds = 0.15) const;
	/** When the newest position arrived; 0 before any. */
	double GetNewestArrival() const { return Points.IsEmpty() ? 0.0 : Points.Last().Seconds; }

private:
	/** The server's path at Time (interpolated, briefly extrapolated, else held), before leans and caps. */
	FAcServerPathPose PathAt(double Time, const FAcServerPathTuning& Tuning, EAcServerPathState& OutState) const;
	/**
	 * Whether the newest server position is out of reach of Target and beyond it as the body comes at it, while the
	 * simulation (the client's sticky pull) is in reach: a burst that overshot a target that has moved on.
	 */
	bool OvershootsTarget(const FVector& Target, const FVector& Simulated, const FVector& PathLocation,
		const FAcServerPathTuning& Tuning) const;
	/** The drawn facing: the target while stuck, the motion just after, else the server's; turn-rate limited. */
	FQuat Face(const FAcServerPathPose& Pose, double NowSeconds, const FAcServerPathTuning& Tuning,
		const FQuat& SimulatedRotation);
	/** Whether the newest server position has reached the held body along the server's heading (#7412). */
	bool HasPathReachedHold() const;
	/** Ends a rejoin hold: the path restarts at the held body at AnchorSeconds and runs on to the newest position. */
	void EndRejoinHold(double AnchorSeconds, const FAcServerPathTuning& Tuning);

	struct FPoint
	{
		FVector Position{FVector::ZeroVector};
		FQuat Rotation{FQuat::Identity};
		double Seconds = 0.0;
	};

	TArray<FPoint> Points;
	TOptional<FVector> LastDrawn;
	FQuat LastDrawnRotation{FQuat::Identity};
	double LastDrawnSeconds = 0.0;
	uint32 LastCount = 0;
	bool bSticky = false;
	bool bWasSticky = false;
	TOptional<FVector> StickyTargetLocation;
	/** The last target it was stuck to: it faces that while backing off after an attack. */
	TOptional<FVector> RecentTargetLocation;
	uint32 RecentTargetId = 0;
	/** The recent target's drawn location by draw time, back to the buffered (drawn) time: what a chase aims at. */
	TArray<TPair<double, FVector>> RecentTargets;
	/** This frame's draw runs at the recent target (EAcServerPathState::Chasing). */
	bool bChasingTarget = false;
	TArray<TPair<double, FVector>> RecentDrawn;
	/** The drawn yaw at each RecentDrawn sample, for the drawn turn rate. */
	TArray<double> RecentYaw;
	FVector Lean{FVector::ZeroVector};
	/** The path's velocity from the last drawn time to the tuning's PathLookaheadSeconds ahead, before leans and caps (cm/s). */
	FVector PathVelocity{FVector::ZeroVector};
	bool bOnSimulation = false;
	/** #7412: standing at RejoinAnchor since RejoinSinceSeconds until the server's path passes it. */
	bool bRejoinHold = false;
	FVector RejoinAnchor{FVector::ZeroVector};
	FQuat RejoinAnchorRotation{FQuat::Identity};
	double RejoinSinceSeconds = 0.0;
	double RunSpeed = 0.0;
	/** How fast the body was drawn over the last frame (cm/s), for MaxAcceleration. */
	double LastDrawnSpeed = 0.0;
	double ReturnUntilSeconds = 0.0;
	EAcServerPathState LastState = EAcServerPathState::None;
};
