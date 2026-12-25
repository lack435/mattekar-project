#pragma once

#include "AcTextStyle.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/SlateFontInfo.h"
#include "InputCoreTypes.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SCompoundWidget.h"

class SBox;

/** The gamepad's wheel of windows (#9506), in the middle of the screen: FAcGamepadWheel's places, drawn. Never hit. */
class SAcGamepadWheel final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAcGamepadWheel) {}
	SLATE_END_ARGS()

	struct FPlace
	{
		FText Label;
		FSlateBrush Glyph;
		bool bEnabled = false;
		/** Its window is open: choosing it goes back there. */
		bool bOpen = false;
	};
	void Construct(const FArguments& InArgs);
	/** The places clockwise from the top, the marked one, and the button that holds the wheel open. */
	void Show(TArray<FPlace> NewPlaces, int32 NewMarked, const FKey& HoldKey);
	/** One frame toward shown or gone; bAtOnce, all the way. False once nothing of it is left. */
	bool Fade(bool bIn, bool bAtOnce, float DeltaSeconds);

	void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override;
	int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;

private:
	/** The wheel's size in a view: at Text Scale, smaller where that has no room. */
	static float FindScale(const FVector2f& View);
	/** A palette color at how much of the wheel shows. */
	FLinearColor Tint(AcTextStyle::EAcPaletteRole Role, float Alpha = 1.0f) const;
	void PaintPlace(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, int32 Index, float Scale) const;
	void PaintMiddle(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, float Scale) const;

	TArray<FPlace> Places;
	int32 Marked = INDEX_NONE;
	FKey ShownKey;
	float ShownTextScale = 0.0f;
	/** From gone to all there. */
	float Shown = 0.0f;
	TSharedPtr<SBox> Hints;
	FSlateRoundedBoxBrush Plate{FLinearColor::White, 8.0f};
};
