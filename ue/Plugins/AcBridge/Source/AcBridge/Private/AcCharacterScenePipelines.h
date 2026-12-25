#pragma once

#include "HAL/Platform.h"

/**
 * Whether everything a place of the character scene has just put up can be drawn (#9652). A packaged game holds back
 * what its graphics driver still compiles pipelines for, and on a new driver cache the ground of a town that stands is
 * missing for seconds. Asked every frame, last of all.
 */
class FAcCharacterScenePipelines final
{
public:
	/** Pending: the pipelines still compiling. bOthersReady: the place is whole but for them. */
	bool Update(uint32 Pending, bool bOthersReady, double NowSeconds);
	/** Another place begins: what is quiet now says nothing of it. */
	void Restart() { Update(0, false, 0.0); }

private:
	double WaitSeconds = 0.0;
	int32 QuietFrames = 0;
	bool bGaveUp = false;
};
