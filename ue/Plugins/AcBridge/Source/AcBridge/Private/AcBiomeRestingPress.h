#pragma once

#include "AcRestingFootprint.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Templates/Function.h"

struct FAcEnvironmentMoverContactV1;

/**
 * Ground cover pressed down around objects resting outdoors (#2827), and parted along the paths of
 * characters moving through it (#2833). A resting footprint eases in when its object appears and out
 * after it leaves (picked up, despawned), so the grass neither pops flat nor springs up in one frame; a
 * character's segments carry their own age-based strengths and ease out only when the character leaves.
 * The presses nearest the view fill the material's bounded slots. Presentation only: it never touches
 * gameplay, snow or physics.
 */
class FAcBiomeRestingPressV1 final
{
public:
	/** Mirrors REST_SLOTS in ue/Tools/biome_motion_material.py. */
	static constexpr int32 MaxShaderStamps = 24;
	/**
	 * Presses farther than this from the view take no slot: the parting would be a few pixels, and every
	 * grass vertex inside the slots' bounding circle pays for every live slot.
	 */
	static constexpr double CharacterViewRangeCm = 2500.0;
	static constexpr double RestingViewRangeCm = 4000.0;
	/** Grass folds down quickly under a dropped object and springs back up slowly once it is gone. */
	static constexpr float PressSeconds = 0.14f;
	static constexpr float RiseSeconds = 1.4f;

	/**
	 * Which presses get the bounded slots first: what lies in the grass must stay visible, then the
	 * local player's own path, then creatures', then other players'. Nearer the view wins within one.
	 */
	enum class EPriority : uint8
	{
		Resting,
		LocalPlayer,
		Creature,
		RemotePlayer,
	};

	/** One straight piece of a character's path: a box from its tail end to its head end. */
	struct FCharacterSegment
	{
		EPriority Priority = EPriority::Creature;
		/** Unique per character and segment; never equal to a resting object's id. */
		uint64 Key = 0;
		FAcRestingFootprintV1 Footprint;
		/** How strongly the grass is parted at the head (newer) and tail (older) ends, 0 to 1. */
		float HeadStrength = 1.0f;
		float TailStrength = 1.0f;
		/** Time since the body crossed each end, for a bough's contact spring. */
		float HeadAgeSeconds = 0.0f;
		float TailAgeSeconds = 0.0f;
		bool bMoving = false;
	};

	struct FStamp
	{
		FAcRestingFootprintV1 Footprint;
		EPriority Priority = EPriority::Resting;
		float Strength01 = 0.0f;
		/** A character parts the grass; a resting object crushes it nearly flat. */
		bool bCharacter = false;
		float HeadStrength = 1.0f;
		float TailStrength = 1.0f;
		float HeadAgeSeconds = 0.0f;
		float TailAgeSeconds = 0.0f;
		bool bMoving = false;
	};

	/** Advances every footprint toward this frame's resting objects and character segments. */
	void Update(const TArray<FAcRestingFootprintV1>& Footprints,
		const TArray<FCharacterSegment>& Segments, float Dt);
	void Reset() { Entries.Reset(); }
	/** The pressing footprints by priority, then nearest ViewAbsoluteCm, at most MaxShaderStamps. */
	void GetShaderStamps(const FVector& ViewAbsoluteCm, TArray<FStamp>& Out) const;
	int32 GetFootprintCount() const { return Entries.Num(); }

private:
	struct FEntry
	{
		FStamp Stamp;
		bool bPresent = false;
	};
	TMap<uint64, FEntry> Entries;
};

/**
 * Turns the moving characters near the player (the environment contact frame's movers) into parting
 * segments laid on the path each one walked (#2833). A character drops a breadcrumb where it is drawn
 * every CrumbSeconds and keeps its trail's worth of them; the segments between them stay where they
 * were laid and fade with the age of their ends, and a live segment joins the newest crumb to the body.
 * A turn only bends the chain, so no part of it sweeps across grass the character never reached; grass
 * stays parted for the trail's hold after the body passed and then springs back, in the order it was walked
 * through, and a standing character keeps a small parted patch.
 *
 * Positions come from where the character is drawn (its interpolated actor), not the contact sample,
 * which steps only when the client's frame advances.
 */
class FAcBiomeCharacterPassV1 final
{
public:
	/** Grass a body walked through stays parted for a hold, then eases back over a fade. */
	struct FTrail
	{
		float HoldSeconds = 0.0f;
		float FadeSeconds = 0.0f;
		float Seconds() const { return HoldSeconds + FadeSeconds; }
	};
	/** The local player's trail: about eight slots while walking. */
	static constexpr FTrail LocalTrail{0.75f, 1.0f};
	/** Creatures' and other players' shorter trails, about four slots each, leave the slots to the
	    local player and to what lies in the grass. */
	static constexpr FTrail OtherTrail{0.25f, 0.6f};
	static constexpr float CrumbSeconds = 0.25f;
	/** Path points closer than this are one spot: no segment, and no heading, between them. */
	static constexpr double StandingCm = 10.0;

	/** A rig's bones sit at its parts' joints; this much past them covers a limb's thickness and ends. */
	static constexpr float LimbCm = 25.0f;
	/** A creature's held body size shrinks this fast once its gait stops reaching as far. */
	static constexpr float BodyShrinkCmPerSecond = 100.0f;

	/**
	 * Where a character is drawn, in absolute centimetres, and its body's half size along and across its
	 * facing (zero when unknown); false falls back to its contact sample. A creature's box grows to its
	 * body when that is bigger than its contact radius, so a large creature parts a lane its own width;
	 * the local player keeps its contact radius.
	 */
	using FLocate = TFunctionRef<bool(uint32 ObjectId, FVector& OutAbsoluteCm, FVector2f& OutHalfBodyCm)>;

	void Update(const TArray<FAcEnvironmentMoverContactV1>& Movers, float Dt, FLocate Locate,
		TArray<FAcBiomeRestingPressV1::FCharacterSegment>& Out);
	void Reset()
	{
		Tracks.Reset();
		ClockSeconds = 0.0;
	}

private:
	struct FCrumb
	{
		double Seconds = 0.0;
		FVector AbsoluteCm{FVector::ZeroVector};
		uint32 Serial = 0;
	};
	struct FTrack
	{
		/** Oldest first. */
		TArray<FCrumb> Crumbs;
		FVector LastAbsoluteCm{FVector::ZeroVector};
		/** Keys this incarnation's live segment; a new one after the track was lost or teleported. */
		uint32 LiveSerial = 0;
		float YawRadians = 0.0f;
		/** The body's half size along and across its facing, held at its widest reach. */
		FVector2f HalfBodyCm{FVector2f::ZeroVector};
	};
	TMap<uint32, FTrack> Tracks;
	double ClockSeconds = 0.0;
	/** Keys every crumb and live segment; never reset, so no key returns while its press still fades. */
	uint32 NextSerial = 0;
};
