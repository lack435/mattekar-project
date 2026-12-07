#pragma once

#include "AcOlthoiWideRoomGeneratorPatch.h"

/**
 * OlthoiWideRoomSpines/ramp_saddle.py and ramp_mucus.py: the original perforated chitin shell and
 * its mucin lenses in normalised (along, across, height) coordinates, before the ramp fitter
 * bends them onto an installation's ledge.
 */
namespace AcOlthoiWideRoomGenerator
{
	inline constexpr double SaddleTailStart = .90;
	/** ramp_saddle.mesh(level): the base shell plus its five plates. */
	FMesh SaddleMesh(int32 Level);
	/** ramp_saddle.mucus(level). */
	FMesh MucusMesh(int32 Level);
}
