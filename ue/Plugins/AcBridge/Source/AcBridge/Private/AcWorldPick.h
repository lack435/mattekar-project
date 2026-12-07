#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Box.h"
#include "Math/Quat.h"
#include "Math/Vector.h"

class USceneComponent;

/**
 * Cursor-ray object picking rules, kept free of the world so they are testable: the ray tests
 * against the pick shapes and the ranking that turns per-object results into one choice.
 * UAcBridgeSubsystem gathers the shapes and traces occlusion (AcBridgeSubsystemPicking.cpp);
 * UAcPickDebugDomain draws the FAcWorldPickReport (below) it can fill.
 *
 * Retail tests the pick ray against each drawn mesh and reports the exact object (and part) hit
 * (re/offsets/object-selection-use.md), so exact geometry decides first. When the ray touches
 * nothing pickable, an object whose pick shape passes within a few screen pixels of the cursor is
 * taken, so small and thin objects stay clickable.
 */
namespace AcWorldPick
{
	/**
	 * #3517: a component tag for drawn art that is never an object's pick geometry: an effect, not the object,
	 * such as a shader drawn inside a proxy mesh far larger than what it shows (the Remastered portal's swirl
	 * in its bound sphere) or a creature's saliva. Its object is picked by the rest of its art.
	 */
	inline constexpr const TCHAR* NoPickTag = TEXT("MattekarNoPick");

	/**
	 * Whether Component is effect art its object is never picked by: it, or a component it rides on, carries
	 * NoPickTag or is a particle emitter. Children inherit it, so an effect's own parts (a forge's cinders under
	 * its smoke volume) need no tag of their own. Defined beside the shape gather (AcBridgeSubsystemPicking.cpp).
	 */
	bool IsPickEffect(const USceneComponent& Component);

	/** A box in world space: Rotation and Center place it, Extent is its world-unit half size. */
	struct FPickBox
	{
		FVector Center = FVector::ZeroVector;
		FQuat Rotation = FQuat::Identity;
		FVector Extent = FVector::ZeroVector;
	};

	/** Two-sided Moller-Trumbore. OutT is the distance along Direction (a unit vector). */
	bool IntersectRayTriangle(const FVector& Origin, const FVector& Direction,
		const FVector& A, const FVector& B, const FVector& C, double& OutT);

	/** Distance along the ray to where it enters Box (0 when Origin is inside); false on a miss. */
	bool IntersectRayBox(const FVector& Origin, const FVector& Direction, const FPickBox& Box,
		double& OutT);

	/**
	 * Closest approach between the ray (from Origin, never behind it) and Box. Returns the gap in
	 * world units; OutRayT is the distance along the ray and OutBoxPoint the nearest point on the
	 * box. A ray that enters the box returns 0.
	 */
	double RayBoxGap(const FVector& Origin, const FVector& Direction, const FPickBox& Box,
		double& OutRayT, FVector& OutBoxPoint);

	/**
	 * #7283: the pick ray's origin for an object drawn DrawOffset away from where the game has it (the Modern
	 * remote-motion smoother). Tested against the object's drawn shapes from here, the ray picks the object where
	 * the game has it, so smoothing never changes what the cursor selects. Distances along the ray are unchanged.
	 */
	inline FVector RayOriginForDrawnOffset(const FVector& RayOrigin, const FVector& DrawOffset)
	{
		return RayOrigin + DrawOffset;
	}

	/** Where an object's exact hit or near miss stands once occlusion is known. */
	struct FCandidate
	{
		bool bSelf = false;
		/** The ray hit the object's geometry at HitDistance, and nothing opaque stands in front. */
		bool bExactHit = false;
		bool bExactVisible = false;
		double HitDistance = 0.0;
		/** The pick shape passes MissPixels from the cursor, at NearDistance from the eye. */
		bool bNearMiss = false;
		bool bNearVisible = false;
		double MissPixels = 0.0;
		double NearDistance = 0.0;
	};

	enum class ERule : uint8
	{
		None,
		/** The nearest visible exact hit on anything but the player. */
		ExactHit,
		/** Nothing else was hit exactly; the visible shape nearest the cursor within tolerance. */
		NearMiss,
		/** Only the player was under the cursor, or a self-first pick hit the player. */
		SelfHit,
	};

	struct FChoice
	{
		int32 Index = INDEX_NONE;
		ERule Rule = ERule::None;
	};

	/**
	 * Rank the candidates: a visible exact hit on another object, else the visible near miss
	 * closest to the cursor (within a pixel, the nearer object), else the player. The player is
	 * the last resort because it stands mid-screen: a screen-center ray (mouse-look, F to use)
	 * passes through it almost every time. Near misses on the player never count.
	 *
	 * bSelfFirst asks the opposite question, "is the player under the cursor?" (a world object
	 * dropped onto the character, #3499): a visible exact hit on the player beats every near miss,
	 * since whatever lies at its feet is nearly always within the near-miss tolerance, and loses
	 * only to a nearer visible exact hit (something standing in front of it).
	 */
	FChoice Choose(TConstArrayView<FCandidate> Candidates, double TolerancePixels, bool bSelfFirst = false);

	/** What a pick is for: it decides which objects count and where the player ranks. */
	enum class EPurpose : uint8
	{
		/** A click, use or hover: any object, the player last. */
		Use,
		/** An inventory item dropped on another character: other characters only. */
		GiveTarget,
		/** "Is the player under the cursor?" (a world object dropped onto the character, #3499). */
		PlayerCheck,
		/** #7464: the click that aims an armed targeted item (a healing kit) at an object. */
		TargetedUse,
	};

	/**
	 * Whether the pick ranks a hit on the player ahead of near misses and exact hits behind it (Choose's
	 * bSelfFirst). A targeted use does when the cursor aims it: the player's own body under the cursor is
	 * the target (a healing kit on yourself), never the corpse or loot at its feet a click would prefer.
	 * A screen-center ray (mouse-look) passes through the player almost every time, so there the player
	 * stays the last resort as for a click.
	 */
	inline bool RanksSelfFirst(EPurpose Purpose, bool bCursorRay)
	{
		return Purpose == EPurpose::PlayerCheck || (Purpose == EPurpose::TargetedUse && bCursorRay);
	}

	const TCHAR* RuleName(ERule Rule);

	/** Which geometry stood in for the object. */
	enum class EShapeSource : uint8
	{
		None,
		/** The static mesh's own CPU triangles. */
		Triangles,
		/** The component's query collision (an imported mesh without CPU data). */
		Collision,
		/** Per-bone boxes of a runtime rig, at this frame's pose. */
		BoneBoxes,
		/** The mesh's local bounds box: no finer geometry was available. */
		BoundsBox,
	};

	const TCHAR* ShapeSourceName(EShapeSource Source);

	/** Why an object was or was not chosen, for the debug display. */
	enum class EVerdict : uint8
	{
		Chosen,
		/** Hit exactly and visible, but something nearer won. */
		Behind,
		/** Hit exactly, but an opaque surface stands in front. */
		Occluded,
		/** Within the near-miss tolerance, but lost (an exact hit, or a closer near miss, won). */
		NearMissLost,
		NearMissOccluded,
		/** Passes outside the near-miss tolerance. */
		Missed,
		/** The player, hit but kept as the last resort. */
		SelfDeferred,
		/** Visible components carry no pickable geometry (e.g. a mesh still loading). */
		NoGeometry,
	};

	const TCHAR* VerdictName(EVerdict Verdict);
}

struct FAcWorldPickCandidateReport
{
	uint32 Id = 0;
	FString ActorName;
	FString MeshName;
	bool bSelf = false;
	bool bCharacter = false;
	AcWorldPick::EShapeSource Source = AcWorldPick::EShapeSource::None;
	AcWorldPick::EVerdict Verdict = AcWorldPick::EVerdict::Missed;
	AcWorldPick::FCandidate Result;
	/** The shapes tested, for drawing (capped). */
	TArray<AcWorldPick::FPickBox> Boxes;
	/** Valid on an exact hit: the hit point and, for a triangle hit, its corners. */
	FVector HitPoint = FVector::ZeroVector;
	bool bHaveTriangle = false;
	FVector Triangle[3] = {FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector};
	/** Valid on a near miss: the nearest point of the shape and the ray point beside it. */
	FVector NearPoint = FVector::ZeroVector;
	FVector NearRayPoint = FVector::ZeroVector;
	/** The opaque surface in front of this object, when one occluded it. */
	FString OccluderName;
	double OccluderDistance = 0.0;
	FVector LabelLocation = FVector::ZeroVector;
};

/** Everything one pick saw, filled only when a caller asks (the debug display). */
struct FAcWorldPickReport
{
	FVector RayOrigin = FVector::ZeroVector;
	FVector RayDirection = FVector::ForwardVector;
	/** False when mouse-look holds the cursor and the pick uses the screen center. */
	bool bCursorRay = false;
	double TolerancePixels = 0.0;
	/** The first opaque world surface along the ray. */
	bool bHaveBlocker = false;
	FVector BlockerPoint = FVector::ZeroVector;
	double BlockerDistance = 0.0;
	FString BlockerName;
	/** Mirrored objects in pick range; Candidates holds those near enough the cursor to report. */
	int32 ConsideredCount = 0;
	TArray<FAcWorldPickCandidateReport> Candidates;
	uint32 ChosenId = 0;
	AcWorldPick::ERule Rule = AcWorldPick::ERule::None;
	double PickMilliseconds = 0.0;

	/** One log line for the pick and one per candidate (`ac.PickDebug.Dump`, click logs). */
	void Describe(TArray<FString>& OutLines) const;
};
