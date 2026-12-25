#pragma once

#include "InputCoreTypes.h"
#include "Misc/Attribute.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SLeafWidget.h"

/** UAcUiButtonPrompt's drawing: one pad button's picture, or words on a key cap. */
class SAcUiButtonPrompt final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcUiButtonPrompt) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	/** Shows PadKey's picture, or without a pad key KeyLabel on a key cap; neither: nothing. Height in layout units. */
	void Show(const FKey& InPadKey, const FText& InKeyLabel, float InHeight);
	/** A ring about the picture that is this full, from 0 (none) to 1: how long the button has been held. */
	void SetHeld(const TAttribute<float>& InHeld) { Held = InHeld; }

	FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override;

private:
	enum class EShape : uint8
	{
		None,
		Face,
		LeftBumper,
		RightBumper,
		LeftTrigger,
		RightTrigger,
		Stick,
		StickClick,
		DPad,
		View,
		Menu,
		KeyCap,
	};
	struct FPicture
	{
		EShape Shape = EShape::None;
		/** The letters on it; the pad's own marks are the same in every language. */
		FText Letters;
		/** The D-pad's pressed arm, from the middle. */
		FVector2f Arm{FVector2f::ZeroVector};
	};
	static FPicture PictureOf(const FKey& Key);
	FVector2f SizeOf(EShape Shape) const;
	FSlateFontInfo LettersFont() const;

	FPicture Picture;
	/** What the shown key's letters are drawn in; the key caps' and plates' is the text color. */
	FLinearColor LettersColor{FLinearColor::White};
	float Height = 24.0f;
	TAttribute<float> Held{0.0f};
	/** White, tinted as each is drawn. The rim is under the plate, which leaves its edge showing. */
	FSlateBrush Rim;
	FSlateBrush Plate;
	FSlateBrush Disc;
	FSlateBrush Bar;
};
