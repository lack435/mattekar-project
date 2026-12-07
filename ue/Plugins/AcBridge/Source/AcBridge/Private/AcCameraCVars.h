#pragma once

// The camera domain owns ac.ExposureEV and ac.BloomIntensity (AcCameraDomain.cpp); the lighting
// controller reads them through these accessors. Never cache an IConsoleVariable* for a
// plugin-owned cvar: a Live Coding patch can re-register it and free the old object, leaving the
// cached pointer dangling (issue #1976).
namespace AcCameraCVars
{
	float ExposureEV();
	float BloomIntensity();
}
