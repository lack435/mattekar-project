#pragma once

#include "Math/Box2D.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UTextBlock;
class UWidget;

/**
 * #2475: a wrap width a HUD panel's settle pass gave a text block (AcUiTextWrap::SettleLayout), held until the block
 * has painted at it (AcUiTextWrap::ReleaseSettleSeeds). C++ only; not part of the kit's reflected surface.
 */
struct FAcUiLayoutSettleSeed
{
	TWeakObjectPtr<UTextBlock> Text;
	/** The width the block wraps at while seeded, in layout units. */
	float Width = 0.0f;
	/** Where the block had last painted when it was seeded (absolute): a paint since moves or resizes it. */
	FBox2D PaintedBefore = FBox2D(ForceInit);
};

/**
 * #2475 S2: a widget a HUD panel's window measured in a settle pass (UAcHudPanel::FindSettleGeometry), and the size it
 * was laid out at then. A later paint at a new size, with no pass, runs one. C++ only.
 */
struct FAcUiLayoutSettleWatch
{
	TWeakObjectPtr<const UWidget> Widget;
	/** The size the last pass laid it out at. */
	FVector2D Size = FVector2D::ZeroVector;
	/** The size it last painted at (a paint that differs from both is a change no pass saw). */
	FVector2D Painted = FVector2D::ZeroVector;
};
