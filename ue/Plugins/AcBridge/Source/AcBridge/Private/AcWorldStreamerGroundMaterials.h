#pragma once

#include "AcWorldStreamerVolcanicGround.h"
#include "AcWorldStreamerTurfDials.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace AcWorldStreamerGround
{
	// Generated terrain owns corner splat parameters; catalog meshes keep authored materials.
	inline void ApplyCornerGroundParameters(
		UMaterialInstanceDynamic* MID, const FAcVolcanicGroundEnvelope* VolcanicEnvelope,
		bool bRemasteredWorldArt)
	{
		if (!MID) { return; }
		AcWorldStreamerVolcanic::ApplyVolcanicGroundParameters(
			MID, VolcanicEnvelope, bRemasteredWorldArt);
		// Holtburg's continuous spatial envelope is evaluated in the material.
		MID->SetScalarParameterValue(TEXT("HoltburgGroundStrength"), bRemasteredWorldArt ? 1.0f : 0.0f);
		AcWorldStreamerTurf::ApplyTurfDials(MID);
	}
}
