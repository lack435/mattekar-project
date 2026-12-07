#include "Kit/SAcUiColorWheel.h"

#include "Kit/AcUiColorWheel.h"

#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

/** The selector ring's radius and the segments a circle is drawn with. */
static constexpr float GAcWheelSelectorRadius = 6.0f;
static constexpr int32 GAcWheelCircleSegments = 48;

/** A circle of Radius around Centre as a closed polyline (local space). */
static TArray<FVector2f> AcWheelCircle(const FVector2f& Centre, float Radius)
{
	TArray<FVector2f> Points;
	Points.Reserve(GAcWheelCircleSegments + 1);
	for (int32 Index = 0; Index <= GAcWheelCircleSegments; ++Index)
	{
		const float Angle = 2.0f * PI * static_cast<float>(Index) / static_cast<float>(GAcWheelCircleSegments);
		Points.Add(Centre + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
	}
	return Points;
}

static TArray<FVector2f> AcWheelRectOutline(const FSlateRect& Rect)
{
	return {FVector2f(Rect.Left, Rect.Top), FVector2f(Rect.Right, Rect.Top), FVector2f(Rect.Right, Rect.Bottom),
		FVector2f(Rect.Left, Rect.Bottom), FVector2f(Rect.Left, Rect.Top)};
}

void SAcUiColorWheel::Construct(const FArguments& InArgs)
{
	OnHsvChanged = InArgs._OnHsvChanged;
	// The engine's hue and saturation disc (runtime Slate core style; staged with Engine/Content/Slate).
	DiscBrush = FCoreStyle::Get().GetBrush(TEXT("ColorWheel.HueValueCircle"));
}

void SAcUiColorWheel::SetHsv(const FLinearColor& InHsv)
{
	Hsv = InHsv;
}

void SAcUiColorWheel::SetPaint(const FAcUiColorWheelPaint& InPaint)
{
	Paint = InPaint;
}

FSlateRect SAcUiColorWheel::DiscRect(const FVector2f& LocalSize)
{
	const float Side = FMath::Max(0.0f, FMath::Min(LocalSize.Y, LocalSize.X - StripGap - StripWidth));
	return FSlateRect(0.0f, 0.0f, Side, Side);
}

FSlateRect SAcUiColorWheel::StripRect(const FVector2f& LocalSize)
{
	const FSlateRect Disc = DiscRect(LocalSize);
	return FSlateRect(Disc.Right + StripGap, 0.0f, Disc.Right + StripGap + StripWidth, Disc.Bottom);
}

FVector2D SAcUiColorWheel::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	(void)LayoutScaleMultiplier;
	return FVector2D(DiscSize + StripGap + StripWidth, DiscSize);
}

int32 SAcUiColorWheel::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	(void)Args;
	(void)MyCullingRect;
	const bool bEnabled = ShouldBeEnabled(bParentEnabled);
	const ESlateDrawEffect Effect = bEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
	const FLinearColor Tint = InWidgetStyle.GetColorAndOpacityTint();
	const FVector2f Size = AllottedGeometry.GetLocalSize();
	const FSlateRect Disc = DiscRect(Size);
	const FSlateRect Strip = StripRect(Size);
	const float Radius = Disc.GetSize().X * 0.5f;
	const FVector2f Centre = FVector2f(Disc.GetCenter());
	const float Value = FMath::Clamp(Hsv.B, 0.0f, 1.0f);

	// The disc, darkened to the value (a grey tint in sRGB, as the colour it picks is).
	if (DiscBrush != nullptr && Radius > 0.0f)
	{
		const uint8 Grey = static_cast<uint8>(FMath::RoundToInt(Value * 255.0f));
		FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
			AllottedGeometry.ToPaintGeometry(FVector2f(Disc.GetSize()), FSlateLayoutTransform(FVector2f(Disc.GetTopLeft()))),
			DiscBrush, Effect, Tint * FLinearColor(FColor(Grey, Grey, Grey, 255)));
	}
	FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(),
		AcWheelCircle(Centre, Radius), Effect, Tint * Paint.Edge, true, 1.0f);

	// The value strip: the hue and saturation at full value down to black, each stop the colour a press
	// there picks (value is linear in sRGB, so the ramp is stepped rather than blended in linear space).
	TArray<FSlateGradientStop> Stops;
	constexpr int32 StripStops = 16;
	for (int32 Index = 0; Index <= StripStops; ++Index)
	{
		const float Fraction = static_cast<float>(Index) / static_cast<float>(StripStops);
		Stops.Emplace(FVector2D(0.0, Fraction * Strip.GetSize().Y),
			FLinearColor(UAcUiColorWheel::ColorFromHsv(FLinearColor(Hsv.R, Hsv.G, 1.0f - Fraction, 1.0f))));
	}
	FSlateDrawElement::MakeGradient(OutDrawElements, LayerId,
		AllottedGeometry.ToPaintGeometry(FVector2f(Strip.GetSize()), FSlateLayoutTransform(FVector2f(Strip.GetTopLeft()))),
		MoveTemp(Stops), Orient_Horizontal, Effect);
	FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(),
		AcWheelRectOutline(Strip), Effect, Tint * Paint.Edge, true, 1.0f);

	// The selector: a 2 px ring with a 1 px keyline inside it, exactly where the colour is.
	const FVector2D Offset = UAcUiColorWheel::DiscOffsetFromHsv(Hsv);
	const FVector2f Selector = Centre + FVector2f(Offset) * Radius;
	FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(),
		AcWheelCircle(Selector, GAcWheelSelectorRadius), Effect, Tint * Paint.SelectorRing, true, 2.0f);
	FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(),
		AcWheelCircle(Selector, GAcWheelSelectorRadius - 1.5f), Effect, Tint * Paint.SelectorKeyline, true, 1.0f);

	// The value marker: a 2 px bar across the strip, keylined above and below.
	const float MarkerY = Strip.Top + (1.0f - Value) * Strip.GetSize().Y;
	const float Left = Strip.Left - 3.0f;
	const float Right = Strip.Right + 3.0f;
	FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(),
		{FVector2f(Left, MarkerY - 2.0f), FVector2f(Right, MarkerY - 2.0f)}, Effect, Tint * Paint.SelectorKeyline, true, 1.0f);
	FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(),
		{FVector2f(Left, MarkerY), FVector2f(Right, MarkerY)}, Effect, Tint * Paint.SelectorRing, true, 2.0f);
	FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 2, AllottedGeometry.ToPaintGeometry(),
		{FVector2f(Left, MarkerY + 2.0f), FVector2f(Right, MarkerY + 2.0f)}, Effect, Tint * Paint.SelectorKeyline, true, 1.0f);
	return LayerId + 2;
}

FReply SAcUiColorWheel::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !IsEnabled())
	{
		return FReply::Unhandled();
	}
	const FVector2f Local = MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition());
	const FVector2f Size = MyGeometry.GetLocalSize();
	const FSlateRect Disc = DiscRect(Size);
	const FSlateRect Strip = StripRect(Size).ExtendBy(FMargin(4.0f, 0.0f));
	if (FVector2f::Distance(Local, FVector2f(Disc.GetCenter())) <= Disc.GetSize().X * 0.5f)
	{
		Drag = EDrag::Disc;
	}
	else if (Strip.ContainsPoint(FVector2D(Local)))
	{
		Drag = EDrag::Value;
	}
	else
	{
		return FReply::Unhandled();
	}
	Follow(MyGeometry, FVector2D(MouseEvent.GetScreenSpacePosition()));
	// The pointer is captured, never hidden or moved; the keyboard stays where it was.
	return FReply::Handled().CaptureMouse(SharedThis(this));
}

FReply SAcUiColorWheel::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// A drag holds the capture; a capture lost ends the drag (OnMouseCaptureLost).
	if (Drag == EDrag::None)
	{
		return FReply::Unhandled();
	}
	Follow(MyGeometry, FVector2D(MouseEvent.GetScreenSpacePosition()));
	return FReply::Handled();
}

FReply SAcUiColorWheel::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || Drag == EDrag::None)
	{
		return FReply::Unhandled();
	}
	// The release's own point is the colour committed (one change, committed).
	Follow(MyGeometry, FVector2D(MouseEvent.GetScreenSpacePosition()), false);
	EndDrag();
	return FReply::Handled().ReleaseMouseCapture();
}

void SAcUiColorWheel::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	SLeafWidget::OnMouseCaptureLost(CaptureLostEvent);
	EndDrag();
}

void SAcUiColorWheel::Follow(const FGeometry& MyGeometry, const FVector2D& ScreenPosition, bool bAnnounce)
{
	const FVector2f Local = MyGeometry.AbsoluteToLocal(FVector2f(ScreenPosition));
	const FVector2f Size = MyGeometry.GetLocalSize();
	FLinearColor Next = Hsv;
	if (Drag == EDrag::Disc)
	{
		const FSlateRect Disc = DiscRect(Size);
		const float Radius = FMath::Max(Disc.GetSize().X * 0.5f, 1.0f);
		const FVector2f Offset = (Local - FVector2f(Disc.GetCenter())) / Radius;
		Next = UAcUiColorWheel::HsvFromDiscOffset(FVector2D(Offset), Hsv.B);
	}
	else if (Drag == EDrag::Value)
	{
		const FSlateRect Strip = StripRect(Size);
		const float Height = FMath::Max(Strip.GetSize().Y, 1.0f);
		Next.B = 1.0f - FMath::Clamp((Local.Y - Strip.Top) / Height, 0.0f, 1.0f);
	}
	else
	{
		return;
	}
	Hsv = Next;
	if (bAnnounce)
	{
		OnHsvChanged.ExecuteIfBound(Hsv, false);
	}
}

void SAcUiColorWheel::EndDrag()
{
	if (Drag == EDrag::None)
	{
		return;
	}
	Drag = EDrag::None;
	OnHsvChanged.ExecuteIfBound(Hsv, true);
}
