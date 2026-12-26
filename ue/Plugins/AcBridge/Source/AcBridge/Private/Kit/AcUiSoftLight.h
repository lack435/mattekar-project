#pragma once

#include "Math/Color.h"

class FSlateWindowElementList;
struct FGeometry;

/** A soft-edged light or shade drawn without a texture (#9476): a stack of rounded boxes, each a little larger and faint. */
namespace AcUiSoftLight
{
	/**
	 * Paints Color over Geometry's box, whole (Color's alpha) in its middle and gone Inset in from its edges plus Outset
	 * past them. Returns the last layer drawn on.
	 */
	int32 Paint(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FLinearColor& Color, float Outset, float Inset);
	/** The same for a wide pool of shade: it eases in as well as out, in steps too fine to see. */
	int32 PaintPool(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FLinearColor& Color, float Outset, float Inset);

	/** How a primary action that is lit from within looks now (UAcUiButton::SetLuminous); each 0 to 1. */
	struct FPlateLight
	{
		float Hover = 0.0f;
		float Press = 0.0f;
		/** The slow glow around it. */
		float Glow = 0.5f;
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
