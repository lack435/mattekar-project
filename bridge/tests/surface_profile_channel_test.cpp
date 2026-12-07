#include "../../ue/Plugins/AcBridge/Source/AcBridge/Public/AcSurfaceProfilePolicy.h"

#include <assert.h>
#include <limits>

int main()
{
	assert(AcIsNormalizedSurfaceWeatherScalar(0.0f));
	assert(AcIsNormalizedSurfaceWeatherScalar(0.5f));
	assert(AcIsNormalizedSurfaceWeatherScalar(1.0f));
	assert(!AcIsNormalizedSurfaceWeatherScalar(-0.01f));
	assert(!AcIsNormalizedSurfaceWeatherScalar(1.01f));
	assert(!AcIsNormalizedSurfaceWeatherScalar(
		std::numeric_limits<float>::quiet_NaN()));
	assert(!AcIsNormalizedSurfaceWeatherScalar(
		std::numeric_limits<float>::infinity()));
	return 0;
}
