#pragma once

#include "Containers/ArrayView.h"
#include "HAL/Platform.h"

class USceneCaptureComponent;

/** One show flag a scene capture keeps, by its FEngineShowFlags name ("Fog", "Lighting"). */
struct FAcCaptureShowFlag
{
	const TCHAR* Name = nullptr;
	bool bEnabled = false;
};

/**
 * Sets Flags as Capture's show-flag settings, keeping its other settings. Never write Capture.ShowFlags
 * directly: every (re)register -- a scalability or material-quality change, r.CustomDepth -- copies the
 * archetype's flags back and re-applies only these settings (#7463, #7468). A Shipping build fixes some
 * flags (DirectionalLights, DirectLighting, Tonemapper, PostProcessMaterial, ...) whatever is set here, so
 * a look that must hold in the packaged game needs another mechanism for those (lighting channels, a
 * light's visibility, a neutral blendable).
 */
void AcSetCaptureShowFlags(USceneCaptureComponent& Capture, TConstArrayView<FAcCaptureShowFlag> Flags);
