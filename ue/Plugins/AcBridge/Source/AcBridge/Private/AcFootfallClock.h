#pragma once

#include "AcAnimationCursorSampler.h"
#include "AcCore/AcDatAnimation.h"
#include "AcCore/AcDatContainer.h"
#include "AcOriginalViewDatSource.h"
#include "Async/Future.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Templates/UniquePtr.h"

class FAcBridgeReader;

/** ac.FootstepDebug, which AcEffectsFootsteps declares: 1 logs plants and steps, 2 every sample. */
int32 AcFootstepDebugLevel();

/** Where a foot comes down in a raw DAT animation, in its frame units (#8649). */
struct FAcFootPlant
{
	float Frame = 0.0f;
	bool bRight = false;
	/** True for a plant met while the clip plays forward; false for one met while it plays in reverse. */
	bool bForward = true;
};

/** This frame's footfall for step sounds: what the drawn animation says, or that the speed timer decides. */
struct FAcFootfall
{
	/** The drawn animation's own plants decide the steps; false leaves them to a speed timer. */
	bool bClocked = false;
	/** A foot came down this frame (only meaningful while bClocked). */
	bool bPlant = false;
	/** With bPlant, the time since the step before it, by when the animation passed them; 0 when none is known. */
	float StepSeconds = 0.0f;
	/** The character is in the air: no step sounds at all, from either source. */
	bool bAirborne = false;
};

/**
 * The local player's step sounds on the clock of the animation the player sees (#8649). The Remastered rig is posed
 * at the retail playback cursor, so a foot lands when that cursor passes a frame where the clip lowers a foot to
 * the ground. Each DAT animation's plants are found once from its foot parts and cached; every frame counts the
 * plants the cursor passed since the last frame, in either play direction and across a loop's wrap, so the steps
 * keep time at any frame rate.
 */
class FAcFootfallClock final
{
public:
	/** The plants of one clip: the frames where foot part 4 (left) or 8 (right) drops to the ground after a swing. */
	static TArray<FAcFootPlant> FindPlants(const AcCore::FDatAnimation& Animation);
	/**
	 * How many plants a cursor passed going from From to To on a node over [LowFrame, HighFrame + 1).
	 * OutShareSince is the share of that travel after the latest of them (unchanged when it passed none).
	 */
	static int32 CountCrossings(TConstArrayView<FAcFootPlant> Plants, double From, double To, int32 LowFrame,
		int32 HighFrame, bool bForward, double& OutShareSince);
	/** The AC motion state that keeps a character in the air (Falling, the body of every jump). */
	/** Whether Current continues Previous's playback, so the cursor travel between them is real. */
	static bool ContinuesNode(const FAcAnimationCursorSampler::FObservation& Previous,
		const FAcAnimationCursorSampler::FObservation& Current);
	static bool IsAirborneMotion(uint32 AnimState) { return (AnimState & 0xFFFFu) == 0x15u; }

	FAcFootfall Advance(const FAcBridgeReader* Reader, const FAcAnimationCursorSampler::FSample& Cursor,
		uint32 AnimState, double NowSeconds);
	void Reset();

private:
	/** Null while the DAT still opens (PendingPortal is valid) and for a clip it cannot read. */
	const TArray<FAcFootPlant>* FindClipPlants(uint32 AnimationId);

	AcOriginalView::FDatSourceTracker Source;
	AcOriginalView::FDatSource PortalSource;
	TUniquePtr<AcCore::FDatContainer> Portal;
	TFuture<TUniquePtr<AcCore::FDatContainer>> PendingPortal;
	bool bTriedPortal = false;
	TMap<uint32, TArray<FAcFootPlant>> Clips;
	TSet<uint32> MissingClips;
	FAcAnimationCursorSampler::FObservation LastNode;
	double LastCursor = 0.0;
	double LastCursorSeconds = 0.0;
	bool bHaveCursor = false;
	bool bWasAirborne = false;
	double LastPlantSeconds = -1.0;
};
