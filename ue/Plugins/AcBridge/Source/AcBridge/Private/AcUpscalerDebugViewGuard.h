#pragma once

struct FEngineShowFlags;

// Keeps a vendor temporal upscaler (DLSS) out of a frame the engine renders with spatial
// upscaling (issue #3923).
//
// A buffer or subsurface visualization (ShowFlag.VisualizeBuffer, ShowFlag.VisualizeSSS) makes
// the engine fall back from temporal to spatial upscaling (SceneRendering.cpp,
// PrepareViewRectsForRendering), but DLSS's view extension still installs itself as the frame's
// temporal upscaler and then asserts that it got TemporalUpscale, which takes the editor down.
// The vendored plugin is not ours to edit, so this registers an is-active functor with every
// IUpscalerModularFeature (the engine's interface for steering an upscaler without depending on
// its plugin). The functor answers "not this frame" while such a view is on and gives no answer
// otherwise, so the upscaler's own checks decide every other frame and DLSS returns the frame
// after the view is turned off.
namespace AcUpscalerDebugViewGuard
{
	// Register with every upscaler modular feature, now and as one registers later.
	void Startup();
	void Shutdown();

	// Whether a frame with these final show flags is rendered with spatial upscaling whatever
	// the upscaler (the engine's own fallback condition for a temporal upscale).
	bool RequiresSpatialUpscale(const FEngineShowFlags& ShowFlags);
}
