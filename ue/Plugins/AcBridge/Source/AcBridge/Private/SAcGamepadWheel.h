#pragma once

#include "AcTextStyle.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/SlateFontInfo.h"
#include "InputCoreTypes.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SCompoundWidget.h"

class SBox;

/**
 * A gamepad's wheel (#9506) in the middle of the screen, of windows, of spell tabs or over a player: FAcGamepadWheel's places, drawn.
 * Never hit.
 */
class SAcGamepadWheel final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAcGamepadWheel) : _OverPlay(false), _Chat(true) {}
		/** In its middle while nothing is marked, and what letting its button go does. */
		SLATE_ARGUMENT(FText, Title)
		SLATE_ARGUMENT(FText, LetGo)
		/** The game goes on under it: smaller, nothing dimmed, and the right stick alone points (FAcGamepadWheel). */
		SLATE_ARGUMENT(bool, OverPlay)
		/** Its line offers chat. */
		SLATE_ARGUMENT(bool, Chat)
	SLATE_END_ARGS()

	/** What fits in one place. */
	static constexpr int32 MaxPictures = 4;
	struct FPlace
	{
		FText Label;
		FSlateBrush Glyph;
		/** Instead of a glyph: small ones, two by two under the label. */
		TArray<FSlateBrush> Pictures;
		/** In the middle while it is marked: its name, else the label; and what is to be said of it, else whether it is open. */
		FText Name;
		FText State;
		bool bEnabled = false;
		/** Can be chosen, with little to be had there. */
		bool bFaint = false;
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
	float FindScale(const FVector2f& View) const;
	/** A palette color at how much of the wheel shows. */
	FLinearColor Tint(AcTextStyle::EAcPaletteRole Role, float Alpha = 1.0f) const;
	void PaintPlace(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, int32 Index, float Scale) const;
	void PaintMiddle(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, float Scale) const;

	FText Title;
	FText LetGo;
	bool bOverPlay = false;
	bool bChat = true;
	TArray<FPlace> Places;
	int32 Marked = INDEX_NONE;
	FKey ShownKey;
	float ShownTextScale = 0.0f;
	/** From gone to all there. */
	float Shown = 0.0f;
	TSharedPtr<SBox> Hints;
	FSlateRoundedBoxBrush Plate{FLinearColor::White, 8.0f};
};
