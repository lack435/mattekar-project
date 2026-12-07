#pragma once

#include "AcRemoteErrorSmoother.h"
#include "AcServerPathFollower.h"

/**
 * #7283: the live tuning of how creatures move and animate, as `ac.Crowd.<Group>.<Name>` console variables, so the
 * ac.CrowdMenu panel (AcCrowdMenu.cpp) lists them and each change applies at once. The defaults are the tuned values.
 */
namespace AcCrowdTuning
{
	/** The server path follower's tuning (ac.Crowd.ServerPath.*, with the legs' speed window and look-ahead). */
	FAcServerPathTuning GetServerPath();
	/** The Modern remote-motion smoother's (ac.Crowd.Smoother.*). */
	FAcRemoteErrorSmootherTuning GetSmoother();
	/** Hand the native worker how the legs' locomotion is chosen (ac.Crowd.Locomotion.*). */
	void PushToNativeWorker();

	/** Upper/lower split (ac.Crowd.Split.*): on, how long the legs fade, and the pelvis's share of the legs. */
	bool IsSplitEnabled();
	double GetSplitFadeSeconds();
	float GetSplitPelvisShare();

	/** How long a creature on the server's path fades from one clip to the next (ac.Crowd.Locomotion.CrossFadeMs). */
	double GetClipCrossFadeSeconds();
}
