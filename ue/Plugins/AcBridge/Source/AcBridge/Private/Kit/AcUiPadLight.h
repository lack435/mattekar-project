#pragma once

#include "Styling/SlateBrush.h"

class FSlateWindowElementList;
class FWidgetStyle;
class SWidget;
struct FGeometry;

/**
 * Where the pad is on a shell's screen (#10353): a light stands around the button it is on, and what is only chosen, or
 * glows by itself, steps back meanwhile. Nothing of it with the mouse or the keyboard. Holds the brushes its draw elements
 * point at.
 */
class FAcUiPadLight
{
public:
	/** The pad is on Control. */
	static bool IsOn(const SWidget& Control);
	/** The pad is on another control than the chosen Row. */
	static bool IsElsewhere(const SWidget& Row);

	/** How far out of a control with a light around it its edge stands. */
	static constexpr float GlowEdgeOut = 4.0f;

	/** The plate of a button that has none of its own. Returns the layer it is on, as do the others. */
	int32 PaintPlate(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FWidgetStyle& Style, bool bPressed) const;
	/** A light around the control, painted under it. */
	int32 PaintGlow(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FWidgetStyle& Style) const;
	/** The lit control's edge, over all of it, Out from its bounds. */
	int32 PaintEdge(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FWidgetStyle& Style, float Out = 0.0f) const;
	/** A chosen row's plate while the pad is elsewhere. */
	int32 PaintChoice(FSlateWindowElementList& OutDrawElements, int32 LayerId, const FGeometry& Geometry,
		const FWidgetStyle& Style) const;

private:
	mutable FSlateBrush Plate;
	mutable FSlateBrush Edge;
};
