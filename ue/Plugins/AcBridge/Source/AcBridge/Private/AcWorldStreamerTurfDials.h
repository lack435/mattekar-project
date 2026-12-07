#pragma once

#include "CoreMinimal.h"

class UMaterialInstanceDynamic;

// Live dials for the authored Holtburg town turf (holtburg-surfaces revision 18). The three
// ac.turf.* console variables map onto the terrain master's HoltburgTurfStrength /
// HoltburgTurfEarth / HoltburgTurfWarmth scalar parameters so the treatment can be judged
// in-game before a change is committed to the art-lab recipe. The neutral values (1, 1, 0)
// reproduce revision 17 exactly; a change re-applies to every resident terrain instance.
namespace AcWorldStreamerTurf
{
	// Set the dial parameters on one terrain material instance from the console variables.
	void ApplyTurfDials(UMaterialInstanceDynamic* MID);
	// ac.turf.TrafficWear (0..1): how strongly the generated traffic-wear map paints trodden
	// earth over the ground (1 = as generated). A block without a wear map samples zero anyway.
	float TrafficWear();
}
