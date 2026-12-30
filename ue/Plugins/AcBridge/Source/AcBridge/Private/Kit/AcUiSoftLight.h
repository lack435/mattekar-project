#pragma once

#include "Math/Color.h"

class FSlateWindowElementList;
struct FGeometry;

/** A soft-edged light or shade (#9476, #9908): continuous analytical falloff with static screen-space dither. */
namespace AcUiSoftLight
{
	/** Preloads /Game/Mattekar/UI/M_UiSoftLight so the first frame painted has no hitch or delay. */
	void WarmMaterial();
	/**
	 * Paints Color over Geometry's box, whole (Color's alpha) in its middle and gone Inset in from its edges plus Outset
	 * past them. Returns the last layer drawn on.
	 */
	int32 Paint(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FLinearColor& Color, float Outset, float Inset);
	/** The same for a wide pool of shade: it eases in as well as out (quintic smoothstep). */
	int32 PaintPool(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FLinearColor& Color, float Outset, float Inset);
	/** Elliptical halo behind a logo or emblem: zero box edges, easing smoothly from InnerRatio to outer ellipse. */
	int32 PaintHalo(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FLinearColor& Color, float OutsetX, float OutsetY, float InnerRatio = 0.24f);
	/** Smooth vertical edge scrim (smoothstep from top or bottom edge to transparent), dithered against 8-bit banding. */
	int32 PaintEdge(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FLinearColor& Color, bool bFromTop);

	/** How a primary action that is lit from within looks now (UAcUiButton::SetLuminous); each 0 to 1. */
	struct FPlateLight
	{
		float Hover = 0.0f;
		float Press = 0.0f;
		/** The slow glow around it. */
		float Glow = 0.5f;
		/** How much of the glow around it shows: none while a gamepad is on another control (#10353). */
		float Around = 1.0f;
		bool bFocusEdge = false;
	};
	/** The gold plate, its inner light, the glow around it and the keyboard's edge. Returns the last layer drawn on. */
	int32 PaintPlate(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FPlateLight& Light, float Opacity);
	/** The label's colour on that plate. */
	FLinearColor PlateInk();
	/** The glow at Seconds: a slow breath, or its middle when bStill (reduced motion). */
	float GlowAt(double Seconds, bool bStill);
}
