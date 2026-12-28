#pragma once

#include "AcShellGamepad.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Math/Box2D.h"
#include "Misc/Optional.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SScaleBox;

/**
 * Where the gamepad is in the windows (#9506): its mark on an item or control, or its free cursor, and along the foot of
 * the screen what its buttons do. Over everything; never hit.
 */
class SAcGamepadCursor final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAcGamepadCursor) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	/** How far the mark is drawn past what it is on, at most. */
	static constexpr float MarkReach = 10.0f;
	struct FState
	{
		/** In absolute pixels: the mark, else the cursor. */
		TOptional<FBox2D> Mark;
		/** How far past it the mark can be drawn on each side, where something touches it. */
		TOptional<FMargin> MarkRoom;
		/** What the mark is on. */
		const void* MarkOn = nullptr;
		TOptional<FVector2D> Cursor;
		/** Instead: the ring a picture is looked at through, and whether there is something in it. */
		TOptional<FVector2D> Ring;
		bool bRingOnPlace = false;
		bool bRingOnPlayer = false;
		/** What is in it, on a plate beside it. */
		FText RingName;
		/** Where the item in hand came from. */
		TOptional<FBox2D> CarriedFrom;
		bool bPressed = false;
		bool bCarrying = false;
		/** How far the button held for the window's action is, from 0 to 1. */
		float MainHeld = 0.0f;
		TArray<FAcGamepadHint> Hints;
		float HintsOpacity = 1.0f;
		/** In layout units: how far right of the screen's bottom center the hints are, and how far over it they end. */
		FVector2D Foot{FVector2D::ZeroVector};
		/** Instead: close under this point, in absolute pixels. */
		TOptional<FVector2D> Under;
		/** The free width there, from the screen's left: they keep in it, and shrink when it is too little. */
		FVector2D Free{FVector2D::ZeroVector};
	};
	void Show(const FState& NewState, float DeltaSeconds);
	/** Where the hints are, in absolute pixels; invalid with none. */
	FBox2D GetHintsRect() const;

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;

private:
	void PaintMark(const FGeometry& Geometry, FSlateWindowElementList& Out, int32& Layer) const;
	void PaintCursor(const FGeometry& Geometry, FSlateWindowElementList& Out, int32& Layer) const;
	void PaintRing(const FGeometry& Geometry, FSlateWindowElementList& Out, int32& Layer) const;
	void PaintDot(const FGeometry& Geometry, FSlateWindowElementList& Out, int32& Layer, const FVector2f& At, float Diameter,
		const FLinearColor& Color) const;

	TSharedPtr<SBox> Hints;
	TSharedPtr<SBox> Fitted;
	TSharedPtr<SScaleBox> Line;
	TSharedPtr<SWidget> Plate;
	/** Round at any size. */
	FSlateRoundedBoxBrush Disc{FLinearColor::White, FVector2f(8.0f, 8.0f)};
	FState State;
	/** The mark on its way from one place to the next. */
	FBox2D Drawn{ForceInit};
	/** Where it was going last frame, and to what. */
	FBox2D Target{ForceInit};
	const void* TargetOn = nullptr;
	/** The hints on show, to make the line again only when they change. */
	FString Shown;
};
