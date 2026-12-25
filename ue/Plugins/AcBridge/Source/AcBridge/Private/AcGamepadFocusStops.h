#pragma once

#include "AcGamepadFocus.h"
#include "Layout/ArrangedWidget.h"
#include "Templates/Function.h"

/** The stops of one window, or of the menu or question over them. */
struct FAcGamepadStopList
{
	const FAcGamepadFocus::FWindow* Window = nullptr;
	TArray<FArrangedWidget> Places;
};

/** Of FAcGamepadFocus's own files. */
namespace AcGamepadFocusStops
{
	/** The item or row id a stop shows; 0 for a plain control and an empty slot. */
	int64 FindStopId(const FAcGamepadFocus::FWindow* Window, const SWidget& Widget);
	/** The described pane Widget is in; the innermost, so a pane may lie in another. */
	int32 FindPane(const FAcGamepadFocus::FWindow& Window, const TSharedPtr<SWidget>& Widget);
	/** The place nearest to At of those that fit; INDEX_NONE with none. */
	int32 FindNearest(const TArray<FArrangedWidget>& Places, const FVector2D& At, TFunctionRef<bool(const FArrangedWidget&)> Fits);
}
