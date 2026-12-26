#include "AcSettingsPageBox.h"

#include "Brushes/SlateColorBrush.h"
#include "Components/Button.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBoxSlot.h"
#include "Framework/Text/ILayoutBlock.h"
#include "Framework/Text/ISlateRunRenderer.h"
#include "Framework/Text/SlateTextHighlightRunRenderer.h"
#include "Framework/Text/SlateTextLayout.h"
#include "Framework/Text/SlateTextRun.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/LayoutUtils.h"
#include "Rendering/DrawElements.h"
#include "UObject/UnrealType.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

/** The button a text is on, whose own fill would hide a plate under the row; null for any other text. */
static const UButton* FindButton(const UTextBlock& Text)
{
	for (const UWidget* Parent = Text.GetParent(); Parent; Parent = Parent->GetParent())
	{
		if (const UButton* Button = Cast<UButton>(Parent))
		{
			return Button;
		}
	}
	return Text.GetTypedOuter<UButton>();
}

/** The color a button gives its label now. */
static FLinearColor GetLabelColor(const UButton& Button)
{
	const FButtonStyle& Style = Button.GetStyle();
	const FSlateColor& Color = !Button.GetIsEnabled() ? Style.DisabledForeground : Button.IsPressed() ? Style.PressedForeground
		: Button.IsHovered() ? Style.HoveredForeground : Style.NormalForeground;
	return Color.GetSpecifiedColor();
}

/** How the block lines its text up; UMG has a setter for it only. */
static ETextJustify::Type GetJustification(const UTextBlock& Text)
{
	static const FByteProperty* const Property = FindFProperty<FByteProperty>(UTextBlock::StaticClass(), TEXT("Justification"));
	return Property ? static_cast<ETextJustify::Type>(Property->GetPropertyValue_InContainer(&Text)) : ETextJustify::Left;
}

/** Mark a button's label with its own highlight, which marks one string: the longest part. Null clears it. */
static void HighlightLabel(const UTextBlock& Text, const UButton& Button, const FAcSettingsTextMarks* Marks, const FSlateBrush* Plate)
{
	const TSharedPtr<SWidget> Slate = Text.GetCachedWidget();
	if (!Slate || Slate->GetType() != FName(TEXT("STextBlock")))
	{
		return;
	}
	FTextRange Longest(0, 0);
	for (const FTextRange& Range : Marks ? Marks->Ranges : TArray<FTextRange>())
	{
		Longest = Range.Len() > Longest.Len() ? Range : Longest;
	}
	const TSharedRef<STextBlock> Label = StaticCastSharedRef<STextBlock>(Slate.ToSharedRef());
	Label->SetHighlightText(Marks ? FText::FromString(Marks->Shown.Mid(Longest.BeginIndex, Longest.Len())) : FText::GetEmpty());
	Label->SetHighlightShape(Plate);
	// Else the highlight turns a label, which takes its button's color, black.
	Label->SetHighlightColor(TAttribute<FLinearColor>::CreateLambda([WeakButton = TWeakObjectPtr<const UButton>(&Button)]()
	{
		return WeakButton.IsValid() ? GetLabelColor(*WeakButton) : FLinearColor::White;
	}));
}

/** A marked text block, and its text laid out again as the block lays it out, to find where the marked parts are. */
struct FAcSettingsPlacedMarks
{
	FAcSettingsTextMarks Marks;
	TSharedRef<FSlateTextLayout> Layout;
	/** The font Layout was filled in, unset before that. */
	mutable TOptional<FSlateFontInfo> Font;
};

/** Every slot takes its child's height and the box's width, as Settings' rows all do. */
class SAcSettingsPageBox final : public SVerticalBox
{
public:
	SLATE_BEGIN_ARGS(SAcSettingsPageBox) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&)
	{
		SVerticalBox::Construct(SVerticalBox::FArguments());
		bHasCustomPrepass = true;
	}

	bool SupportsKeyboardFocus() const override { return bTakesKeyboard; }
	/** What the keyboard is on is outlined by its row. */
	const FSlateBrush* GetFocusBrush() const override { return nullptr; }
	void SetTakesKeyboard(bool bInTakesKeyboard) { bTakesKeyboard = bInTakesKeyboard; }

	void SetShown(const TArray<int32>& InShown, bool bInFiltered)
	{
		Shown = InShown;
		bFiltered = bInFiltered;
		Invalidate(EInvalidateWidgetReason::ChildOrder | EInvalidateWidgetReason::Prepass);
	}

	void SetMarks(const TArray<FAcSettingsTextMarks>& InMarks, const FLinearColor& Color)
	{
		Marks.Reset(InMarks.Num());
		for (const FAcSettingsTextMarks& Mark : InMarks)
		{
			if (Mark.Text.IsValid() && !FindButton(*Mark.Text))
			{
				Marks.Add({Mark, FSlateTextLayout::Create(this, FTextBlockStyle::GetDefault())});
			}
		}
		MarkColor = Color;
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& CullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& WidgetStyle, bool bParentEnabled) const override
	{
		if (!Marks.IsEmpty())
		{
			PaintMarks(AllottedGeometry, CullingRect, OutDrawElements, LayerId, WidgetStyle);
			++LayerId;
		}
		return SVerticalBox::OnPaint(Args, AllottedGeometry, CullingRect, OutDrawElements, LayerId, WidgetStyle, bParentEnabled);
	}

	void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override
	{
		if (!bFiltered)
		{
			SVerticalBox::OnArrangeChildren(AllottedGeometry, ArrangedChildren);
			return;
		}
		float Top = 0.0f;
		ForEachShown([&](const SBoxPanel::FSlot& ChildSlot, const TSharedRef<SWidget>& Child, EVisibility ChildVisibility)
		{
			const FMargin Padding = ChildSlot.GetPadding();
			const FVector2D Size(FMath::Max(0.0, AllottedGeometry.GetLocalSize().X - Padding.GetTotalSpaceAlong<Orient_Horizontal>()),
				Child->GetDesiredSize().Y);
			ArrangedChildren.AddWidget(ChildVisibility, AllottedGeometry.MakeChild(Child,
				FVector2D(Padding.Left, Top + Padding.Top), Size));
			Top += Size.Y + Padding.GetTotalSpaceAlong<Orient_Vertical>();
		});
	}

private:
	void PaintMarks(const FGeometry& AllottedGeometry, const FSlateRect& CullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& WidgetStyle) const
	{
		TSet<TSharedRef<SWidget>> Texts;
		for (const FAcSettingsPlacedMarks& Mark : Marks)
		{
			const TSharedPtr<SWidget> Text = Mark.Marks.Text.IsValid() ? Mark.Marks.Text->GetCachedWidget() : nullptr;
			if (Text)
			{
				Texts.Add(Text.ToSharedRef());
			}
		}
		// This paint's places: a scrolled page's last painted ones are a frame old.
		TMap<TSharedRef<SWidget>, FArrangedWidget> Places;
		FindChildGeometries(AllottedGeometry, Texts, Places);
		static const FSlateColorBrush Plate(FLinearColor::White);
		for (const FAcSettingsPlacedMarks& Mark : Marks)
		{
			const UTextBlock* const Text = Mark.Marks.Text.Get();
			const TSharedPtr<SWidget> Slate = Text ? Text->GetCachedWidget() : nullptr;
			const FArrangedWidget* const Place = Slate ? Places.Find(Slate.ToSharedRef()) : nullptr;
			if (!Place || !FSlateRect::DoRectanglesIntersect(Place->Geometry.GetLayoutBoundingRect(), CullingRect) ||
				!Text->GetText().ToString().Equals(Mark.Marks.Shown, ESearchCase::CaseSensitive))
			{
				continue;
			}
			const FGeometry& Geometry = Place->Geometry;
			const float InverseScale = Inverse(Geometry.Scale);
			for (const FTextLayout::FLineView& Line : LayOut(Mark, *Text, Geometry).GetLineViews())
			{
				for (const TSharedRef<ILayoutBlock>& Block : Line.Blocks)
				{
					if (Block->GetRenderer())
					{
						const FVector2D Offset = FVector2D(Block->GetLocationOffset().X, Line.Offset.Y) * InverseScale;
						// Text too long for its place is cut off there.
						const double Width = FMath::Min(Block->GetSize().X * InverseScale, Geometry.GetLocalSize().X - Offset.X);
						if (Width > 0.0)
						{
							FSlateDrawElement::MakeBox(OutDrawElements, LayerId, Geometry.ToPaintGeometry(
								FVector2D(Width, Line.Size.Y * InverseScale), FSlateLayoutTransform(Offset)),
								&Plate, ESlateDrawEffect::None, WidgetStyle.GetColorAndOpacityTint() * MarkColor);
						}
					}
				}
			}
		}
	}

	/** Mark's text at this place, a block with a renderer for each marked part. */
	static const FSlateTextLayout& LayOut(const FAcSettingsPlacedMarks& Mark, const UTextBlock& Text, const FGeometry& Geometry)
	{
		if (!Mark.Font || !Mark.Font->IsIdenticalTo(Text.GetFont()))
		{
			Mark.Font = Text.GetFont();
			FTextBlockStyle Style = FTextBlockStyle::GetDefault();
			Style.SetFont(Text.GetFont());
			Mark.Layout->SetDefaultTextStyle(Style);
			Mark.Layout->ClearLines();
			TArray<FTextRange> Lines;
			FTextRange::CalculateLineRangesFromString(Mark.Marks.Shown, Lines);
			TArray<FTextRunRenderer> Renderers;
			for (int32 Index = 0; Index < Lines.Num(); ++Index)
			{
				const TSharedRef<FString> Line = MakeShared<FString>(Mark.Marks.Shown.Mid(Lines[Index].BeginIndex, Lines[Index].Len()));
				Mark.Layout->AddLine(FTextLayout::FNewLineData(Line, {FSlateTextRun::Create(FRunInfo(), Line, Style)}));
				for (const FTextRange& Range : Mark.Marks.Ranges)
				{
					const FTextRange Part = Range.Intersect(Lines[Index]);
					if (!Part.IsEmpty())
					{
						Renderers.Emplace(Index, FTextRange(Part.BeginIndex - Lines[Index].BeginIndex,
							Part.EndIndex - Lines[Index].BeginIndex), FSlateTextHighlightRunRenderer::Create());
					}
				}
			}
			Mark.Layout->SetRunRenderers(Renderers);
		}
		// Wrapped as the block wraps: at its own width, its place's, or the smaller of both.
		float Wrap = Text.GetWrapTextAt();
		if (Text.GetAutoWrapText())
		{
			const float Width = static_cast<float>(Geometry.GetLocalSize().X);
			Wrap = Wrap >= 1.0f ? FMath::Min(Wrap, Width) : Width;
		}
		Mark.Layout->SetScale(Geometry.Scale);
		Mark.Layout->SetWrappingWidth(FMath::Max(0.0f, Wrap));
		Mark.Layout->SetJustification(GetJustification(Text));
		Mark.Layout->SetVisibleRegion(FVector2D(Geometry.GetLocalSize()), FVector2D::ZeroVector);
		Mark.Layout->UpdateIfNeeded();
		return *Mark.Layout;
	}

	FVector2D ComputeDesiredSize(float LayoutScale) const override
	{
		if (!bFiltered)
		{
			return SVerticalBox::ComputeDesiredSize(LayoutScale);
		}
		FVector2D Size = FVector2D::ZeroVector;
		ForEachShown([&Size](const SBoxPanel::FSlot& ChildSlot, const TSharedRef<SWidget>& Child, EVisibility)
		{
			const FMargin Padding = ChildSlot.GetPadding();
			Size.X = FMath::Max(Size.X, Child->GetDesiredSize().X + Padding.GetTotalSpaceAlong<Orient_Horizontal>());
			Size.Y += Child->GetDesiredSize().Y + Padding.GetTotalSpaceAlong<Orient_Vertical>();
		});
		return Size;
	}

	bool CustomPrepass(float LayoutScale) override
	{
		if (!bFiltered)
		{
			return true;
		}
		// Only what shows is measured: a search has every page's rows here, some hundreds.
		ForEachShown([LayoutScale](const SBoxPanel::FSlot&, const TSharedRef<SWidget>& Child, EVisibility)
		{
			Child->SlatePrepass(LayoutScale);
		});
		return false;
	}

	template<typename FunctionType>
	void ForEachShown(const FunctionType& Function) const
	{
		for (const int32 Index : Shown)
		{
			if (!Children.IsValidIndex(Index))
			{
				continue;
			}
			const TSharedRef<SWidget>& Child = Children[Index].GetWidget();
			const EVisibility ChildVisibility = Child->GetVisibility();
			if (ChildVisibility != EVisibility::Collapsed)
			{
				Function(Children[Index], Child, ChildVisibility);
			}
		}
	}

	TArray<int32> Shown;
	bool bFiltered = false;
	bool bTakesKeyboard = false;
	TArray<FAcSettingsPlacedMarks> Marks;
	FLinearColor MarkColor = FLinearColor::Transparent;
};

void UAcSettingsPageBox::ShowOnly(TConstArrayView<int32> Children)
{
	if (bFiltered && Shown == TArray<int32>(Children))
	{
		return;
	}
	Shown = Children;
	bFiltered = true;
	if (PageBox)
	{
		PageBox->SetShown(Shown, bFiltered);
	}
}

void UAcSettingsPageBox::ShowAll()
{
	if (!bFiltered)
	{
		return;
	}
	Shown.Reset();
	bFiltered = false;
	if (PageBox)
	{
		PageBox->SetShown(Shown, bFiltered);
	}
}

void UAcSettingsPageBox::SetMarks(TArray<FAcSettingsTextMarks> InMarks, const FLinearColor& Color)
{
	static FSlateColorBrush Plate(FLinearColor::White);
	const auto MarkLabels = [this](bool bMark)
	{
		for (const FAcSettingsTextMarks& Mark : Marks)
		{
			if (const UButton* const Button = Mark.Text.IsValid() ? FindButton(*Mark.Text) : nullptr)
			{
				HighlightLabel(*Mark.Text, *Button, bMark ? &Mark : nullptr, &Plate);
			}
		}
	};
	MarkLabels(false);
	Marks = MoveTemp(InMarks);
	MarkColor = Color;
	// The highlight draws in its brush's own color.
	Plate.TintColor = FSlateColor(Color);
	MarkLabels(true);
	if (PageBox)
	{
		PageBox->SetMarks(Marks, MarkColor);
	}
}

void UAcSettingsPageBox::SetTakesKeyboard(bool bInTakesKeyboard)
{
	bTakesKeyboard = bInTakesKeyboard;
	if (PageBox)
	{
		PageBox->SetTakesKeyboard(bTakesKeyboard);
	}
}

TArray<UWidget*> UAcSettingsPageBox::GetShownChildren() const
{
	if (!bFiltered)
	{
		return GetAllChildren();
	}
	TArray<UWidget*> Widgets;
	for (const int32 Index : Shown)
	{
		if (UWidget* Child = GetChildAt(Index))
		{
			Widgets.Add(Child);
		}
	}
	return Widgets;
}

void UAcSettingsPageBox::OnSlotRemoved(UPanelSlot* InSlot)
{
	ShowAll();
	Super::OnSlotRemoved(InSlot);
}

TSharedRef<SWidget> UAcSettingsPageBox::RebuildWidget()
{
	PageBox = SNew(SAcSettingsPageBox);
	MyVerticalBox = PageBox;
	for (UPanelSlot* PanelSlot : Slots)
	{
		if (UVerticalBoxSlot* TypedSlot = Cast<UVerticalBoxSlot>(PanelSlot))
		{
			TypedSlot->Parent = this;
			TypedSlot->BuildSlot(PageBox.ToSharedRef());
		}
	}
	PageBox->SetShown(Shown, bFiltered);
	PageBox->SetTakesKeyboard(bTakesKeyboard);
	PageBox->SetMarks(Marks, MarkColor);
	return PageBox.ToSharedRef();
}

void UAcSettingsPageBox::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	PageBox.Reset();
}
