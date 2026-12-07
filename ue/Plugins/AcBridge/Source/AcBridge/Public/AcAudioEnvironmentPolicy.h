#pragma once

#include "CoreMinimal.h"

/** World-free eligibility for soundscape layers derived from the exterior region state. */
struct FAcAudioEnvironmentPolicy
{
	/**
	 * Enclosed EnvCells have no independent terrain/STB ambience binding and no listener-local weather.
	 * Surface buildings with SeenOutside are not bIndoors, so they retain the exterior soundscape.
	 */
	static constexpr bool AllowsExteriorSoundscape(bool bIndoors)
	{
		return !bIndoors;
	}
};
