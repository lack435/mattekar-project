#pragma once

#include "Layout/ArrangedWidget.h"
#include "Layout/Margin.h"
#include "Math/Box2D.h"
#include "Math/IntPoint.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class SWidget;

/**
 * Where a gamepad's step goes (#9506), the same in the shells (AcShellGamepad.h) and in the windows (AcGamepadFocus.h):
 * they differ only in which widgets it can stop on. Every rectangle is in absolute pixels.
 */
namespace AcGamepadStops
{
	/** Whether the pad can stop on a shown, enabled widget. */
	using FIsStop = TFunctionRef<bool(const SWidget&)>;
	/** Whether to look inside a shown widget at all. */
	using FEnters = TFunctionRef<bool(const SWidget&)>;

	/**
	 * The stops under Root as they are arranged now (a row scrolled out of sight was never painted); of nested ones, the
	 * inner. Held, when given, is among them whatever it is. With bOffToo, IsStop is asked about disabled ones as well.
	 */
	void Gather(SWidget& Root, FIsStop IsStop, FEnters Enters, const SWidget* Held, TArray<FArrangedWidget>& Out,
		bool bOffToo = false);
	FBox2D FindRect(const FGeometry& Geometry);

	/**
	 * The stop a step in Direction (X right, Y down) from From goes to: up and down the rest of Held's own scrolled list
	 * first, then straight on, however far, then what is least to the side. A stop scrolled out of sight is only reached
	 * from Held's own list. Null when nothing lies that way.
	 * OutCost compares the answers of two searches from the same place.
	 */
	const FArrangedWidget* FindBeside(const TArray<FArrangedWidget>& Stops, const FBox2D& From, const TSharedPtr<SWidget>& Held,
		const FIntPoint& Direction, double* OutCost = nullptr);
	/** What a stop to the side costs beside one straight on. */
	inline constexpr double AsideCost = 1.0e5;

	/**
	 * How far on each side Rect, where Widget is, can be drawn past before it covers a text or a control beside it; Reach
	 * where there is none so near.
	 */
	FMargin FindRoom(SWidget& Root, const SWidget& Widget, const FBox2D& Rect, float Reach);

	/** The middle of Rect, where Widget is, can be seen in the list Widget scrolls in (true in none). */
	bool IsInView(const TSharedRef<SWidget>& Widget, const FBox2D& Rect);
	/** Widget is inside Root, with everything from it up to there shown. */
	bool IsShownUnder(const TSharedPtr<SWidget>& Widget, const SWidget& Root);
	bool IsEnabledUnder(const TSharedPtr<SWidget>& Widget, const SWidget& Root);
}
