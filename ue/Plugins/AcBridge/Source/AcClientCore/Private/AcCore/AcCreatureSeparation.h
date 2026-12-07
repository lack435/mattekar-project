#pragma once

#include "AcCore/AcCreatureSeparationTuning.h"
#include "AcCore/AcSphereTransition.h"

#include <cstdint>
#include <map>
#include <vector>

namespace AcCore
{
	struct FSeparationBody
	{
		uint32_t Id = 0;
		FTransitionPosition Position{};
		float Radius = 0.0f;
		/** Running, sidestepping or on a MoveTo. A body standing still is never eased, so a resting pack settles. */
		bool bMoving = false;
	};

	/**
	 * #7283 Modern creature separation: instead of a hard block that fights the server's path, creatures that are not
	 * players may overlap and are eased apart. Each body's horizontal velocity (m/s) away from those it overlaps:
	 * proportional to the overlap past a small tolerance, capped; only moving bodies are eased. The caller moves it through the sweep, so terrain and walls still hold.
	 */
	std::map<uint32_t, FDatVector> ComputeSeparationVelocities(const std::vector<FSeparationBody>& Bodies,
		const FCreatureSeparationTuning& Tuning = FCreatureSeparationTuning{});
}
