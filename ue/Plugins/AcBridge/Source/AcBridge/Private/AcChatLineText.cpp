#include "AcChatLineText.h"

#include "AcUiPresentation.h"
#include "AcUiTheme.h"

#include "Framework/Text/PlainTextLayoutMarshaller.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Framework/Text/TextRange.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Layout/Clipping.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SOverlay.h"

// ADR 0046 P3-27c: a chat log line's selection. The block's own STextBlock draws the text; a leaf behind it
// draws the selected rows, laid out by a text layout built the way STextBlock builds its own
// (FSlateTextBlockLayout: the plain-text marshaller, the block's font, shadow and wrap settings, the paint's scale),
// which the window's drag also reads to find the character under the pointer.

/** Paints the owning line's selection behind its text, in color.textHighlight. */
class SAcChatLineHighlight final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SAcChatLineHighlight) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const UAcChatLineText& InOwner)
	{
		(void)InArgs;
		Owner = &InOwner;
		SetVisibility(EVisibility::HitTestInvisible);
	}

	int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		(void)Args;
		(void)MyCullingRect;
		(void)bParentEnabled;
		const UAcChatLineText* Line = Owner.Get();
		if (!Line || (!Line->HasSelection() && !Line->HasLinks()))
		{
			return LayerId;
		}
		const bool bHighContrast = AcUiPresentation::IsHighContrast();
		const FSlateBrush* Brush = FCoreStyle::Get().GetBrush(TEXT("GenericWhiteBox"));
		TArray<FSlateRect> Rects;
		Line->GetSelectionRects(AllottedGeometry, Rects);
		const FLinearColor Color = AcUiTheme::GetShared()->Get(TEXT("color.textHighlight"), bHighContrast) *
			InWidgetStyle.GetColorAndOpacityTint();
		for (const FSlateRect& Rect : Rects)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
				AllottedGeometry.ToPaintGeometry(Rect.GetSize2f(), FSlateLayoutTransform(Rect.GetTopLeft2f())),
				Brush, ESlateDrawEffect::None, Color);
		}
		// A link (#5489): a 1-unit underline in horn along each of its rows' bottoms.
		Line->GetLinkRects(AllottedGeometry, Rects);
		const FLinearColor LinkColor = AcUiTheme::GetShared()->Get(TEXT("color.accent"), bHighContrast) *
			InWidgetStyle.GetColorAndOpacityTint();
		for (const FSlateRect& Rect : Rects)
		{
			const FVector2f Size(Rect.Right - Rect.Left, 1.0f);
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId,
				AllottedGeometry.ToPaintGeometry(Size, FSlateLayoutTransform(FVector2f(Rect.Left, Rect.Bottom - 2.0f))),
				Brush, ESlateDrawEffect::None, LinkColor);
		}
		return LayerId;
	}

protected:
	FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
	{
		(void)LayoutScaleMultiplier;
		return FVector2D::ZeroVector;
	}

private:
	TWeakObjectPtr<const UAcChatLineText> Owner;
};

/**
 * #7805: draws the owning line's text, its leading timestamp muted. The block's text is painted twice, each clipped:
 * once outside the timestamp in the line's colour and once over it, faded, so both keep the block's own layout.
 */
class SAcChatLineTimestampText final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAcChatLineTimestampText) {}
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const UAcChatLineText& InOwner)
	{
		Owner = &InOwner;
		ChildSlot[InArgs._Content.Widget];
	}

	int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
	{
		const UAcChatLineText* Line = Owner.Get();
		FSlateRect Stamp;
		if (!Line || !Line->GetTimestampRect(AllottedGeometry, Stamp))
		{
			return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle,
				bParentEnabled);
		}
		// Far enough past the block that a glyph's overhang or shadow is never cut at its outer edges.
		constexpr float Reach = 10000.0f;
		const FSlateRect Rest[] = {
			FSlateRect(Stamp.Right, -Reach, Reach, Stamp.Bottom),
			FSlateRect(-Reach, Stamp.Bottom, Reach, Reach)};
		int32 OutLayer = LayerId;
		for (const FSlateRect& Rect : Rest)
		{
			OutLayer = FMath::Max(OutLayer, PaintClipped(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId,
				InWidgetStyle, bParentEnabled, Rect));
		}
		// Muted: the line's colour, faded (Original View draws its stamps in one dim colour).
		FWidgetStyle Muted = InWidgetStyle;
		Muted.BlendColorAndOpacityTint(FLinearColor(1.0f, 1.0f, 1.0f, 0.6f));
		return FMath::Max(OutLayer, PaintClipped(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, Muted,
			bParentEnabled, FSlateRect(-Reach, -Reach, Stamp.Right, Stamp.Bottom)));
	}

private:
	int32 PaintClipped(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& Style, bool bParentEnabled,
		const FSlateRect& LocalRect) const
	{
		const FPaintGeometry Clip = AllottedGeometry.ToPaintGeometry(LocalRect.GetSize2f(),
			FSlateLayoutTransform(LocalRect.GetTopLeft2f()));
		OutDrawElements.PushClip(FSlateClippingZone(Clip));
		const int32 OutLayer = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId,
			Style, bParentEnabled);
		OutDrawElements.PopClip();
		return OutLayer;
	}

	TWeakObjectPtr<const UAcChatLineText> Owner;
};

TSharedRef<SWidget> UAcChatLineText::RebuildWidget()
{
	const TSharedRef<SWidget> TextWidget = Super::RebuildWidget();
	return SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SAssignNew(Highlight, SAcChatLineHighlight, *this)
		]
		+ SOverlay::Slot()
		[
			SAssignNew(TimestampText, SAcChatLineTimestampText, *this)
			[
				TextWidget
			]
		];
}

void UAcChatLineText::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	// The layout first: it names the highlight as its owner.
	Layout.Reset();
	Highlight.Reset();
	TimestampText.Reset();
	LayoutWrapWidth = -1.0f;
}

void UAcChatLineText::SetSelectionRange(int32 Begin, int32 End, bool bBreak)
{
	if (End <= Begin && !bBreak && !HasSelection())
	{
		// Nothing selected, nothing to select (every refresh asks this of every line).
		return;
	}
	const int32 Length = GetText().ToString().Len();
	Begin = FMath::Clamp(Begin, 0, Length);
	End = FMath::Clamp(End, Begin, Length);
	if (Begin == SelectionBegin && End == SelectionEnd && bBreak == bSelectionBreak)
	{
		return;
	}
	SelectionBegin = Begin;
	SelectionEnd = End;
	bSelectionBreak = bBreak;
	if (Highlight)
	{
		Highlight->Invalidate(EInvalidateWidgetReason::Paint);
	}
}

const FSlateTextLayout* UAcChatLineText::LayOut(const FGeometry& Geometry) const
{
	// STextBlock's wrap rule (FSlateTextBlockLayout::CalculateWrappingWidth): the smaller of WrapTextAt and,
	// with AutoWrapText, the width it is painted at.
	const float Width = static_cast<float>(Geometry.GetLocalSize().X);
	float WrapWidth = GetWrapTextAt();
	if (GetAutoWrapText() && Width >= 1.0f)
	{
		WrapWidth = WrapWidth >= 1.0f ? FMath::Min(WrapWidth, Width) : Width;
	}
	WrapWidth = FMath::Max(0.0f, WrapWidth);
	const float Scale = Geometry.Scale;
	const FString LineText = GetText().ToString();
	const FVector2D LineShadowOffset = GetShadowOffset();
	if (Layout && LayoutText == LineText && LayoutFont.IsIdenticalTo(GetFont()) && LayoutShadowOffset == LineShadowOffset &&
		LayoutWrapWidth == WrapWidth && LayoutScale == Scale)
	{
		return Layout.Get();
	}
	if (!Highlight)
	{
		// Not built yet (or released): nothing is shown to lay out.
		return nullptr;
	}
	FTextBlockStyle Style = FTextBlockStyle::GetDefault();
	Style.SetFont(GetFont());
	// A text run measures its shadow into each row (FSlateTextRun::Measure), so the block's rows do too.
	Style.SetShadowOffset(LineShadowOffset);
	// The layout's owner is the line's highlight (a text layout needs one: its runs' children belong to it).
	Layout = FSlateTextLayout::Create(Highlight.Get(), Style);
	if (ShapedTextOptions.bOverride_TextShapingMethod)
	{
		Layout->SetTextShapingMethod(ShapedTextOptions.TextShapingMethod);
	}
	if (ShapedTextOptions.bOverride_TextFlowDirection)
	{
		Layout->SetTextFlowDirection(ShapedTextOptions.TextFlowDirection);
	}
	Layout->SetWrappingWidth(WrapWidth);
	Layout->SetWrappingPolicy(WrappingPolicy);
	Layout->SetTransformPolicy(GetTextTransformPolicy());
	Layout->SetMargin(Margin);
	Layout->SetJustification(Justification);
	Layout->SetLineHeightPercentage(LineHeightPercentage);
	Layout->SetApplyLineHeightToBottomLine(ApplyLineHeightToBottomLine);
	Layout->SetScale(Scale);
	FPlainTextLayoutMarshaller::Create()->SetText(LineText, *Layout);
	Layout->UpdateIfNeeded();
	LayoutText = LineText;
	LayoutFont = GetFont();
	LayoutShadowOffset = LineShadowOffset;
	LayoutWrapWidth = WrapWidth;
	LayoutScale = Scale;
	TArray<FTextRange> LineRanges;
	FTextRange::CalculateLineRangesFromString(LineText, LineRanges);
	LayoutLineStarts.Reset(LineRanges.Num());
	for (const FTextRange& Range : LineRanges)
	{
		LayoutLineStarts.Add(Range.BeginIndex);
	}
	return Layout.Get();
}

int32 UAcChatLineText::ToFlatOffset(int32 LineIndex, int32 Offset) const
{
	const int32 Start = LayoutLineStarts.IsValidIndex(LineIndex) ? LayoutLineStarts[LineIndex] : 0;
	return FMath::Clamp(Start + Offset, 0, LayoutText.Len());
}

void UAcChatLineText::AddRangeRects(const FSlateTextLayout& Laid, int32 RangeBegin, int32 RangeEnd,
	TArray<FSlateRect>& OutRects) const
{
	if (Laid.GetScale() <= 0.0f || RangeEnd <= RangeBegin)
	{
		return;
	}
	const float InverseScale = 1.0f / Laid.GetScale();
	for (const FTextLayout::FLineView& Row : Laid.GetLineViews())
	{
		// The row's characters in the flat text, and the part of them in the range.
		const int32 RowBegin = ToFlatOffset(Row.ModelIndex, Row.Range.BeginIndex);
		const int32 RowEnd = ToFlatOffset(Row.ModelIndex, Row.Range.EndIndex);
		const int32 Begin = FMath::Max(RangeBegin, RowBegin);
		const int32 End = FMath::Min(RangeEnd, RowEnd);
		if (End <= Begin)
		{
			continue;
		}
		// A row's own ends are its edges (a boundary offset could name either of two rows); between them, the run's place.
		const auto XAt = [&Laid, &Row, RowBegin](int32 FlatOffset)
		{
			const FTextLocation Location(Row.ModelIndex, Row.Range.BeginIndex + (FlatOffset - RowBegin));
			return Laid.GetLocationAt(Location, false).X;
		};
		const double Left = Begin == RowBegin ? Row.Offset.X : XAt(Begin);
		const double Right = End == RowEnd ? Row.Offset.X + Row.Size.X : XAt(End);
		if (Right <= Left)
		{
			continue;
		}
		OutRects.Add(FSlateRect(
			static_cast<float>(Left * InverseScale), static_cast<float>(Row.Offset.Y * InverseScale),
			static_cast<float>(Right * InverseScale), static_cast<float>((Row.Offset.Y + Row.Size.Y) * InverseScale)));
	}
}

void UAcChatLineText::SetTimestampLength(int32 Length)
{
	Length = FMath::Max(0, Length);
	if (Length == TimestampLength)
	{
		return;
	}
	TimestampLength = Length;
	if (TimestampText)
	{
		TimestampText->Invalidate(EInvalidateWidgetReason::Paint);
	}
}

bool UAcChatLineText::GetTimestampRect(const FGeometry& Geometry, FSlateRect& OutRect) const
{
	const FSlateTextLayout* Laid = TimestampLength > 0 ? LayOut(Geometry) : nullptr;
	if (!Laid)
	{
		return false;
	}
	TArray<FSlateRect> Rects;
	AddRangeRects(*Laid, 0, TimestampLength, Rects);
	// A stamp is a few characters at the line's start: on its first row (a column too narrow for it: none muted).
	if (Rects.Num() != 1)
	{
		return false;
	}
	OutRect = Rects[0];
	return true;
}

void UAcChatLineText::SetLinkRanges(TArray<TPair<int32, int32>> Ranges)
{
	if (Ranges == LinkRanges)
	{
		return;
	}
	LinkRanges = MoveTemp(Ranges);
	if (Highlight)
	{
		Highlight->Invalidate(EInvalidateWidgetReason::Paint);
	}
}

void UAcChatLineText::GetLinkRects(const FGeometry& Geometry, TArray<FSlateRect>& OutRects) const
{
	OutRects.Reset();
	const FSlateTextLayout* Laid = HasLinks() ? LayOut(Geometry) : nullptr;
	if (!Laid)
	{
		return;
	}
	for (const TPair<int32, int32>& Range : LinkRanges)
	{
		AddRangeRects(*Laid, Range.Key, Range.Value, OutRects);
	}
}

int32 UAcChatLineText::FindLinkAt(const FGeometry& Geometry, const FVector2D& ScreenPosition) const
{
	const FSlateTextLayout* Laid = HasLinks() ? LayOut(Geometry) : nullptr;
	if (!Laid)
	{
		return INDEX_NONE;
	}
	const FVector2f Local(Geometry.AbsoluteToLocal(ScreenPosition));
	TArray<FSlateRect> Rects;
	for (int32 Index = 0; Index < LinkRanges.Num(); ++Index)
	{
		Rects.Reset();
		AddRangeRects(*Laid, LinkRanges[Index].Key, LinkRanges[Index].Value, Rects);
		for (const FSlateRect& Rect : Rects)
		{
			if (Local.X >= Rect.Left && Local.X < Rect.Right && Local.Y >= Rect.Top && Local.Y < Rect.Bottom)
			{
				return Index;
			}
		}
	}
	return INDEX_NONE;
}

int32 UAcChatLineText::FindCharacterAt(const FGeometry& Geometry, const FVector2D& ScreenPosition) const
{
	const FSlateTextLayout* Laid = LayOut(Geometry);
	if (!Laid)
	{
		return 0;
	}
	// The layout's space is the paint's scaled space (as an editable text's hit test).
	const FVector2D Relative = FVector2D(Geometry.AbsoluteToLocal(ScreenPosition)) * Laid->GetScale();
	const FTextLocation Location = Laid->GetTextLocationAt(Relative);
	return ToFlatOffset(Location.GetLineIndex(), Location.GetOffset());
}

void UAcChatLineText::GetSelectionRects(const FGeometry& Geometry, TArray<FSlateRect>& OutRects) const
{
	OutRects.Reset();
	const FSlateTextLayout* Laid = HasSelection() ? LayOut(Geometry) : nullptr;
	if (!Laid || Laid->GetScale() <= 0.0f)
	{
		return;
	}
	const float InverseScale = 1.0f / Laid->GetScale();
	AddRangeRects(*Laid, SelectionBegin, SelectionEnd, OutRects);
	const TArray<FTextLayout::FLineView>& Rows = Laid->GetLineViews();
	if (bSelectionBreak && !Rows.IsEmpty())
	{
		// The line's break: a mark a third of a row wide after its last row, kept inside the block (a full row ends at its
		// edge, so the mark then covers the row's last part), joined to that row's selection where it has one.
		const FTextLayout::FLineView& Last = Rows.Last();
		const float Top = static_cast<float>(Last.Offset.Y * InverseScale);
		const float Bottom = static_cast<float>((Last.Offset.Y + Last.Size.Y) * InverseScale);
		const float Mark = (Bottom - Top) / 3.0f;
		const float Width = static_cast<float>(Geometry.GetLocalSize().X);
		const float Right = FMath::Min(static_cast<float>((Last.Offset.X + Last.Size.X) * InverseScale) + Mark, Width);
		const float Left = FMath::Max(0.0f, Right - Mark);
		if (!OutRects.IsEmpty() && FMath::IsNearlyEqual(OutRects.Last().Top, Top) && OutRects.Last().Right >= Left)
		{
			OutRects.Last().Right = FMath::Max(OutRects.Last().Right, Right);
		}
		else
		{
			OutRects.Add(FSlateRect(Left, Top, Right, Bottom));
		}
	}
}
