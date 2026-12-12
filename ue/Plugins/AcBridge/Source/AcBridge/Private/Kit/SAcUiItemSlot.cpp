#include "Kit/SAcUiItemSlot.h"

#include "AcUiClassicArt.h"

#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitMetrics.h"

#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Layout/FlowDirection.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

// Named, not anonymous: a unity build puts this file beside others with helpers of these names.
namespace AcUiItemSlotPaintDetail
{
	/** A solid rectangle at Position (local) of Size, in Color; nothing when clear or empty. */
	void Fill(FSlateWindowElementList& Out, int32 Layer, const FGeometry& Geometry, const FVector2f& Position,
		const FVector2f& Size, const FLinearColor& Color)
	{
		if (Color.A <= 0.0f || Size.X <= 0.0f || Size.Y <= 0.0f)
		{
			return;
		}
		FSlateDrawElement::MakeBox(Out, Layer, Geometry.ToPaintGeometry(Size, FSlateLayoutTransform(Position)),
			FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")), ESlateDrawEffect::None, Color);
	}

	/** A ring Width wide just inside the rectangle at Position of Size. */
	void Ring(FSlateWindowElementList& Out, int32 Layer, const FGeometry& Geometry, const FVector2f& Position,
		const FVector2f& Size, float Width, const FLinearColor& Color)
	{
		if (Color.A <= 0.0f || Width <= 0.0f)
		{
			return;
		}
		const float Side = FMath::Max(0.0f, Size.Y - 2.0f * Width);
		Fill(Out, Layer, Geometry, Position, FVector2f(Size.X, Width), Color);
		Fill(Out, Layer, Geometry, Position + FVector2f(0.0f, Size.Y - Width), FVector2f(Size.X, Width), Color);
		Fill(Out, Layer, Geometry, Position + FVector2f(0.0f, Width), FVector2f(Width, Side), Color);
		Fill(Out, Layer, Geometry, Position + FVector2f(Size.X - Width, Width), FVector2f(Width, Side), Color);
	}

	/**
	 * Position and Size (local) moved out to whole physical pixels: the batcher rounds each corner to a
	 * pixel on its own, so a 1-unit edge at a fractional layout scale comes out 1 px or 2 px by where it
	 * lands. Snapping the rectangle first makes every edge built on it the same whole number of pixels.
	 * OutPixel is one pixel in local units. False (nothing changed) when the paint is rotated or sheared.
	 */
	bool SnapToPixels(const FGeometry& Geometry, FVector2f& InOutPosition, FVector2f& InOutSize, FVector2f& OutPixel)
	{
		const FSlateRenderTransform& Render = Geometry.GetAccumulatedRenderTransform();
		float ScaleX = 0.0f;
		float ShearA = 0.0f;
		float ShearB = 0.0f;
		float ScaleY = 0.0f;
		Render.GetMatrix().GetMatrix(ScaleX, ShearA, ShearB, ScaleY);
		if (!FMath::IsNearlyZero(ShearA) || !FMath::IsNearlyZero(ShearB) || ScaleX <= UE_KINDA_SMALL_NUMBER ||
			ScaleY <= UE_KINDA_SMALL_NUMBER)
		{
			return false;
		}
		const auto ToPixel = [](const FVector2f& Point)
		{
			return FVector2f(FMath::RoundToFloat(Point.X), FMath::RoundToFloat(Point.Y));
		};
		const FSlateRenderTransform Inverse = Render.Inverse();
		const FVector2f TopLeft = Inverse.TransformPoint(ToPixel(Render.TransformPoint(InOutPosition)));
		const FVector2f BottomRight = Inverse.TransformPoint(ToPixel(Render.TransformPoint(InOutPosition + InOutSize)));
		InOutPosition = TopLeft;
		InOutSize = BottomRight - TopLeft;
		OutPixel = FVector2f(1.0f / ScaleX, 1.0f / ScaleY);
		return true;
	}

	/**
	 * Ring, on whole pixels: the rectangle snapped (SnapToPixels) and each side Width rounded to whole
	 * pixels (at least one), so an edge reads the same everywhere at any UI Scale. OutInner is what the
	 * ring encloses, for a keyline to sit against it with no gap.
	 */
	void SnappedRing(FSlateWindowElementList& Out, int32 Layer, const FGeometry& Geometry, const FVector2f& Position,
		const FVector2f& Size, float Width, const FLinearColor& Color, FVector2f* OutInnerPosition = nullptr,
		FVector2f* OutInnerSize = nullptr)
	{
		FVector2f At = Position;
		FVector2f Extent = Size;
		FVector2f Pixel(1.0f, 1.0f);
		const bool bSnapped = SnapToPixels(Geometry, At, Extent, Pixel);
		const FVector2f Side = bSnapped
			? FVector2f(FMath::Max(1.0f, FMath::RoundToFloat(Width / Pixel.X)) * Pixel.X,
				FMath::Max(1.0f, FMath::RoundToFloat(Width / Pixel.Y)) * Pixel.Y)
			: FVector2f(Width, Width);
		if (OutInnerPosition && OutInnerSize)
		{
			*OutInnerPosition = At + Side;
			*OutInnerSize = FVector2f(FMath::Max(0.0f, Extent.X - 2.0f * Side.X), FMath::Max(0.0f, Extent.Y - 2.0f * Side.Y));
		}
		if (Color.A <= 0.0f || Width <= 0.0f)
		{
			return;
		}
		const float Tall = FMath::Max(0.0f, Extent.Y - 2.0f * Side.Y);
		Fill(Out, Layer, Geometry, At, FVector2f(Extent.X, Side.Y), Color);
		Fill(Out, Layer, Geometry, At + FVector2f(0.0f, Extent.Y - Side.Y), FVector2f(Extent.X, Side.Y), Color);
		Fill(Out, Layer, Geometry, At + FVector2f(0.0f, Side.Y), FVector2f(Side.X, Tall), Color);
		Fill(Out, Layer, Geometry, At + FVector2f(Extent.X - Side.X, Side.Y), FVector2f(Side.X, Tall), Color);
	}

	/** A polyline through local Points, Thickness wide. */
	void Lines(FSlateWindowElementList& Out, int32 Layer, const FGeometry& Geometry, TArray<FVector2f> Points,
		const FLinearColor& Color, float Thickness)
	{
		if (Color.A > 0.0f && Points.Num() > 1)
		{
			FSlateDrawElement::MakeLines(Out, Layer, Geometry.ToPaintGeometry(), MoveTemp(Points), ESlateDrawEffect::None,
				Color, true, Thickness);
		}
	}

	/** A five-pointed star of outer Radius round Centre, filled by drawing its outline smaller and smaller. */
	void Star(FSlateWindowElementList& Out, int32 Layer, const FGeometry& Geometry, const FVector2f& Centre, float Radius,
		const FLinearColor& Color)
	{
		for (const float Scale : {1.0f, 0.72f, 0.45f, 0.2f})
		{
			TArray<FVector2f> Points;
			for (int32 Point = 0; Point <= 10; ++Point)
			{
				const float Angle = FMath::DegreesToRadians(-90.0f + 36.0f * static_cast<float>(Point % 10));
				const float Reach = Radius * Scale * (Point % 2 == 0 ? 1.0f : 0.42f);
				Points.Add(Centre + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Reach);
			}
			Lines(Out, Layer, Geometry, MoveTemp(Points), Color, 1.2f);
		}
	}

	/** A padlock filling a disc of Size round Centre: a solid body under a shackle's arch. */
	void Padlock(FSlateWindowElementList& Out, int32 Layer, const FGeometry& Geometry, const FVector2f& Centre, float Size,
		const FLinearColor& Color)
	{
		const FVector2f Body(Size * 0.56f, Size * 0.36f);
		const FVector2f BodyAt(Centre.X - Body.X * 0.5f, Centre.Y - Size * 0.02f);
		Fill(Out, Layer, Geometry, BodyAt, Body, Color);
		const float Arch = Size * 0.17f;
		TArray<FVector2f> Shackle;
		for (int32 Step = 0; Step <= 8; ++Step)
		{
			const float Angle = FMath::DegreesToRadians(180.0f + 22.5f * static_cast<float>(Step));
			Shackle.Add(FVector2f(Centre.X, BodyAt.Y) + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle) * 1.3f) * Arch);
		}
		Lines(Out, Layer, Geometry, MoveTemp(Shackle), Color, 1.2f);
	}

	/**
	 * The kit's staged mark: a right-angled wedge of side Side in the corner at (CornerX, At.Y), filled in
	 * Fill row by row (each Step tall) and edged in Edge along its long side; it points into the tile from
	 * the leading corner (CornerX the art's left edge, or its right edge right to left).
	 */
	void StagedWedge(FSlateWindowElementList& Out, int32 Layer, const FGeometry& Geometry, const FVector2f& At, float Side,
		float Step, float CornerX, const FLinearColor& FillColor, const FLinearColor& Edge)
	{
		if (Side <= 0.0f)
		{
			return;
		}
		const float Row = FMath::Max(Step, 0.5f);
		const bool bFromRight = CornerX > At.X;
		for (float Y = 0.0f; Y < Side; Y += Row)
		{
			const float Width = Side - Y;
			Fill(Out, Layer, Geometry, FVector2f(bFromRight ? CornerX - Width : CornerX, At.Y + Y),
				FVector2f(Width, FMath::Min(Row, Side - Y)), FillColor);
		}
		const float Sign = bFromRight ? -1.0f : 1.0f;
		Lines(Out, Layer + 1, Geometry, {FVector2f(CornerX + Sign * Side, At.Y), FVector2f(CornerX, At.Y + Side)}, Edge, 1.0f);
	}

	static FVector2f MeasureText(const FText& Text, const FSlateFontInfo& Font, float LayoutScale = 1.0f)
	{
		if (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().GetRenderer())
		{
			return FVector2f::ZeroVector;
		}
		return FVector2f(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text, Font, LayoutScale)) / LayoutScale;
	}
}

void SAcUiItemSlot::Construct(const SButton::FArguments& InArgs, FPointerEventHandler InDoubleClicked,
	FPointerEventHandler InRightPressed)
{
	DoubleClicked = MoveTemp(InDoubleClicked);
	RightPressed = MoveTemp(InRightPressed);
	SButton::Construct(InArgs);
}

void SAcUiItemSlot::SetPaint(const FAcUiItemSlotSlatePaint& InPaint, SWidget* RepaintTarget)
{
	Paint = InPaint;
	RepaintThrough = RepaintTarget ? TWeakPtr<SWidget>(RepaintTarget->AsShared()) : TWeakPtr<SWidget>();
	InvalidateTile();
	// The throbber turns only while it shows: one timer, stopped as soon as the art lands or fails.
	const bool bTurning = !Paint.bEmpty && Paint.bLoadingBase;
	if (bTurning && !ThrobberTimer.IsValid())
	{
		ThrobberTimer = RegisterActiveTimer(AcUiKitMetrics::ItemSlotThrobberStepSeconds,
			FWidgetActiveTimerDelegate::CreateSP(this, &SAcUiItemSlot::StepThrobber));
	}
	else if (!bTurning)
	{
		if (const TSharedPtr<FActiveTimerHandle> Timer = ThrobberTimer.Pin())
		{
			UnRegisterActiveTimer(Timer.ToSharedRef());
		}
		ThrobberTimer.Reset();
	}
}

void SAcUiItemSlot::InvalidateTile()
{
	// #4010: through the ancestor panel when there is one, so a culled slot never repaints from a stale clip.
	const TSharedPtr<SWidget> Target = RepaintThrough.Pin();
	(Target.IsValid() ? *Target : static_cast<SWidget&>(*this)).Invalidate(EInvalidateWidgetReason::Paint);
}

EActiveTimerReturnType SAcUiItemSlot::StepThrobber(double CurrentTime, float DeltaTime)
{
	(void)CurrentTime;
	(void)DeltaTime;
	if (Paint.bEmpty || !Paint.bLoadingBase)
	{
		ThrobberTimer.Reset();
		return EActiveTimerReturnType::Stop;
	}
	InvalidateTile();
	return EActiveTimerReturnType::Continue;
}

FReply SAcUiItemSlot::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// An empty slot is a place to drop on, not a control: no press, no sound, no drag.
	if (Paint.bEmpty)
	{
		return FReply::Unhandled();
	}
	if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton && RightPressed.IsBound())
	{
		const FReply Reply = RightPressed.Execute(MyGeometry, MouseEvent);
		if (Reply.IsEventHandled())
		{
			return Reply;
		}
	}
	return SButton::OnMouseButtonDown(MyGeometry, MouseEvent);
}

FReply SAcUiItemSlot::OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (Paint.bEmpty)
	{
		return FReply::Unhandled();
	}
	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && DoubleClicked.IsBound())
	{
		const FReply Reply = DoubleClicked.Execute(MyGeometry, MouseEvent);
		if (Reply.IsEventHandled())
		{
			return Reply;
		}
	}
	return SButton::OnMouseButtonDoubleClick(MyGeometry, MouseEvent);
}

int32 SAcUiItemSlot::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	using namespace AcUiItemSlotPaintDetail;
	using namespace AcUiKitMetrics;
	const AcUiKitStyle::FItemSlotPaint& Colors = Paint.Colors;
	const FLinearColor Tint = InWidgetStyle.GetColorAndOpacityTint();
	const FVector2f Size = AllottedGeometry.GetLocalSize();
	const float Tile = FMath::Min3(Paint.TileSize, Size.X, Size.Y);
	// Leading and trailing follow the reading direction: a row's tile, the check mark, the count.
	const bool bRightToLeft = GSlateFlowDirection == EFlowDirection::RightToLeft;
	const FVector2f TileAt(Paint.bRow && bRightToLeft ? Size.X - Tile : 0.0f, 0.0f);
	const FVector2f TileSize(Tile, Tile);
	const float Leading = bRightToLeft ? TileAt.X + Tile : TileAt.X;
	const float TrailingSign = bRightToLeft ? -1.0f : 1.0f;
	const float Trailing = bRightToLeft ? TileAt.X : TileAt.X + Tile;
	int32 Layer = LayerId;

	// The tile: an empty slot's well or its empty art, or the art (faded while its request runs).
	if (Paint.bEmpty && Paint.EmptyArt.DrawAs != ESlateBrushDrawType::NoDrawType && Colors.LockGlyph.A <= 0.0f)
	{
		// The place's own empty art (retail's slot-type underlay) where the item's art would be, on
		// whole pixels so its bevel reads the same in every cell; the inset margin stays clear.
		const float ArtSide = FMath::Max(0.0f, Tile - 2.0f * Paint.ArtInset);
		FVector2f ArtAt = TileAt + FVector2f(Paint.ArtInset, Paint.ArtInset);
		FVector2f ArtSize(ArtSide, ArtSide);
		FVector2f Pixel;
		SnapToPixels(AllottedGeometry, ArtAt, ArtSize, Pixel);
		FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(ArtSize, FSlateLayoutTransform(ArtAt)),
			&Paint.EmptyArt, ESlateDrawEffect::None, Tint);
	}
	else if (const FSlateBrush* ClassicWell = Paint.bEmpty && Colors.LockGlyph.A <= 0.0f
		? AcUiClassicArt::FindEmptyItemSlot() : nullptr)
	{
		// #7636: the Classic theme's well is retail's empty slot (a dark stone bevel) over the whole tile.
		FVector2f WellAt = TileAt;
		FVector2f WellSize = TileSize;
		FVector2f Pixel;
		SnapToPixels(AllottedGeometry, WellAt, WellSize, Pixel);
		FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(WellSize,
			FSlateLayoutTransform(WellAt)), ClassicWell, ESlateDrawEffect::None, Tint);
	}
	else if (Paint.bEmpty)
	{
		// The well and its edge on whole pixels: tiles abut, and an edge that rounds 1 px here and 2 px
		// there reads as a ragged grid at a fractional UI Scale.
		FVector2f WellAt = TileAt;
		FVector2f WellSize = TileSize;
		FVector2f Pixel;
		SnapToPixels(AllottedGeometry, WellAt, WellSize, Pixel);
		Fill(OutDrawElements, Layer, AllottedGeometry, WellAt, WellSize, Colors.Well * Tint);
		SnappedRing(OutDrawElements, Layer, AllottedGeometry, TileAt, TileSize, ItemSlotEmptyEdgeWidth, Colors.WellEdge * Tint);
		if (Colors.LockGlyph.A > 0.0f)
		{
			// A place not open to items: a padlock on its dimmed well.
			Padlock(OutDrawElements, Layer, AllottedGeometry, TileAt + TileSize * 0.5f, Tile * ItemSlotLockGlyphShare,
				Colors.LockGlyph * Tint);
		}
	}
	else
	{
		const FVector2f ArtAt = TileAt + FVector2f(Paint.ArtInset, Paint.ArtInset);
		const FVector2f ArtSize(FMath::Max(0.0f, Tile - 2.0f * Paint.ArtInset), FMath::Max(0.0f, Tile - 2.0f * Paint.ArtInset));
		const FLinearColor ArtTint = FLinearColor(1.0f, 1.0f, 1.0f, Colors.ArtAlpha) * Tint;
		// The effect layer may draw larger than the art, centred on it (a rim with room past the art's edge).
		const float EffectMargin = 0.5f * ArtSize.X * (FMath::Max(1.0f, Paint.EffectScale) - 1.0f);
		const FVector2f EffectAt = ArtAt - FVector2f(EffectMargin, EffectMargin);
		const FVector2f EffectSize = ArtSize + FVector2f(2.0f * EffectMargin, 2.0f * EffectMargin);
		const auto DrawArt = [&](const FSlateBrush (&Brushes)[5], const FLinearColor& BackdropColor)
		{
			if (Brushes[0].DrawAs == ESlateBrushDrawType::NoDrawType && BackdropColor.A > 0.0f)
			{
				// No backdrop texture: the art's flat fill (a spell's level colour) in its place.
				Fill(OutDrawElements, Layer++, AllottedGeometry, ArtAt, ArtSize, BackdropColor * ArtTint);
			}
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(Brushes); ++Index)
			{
				const FSlateBrush& LayerBrush = Brushes[Index];
				if (LayerBrush.DrawAs != ESlateBrushDrawType::NoDrawType)
				{
					// Each art layer on its own draw layer: Slate batches one layer's elements by texture,
					// which can put the backdrop over the base.
					const bool bEffect = Index == 1;
					FSlateDrawElement::MakeBox(OutDrawElements, Layer++,
						AllottedGeometry.ToPaintGeometry(bEffect ? EffectSize : ArtSize,
							FSlateLayoutTransform(bEffect ? EffectAt : ArtAt)), &LayerBrush,
						ESlateDrawEffect::None, ArtTint);
				}
			}
		};
		const float Spent = ArtSize.Y * FMath::Clamp(Paint.CooldownRatio, 0.0f, 1.0f);
		if (Paint.bCooldownGreyed && Spent > 0.0f)
		{
			// A greyed cooldown: the spent band from the greyed art, the rest from the art in colour, each
			// clipped to its own band (a full share draws only the greys, as a desaturated slot does).
			const float Edge = Paint.bCooldownFromTop ? Spent : ArtSize.Y - Spent;
			// Each band reaches out over the effect's margin on its outer sides, so a rim past the art keeps its edge.
			const float Margin = EffectMargin;
			const FVector2f GreyAt = ArtAt + FVector2f(-Margin, Paint.bCooldownFromTop ? -Margin : Edge);
			const FVector2f ColourAt = ArtAt + FVector2f(-Margin, Paint.bCooldownFromTop ? Edge : -Margin);
			const FVector2f GreySize(ArtSize.X + 2.0f * Margin, Spent + Margin);
			const FVector2f ColourSize(ArtSize.X + 2.0f * Margin, ArtSize.Y - Spent + Margin);
			if (ArtSize.Y - Spent > 0.0f)
			{
				OutDrawElements.PushClip(FSlateClippingZone(AllottedGeometry.ToPaintGeometry(ColourSize,
					FSlateLayoutTransform(ColourAt))));
				DrawArt(Paint.Layers, Paint.BackdropColor);
				OutDrawElements.PopClip();
			}
			OutDrawElements.PushClip(FSlateClippingZone(AllottedGeometry.ToPaintGeometry(GreySize,
				FSlateLayoutTransform(GreyAt))));
			DrawArt(Paint.GreyLayers, Paint.GreyBackdropColor);
			OutDrawElements.PopClip();
		}
		else
		{
			DrawArt(Paint.Layers, Paint.BackdropColor);
		}
		if (Paint.bLoadingBase)
		{
			// Art on its way, not missing: a ring of dots round the art's centre, the lit one stepping on with a
			// fading tail, each dot on a keyline disc so it reads on any backdrop.
			const int32 Dots = ItemSlotThrobberDots;
			const float Side = FMath::Min(ArtSize.X, ArtSize.Y);
			const float Radius = Side * ItemSlotThrobberRingShare * 0.5f;
			const float Dot = FMath::Max(2.0f, Side * ItemSlotThrobberDotShare);
			const FVector2f Centre = ArtAt + ArtSize * 0.5f;
			const int32 Lit = static_cast<int32>(FMath::FloorToDouble(Args.GetCurrentTime() / ItemSlotThrobberStepSeconds)) % Dots;
			for (int32 Index = 0; Index < Dots; ++Index)
			{
				const int32 Behind = (Lit - Index + Dots) % Dots;
				const float Alpha = FMath::Max(0.2f, 1.0f - 0.2f * static_cast<float>(Behind));
				const float Angle = 2.0f * UE_PI * static_cast<float>(Index) / static_cast<float>(Dots) - 0.5f * UE_PI;
				const FVector2f At = Centre + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius;
				const float Disc = Dot + 2.0f;
				FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(FVector2f(Disc, Disc),
					FSlateLayoutTransform(At - FVector2f(Disc, Disc) * 0.5f)), &Paint.MarkDisc, ESlateDrawEffect::None,
					Colors.Keyline.CopyWithNewOpacity(Colors.Keyline.A * Alpha) * Tint);
				FSlateDrawElement::MakeBox(OutDrawElements, Layer + 1, AllottedGeometry.ToPaintGeometry(FVector2f(Dot, Dot),
					FSlateLayoutTransform(At - FVector2f(Dot, Dot) * 0.5f)), &Paint.MarkDisc, ESlateDrawEffect::None,
					Colors.Throbber.CopyWithNewOpacity(Colors.Throbber.A * Alpha) * Tint);
			}
			Layer += 2;
		}
		else if (Paint.bMissingBase)
		{
			// A diagnostic, not player copy: art that should be here is not.
			static const FText Missing = FText::FromString(TEXT("!"));
			const FVector2f Measure = MeasureText(Missing, Paint.MissingFont);
			FSlateDrawElement::MakeText(OutDrawElements, Layer,
				AllottedGeometry.ToPaintGeometry(Measure, FSlateLayoutTransform(TileAt + (TileSize - Measure) * 0.5f)),
				Missing, Paint.MissingFont, ESlateDrawEffect::None, FLinearColor(1.0f, 0.0f, 0.8f) * Tint);
		}
		if (Paint.CooldownRatio > 0.0f)
		{
			// A cooldown: the scrim over its share of the art from the bottom (or the top), unless that share is
			// greyed instead, then the seconds left.
			if (!Paint.bCooldownGreyed)
			{
				// It reaches over the effect's margin on the spent side, so a rim past the art dims with it.
				const float Margin = Spent > 0.0f ? EffectMargin : 0.0f;
				Fill(OutDrawElements, ++Layer, AllottedGeometry,
					ArtAt + FVector2f(-Margin, Paint.bCooldownFromTop ? -Margin : ArtSize.Y - Spent),
					FVector2f(ArtSize.X + 2.0f * Margin, Spent + Margin), Colors.CooldownScrim * Tint);
			}
			if (!Paint.CooldownText.IsEmpty())
			{
				const FVector2f Measure = MeasureText(Paint.CooldownText, Paint.CooldownFont);
				FSlateDrawElement::MakeText(OutDrawElements, ++Layer,
					AllottedGeometry.ToPaintGeometry(Measure, FSlateLayoutTransform(ArtAt + (ArtSize - Measure) * 0.5f)),
					Paint.CooldownText, Paint.CooldownFont, ESlateDrawEffect::None, Colors.CooldownText * Tint);
			}
		}
		if (Paint.bStagedMark)
		{
			// On a vendor's sell list (retail's sell state): its art over the item's, on whole pixels and at full
			// strength (a dimmed or pending item's mark still reads), else the kit's wedge in the leading top corner.
			FVector2f MarkAt = ArtAt;
			FVector2f MarkSize = ArtSize;
			FVector2f Pixel(1.0f, 1.0f);
			SnapToPixels(AllottedGeometry, MarkAt, MarkSize, Pixel);
			if (Paint.StagedMarkArt.DrawAs != ESlateBrushDrawType::NoDrawType)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, ++Layer, AllottedGeometry.ToPaintGeometry(MarkSize,
					FSlateLayoutTransform(MarkAt)), &Paint.StagedMarkArt, ESlateDrawEffect::None, Tint);
			}
			else
			{
				StagedWedge(OutDrawElements, ++Layer, AllottedGeometry, MarkAt, MarkSize.X * ItemSlotStagedWedgeShare, Pixel.Y,
					bRightToLeft ? MarkAt.X + MarkSize.X : MarkAt.X, Colors.StagedMark * Tint, Colors.Keyline * Tint);
				++Layer;
			}
		}
	}
	// The button's own content: a row's label.
	Layer = SButton::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, Layer + 1, InWidgetStyle, bParentEnabled) + 1;

	// The state: one wash over the whole slot, then one ring inside its edge with its keyline.
	Fill(OutDrawElements, Layer, AllottedGeometry, FVector2f::ZeroVector, Size, Colors.Wash * Tint);
	if (Colors.RingWidth > 0.0f)
	{
		// On whole pixels too, the keyline against the ring's inner edge.
		FVector2f InnerAt = FVector2f::ZeroVector;
		FVector2f InnerSize = Size;
		SnappedRing(OutDrawElements, Layer, AllottedGeometry, FVector2f::ZeroVector, Size, Colors.RingWidth, Colors.Ring * Tint,
			&InnerAt, &InnerSize);
		SnappedRing(OutDrawElements, Layer, AllottedGeometry, InnerAt, InnerSize, ItemSlotKeylineWidth, Colors.RingKeyline * Tint);
	}
	if (Colors.InsertBar.A > 0.0f)
	{
		// On a grid, down the leading or trailing edge; on a row, along its top or bottom.
		const float Bar = ItemSlotInsertBarWidth;
		const bool bFarSide = Colors.bInsertAfter != (!Paint.bRow && bRightToLeft);
		const FVector2f BarAt = Paint.bRow ? FVector2f(0.0f, Colors.bInsertAfter ? Size.Y - Bar : 0.0f)
			: FVector2f(bFarSide ? Size.X - Bar : 0.0f, 0.0f);
		Fill(OutDrawElements, Layer, AllottedGeometry, BarAt, Paint.bRow ? FVector2f(Size.X, Bar) : FVector2f(Bar, Size.Y),
			Colors.InsertBar * Tint);
	}
	++Layer;
	if (Paint.DropArt.DrawAs != ESlateBrushDrawType::NoDrawType)
	{
		// A drag's verdict art (retail's accept ring, drop-in arrow or reject slash) over the item's art,
		// on whole pixels like the rings; in High Contrast the verdict's ring shows under it.
		const float ArtSide = FMath::Max(0.0f, Tile - 2.0f * Paint.ArtInset);
		FVector2f ArtAt = TileAt + FVector2f(Paint.ArtInset, Paint.ArtInset);
		FVector2f ArtSize(ArtSide, ArtSide);
		FVector2f Pixel;
		SnapToPixels(AllottedGeometry, ArtAt, ArtSize, Pixel);
		FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(ArtSize, FSlateLayoutTransform(ArtAt)),
			&Paint.DropArt, ESlateDrawEffect::None, Tint);
		++Layer;
	}
	if (Colors.bIntoArrow)
	{
		// An arrow down into the container, at the top of its tile: gold over a keyline.
		const FVector2f Tip(TileAt.X + Tile * 0.5f, ItemSlotCornerInset + 5.0f);
		const TArray<FVector2f> Chevron = {Tip + FVector2f(-4.0f, -3.0f), Tip, Tip + FVector2f(4.0f, -3.0f)};
		Lines(OutDrawElements, Layer, AllottedGeometry, Chevron, Colors.Keyline * Tint, 4.0f);
		Lines(OutDrawElements, Layer + 1, AllottedGeometry, Chevron, Colors.Ring * Tint, 2.0f);
	}
	if (Colors.CheckFill.A > 0.0f)
	{
		// The selection-mode mark in the leading corner: hollow, or filled with a tick.
		const float Mark = Paint.CheckSize;
		const FVector2f MarkAt(Leading + TrailingSign * ItemSlotCornerInset - (bRightToLeft ? Mark : 0.0f),
			ItemSlotCornerInset);
		Fill(OutDrawElements, Layer, AllottedGeometry, MarkAt, FVector2f(Mark, Mark), Colors.CheckFill * Tint);
		Ring(OutDrawElements, Layer + 1, AllottedGeometry, MarkAt, FVector2f(Mark, Mark), ItemSlotKeylineWidth,
			Colors.CheckRim * Tint);
		Lines(OutDrawElements, Layer + 1, AllottedGeometry, {MarkAt + FVector2f(0.22f, 0.52f) * Mark,
			MarkAt + FVector2f(0.42f, 0.72f) * Mark, MarkAt + FVector2f(0.78f, 0.28f) * Mark}, Colors.CheckTick * Tint, 1.6f);
	}
	if (!Paint.bEmpty && (Paint.bFavorite || Paint.bProtected))
	{
		// The favourite star and the protected padlock on dark discs in the trailing top corner.
		const float Disc = Paint.MarkSize;
		float Along = Trailing - TrailingSign * (ItemSlotCornerInset + Disc * 0.5f);
		for (const bool bPadlock : {true, false})
		{
			if (bPadlock ? !Paint.bProtected : !Paint.bFavorite)
			{
				continue;
			}
			const FVector2f Centre(Along, ItemSlotCornerInset + Disc * 0.5f);
			FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(FVector2f(Disc, Disc),
				FSlateLayoutTransform(Centre - FVector2f(Disc * 0.5f, Disc * 0.5f))), &Paint.MarkDisc,
				ESlateDrawEffect::None, Colors.Keyline * Tint);
			if (bPadlock)
			{
				Padlock(OutDrawElements, Layer + 1, AllottedGeometry, Centre, Disc, Colors.Padlock * Tint);
			}
			else
			{
				Star(OutDrawElements, Layer + 1, AllottedGeometry, Centre, Disc * 0.42f, Colors.Star * Tint);
			}
			Along -= TrailingSign * (Disc + 1.0f);
		}
	}
	if (!Paint.bEmpty && Paint.Fullness >= 0.0f)
	{
		// The fullness meter where retail's is (ItemSlotFullnessRect: in proportion to the art, whatever
		// the tile's size), in a keyline, filled from the bottom; every edge on whole pixels.
		const float ArtSide = FMath::Max(0.0f, Tile - 2.0f * Paint.ArtInset);
		const FItemSlotFullnessRect Bar = ItemSlotFullnessRect(ArtSide, bRightToLeft);
		const FVector2f BarAt = TileAt + FVector2f(Paint.ArtInset + Bar.X, Paint.ArtInset + Bar.Y);
		const FVector2f BarSize(Bar.Width, Bar.Height);
		FVector2f InnerAt = BarAt;
		FVector2f InnerSize = BarSize;
		SnappedRing(OutDrawElements, Layer, AllottedGeometry, BarAt, BarSize, 1.0f, Colors.Keyline * Tint, &InnerAt, &InnerSize);
		Fill(OutDrawElements, Layer + 1, AllottedGeometry, InnerAt, InnerSize, Paint.FullnessTrack * Tint);
		FVector2f PixelAt = InnerAt;
		FVector2f PixelSize = InnerSize;
		FVector2f Pixel(1.0f, 1.0f);
		SnapToPixels(AllottedGeometry, PixelAt, PixelSize, Pixel);
		const float Filled = FMath::Min(InnerSize.Y,
			FMath::RoundToFloat(InnerSize.Y * FMath::Clamp(Paint.Fullness, 0.0f, 1.0f) / Pixel.Y) * Pixel.Y);
		Fill(OutDrawElements, Layer + 2, AllottedGeometry, InnerAt + FVector2f(0.0f, InnerSize.Y - Filled),
			FVector2f(InnerSize.X, Filled), Paint.FullnessFill * Tint);
	}
	if (!Paint.bEmpty && !Paint.CountText.IsEmpty())
	{
		// The count in the trailing bottom corner, outlined in the keyline so it reads on any art.
		// Rasterized font metrics change with layout scale. Fit against the actual tile, not just
		// the size requested by the UObject, using the same metrics for selection and placement.
		const float LayoutScale = AllottedGeometry.GetAccumulatedLayoutTransform().GetScale();
		FSlateFontInfo CountFont = Paint.CountFont;
		const float Outline = FMath::RoundToFloat(CountFont.OutlineSettings.OutlineSize * LayoutScale) / LayoutScale;
		const float Room = FMath::Max(0.0f, Tile - 2.0f * (ItemSlotCornerInset + Outline));
		FText CountText = Paint.CountText;
		const auto Fits = [&CountFont, LayoutScale, Room](const FText& Text)
		{
			return MeasureText(Text, CountFont, LayoutScale).X <= Room;
		};
		if (!Fits(CountText))
		{
			CountText = UAcUiItemSlot::ShortCountText(Paint.Count, Fits);
		}
		// A small exact count ("999") or the shortest suffix can still exceed a small tile at
		// large Text Scale. Reduce only that count's face until it fits; never lose a digit.
		while (!Fits(CountText) && CountFont.Size > 1.0f)
		{
			CountFont.Size = FMath::Max(1.0f, CountFont.Size - 1.0f);
		}
		const FVector2f Measure = MeasureText(CountText, CountFont, LayoutScale);
		const float CountX = bRightToLeft ? TileAt.X + ItemSlotCornerInset + Outline
			: TileAt.X + Tile - ItemSlotCornerInset - Outline - Measure.X;
		FSlateDrawElement::MakeText(OutDrawElements, Layer + 2,
			AllottedGeometry.ToPaintGeometry(Measure, FSlateLayoutTransform(FVector2f(CountX, Tile - Outline - Measure.Y))),
			CountText, CountFont, ESlateDrawEffect::None, Colors.Count * Tint);
	}
	if (!Paint.KeyLabel.IsEmpty())
	{
		// The key that uses the slot in the leading top corner, outlined in the keyline, filled or empty;
		// its face shrinks until the whole chord ("Ctrl+1") fits the tile on one line.
		const float LayoutScale = AllottedGeometry.GetAccumulatedLayoutTransform().GetScale();
		FSlateFontInfo KeyFont = Paint.KeyLabelFont;
		KeyFont.OutlineSettings.OutlineColor = Colors.Keyline;
		const float Outline = FMath::RoundToFloat(KeyFont.OutlineSettings.OutlineSize * LayoutScale) / LayoutScale;
		const float Room = FMath::Max(0.0f, Tile - 2.0f * (ItemSlotCornerInset + Outline));
		FVector2f Measure = MeasureText(Paint.KeyLabel, KeyFont, LayoutScale);
		while (Measure.X > Room && KeyFont.Size > 1.0f)
		{
			KeyFont.Size = FMath::Max(1.0f, KeyFont.Size - 1.0f);
			Measure = MeasureText(Paint.KeyLabel, KeyFont, LayoutScale);
		}
		const float KeyX = bRightToLeft ? TileAt.X + Tile - ItemSlotCornerInset - Outline - Measure.X
			: TileAt.X + ItemSlotCornerInset + Outline;
		FSlateDrawElement::MakeText(OutDrawElements, Layer + 3,
			AllottedGeometry.ToPaintGeometry(Measure, FSlateLayoutTransform(FVector2f(KeyX, ItemSlotCornerInset - 1.0f + Outline))),
			Paint.KeyLabel, KeyFont, ESlateDrawEffect::None, Colors.KeyLabel * Tint);
		return Layer + 3;
	}
	return Layer + 2;
}
