#include "Kit/SAcUiButtonPrompt.h"

#include "AcInputActionCatalog.h"
#include "AcTextStyle.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"

using EPalette = AcTextStyle::EAcPaletteRole;

static constexpr float RimWidth = 1.5f;

void SAcUiButtonPrompt::Construct(const FArguments&)
{
	SetCanTick(false);
	SetVisibility(EVisibility::HitTestInvisible);
}

SAcUiButtonPrompt::FPicture SAcUiButtonPrompt::PictureOf(const FKey& Key)
{
	static const TMap<FKey, FPicture> Pictures = {
		{EKeys::Gamepad_FaceButton_Bottom, {EShape::Face, INVTEXT("A")}},
		{EKeys::Gamepad_FaceButton_Right, {EShape::Face, INVTEXT("B")}},
		{EKeys::Gamepad_FaceButton_Left, {EShape::Face, INVTEXT("X")}},
		{EKeys::Gamepad_FaceButton_Top, {EShape::Face, INVTEXT("Y")}},
		{EKeys::Gamepad_LeftShoulder, {EShape::LeftBumper, INVTEXT("LB")}},
		{EKeys::Gamepad_RightShoulder, {EShape::RightBumper, INVTEXT("RB")}},
		{EKeys::Gamepad_LeftTrigger, {EShape::LeftTrigger, INVTEXT("LT")}},
		{EKeys::Gamepad_RightTrigger, {EShape::RightTrigger, INVTEXT("RT")}},
		{EKeys::Gamepad_LeftTriggerAxis, {EShape::LeftTrigger, INVTEXT("LT")}},
		{EKeys::Gamepad_RightTriggerAxis, {EShape::RightTrigger, INVTEXT("RT")}},
		{EKeys::Gamepad_Left2D, {EShape::Stick, INVTEXT("L")}},
		{EKeys::Gamepad_Right2D, {EShape::Stick, INVTEXT("R")}},
		{EKeys::Gamepad_LeftThumbstick, {EShape::StickClick, INVTEXT("L")}},
		{EKeys::Gamepad_RightThumbstick, {EShape::StickClick, INVTEXT("R")}},
		{EKeys::Gamepad_DPad_Up, {EShape::DPad, FText(), FVector2f(0.0f, -1.0f)}},
		{EKeys::Gamepad_DPad_Down, {EShape::DPad, FText(), FVector2f(0.0f, 1.0f)}},
		{EKeys::Gamepad_DPad_Left, {EShape::DPad, FText(), FVector2f(-1.0f, 0.0f)}},
		{EKeys::Gamepad_DPad_Right, {EShape::DPad, FText(), FVector2f(1.0f, 0.0f)}},
		{EKeys::Gamepad_Special_Left, {EShape::View}},
		{EKeys::Gamepad_Special_Right, {EShape::Menu}},
	};
	if (const FPicture* Found = Pictures.Find(Key))
	{
		return *Found;
	}
	// A key with no picture (one direction of a stick, another pad's button) says its name.
	FAcInputChord Chord;
	Chord.Key = Key;
	return {EShape::KeyCap, FText::FromString(Chord.ToShortDisplayString())};
}

void SAcUiButtonPrompt::Show(const FKey& InPadKey, const FText& InKeyLabel, float InHeight)
{
	Height = InHeight;
	Picture = InPadKey.IsValid() ? PictureOf(InPadKey)
		: InKeyLabel.IsEmpty() ? FPicture() : FPicture{EShape::KeyCap, InKeyLabel};
	LettersColor = AcTextStyle::Color(InPadKey == EKeys::Gamepad_FaceButton_Bottom ? EPalette::Positive
		: InPadKey == EKeys::Gamepad_FaceButton_Right ? EPalette::Negative
		: InPadKey == EKeys::Gamepad_FaceButton_Left ? EPalette::Info
		: InPadKey == EKeys::Gamepad_FaceButton_Top ? EPalette::AccentStrong : EPalette::Text);

	// Clockwise from the top left. A bumper is rounded on its outer shoulder, a trigger all across its top.
	const float Small = Height * 0.14f;
	const float Large = Height * 0.42f;
	const FVector4 Corners = Picture.Shape == EShape::LeftBumper ? FVector4(Large, Small, Small, Small)
		: Picture.Shape == EShape::RightBumper ? FVector4(Small, Large, Small, Small)
		: Picture.Shape == EShape::LeftTrigger ? FVector4(Large * 1.3f, Small, Small, Small)
		: Picture.Shape == EShape::RightTrigger ? FVector4(Small, Large * 1.3f, Small, Small)
		: FVector4(Small, Small, Small, Small);
	const FVector4 Inner(FMath::Max(Corners.X - RimWidth, 1.0), FMath::Max(Corners.Y - RimWidth, 1.0),
		FMath::Max(Corners.Z - RimWidth, 1.0), FMath::Max(Corners.W - RimWidth, 1.0));
	Rim = FSlateRoundedBoxBrush(FLinearColor::White, Corners);
	Plate = FSlateRoundedBoxBrush(FLinearColor::White, Inner);
	Disc = FSlateRoundedBoxBrush(FLinearColor::White, FVector2f(Height, Height));
	Bar = FSlateRoundedBoxBrush(FLinearColor::White, Height * 0.06f);
	Invalidate(EInvalidateWidgetReason::Layout);
}

FSlateFontInfo SAcUiButtonPrompt::LettersFont() const
{
	FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud);
	// By the picture's height, which already has Text Scale in it.
	const float Share = Picture.Shape == EShape::Face ? 0.50f
		: Picture.Shape == EShape::Stick || Picture.Shape == EShape::StickClick ? 0.42f : 0.40f;
	Font.Size = Height * Share;
	return Font;
}

FVector2f SAcUiButtonPrompt::SizeOf(EShape Shape) const
{
	switch (Shape)
	{
	case EShape::None:
		return FVector2f::ZeroVector;
	case EShape::LeftBumper:
	case EShape::RightBumper:
		return FVector2f(Height * 1.5f, Height * 0.8f);
	case EShape::LeftTrigger:
	case EShape::RightTrigger:
		return FVector2f(Height * 1.15f, Height);
	case EShape::KeyCap:
	{
		const FVector2f Words(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(
			Picture.Letters, LettersFont()));
		return FVector2f(FMath::Max(Words.X + Height * 0.55f, Height), Height);
	}
	default:
		return FVector2f(Height, Height);
	}
}

FVector2D SAcUiButtonPrompt::ComputeDesiredSize(float) const
{
	// A bumper's plate is low, but its row keeps the line's height.
	return Picture.Shape == EShape::None ? FVector2D::ZeroVector : FVector2D(SizeOf(Picture.Shape).X, Height);
}

int32 SAcUiButtonPrompt::OnPaint(const FPaintArgs&, const FGeometry& AllottedGeometry, const FSlateRect&,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	if (Picture.Shape == EShape::None)
	{
		return LayerId;
	}
	const ESlateDrawEffect Effect = ShouldBeEnabled(bParentEnabled) ? ESlateDrawEffect::None
		: ESlateDrawEffect::DisabledEffect;
	const FLinearColor Tint = InWidgetStyle.GetColorAndOpacityTint();
	const FLinearColor Dark = AcTextStyle::Color(EPalette::Backdrop, 1.0f);
	const FLinearColor Light = AcTextStyle::Color(EPalette::Text);
	const FLinearColor Lit = AcTextStyle::Color(EPalette::Accent);
	const FVector2f Middle = FVector2f(AllottedGeometry.GetLocalSize()) * 0.5f;
	int32 Layer = LayerId;
	const auto Box = [&](const FSlateBrush& Brush, const FVector2f& Center, const FVector2f& Size, const FLinearColor& Color)
	{
		FSlateDrawElement::MakeBox(OutDrawElements, Layer++,
			AllottedGeometry.ToPaintGeometry(Size, FSlateLayoutTransform(Center - Size * 0.5f)), &Brush, Effect, Color * Tint);
	};
	const auto Lines = [&](TArray<FVector2f> Points, const FLinearColor& Color, float Thickness)
	{
		for (FVector2f& Point : Points)
		{
			Point = Middle + Point * Height;
		}
		FSlateDrawElement::MakeLines(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(), MoveTemp(Points), Effect,
			Color * Tint, true, Thickness);
	};
	const FVector2f Size = SizeOf(Picture.Shape);
	const FVector2f Rims(RimWidth * 2.0f, RimWidth * 2.0f);
	FLinearColor Letters = LettersColor;
	switch (Picture.Shape)
	{
	case EShape::Face:
		Box(Disc, Middle, Size, Light);
		Box(Disc, Middle, Size - Rims, Dark);
		break;
	case EShape::Stick:
	case EShape::StickClick:
	{
		// Clicked, its cap is lit; moved, marks point the ways it goes.
		const bool bClick = Picture.Shape == EShape::StickClick;
		Box(Disc, Middle, Size, Light);
		Box(Disc, Middle, Size - Rims, Dark);
		if (bClick)
		{
			Box(Disc, Middle, Size * 0.78f, Lit);
		}
		else
		{
			const float Mark = Height * 0.12f;
			for (const FVector2f& Way : {FVector2f(0.0f, -1.0f), FVector2f(1.0f, 0.0f), FVector2f(0.0f, 1.0f), FVector2f(-1.0f, 0.0f)})
			{
				Box(Bar, Middle + Way * Height * 0.37f, FVector2f(Mark, Mark), Lit);
			}
		}
		Letters = bClick ? Dark : Light;
		break;
	}
	case EShape::DPad:
	{
		const float Arm = Height * 0.40f;
		const FLinearColor Quiet = AcTextStyle::Color(EPalette::TextMuted);
		Box(Bar, Middle, FVector2f(Arm, Height), Quiet);
		Box(Bar, Middle, FVector2f(Height, Arm), Quiet);
		Box(Bar, Middle, FVector2f(Arm, Height) - Rims, Dark);
		Box(Bar, Middle, FVector2f(Height, Arm) - Rims, Dark);
		// The pressed arm is one solid block, wider than the quiet ones, so that which one it is reads at a glance. Its
		// dark edge keeps it on a light page.
		const float Across = Arm * 1.2f;
		const float Reach = Height * 0.42f;
		const FVector2f Block = Picture.Arm.X != 0.0f ? FVector2f(Reach, Across) : FVector2f(Across, Reach);
		const FVector2f At = Middle + Picture.Arm * (Height * 0.5f - Reach * 0.5f);
		Box(Bar, At, Block + FVector2f(RimWidth, RimWidth), Dark);
		Box(Bar, At, Block, Lit);
		break;
	}
	case EShape::View:
		Box(Disc, Middle, Size, Light);
		Box(Disc, Middle, Size - Rims, Dark);
		// One window behind another.
		Lines({{-0.06f, 0.05f}, {-0.22f, 0.05f}, {-0.22f, -0.18f}, {0.10f, -0.18f}, {0.10f, -0.08f}}, Light, RimWidth);
		Lines({{-0.06f, -0.08f}, {0.24f, -0.08f}, {0.24f, 0.17f}, {-0.06f, 0.17f}, {-0.06f, -0.08f}}, Light, RimWidth);
		break;
	case EShape::Menu:
		Box(Disc, Middle, Size, Light);
		Box(Disc, Middle, Size - Rims, Dark);
		for (const float Row : {-0.15f, 0.0f, 0.15f})
		{
			Box(Bar, Middle + FVector2f(0.0f, Row * Height), FVector2f(Height * 0.42f, FMath::Max(Height * 0.07f, 1.5f)), Light);
		}
		break;
	default:
		Box(Rim, Middle, Size, Light);
		Box(Plate, Middle, Size - Rims, Dark);
		break;
	}
	if (!Picture.Letters.IsEmpty())
	{
		const FSlateFontInfo Font = LettersFont();
		const FVector2f Words(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Picture.Letters, Font));
		FSlateDrawElement::MakeText(OutDrawElements, Layer++,
			AllottedGeometry.ToPaintGeometry(Words, FSlateLayoutTransform(Middle - Words * 0.5f)),
			Picture.Letters, Font, Effect, Letters * Tint);
	}
	if (const float Filled = FMath::Clamp(Held.Get(), 0.0f, 1.0f); Filled > 0.0f)
	{
		constexpr int32 Sides = 40;
		constexpr float Reach = 0.6f;
		const auto Ring = [&](float Share, const FLinearColor& Color, float Thickness)
		{
			TArray<FVector2f> Points;
			for (int32 Side = 0; Side <= FMath::CeilToInt32(Sides * Share); ++Side)
			{
				const float Angle = UE_TWO_PI * FMath::Min(static_cast<float>(Side) / Sides, Share);
				Points.Add(FVector2f(FMath::Sin(Angle), -FMath::Cos(Angle)) * Reach);
			}
			Lines(MoveTemp(Points), Color, Thickness);
			++Layer;
		};
		Ring(1.0f, Dark, Height * 0.24f);
		Ring(Filled, Lit, Height * 0.15f);
	}
	return Layer;
}
