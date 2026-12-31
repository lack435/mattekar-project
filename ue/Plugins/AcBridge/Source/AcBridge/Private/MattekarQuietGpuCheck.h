#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Templates/SharedPointer.h"

/**
 * #10102: the startup hardware check without its wait. It draws the engine benchmark's five weighted passes with the engine's
 * own shaders and nothing waits for them: short rounds go to the graphics card while the game still loads, a few ahead of the
 * card at a time, until its speed has stopped rising (MattekarHardwareBenchmark::FSteadyIndex, #10513).
 */
class FMattekarQuietGpuCheck final
{
public:
	enum class EState : uint8
	{
		Idle,
		Running,
		Done,
		/** This renderer cannot take the passes, or has no usable timer queries. */
		Unavailable
	};

	~FMattekarQuietGpuCheck();

	/** Begins to measure. The render thread keeps it going by itself, also while the game thread loads. */
	void Start();
	/** The game now draws frames: leaves the card free for them between two rounds, and soon ends a check that is not done. */
	void MakeRoomForFrames();
	/** Never blocks. */
	EState Poll();
	/** The whole check at once, for Detect Recommended Settings: blocks the game thread for a second or two. -1 if it cannot measure. */
	static float MeasureNow();
	/** On the scale of the engine benchmark's GPU index, but of a card at full speed, so higher than its own. Valid once Done. */
	float GetGpuPerfIndex() const;

	struct FShared;

private:
	TSharedPtr<FShared, ESPMode::ThreadSafe> Shared;
};
