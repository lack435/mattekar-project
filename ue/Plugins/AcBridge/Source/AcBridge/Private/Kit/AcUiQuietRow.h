#pragma once

#include "Layout/Geometry.h"

class FSlateWindowElementList;

/**
 * The light of a quiet list row (#9476): no plate at rest, a wash from the left for the pointer and the choice, and a
 * horn edge for the choice. It eases, so a row that paints one is volatile.
 */
class FAcUiQuietRow
{
public:
	struct FState
	{
		bool bHovered = false;
		bool bPressed = false;
		bool bChosen = false;
		/** The keyboard's or the gamepad's edge. */
		bool bFocusEdge = false;
		/** The pad is on it: its light is at its strongest. On another row or button: the choice is dim. */
		bool bPadHere = false;
		bool bPadElsewhere = false;
	};
	/** Paints on LayerId and the one above it. Seconds: the paint's time, which the easing runs on. */
	void Paint(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry, const FState& State,
		double Seconds, float Opacity) const;

private:
	mutable double LightSeconds = 0.0;
	mutable float HoverLight = 0.0f;
	mutable float ChosenLight = 0.0f;
	mutable float WashLight = 0.0f;
};
