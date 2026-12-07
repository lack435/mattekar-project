#pragma once

namespace AcCore
{
	/**
	 * #7283 Modern creature separation's soft ease: how creatures that overlap are pushed apart. The defaults are the
	 * tuned values; ac.Crowd.Separation.* sets them live (AcCrowdTuning).
	 */
	struct FCreatureSeparationTuning
	{
		/** m/s of push per metre of overlap. */
		float Gain = 3.0f;
		/** The push never exceeds this (m/s). */
		float MaxSpeed = 1.5f;
		/** Overlap (m) left alone, so a resting pack settles. */
		float Tolerance = 0.15f;
	};
}
