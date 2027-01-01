#include "AcGamepadZoom.h"

void FAcGamepadZoom::Press()
{
	Axis = FAcStickAxis();
	HeldSeconds = 0.0f;
	bHeld = true;
	bStickRested = false;
	bZoomed = false;
}

bool FAcGamepadZoom::Release()
{
	const bool bTap = bHeld && !bZoomed;
	bHeld = false;
	return bTap;
}

float FAcGamepadZoom::Follow(const FVector2D& Stick, float DeltaSeconds)
{
	const bool bRests = Stick.IsNearlyZero();
	if (bRests)
	{
		bHasStick = false;
	}
	if (!bHeld)
	{
		return 0.0f;
	}
	HeldSeconds += DeltaSeconds;
	bStickRested |= bRests;
	// Until then a stick the last hold had stays off the look, but zooms nothing: pressed again, a tap is still a tap.
	const bool bZooms = !bRests && (bStickRested || HeldSeconds >= HoldSeconds);
	bHasStick |= bZooms;
	const float Zoom = bZooms ? static_cast<float>(Axis.Update(Stick).Y) : 0.0f;
	bZoomed |= Zoom != 0.0f;
	return Zoom;
}
