#pragma once

#include "AcSpellWakeTable.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Math/Vector.h"
#include "Util/AcWindWake.h"

/**
 * The paths spell projectiles have flown, as the wakes they leave in the wind (#4951): each flight is laid down as
 * straight stretches, the newest growing with the projectile, a new one starting where it turns. A stretch outlives
 * its projectile until the slowest plant it stirred has rung down, so a bolt that missed, or was gone a frame after
 * it struck, still leaves its wake along the path it flew. Positions are absolute world cm (world plus the origin
 * rebase), so a rebase does not move a wake. Pure: the domain feeds it each frame (UAcSpellWakeDomain).
 */
class FAcSpellWakeFlights
{
public:
	/** Seconds a stretch is kept after the projectile left its end: a slow bough has rung down by then. */
	static constexpr double LifetimeSeconds = 5.0;
	/** Over its last this many seconds a stretch's strength fades, so dropping it never shows. */
	static constexpr double FadeSeconds = 1.5;

	/** Where ObjectId is now (absolute world cm), at Now (world seconds), and the wake its weenie leaves. */
	void Observe(uint32 ObjectId, const FVector& AbsoluteCm, double Now, const FAcSpellWake& Wake);

	/** A burst of air at one spot (absolute world cm) at Now: a wake with no length, so Wake.Spread 1 pushes straight
	 *  out from it as a ring. It is kept, fades and is dropped as a flown stretch is. */
	void Burst(const FVector& AbsoluteCm, double Now, const FAcSpellWake& Wake);

	/** End every flight not observed since the last Build where it was last seen, drop the stretches that have rung
	 *  down, and write the newest AcWindWake::MaxSlots into OutState in world cm (absolute less OriginCm), their
	 *  strengths scaled by Scale. */
	void Build(double Now, const FVector& OriginCm, float Scale, AcWindWake::FState& OutState);

	void Reset();
	bool IsEmpty() const { return Flights.IsEmpty() && Finished.IsEmpty(); }

private:
	struct FStretch
	{
		FVector Start{FVector::ZeroVector};
		FVector End{FVector::ZeroVector};
		double StartSeconds = 0.0;
		double EndSeconds = 0.0;
		FAcSpellWake Wake;
	};

	struct FFlight
	{
		FStretch Current;
		bool bSeen = false;
	};

	/** Keep Stretch while it has been laid down (it has a length). */
	void Finish(const FStretch& Stretch);

	TMap<uint32, FFlight> Flights;
	TArray<FStretch> Finished;
};

/**
 * When a caster's casting windup charges another stage: retail's windup adds its emitters a stage at a time
 * (MagicPowerUp01..10, FAcSpellCastingTable), and each new stage sends a burst of air out from the orb
 * (UAcSpellWakeDomain). A stage's emitters can arrive over a few frames, so only emitters newer than the last seen that
 * reach a higher stage are new, or any new ones once the caster's windup was over (its next windup). A caster is one
 * incarnation of a census owner (its object id and owner serial, CasterKey), and a census epoch resets the whole (Reset).
 * A caster missing from the census a moment keeps its place, so its windup's stage is not sent again when it returns.
 * Pure: the domain feeds it each frame.
 */
class FAcSpellWindupBursts
{
public:
	/** A caster unseen this long is forgotten (s): a census gap is shorter, a finished windup's lingering emitters longer. */
	static constexpr double ForgetSeconds = 2.0;

	/** One windup stage emitter on a caster this frame: its census instance and its stage (0 to 1). */
	struct FStageEmitter
	{
		uint32 Instance = 0;
		float Stage = 0.0f;
	};

	/** A census owner's incarnation. */
	static uint64 CasterKey(uint32 ObjectId, uint32 OwnerSerial)
	{
		return (static_cast<uint64>(ObjectId) << 32) | OwnerSerial;
	}

	/**
	 * A present caster's stage emitters at Now, and whether it plays a windup animation. True when they charge a new stage,
	 * OutStage. Out of the windup animation, or with no stage emitter, its windup is over even while the last one's
	 * emitters linger: the next new ones are a new windup, whatever their stage.
	 */
	bool Observe(uint64 Caster, TConstArrayView<FStageEmitter> Emitters, bool bWindupAnimation, double Now, float& OutStage);
	/** Forget every caster unseen for ForgetSeconds. */
	void Forget(double Now);
	void Reset() { Casters.Reset(); }

private:
	struct FCaster
	{
		uint32 NewestInstance = 0;
		float Stage = 0.0f;
		/** Seen with no stage emitter, or out of the windup animation, since its last burst: the next new ones are a new
		 *  windup. */
		bool bIdle = false;
		double SeenSeconds = 0.0;
	};
	TMap<uint64, FCaster> Casters;
};
