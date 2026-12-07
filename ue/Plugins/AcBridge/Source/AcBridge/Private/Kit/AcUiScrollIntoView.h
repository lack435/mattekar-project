#pragma once

#include "Templates/SharedPointer.h"

class SScrollBox;
class SWidget;
struct FGeometry;

/**
 * ADR 0046 P3 kit: bringing a widget inside a scroll box into view, from where the box arranges it now
 * (a widget below the fold is arranged but never painted, so its painted geometry is empty). Shared by
 * the kit confirmation (a question asked at a scroll box's fold scrolls its answers into view, #2205)
 * and `ac_ui scroll` (#2206). Not SScrollBox::ScrollDescendantIntoView: on the Character sheet's Property
 * tab its clamp stopped short of the end GetScrollOffsetOfEnd reports, leaving the control's lower half
 * under the fold.
 */
namespace AcUiScrollIntoView
{
	/** The nearest Slate scroll box at or above Widget; StopAt (when set) ends the walk up. */
	TSharedPtr<SScrollBox> FindScrollBox(const TSharedPtr<SWidget>& Widget, const TSharedPtr<SWidget>& StopAt = nullptr);

	/** Where Widget, arranged in Geometry, places Target (a descendant); false when it does not. */
	bool FindArrangedGeometry(const SWidget& Widget, const FGeometry& Geometry, const SWidget& Target, FGeometry& OutGeometry);

	/** Centre Target in Box along the box's axis (not clamped to its end; the box clamps what it shows). */
	void CentreTarget(SScrollBox& Box, const TSharedRef<SWidget>& Target);

	/**
	 * Scroll Box the least that puts all of Target in its view (its leading edge first when it is taller
	 * than the view), along the box's axis; false when Box does not arrange Target or it has no size yet.
	 * Not clamped to the box's end: a caller clamps once the layout has settled (ClampToEnd).
	 */
	bool BringIntoView(SScrollBox& Box, const TSharedRef<SWidget>& Target);

	/** Keep Box's offset within its end (an offset past it moves nothing until the wheel undoes it). */
	void ClampToEnd(SScrollBox& Box);
}
