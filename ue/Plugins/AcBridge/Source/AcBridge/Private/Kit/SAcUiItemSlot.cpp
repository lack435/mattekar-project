#include "Kit/SAcUiItemSlot.h"

#include "AcTextStyle.h"
#include "AcUiClassicArt.h"
#include "AcUiSkin.h"

#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiSkinSlot.h"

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

	/** #8221: a dashed ring Width wide just inside the rectangle at Position of Size, on whole pixels. */
	void DashedRing(FSlateWindowElementList& Out, int32 Layer, const FGeometry& Geometry, const FVector2f& Position,
		const FVector2f& Size, float Width, float Dash, float Gap, const FLinearColor& Color)
	{
		FVector2f At = Position;
		FVector2f Extent = Size;
		FVector2f Pixel(1.0f, 1.0f);
		SnapToPixels(Geometry, At, Extent, Pixel);
		const float Edge = FMath::Max(1.0f, FMath::RoundToFloat(Width / Pixel.X)) * Pixel.X;
		const float Step = Dash + Gap;
		// Each side's dashes start from its corners so the four corners always read as drawn.
		for (float Along = 0.0f; Along < Extent.X; Along += Step)
		{
			const float Length = FMath::Min(Dash, Extent.X - Along);
			Fill(Out, Layer, Geometry, At + FVector2f(Along, 0.0f), FVector2f(Length, Edge), Color);
			Fill(Out, Layer, Geometry, At + FVector2f(Extent.X - Along - Length, Extent.Y - Edge), FVector2f(Length, Edge), Color);
		}
		for (float Along = 0.0f; Along < Extent.Y; Along += Step)
		{
			const float Length = FMath::Min(Dash, Extent.Y - Along);
			Fill(Out, Layer, Geometry, At + FVector2f(0.0f, Extent.Y - Along - Length), FVector2f(Edge, Length), Color);
			Fill(Out, Layer, Geometry, At + FVector2f(Extent.X - Edge, Along), FVector2f(Edge, Length), Color);
		}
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

void SAcUiItemSlot::SetOwner(UAcUiItemSlot* InOwner)
{
	Owner = InOwner;
}

const UAcUiItemSlot* SAcUiItemSlot::GetOwner() const
{
	return Owner.Get();
}

const SAcUiItemSlot* SAcUiItemSlot::Cast(const SWidget& Widget)
{
	static const FName Type(TEXT("SAcUiItemSlot"));
	return Widget.GetType() == Type ? static_cast<const SAcUiItemSlot*>(&Widget) : nullptr;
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

void SAcUiItemSlot::PaintCount(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 Layer,
	const FVector2f& TileAt, float Tile, bool bRightToLeft, bool bSkinned, const FLinearColor& Tint) const
{
	using namespace AcUiItemSlotPaintDetail;
	using namespace AcUiKitMetrics;
	const AcUiKitStyle::FItemSlotPaint& Colors = Paint.Colors;
	// The count in the trailing bottom corner, outlined in the keyline so it reads on any art.
	// Rasterized font metrics change with layout scale. Fit against the actual tile, not just
	// the size requested by the UObject, using the same metrics for selection and placement.
	const float LayoutScale = AllottedGeometry.GetAccumulatedLayoutTransform().GetScale();
	FSlateFontInfo CountFont = Paint.CountFont;
	if (bSkinned)
	{
		// #8689: the skin's count style: a shadow below the text in place of the outline.
		CountFont.OutlineSettings.OutlineSize = 0;
	}
	const float Outline = FMath::RoundToFloat(CountFont.OutlineSettings.OutlineSize * LayoutScale) / LayoutScale;
	// Under a skin (ACUI), keep the stack count inside the slot's 2-unit border so large text scales never touch
	// or cross the slot rim; Mattekar and Classic keep their exact unskinned corner inset.
	const float SideInset = bSkinned ? (AcUiSkinSlot::BorderWidth + ItemSlotCornerInset) : (ItemSlotCornerInset + Outline);
	const float Room = FMath::Max(0.0f, Tile - 2.0f * SideInset);
	const float MaxHeight = bSkinned ? FMath::Max(1.0f, (Tile - 2.0f * AcUiSkinSlot::BorderWidth) * 0.55f) : Tile;
	FText CountText = Paint.CountText;
	const auto Fits = [&CountFont, LayoutScale, Room, MaxHeight, bSkinned](const FText& Text)
	{
		const FVector2f Size = MeasureText(Text, CountFont, LayoutScale);
		return Size.X <= Room && (!bSkinned || Size.Y <= MaxHeight);
	};
	if (!Fits(CountText))
	{
		CountText = UAcUiItemSlot::ShortCountText(Paint.Count, Fits);
	}
	// A small exact count ("999") or the shortest suffix can still exceed a small tile at
	// large Text Scale. Reduce only that count's face until it fits; never lose a digit.
	const float MaxCountHeight = bSkinned
		? Tile * (Paint.KeyLabel.IsEmpty() ? 0.50f : 0.42f) : FLT_MAX;
	const auto FitsHeight = [&CountFont, LayoutScale, MaxCountHeight](const FText& Text)
	{
		return MeasureText(Text, CountFont, LayoutScale).Y <= MaxCountHeight;
	};
	while ((!Fits(CountText) || !FitsHeight(CountText)) && CountFont.Size > 1.0f)
	{
		CountFont.Size = FMath::Max(1.0f, CountFont.Size - (bSkinned ? 0.5f : 1.0f));
	}
	const FVector2f Measure = MeasureText(CountText, CountFont, LayoutScale);
	const float CountX = bRightToLeft ? TileAt.X + SideInset
		: TileAt.X + Tile - SideInset - Measure.X;
	if (bSkinned)
	{
		const float Shadow = AcUiSkinSlot::CountShadowOffset;
		const float BottomInset = AcUiSkinSlot::BorderWidth;
		FSlateDrawElement::MakeText(OutDrawElements, Layer + 1,
			AllottedGeometry.ToPaintGeometry(Measure, FSlateLayoutTransform(FVector2f(CountX, Tile - BottomInset - Shadow - Measure.Y))),
			CountText, CountFont, ESlateDrawEffect::None, Colors.Keyline * Tint);
		FSlateDrawElement::MakeText(OutDrawElements, Layer + 2,
			AllottedGeometry.ToPaintGeometry(Measure, FSlateLayoutTransform(FVector2f(CountX, Tile - BottomInset - 2.0f * Shadow - Measure.Y))),
			CountText, CountFont, ESlateDrawEffect::None, Colors.Count * Tint);
	}
	else
	{
		FSlateDrawElement::MakeText(OutDrawElements, Layer + 2,
			AllottedGeometry.ToPaintGeometry(Measure, FSlateLayoutTransform(FVector2f(CountX, Tile - Outline - Measure.Y))),
			CountText, CountFont, ESlateDrawEffect::None, Colors.Count * Tint);
	}
}

static FBox2f MeasureAcuiKeyBox(const FText& KeyLabel, const FSlateFontInfo& BaseFont, float LayoutScale,
	const FVector2f& TileAt, float Tile, bool bRightToLeft, FSlateFontInfo& OutFont, FVector2f& OutMeasure)
{
	using namespace AcUiItemSlotPaintDetail;
	// #8689: ACUI shortcut key label (standards/windows/shortcut_menu.md:25): top right (left in RTL),
	// 3 in from the slot edge, gold #E0C77E on 80% black backing >= 12 high with 3 horizontal padding.
	constexpr float KeyInset = 3.0f;
	constexpr float KeyPadX = 3.0f;
	constexpr float KeyMinHeight = 12.0f;
	OutFont = BaseFont;
	OutFont.OutlineSettings.OutlineSize = 0;
	const float MaxTextWidth = FMath::Max(0.0f, Tile - 2.0f * (KeyInset + KeyPadX));
	// Reserve separate vertical room for stack counts at large Text Scale.
	const float MaxBoxHeight = FMath::Max(KeyMinHeight, Tile * 0.36f);
	OutMeasure = MeasureText(KeyLabel, OutFont, LayoutScale);
	while ((OutMeasure.X > MaxTextWidth || OutMeasure.Y > MaxBoxHeight) && OutFont.Size > 5.0f)
	{
		OutFont.Size = FMath::Max(5.0f, OutFont.Size - 0.5f);
		OutMeasure = MeasureText(KeyLabel, OutFont, LayoutScale);
	}
	const float BoxWidth = FMath::Min(Tile - 2.0f * KeyInset, OutMeasure.X + 2.0f * KeyPadX);
	const float BoxHeight = FMath::Max(KeyMinHeight, FMath::CeilToFloat(OutMeasure.Y));
	const float BoxX = bRightToLeft ? TileAt.X + KeyInset : TileAt.X + Tile - KeyInset - BoxWidth;
	const float BoxY = TileAt.Y + KeyInset;
	return FBox2f(FVector2f(BoxX, BoxY), FVector2f(BoxX + BoxWidth, BoxY + BoxHeight));
}

void SAcUiItemSlot::PaintMarks(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 Layer,
	const FVector2f& TileAt, float Tile, bool bRightToLeft, bool bSkinned, bool bHasProtectedMark,
	const FLinearColor& Tint) const
{
	using namespace AcUiItemSlotPaintDetail;
	using namespace AcUiKitMetrics;
	const AcUiKitStyle::FItemSlotPaint& Colors = Paint.Colors;
	// The favourite star and the protected padlock on dark discs in the trailing top corner, or in the leading
	// top corner (below the key badge when a wide chord spans the top) when an ACUI key badge occupies the
	// trailing top corner.
	const float Disc = Paint.MarkSize;
	const float Leading = bRightToLeft ? TileAt.X + Tile : TileAt.X;
	const float Trailing = bRightToLeft ? TileAt.X : TileAt.X + Tile;
	const float TrailingSign = bRightToLeft ? -1.0f : 1.0f;
	const bool bAvoidAcuiKey = bSkinned && !Paint.KeyLabel.IsEmpty();
	FBox2f KeyBox(ForceInit);
	if (bAvoidAcuiKey)
	{
		FSlateFontInfo UnusedFont;
		FVector2f UnusedMeasure;
		KeyBox = MeasureAcuiKeyBox(Paint.KeyLabel, Paint.KeyLabelFont,
			AllottedGeometry.GetAccumulatedLayoutTransform().GetScale(), TileAt, Tile, bRightToLeft,
			UnusedFont, UnusedMeasure);
	}
	const float MarkAnchor = bAvoidAcuiKey ? Leading : Trailing;
	const float MarkStep = bAvoidAcuiKey ? -TrailingSign : TrailingSign;
	float Along = MarkAnchor - MarkStep * (ItemSlotCornerInset + Disc * 0.5f);
	for (const bool bPadlock : {true, false})
	{
		if (bPadlock ? !Paint.bProtected || bHasProtectedMark : !Paint.bFavorite)
		{
			continue;
		}
		float CentreY = TileAt.Y + ItemSlotCornerInset + Disc * 0.5f;
		if (bAvoidAcuiKey)
		{
			const float DiscMinX = Along - Disc * 0.5f;
			const float DiscMaxX = Along + Disc * 0.5f;
			if (DiscMinX < KeyBox.Max.X && DiscMaxX > KeyBox.Min.X)
			{
				CentreY = KeyBox.Max.Y + 1.0f + Disc * 0.5f;
			}
		}
		const FVector2f Centre(Along, CentreY);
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
		Along -= MarkStep * (Disc + 1.0f);
	}
}

void SAcUiItemSlot::PaintKeyLabel(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 Layer,
	const FVector2f& TileAt, float Tile, bool bRightToLeft, bool bSkinned, const FLinearColor& Tint) const
{
	using namespace AcUiItemSlotPaintDetail;
	using namespace AcUiKitMetrics;
	const AcUiKitStyle::FItemSlotPaint& Colors = Paint.Colors;
	const float LayoutScale = AllottedGeometry.GetAccumulatedLayoutTransform().GetScale();
	if (bSkinned)
	{
		static const FLinearColor KeyGold = FLinearColor::FromSRGBColor(FColor(0xE0, 0xC7, 0x7E, 0xFF));
		static const FLinearColor KeyBacking(0.0f, 0.0f, 0.0f, 0.80f);
		FSlateFontInfo KeyFont;
		FVector2f Measure;
		const FBox2f KeyBox = MeasureAcuiKeyBox(Paint.KeyLabel, Paint.KeyLabelFont, LayoutScale, TileAt, Tile,
			bRightToLeft, KeyFont, Measure);
		const FVector2f BoxSize = KeyBox.GetSize();
		Fill(OutDrawElements, Layer + 2, AllottedGeometry, KeyBox.Min, BoxSize, KeyBacking * Tint);
		const float CapNudge = AcTextStyle::CapHeightOffsetY(KeyFont);
		const float TextX = KeyBox.Min.X + (BoxSize.X - Measure.X) * 0.5f;
		const float TextY = KeyBox.Min.Y + (BoxSize.Y - Measure.Y) * 0.5f + CapNudge;
		FSlateDrawElement::MakeText(OutDrawElements, Layer + 3,
			AllottedGeometry.ToPaintGeometry(Measure, FSlateLayoutTransform(FVector2f(TextX, TextY))),
			Paint.KeyLabel, KeyFont, ESlateDrawEffect::None, KeyGold * Tint);
		return;
	}
	// The key that uses the slot in the leading top corner, outlined in the keyline, filled or empty;
	// its face shrinks until the whole chord ("Ctrl+1") fits the tile on one line.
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
	int32 Layer = LayerId;

	// #8689: under an interface skin the tile stands on the skin's slot piece (its picture overhanging the tile by its
	// pad), which stands in for the well; the art, an equipment place's picture and the marks draw over it.
	const AcUiSkin::FPiece* SkinPiece = nullptr;
	if (!Paint.SkinSlot.IsNone())
	{
		const TPair<FName, FName> Piece = AcUiSkinSlot::PieceFor(Paint.SkinSlot, Paint.bSkinDrop, Paint.bSkinSelected,
			AcUiKitSkin::GetInteraction(true, IsPressed() && !Paint.bEmpty, Paint.bSkinHovered));
		SkinPiece = AcUiSkin::Find(Piece.Key, Piece.Value);
	}
	if (SkinPiece)
	{
		const TPair<FVector2f, FVector2f> SlotDraw = AcUiSkinSlot::DrawBoxFor(TileAt, Tile, *SkinPiece);
		AcUiSkin::Draw(*SkinPiece, OutDrawElements, Layer++, AllottedGeometry, SlotDraw.Key, SlotDraw.Value,
			ESlateDrawEffect::None, Tint);
	}
	const float EffectiveArtInset = SkinPiece
		? AcUiSkinSlot::ArtInsetFor(Tile, Paint.ArtInset, *SkinPiece) : Paint.ArtInset;

	// The tile: an empty slot's well or its empty art, or the art (faded while its request runs).
	if (Paint.bEmpty && Paint.EmptyArt.DrawAs != ESlateBrushDrawType::NoDrawType && Colors.LockGlyph.A <= 0.0f)
	{
		// The place's own empty art (retail's slot-type underlay) where the item's art would be, on
		// whole pixels so its bevel reads the same in every cell; the inset margin stays clear.
		const float ArtSide = FMath::Max(0.0f, Tile - 2.0f * EffectiveArtInset);
		FVector2f ArtAt = TileAt + FVector2f(EffectiveArtInset, EffectiveArtInset);
		FVector2f ArtSize(ArtSide, ArtSide);
		FVector2f Pixel;
		SnapToPixels(AllottedGeometry, ArtAt, ArtSize, Pixel);
		FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(ArtSize, FSlateLayoutTransform(ArtAt)),
			&Paint.EmptyArt, ESlateDrawEffect::None, Tint);
	}
	else if (SkinPiece && Paint.bEmpty)
	{
		if (Colors.LockGlyph.A > 0.0f)
		{
			// A place not open to items: the padlock on the skin's slot.
			Padlock(OutDrawElements, Layer, AllottedGeometry, TileAt + TileSize * 0.5f, Tile * ItemSlotLockGlyphShare,
				Colors.LockGlyph * Tint);
		}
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
		const FVector2f ArtAt = TileAt + FVector2f(EffectiveArtInset, EffectiveArtInset);
		const FVector2f ArtSize(FMath::Max(0.0f, Tile - 2.0f * EffectiveArtInset),
			FMath::Max(0.0f, Tile - 2.0f * EffectiveArtInset));
		const FLinearColor ArtTint = FLinearColor(1.0f, 1.0f, 1.0f, Colors.ArtAlpha) * Tint;
		// The effect layer may draw larger than the art, centred on it (a rim with room past the art's edge).
		const float EffectMargin = 0.5f * ArtSize.X * (FMath::Max(1.0f, Paint.EffectScale) - 1.0f);
		const FVector2f EffectAt = ArtAt - FVector2f(EffectMargin, EffectMargin);
		const FVector2f EffectSize = ArtSize + FVector2f(2.0f * EffectMargin, 2.0f * EffectMargin);
		// #8221: a cantrip tier's underlay, a glow rising from the art's foot over the backdrop and under the item.
		const bool bLootUnderlay = Paint.bLootGlow;
		const auto DrawLootUnderlay = [&]()
		{
			constexpr int32 Bands = 12;
			const float Reach = ArtSize.Y * AcUiKitMetrics::ItemSlotLootGlowReach;
			const float Band = Reach / static_cast<float>(Bands);
			for (int32 Step = 0; Step < Bands; ++Step)
			{
				const float Up = (static_cast<float>(Step) + 0.5f) / static_cast<float>(Bands);
				const FLinearColor Glow = Paint.LootColor.CopyWithNewOpacity(AcUiKitMetrics::ItemSlotLootGlowAlpha * (1.0f - Up * Up));
				Fill(OutDrawElements, Layer, AllottedGeometry, ArtAt + FVector2f(0.0f, ArtSize.Y - Band * (Step + 1)),
					FVector2f(ArtSize.X, Band), Glow * ArtTint);
			}
			++Layer;
		};
		const auto DrawArt = [&](const FSlateBrush (&Brushes)[5], const FLinearColor& BackdropColor)
		{
			if (Brushes[0].DrawAs == ESlateBrushDrawType::NoDrawType && BackdropColor.A > 0.0f)
			{
				// No backdrop texture: the art's flat fill (a spell's level colour) in its place.
				Fill(OutDrawElements, Layer++, AllottedGeometry, ArtAt, ArtSize, BackdropColor * ArtTint);
			}
			for (int32 Index = 0; Index < UE_ARRAY_COUNT(Brushes); ++Index)
			{
				if (Index == 1 && bLootUnderlay)
				{
					DrawLootUnderlay();
				}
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
				const float LayoutScale = AllottedGeometry.GetAccumulatedLayoutTransform().GetScale();
				FSlateFontInfo CooldownFont = Paint.CooldownFont;
				FVector2f Measure = MeasureText(Paint.CooldownText, CooldownFont, LayoutScale);
				FVector2f TextAt = ArtAt + (ArtSize - Measure) * 0.5f;
				if (SkinPiece && (!Paint.KeyLabel.IsEmpty() || !Paint.CountText.IsEmpty()))
				{
					// #8689: keep the cooldown seconds clear of the backed top-right key label and bottom count.
					const float TopSafe = !Paint.KeyLabel.IsEmpty()
						? TileAt.Y + 3.0f + FMath::Max(12.0f, Tile * 0.36f) + 1.0f : ArtAt.Y;
					const float BottomSafe = !Paint.CountText.IsEmpty()
						? TileAt.Y + Tile - FMath::Max(12.0f, Tile * 0.34f) - 1.0f : ArtAt.Y + ArtSize.Y;
					const float BandHeight = FMath::Max(8.0f, BottomSafe - TopSafe);
					while ((Measure.X > ArtSize.X || Measure.Y > BandHeight) && CooldownFont.Size > 5.0f)
					{
						CooldownFont.Size = FMath::Max(5.0f, CooldownFont.Size - 0.5f);
						Measure = MeasureText(Paint.CooldownText, CooldownFont, LayoutScale);
					}
					TextAt = FVector2f(ArtAt.X + (ArtSize.X - Measure.X) * 0.5f,
						TopSafe + (BandHeight - Measure.Y) * 0.5f);
				}
				FSlateDrawElement::MakeText(OutDrawElements, ++Layer,
					AllottedGeometry.ToPaintGeometry(Measure, FSlateLayoutTransform(TextAt)),
					Paint.CooldownText, CooldownFont, ESlateDrawEffect::None, Colors.CooldownText * Tint);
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

	// #8221: a magic item not yet examined: a dashed edge (under the state's ring, so a selection still shows).
	if (!Paint.bEmpty && Paint.bLootUnexamined)
	{
		DashedRing(OutDrawElements, Layer, AllottedGeometry, TileAt, TileSize, ItemSlotLootEdgeWidth, ItemSlotLootDash,
			ItemSlotLootGap, Paint.LootColor * Tint);
	}
	++Layer;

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
		const float ArtSide = FMath::Max(0.0f, Tile - 2.0f * EffectiveArtInset);
		FVector2f ArtAt = TileAt + FVector2f(EffectiveArtInset, EffectiveArtInset);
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
	// #8689: the skin's protected mark (ACUI's mark_protected: at the art's bottom leading corner, 2 in from the tile's
	// edge, over the art and under the count) in place of the kit's padlock disc.
	const AcUiSkin::FPiece* ProtectedMark = SkinPiece && !Paint.bEmpty && Paint.bProtected
		? AcUiSkin::Find(AcUiSkinSlot::Protected) : nullptr;
	if (ProtectedMark)
	{
		const FVector2f Mark = FVector2f(ProtectedMark->GetBoxSize());
		const float MarkInset = FMath::Max(AcUiSkinSlot::MarkInset, EffectiveArtInset);
		const FVector2f MarkAt(bRightToLeft ? TileAt.X + Tile - MarkInset - Mark.X
			: TileAt.X + MarkInset, Tile - MarkInset - Mark.Y);
		AcUiSkin::Draw(*ProtectedMark, OutDrawElements, Layer, AllottedGeometry, MarkAt, Mark, ESlateDrawEffect::None, Tint);
	}
	if (!Paint.bEmpty && (Paint.bFavorite || (Paint.bProtected && !ProtectedMark)))
	{
		PaintMarks(AllottedGeometry, OutDrawElements, Layer, TileAt, Tile, bRightToLeft, SkinPiece != nullptr,
			ProtectedMark != nullptr, Tint);
	}
	if (!Paint.bEmpty && Paint.Fullness >= 0.0f)
	{
		// The fullness meter where retail's is (ItemSlotFullnessRect: in proportion to the art, whatever
		// the tile's size), in a keyline, filled from the bottom; every edge on whole pixels.
		const float ArtSide = FMath::Max(0.0f, Tile - 2.0f * EffectiveArtInset);
		const FItemSlotFullnessRect Bar = ItemSlotFullnessRect(ArtSide, bRightToLeft);
		const FVector2f BarAt = TileAt + FVector2f(EffectiveArtInset + Bar.X, EffectiveArtInset + Bar.Y);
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
		PaintCount(AllottedGeometry, OutDrawElements, Layer, TileAt, Tile, bRightToLeft, SkinPiece != nullptr, Tint);
	}
	if (!Paint.KeyLabel.IsEmpty())
	{
		PaintKeyLabel(AllottedGeometry, OutDrawElements, Layer, TileAt, Tile, bRightToLeft, SkinPiece != nullptr, Tint);
		return Layer + 3;
	}
	return Layer + 2;
}
