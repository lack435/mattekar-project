#pragma once

#include "AcAuthoredPropPolicy.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/Vector.h"

namespace AcOlthoiAcid
{

// A setup the acid basin remaster draws, its light restyled rather than replaced: the basin's own and the
// tunnels' green wall ooze, the same retail model under an older texture (#4270).
inline bool IsBasinSetup(uint32 SetupId)
{
	return AcAuthoredProp::Role(SetupId) == AcAuthoredProp::ERole::OlthoiAcidBasin;
}

struct FPhases
{
	double Brightness = 0;
	double Colour = 0;
};

FPhases MakePhases(const FVector& AbsoluteEmitter);
float Brightness(double Seconds, const FPhases& Phases, float Motion);
float Whitening(double Seconds, const FPhases& Phases, float Motion);
FLinearColor Tint(const FLinearColor& Native, float Whitening);

}
