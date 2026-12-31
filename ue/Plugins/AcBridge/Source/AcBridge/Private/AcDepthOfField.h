#pragma once

#include "CoreTypes.h"

struct FPostProcessSettings;
class UObject;

/** What the follow camera is showing this frame, for its depth of field. */
enum class EAcDepthOfFieldShot : uint8
{
	Off,        // the player's Depth of field setting is off, or the view is first person or the free camera's
	Gameplay,   // the third-person follow view
	Cinematic,  // a playing cinematic camera path
};

/**
 * Depth of field on the follow camera's own post-process, so the editor's ejected (Shift+F8) view stays
 * sharp. Gameplay softens only the distance: at the follow camera's 105 deg FOV a physical lens
 * barely blurs anything, and one stopped down far enough to show would blur a creature 30 m away
 * almost as much as the horizon. So gameplay leans on the renderer's depth blur, which grows with
 * distance and never touches the foreground. Cinematic paths, at narrower FOVs, add a real lens
 * focused on the player.
 */
namespace AcDepthOfField
{
	/** FocusDistanceCm is the camera-to-subject distance (0 = none, depth blur only). ac.DepthOfField
	 *  0 forces Off for every shot. Off writes explicit zeros so no lower volume can enable it.
	 *  PostProcessQuality is the live scalability level (0 Low .. 3 Ultra) and GroundRadius the streamed
	 *  window's (AcGroundWindow::GetRadius); together they set the distance blur. */
	void Apply(FPostProcessSettings& Settings, EAcDepthOfFieldShot Shot, float FocusDistanceCm,
		int32 PostProcessQuality, int32 GroundRadius);
	/** The distance blur for a Post Processing quality and a ground window radius in landblocks: the
	 *  distance in km at which it reaches half strength and its largest radius in pixels at 1920 wide
	 *  (ac.DofBlurKm / ac.DofBlurRadius >= 0 override them). */
	void GetDistanceBlur(int32 PostProcessQuality, int32 GroundRadius, float& OutHalfDistanceKm,
		float& OutRadiusPixels);
	/** Keeps the sky sharp in the gameplay shot. The moon and night-sky parents draw in the After
	 *  DOF translucency pass, but the engine rebins After DOF primitives far behind the focus
	 *  before DOF (r.Translucency.AutoBeforeDOF), and every sky layer sits 200 km out, so the
	 *  distance blur softened the moons as if the character could not see. Gameplay turns that
	 *  rebinning off; every other shot gives the cvar back, so a cinematic lens blurs the sky
	 *  like a real one and distant particles there stay behind the blur. Owner is the camera
	 *  calling (one per PIE world): the hold lasts while any owner is in gameplay. Writes only
	 *  on change. */
	void ApplySkyTranslucency(const UObject& Owner, EAcDepthOfFieldShot Shot);
}
