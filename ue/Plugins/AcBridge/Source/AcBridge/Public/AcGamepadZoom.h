#pragma once

#include "AcGamepadRepeat.h"
#include "Math/Vector2D.h"

/** The look stick as a zoom while the Previous Target button is held, and what that button's release then means (#10644). */
class ACBRIDGE_API FAcGamepadZoom final
{
public:
	/** Held this long, the button has the stick even if it was already pushed at the press. */
	static constexpr float HoldSeconds = 0.25f;

	void Press();
	/** Whether the hold zoomed nothing, so the button's own action is due. */
	bool Release();
	bool IsHeld() const { return bHeld; }
	/** Stick, past its dead zone: how hard it zooms this frame, closer above zero. */
	float Follow(const FVector2D& Stick, float DeltaSeconds);
	/** The stick is not the look's: from its use in a hold until it is back in the middle, so letting go never jerks the camera. */
	bool HasStick() const { return bHasStick; }

private:
	FAcStickAxis Axis;
	float HeldSeconds = 0.0f;
	bool bHeld = false;
	/** The stick was in the middle since the press, so a push is meant for the zoom at once. */
	bool bStickRested = false;
	bool bHasStick = false;
	bool bZoomed = false;
};
