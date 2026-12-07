#pragma once

#include "Layout/SlateRect.h"
#include "Math/Color.h"
#include "Widgets/SLeafWidget.h"

/** The colours a colour wheel paints its chrome with, all from the theme (UAcUiColorWheel::ResolvePaint). */
struct FAcUiColorWheelPaint
{
	/** The disc's and the value strip's hairline (control.fieldEdge). */
	FLinearColor Edge = FLinearColor::Black;
	/** The selector's 2 px ring and the value marker (color.text). */
	FLinearColor SelectorRing = FLinearColor::White;
	/** The 1 px ring inside the selector's ring, and the marker's edges (slot.keyline). */
	FLinearColor SelectorKeyline = FLinearColor::Black;
};

DECLARE_DELEGATE_TwoParams(FAcUiOnWheelHsvChanged, const FLinearColor& /*Hsv*/, bool /*bCommitted*/);

/**
 * ADR 0046 P3-27c kit: the Slate side of UAcUiColorWheel. A disc of hue (angle) and saturation (radius),
 * the engine's colour-wheel picture tinted by the value, and beside it a strip of value (full at the top).
 * A left press on either captures the pointer, and the colour follows the pointer exactly (no hidden
 * cursor, no scaled deltas, no warp on release: SColorWheel's input is not used); the release, or a
 * capture lost, commits it. It never takes keyboard focus.
 */
class SAcUiColorWheel final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcUiColorWheel) {}
		SLATE_EVENT(FAcUiOnWheelHsvChanged, OnHsvChanged)
	SLATE_END_ARGS()

	/** The disc's side, the gap to the strip and the strip's width (layout units). */
	static constexpr float DiscSize = 160.0f;
	static constexpr float StripGap = 12.0f;
	static constexpr float StripWidth = 18.0f;

	void Construct(const FArguments& InArgs);

	/** Hue in degrees (R), saturation (G) and value (B), each saturation and value 0 to 1. */
	void SetHsv(const FLinearColor& InHsv);
	FLinearColor GetHsv() const { return Hsv; }
	void SetPaint(const FAcUiColorWheelPaint& InPaint);
	/** The pointer is held on the disc or the strip. */
	bool IsDragging() const { return Drag != EDrag::None; }

	/** The disc's and the strip's rects in a widget of LocalSize (local space). */
	static FSlateRect DiscRect(const FVector2f& LocalSize);
	static FSlateRect StripRect(const FVector2f& LocalSize);

	//~ SWidget
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
	virtual bool SupportsKeyboardFocus() const override { return false; }

private:
	enum class EDrag : uint8
	{
		None,
		Disc,
		Value,
	};

	/** Move the held part's colour to the pointer at ScreenPosition and, with bAnnounce, say so (not committed). */
	void Follow(const FGeometry& MyGeometry, const FVector2D& ScreenPosition, bool bAnnounce = true);
	/** The drag ends: the colour it left is committed. */
	void EndDrag();

	FAcUiOnWheelHsvChanged OnHsvChanged;
	const FSlateBrush* DiscBrush = nullptr;
	FLinearColor Hsv = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);
	FAcUiColorWheelPaint Paint;
	EDrag Drag = EDrag::None;
};
