#pragma once

#include "HAL/CriticalSection.h"
#include "HAL/Platform.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

class FAcMeshArrivals;

// Spreads mesh uploads over frames: a destination's over the hold that covers them (#9364), and what streams in
// while the player looks on over the frames of play.
//
// The engine limits how long async loading works on the game thread each frame, but not what it hands to
// the render thread: 4 ms of loading can finish over a hundred static meshes, whose buffers then take the
// render thread hundreds of milliseconds to create and fill, and the picture stands still meanwhile. This
// owns the per-frame loading slice instead: it loads in short steps, in the order the assets were asked for, and
// stops for the frame once the meshes that arrived fill the upload budget, at the measured cost of a megabyte
// here. A mesh over the budget by itself still arrives, and then nothing more does that frame.
//
// Only cooked content uploads that way. The editor finishes its meshes through the asset compiler, so there
// the engine keeps its slice, and a hold adds the part a Frame Rate Limit scales it by (#4480). It also loads on
// the game thread what a cooked game loads beside it, so out of view each frame gives it UncookedLoadScale slices
// or more: on 5 ms of a slow frame, a fresh editor's first town was still empty when its hold gave up (#10188).
class FAcHoldAssetPacer
{
public:
	/** The render thread's upload time one frame may be given. */
	static constexpr double UploadBudgetSeconds = 0.025;
	/** The same with no cover over it, where a longer frame shows (#9552). */
	static constexpr double InViewUploadSeconds = 0.006;
	/** Assumed at the start of a hold, until its uploads have been measured (0.7 ms on a desktop 3080 Ti). */
	static constexpr double InitialSecondsPerMegabyte = 0.001;
	/** The least of the engine's slices one frame out of view loads of uncooked content: 40 ms at its 5 ms default. */
	static constexpr double UncookedLoadScale = 8.0;

	FAcHoldAssetPacer();
	explicit FAcHoldAssetPacer(bool bInPaceUploads);
	~FAcHoldAssetPacer();

	/** False when ac.hold.PaceUploads leaves the uploads of play to the engine, for comparison. */
	static bool PacesPlay();

	/** Call as a hold begins: the engine loads its own slice before the hold's first Tick. */
	void BeginHold();

	/**
	 * Call once a frame with AcHoldPacing's budget scale; loads this frame's slice while bLoads. The first
	 * call without it gives the engine its slice back, so make one if the calls stop. bInView is for
	 * loading beside a picture the player watches: its uploads get InViewUploadSeconds of a frame.
	 */
	void Tick(bool bLoads, double BudgetScale, bool bInView = false);

	/** How much mesh data one frame may take in, at SecondsPerMegabyte of render-thread time. */
	static double GetMegabytesPerFrame(double SecondsPerMegabyte, double BudgetScale, bool bInView = false);

private:
	/** Written by the render thread when it reaches the end of a step's commands. */
	struct FUploads
	{
		FCriticalSection Lock;
		double Seconds = 0.0;
		double Megabytes = 0.0;
	};

	bool PacesUploads() const;
	void TakeOverLoadingSlice();
	void ReturnLoadingSlice();
	void MeasureUploads();
	static void LoadRestOfScaledSlice(double BudgetScale);

	TSharedRef<FUploads, ESPMode::ThreadSafe> Uploads = MakeShared<FUploads, ESPMode::ThreadSafe>();
	/** Exists while this holds the slice. */
	TUniquePtr<FAcMeshArrivals> MeshArrivals;
	bool bPaceUploads = false;
	double SecondsPerMegabyte = InitialSecondsPerMegabyte;
};
