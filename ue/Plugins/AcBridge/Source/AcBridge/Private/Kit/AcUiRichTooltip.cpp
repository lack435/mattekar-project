#include "Kit/AcUiRichTooltip.h"

#include "AcTextStyle.h"
#include "AcUiTheme.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Engine/Texture2D.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Materials/MaterialInterface.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateBrush.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

FAcUiRichTooltipContent& FAcUiRichTooltipContent::AddTitle(const FText& Text)
{
	Lines.Add({EAcUiRichTooltipLineKind::Title, Text, FText::GetEmpty(), EAcUiTone::Normal});
	return *this;
}

FAcUiRichTooltipContent& FAcUiRichTooltipContent::AddSubtitle(const FText& Text)
{
	Lines.Add({EAcUiRichTooltipLineKind::Subtitle, Text, FText::GetEmpty(), EAcUiTone::Muted});
	return *this;
}

FAcUiRichTooltipContent& FAcUiRichTooltipContent::AddSection(const FText& Text)
{
	Lines.Add({EAcUiRichTooltipLineKind::Section, Text, FText::GetEmpty(), EAcUiTone::Normal});
	return *this;
}

FAcUiRichTooltipContent& FAcUiRichTooltipContent::AddRow(const FText& Label, const FText& Value, EAcUiTone Tone,
	UTexture2D* Icon, UMaterialInterface* IconRim)
{
	FAcUiRichTooltipLine& Line = Lines.Add_GetRef({EAcUiRichTooltipLineKind::Row, Label, Value, Tone, Icon});
	Line.IconRim = Icon ? IconRim : nullptr;
	return *this;
}

FAcUiRichTooltipContent& FAcUiRichTooltipContent::AddNote(const FText& Text, EAcUiTone Tone, const FText& Emphasis)
{
	Lines.Add({EAcUiRichTooltipLineKind::Note, Text, FText::GetEmpty(), Tone, nullptr, Emphasis});
	return *this;
}

FAcUiRichTooltipContent& FAcUiRichTooltipContent::AddBadges(const TArray<FAcUiRichTooltipBadge>& Badges)
{
	if (!Badges.IsEmpty())
	{
		FAcUiRichTooltipLine Line{EAcUiRichTooltipLineKind::Badges, FText::GetEmpty(), FText::GetEmpty(), EAcUiTone::Normal};
		Line.Badges = Badges;
		Lines.Add(MoveTemp(Line));
	}
	return *this;
}

FAcUiRichTooltipContent& FAcUiRichTooltipContent::AddSeparator()
{
	if (!Lines.IsEmpty() && Lines.Last().Kind != EAcUiRichTooltipLineKind::Separator)
	{
		Lines.Add({EAcUiRichTooltipLineKind::Separator, FText::GetEmpty(), FText::GetEmpty(), EAcUiTone::Normal});
	}
	return *this;
}

FAcUiRichTooltipContent& FAcUiRichTooltipContent::AddColumnBreak()
{
	if (!Lines.IsEmpty() && Lines.Last().Kind == EAcUiRichTooltipLineKind::Separator)
	{
		Lines.Pop();
	}
	if (!Lines.IsEmpty() && Lines.Last().Kind != EAcUiRichTooltipLineKind::ColumnBreak)
	{
		Lines.Add({EAcUiRichTooltipLineKind::ColumnBreak, FText::GetEmpty(), FText::GetEmpty(), EAcUiTone::Normal});
	}
	return *this;
}

FText FAcUiRichTooltipContent::ToText() const
{
	TArray<FString> Out;
	for (const FAcUiRichTooltipLine& Line : Lines)
	{
		if (Line.Kind == EAcUiRichTooltipLineKind::Separator || Line.Kind == EAcUiRichTooltipLineKind::ColumnBreak)
		{
			continue;
		}
		if (Line.Kind == EAcUiRichTooltipLineKind::Badges)
		{
			// A badge's words are its label, never drawn but read.
			TArray<FString> Labels;
			for (const FAcUiRichTooltipBadge& Badge : Line.Badges)
			{
				Labels.Add(Badge.Label.ToString());
			}
			Out.Add(FString::Join(Labels, TEXT(", ")));
			continue;
		}
		Out.Add(Line.Kind == EAcUiRichTooltipLineKind::Row && !Line.Value.IsEmpty()
			? FText::Format(LOCTEXT("RichTooltipRowText", "{0}: {1}"), Line.Text, Line.Value).ToString()
			: Line.Text.ToString());
	}
	return FText::FromString(FString::Join(Out, TEXT("\n")));
}

/** The face a line of Kind is set in (RebuildLines'). */
static FSlateFontInfo RichTooltipLineFont(EAcUiRichTooltipLineKind Kind)
{
	return Kind == EAcUiRichTooltipLineKind::Title
		? AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud, AcUiKitMetrics::RichTooltipTitleSize)
		: AcTextStyle::Font(AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud);
}

static TSharedPtr<FSlateFontMeasure> RichTooltipFontMeasure()
{
	return FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer() != nullptr
		? FSlateApplication::Get().GetRenderer()->GetFontMeasureService() : TSharedPtr<FSlateFontMeasure>();
}

/** One wrapped line's height in Font: the font's own, else (no renderer) a near estimate from its size. */
static float RichTooltipFontLineHeight(const FSlateFontInfo& Font)
{
	const TSharedPtr<FSlateFontMeasure> Measure = RichTooltipFontMeasure();
	return Measure.IsValid() ? static_cast<float>(Measure->GetMaxCharacterHeight(Font)) : Font.Size * 1.6f;
}

static float RichTooltipTextWidth(const FString& Text, const FSlateFontInfo& Font)
{
	const TSharedPtr<FSlateFontMeasure> Measure = RichTooltipFontMeasure();
	return Measure.IsValid() ? static_cast<float>(Measure->Measure(Text, Font).X) : Text.Len() * Font.Size * 0.62f;
}

/**
 * How many lines Text wraps to at Width in Font, words kept whole as the text block keeps them (a
 * word wider than the width breaks inside it); an explicit line break starts a line.
 */
static int32 RichTooltipWrappedLines(const FString& Text, const FSlateFontInfo& Font, float Width)
{
	TArray<FString> Paragraphs;
	Text.ParseIntoArray(Paragraphs, TEXT("\n"), false);
	if (Width <= 1.0f || Paragraphs.IsEmpty())
	{
		return FMath::Max(1, Paragraphs.Num());
	}
	const float Space = RichTooltipTextWidth(TEXT(" "), Font);
	int32 Lines = 0;
	for (const FString& Paragraph : Paragraphs)
	{
		TArray<FString> Words;
		Paragraph.ParseIntoArrayWS(Words);
		++Lines;
		float Current = 0.0f;
		for (const FString& Word : Words)
		{
			const float WordWidth = RichTooltipTextWidth(Word, Font);
			if (Current > 0.0f && Current + Space + WordWidth <= Width)
			{
				Current += Space + WordWidth;
				continue;
			}
			if (Current > 0.0f)
			{
				++Lines;
			}
			const int32 Breaks = FMath::FloorToInt32(WordWidth / Width);
			Lines += Breaks;
			Current = WordWidth - Breaks * Width;
		}
	}
	return Lines;
}

float UAcUiRichTooltip::GetDefaultColumnWidth()
{
	return AcUiKitMetrics::RichTooltipMaxWidth * FMath::Max(0.1f, AcUiPresentation::GetTextScale());
}

float UAcUiRichTooltip::GetColumnSpacing()
{
	return AcUiKitMetrics::RichTooltipColumnSpacing * FMath::Max(0.1f, AcUiPresentation::GetTextScale());
}

float UAcUiRichTooltip::MeasureLineHeight(const FAcUiRichTooltipLine& Line, float ColumnWidth)
{
	const FSlateFontInfo Font = RichTooltipLineFont(Line.Kind);
	const float LineHeight = RichTooltipFontLineHeight(Font);
	const float Gaps = 2.0f * AcUiKitMetrics::RichTooltipLineGap;
	switch (Line.Kind)
	{
	case EAcUiRichTooltipLineKind::ColumnBreak:
		return 0.0f;
	case EAcUiRichTooltipLineKind::Separator:
		return 1.0f + AcUiKitMetrics::RichTooltipSectionGap;
	case EAcUiRichTooltipLineKind::Row:
	{
		const float IconSide = Line.Icon != nullptr
			? AcUiKitMetrics::RichTooltipIconSize * FMath::Max(0.1f, AcUiPresentation::GetTextScale()) : 0.0f;
		return FMath::Max(LineHeight, IconSide) + Gaps;
	}
	case EAcUiRichTooltipLineKind::Badges:
		return AcUiKitMetrics::RichTooltipBadgeSize * FMath::Max(0.1f, AcUiPresentation::GetTextScale()) + Gaps;
	case EAcUiRichTooltipLineKind::Section:
		return RichTooltipWrappedLines(Line.Text.ToString(), Font, ColumnWidth) * LineHeight +
			AcUiKitMetrics::RichTooltipSectionGap + AcUiKitMetrics::RichTooltipLineGap;
	default:
		return RichTooltipWrappedLines(Line.Text.ToString(), Font, ColumnWidth) * LineHeight + Gaps;
	}
}

FVector2f UAcUiRichTooltip::SplitRowWidths(float Room, float LabelWidth, float ValueWidth)
{
	const float Half = FMath::Max(0.0f, Room) * 0.5f;
	// Room to spare: the measure is at scale 1, and the text laid out at the screen's DPI rounds each glyph's advance,
	// which wrapped "Mana cost" in a box its measure said it fit.
	const auto Need = [](float Width) { return FMath::CeilToFloat(FMath::Max(0.0f, Width) * 1.05f) + 4.0f; };
	const float Label = Need(LabelWidth);
	const float Value = Need(ValueWidth);
	if (Label + Value <= Room || Label <= Half)
	{
		// Both fit, or the label does in its half: it takes what it needs and the value the rest.
		return FVector2f(Label, Room - Label);
	}
	if (Value <= Half)
	{
		return FVector2f(Room - Value, Value);
	}
	return FVector2f(Half, Half);
}

FText UAcUiRichTooltip::ShortenNote(const FText& Text, int32 MaxLines, float ColumnWidth)
{
	const FSlateFontInfo Font = RichTooltipLineFont(EAcUiRichTooltipLineKind::Note);
	const FString Whole = Text.ToString();
	if (MaxLines <= 0 || RichTooltipWrappedLines(Whole, Font, ColumnWidth) <= MaxLines)
	{
		return Text;
	}
	TArray<FString> Words;
	Whole.ParseIntoArrayWS(Words);
	// The most words that still fit with the mark after them.
	const auto Prefix = [&Words](int32 Count)
	{
		TArray<FString> Kept(Words.GetData(), Count);
		FString Out = FString::Join(Kept, TEXT(" "));
		while (!Out.IsEmpty() && (Out.EndsWith(TEXT(",")) || Out.EndsWith(TEXT(".")) || Out.EndsWith(TEXT(";"))))
		{
			Out.LeftChopInline(1);
		}
		return Out + TEXT("...");
	};
	int32 Low = 0;
	int32 High = Words.Num() - 1;
	while (Low < High)
	{
		const int32 Mid = (Low + High + 1) / 2;
		if (RichTooltipWrappedLines(Prefix(Mid), Font, ColumnWidth) <= MaxLines)
		{
			Low = Mid;
		}
		else
		{
			High = Mid - 1;
		}
	}
	return FText::FromString(Prefix(FMath::Max(1, Low)));
}

UAcUiRichTooltip::UAcUiRichTooltip(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// A tooltip is read, never pressed: the pointer passes through it.
	SetVisibilityInternal(ESlateVisibility::HitTestInvisible);
}

void UAcUiRichTooltip::SetContent(const FAcUiRichTooltipContent& InContent)
{
	if (InContent == Content && MyBox.IsValid())
	{
		return;
	}
	Content = InContent;
	RebuildLines();
}

void UAcUiRichTooltip::SetFillsWidth(bool bInFillsWidth)
{
	if (bFillsWidth != bInFillsWidth)
	{
		bFillsWidth = bInFillsWidth;
		RebuildLines();
	}
}

bool UAcUiRichTooltip::SetFillWidth(float Width)
{
	const float Whole = FMath::Max(0.0f, FMath::FloorToFloat(Width));
	if (FMath::IsNearlyEqual(FillWidth, Whole, 0.5f))
	{
		return false;
	}
	FillWidth = Whole;
	if (bFillsWidth)
	{
		RebuildLines();
	}
	return bFillsWidth;
}

TSharedRef<SWidget> UAcUiRichTooltip::RebuildWidget()
{
	MyBox = SNew(SBox);
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload lay the lines out again (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { RebuildLines(); });
	}
	RebuildLines();
	return MyBox.ToSharedRef();
}

void UAcUiRichTooltip::RebuildLines()
{
	if (!MyBox.IsValid())
	{
		return;
	}
	using AcTextStyle::EAcPaletteRole;
	using AcTextStyle::EAcTextRole;
	using AcTextStyle::EAcTextSurface;
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const float TextScale = FMath::Max(0.1f, AcUiPresentation::GetTextScale());
	const auto Palette = [bHighContrast](EAcPaletteRole Role) { return AcTextStyle::PaletteColor(Role, bHighContrast); };
	const FSlateFontInfo TitleFont = AcTextStyle::Font(EAcTextRole::Body, EAcTextSurface::Hud,
		AcUiKitMetrics::RichTooltipTitleSize);
	const FSlateFontInfo CaptionFont = AcTextStyle::Font(EAcTextRole::Caption, EAcTextSurface::Hud);
	// A fixed measure, not AutoWrapText: a tooltip is measured before it has a width to wrap at. One that
	// fills a frame of a set width wraps at that width instead. A builder may narrow it (#2238).
	const float WrapAt = (Content.ColumnMeasure > 0.0f ? Content.ColumnMeasure : AcUiKitMetrics::RichTooltipMaxWidth) *
		TextScale;
	const float ColumnMinWidth = FMath::Min(AcUiKitMetrics::RichTooltipMinWidth * TextScale, WrapAt);
	// Filling a frame, the lines wrap at the width it is laid out at once that is known (SetFillWidth: one column
	// only), else at their last paint's.
	const bool bKnownFill = bFillsWidth && FillWidth >= 1.0f && !Content.Lines.ContainsByPredicate(
		[](const FAcUiRichTooltipLine& Line) { return Line.Kind == EAcUiRichTooltipLineKind::ColumnBreak; });
	const float LineWrapAt = !bFillsWidth ? WrapAt : bKnownFill ? FillWidth : 0.0f;
	FLinearColor Rule = Palette(EAcPaletteRole::Accent);
	Rule.A *= AcUiKitMetrics::RichTooltipRuleAlpha;

	const float IconSide = AcUiKitMetrics::RichTooltipIconSize * TextScale;
	IconBrushes.Reset();
	// Each column is as wide as a one-column tooltip; a column break starts the next beside it.
	TSharedRef<SHorizontalBox> Columns = SNew(SHorizontalBox);
	TSharedPtr<SVerticalBox> Stack;
	const bool bFill = bFillsWidth;
	auto StartColumn = [&Columns, &Stack, WrapAt, ColumnMinWidth, TextScale, bFill]()
	{
		Stack = SNew(SVerticalBox);
		const FMargin Spacing(Columns->NumSlots() > 0 ? AcUiKitMetrics::RichTooltipColumnSpacing * TextScale : 0.0f,
			0.0f, 0.0f, 0.0f);
		if (bFill)
		{
			// Filling its frame: the frame sets the width, so the column takes all of it.
			Columns->AddSlot().FillWidth(1.0f).Padding(Spacing)[Stack.ToSharedRef()];
			return;
		}
		Columns->AddSlot()
			.AutoWidth()
			.Padding(Spacing)
			[
				SNew(SBox)
				.MinDesiredWidth(ColumnMinWidth)
				.MaxDesiredWidth(WrapAt)
				[
					Stack.ToSharedRef()
				]
			];
	};
	StartColumn();
	for (const FAcUiRichTooltipLine& Line : Content.Lines)
	{
		if (Line.Kind == EAcUiRichTooltipLineKind::ColumnBreak)
		{
			StartColumn();
			continue;
		}
		const FSlateColor ToneColor(AcUiKitStyle::ToneColor(Line.Tone, bHighContrast));
		TSharedPtr<SWidget> Built;
		FMargin Padding(0.0f, AcUiKitMetrics::RichTooltipLineGap);
		switch (Line.Kind)
		{
		case EAcUiRichTooltipLineKind::Title:
			Built = SNew(STextBlock).Text(Line.Text).Font(TitleFont).WrapTextAt(LineWrapAt).AutoWrapText(bFillsWidth)
				.ColorAndOpacity(FSlateColor(Palette(EAcPaletteRole::Text)));
			break;
		case EAcUiRichTooltipLineKind::Subtitle:
			Built = SNew(STextBlock).Text(Line.Text).Font(CaptionFont).WrapTextAt(LineWrapAt).AutoWrapText(bFillsWidth)
				.ColorAndOpacity(FSlateColor(Palette(EAcPaletteRole::TextMuted)));
			break;
		case EAcUiRichTooltipLineKind::Section:
			Padding.Top = AcUiKitMetrics::RichTooltipSectionGap;
			Built = SNew(STextBlock).Text(Line.Text).Font(CaptionFont).WrapTextAt(LineWrapAt).AutoWrapText(bFillsWidth)
				.ColorAndOpacity(FSlateColor(Palette(EAcPaletteRole::Accent)));
			break;
		case EAcUiRichTooltipLineKind::Note:
			if (Line.Emphasis.IsEmpty())
			{
				Built = SNew(STextBlock).Text(Line.Text).Font(CaptionFont).WrapTextAt(LineWrapAt).AutoWrapText(bFillsWidth)
					.ColorAndOpacity(ToneColor);
				break;
			}
			{
				// The emphasised words are the text block's highlight, drawn in the accent with no shape behind
				// them; the rest takes the tone as the foreground (a highlight only recolours foreground text).
				static const FSlateNoResource NoHighlightShape;
				Built = SNew(SBorder).BorderImage(&NoHighlightShape).Padding(0.0f).ForegroundColor(ToneColor)
					[
						SNew(STextBlock).Text(Line.Text).Font(CaptionFont).WrapTextAt(LineWrapAt).AutoWrapText(bFillsWidth)
						.ColorAndOpacity(FSlateColor::UseForeground())
						.HighlightText(Line.Emphasis)
						.HighlightColor(Palette(EAcPaletteRole::Accent))
						.HighlightShape(&NoHighlightShape)
					];
			}
			break;
		case EAcUiRichTooltipLineKind::Badges:
		{
			// Each badge: its layers over each other, each in its theme token's colour, an icon gap apart.
			const float BadgeSide = AcUiKitMetrics::RichTooltipBadgeSize * TextScale;
			const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
			TSharedRef<SHorizontalBox> Strip = SNew(SHorizontalBox);
			const auto AddBrush = [this, BadgeSide](UTexture2D* Texture)
			{
				TSharedPtr<FSlateBrush> Brush = MakeShared<FSlateBrush>();
				Brush->SetResourceObject(Texture);
				Brush->ImageSize = FVector2D(BadgeSide, BadgeSide);
				IconBrushes.Add(Brush);
				return Brush.Get();
			};
			for (int32 Index = 0; Index < Line.Badges.Num(); ++Index)
			{
				const FAcUiRichTooltipBadge& Badge = Line.Badges[Index];
				TSharedRef<SOverlay> Layers = SNew(SOverlay);
				for (const FAcUiRichTooltipBadgeLayer& Layer : Badge.Layers)
				{
					if (Layer.Texture == nullptr)
					{
						continue;
					}
					const FLinearColor Tint = Layer.ColorToken.IsNone() || !Theme->Find(Layer.ColorToken, bHighContrast)
						? Palette(EAcPaletteRole::Text) : Theme->Get(Layer.ColorToken, bHighContrast);
					Layers->AddSlot()[SNew(SImage).Image(AddBrush(Layer.Texture)).ColorAndOpacity(FSlateColor(Tint))];
				}
#if WITH_ACCESSIBILITY
				Layers->SetAccessibleBehavior(EAccessibleBehavior::Custom, Badge.Label);
#endif
				Strip->AddSlot()
					.AutoWidth()
					.Padding(FMargin(0.0f, 0.0f, Index + 1 < Line.Badges.Num() ? AcUiKitMetrics::RichTooltipIconGap * TextScale : 0.0f, 0.0f))
					[
						SNew(SBox).WidthOverride(BadgeSide).HeightOverride(BadgeSide)[Layers]
					];
			}
			Built = Strip;
			break;
		}
		case EAcUiRichTooltipLineKind::Separator:
			Padding = FMargin(0.0f, AcUiKitMetrics::RichTooltipSectionGap * 0.5f);
			Built = SNew(SBox).HeightOverride(1.0f)
				[
					SNew(SImage).Image(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush"))).ColorAndOpacity(FSlateColor(Rule))
				];
			break;
		case EAcUiRichTooltipLineKind::Row:
		default:
		{
			TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
			if (Line.Icon != nullptr)
			{
				TSharedPtr<FSlateBrush> Brush = MakeShared<FSlateBrush>();
				Brush->SetResourceObject(Line.Icon);
				Brush->ImageSize = FVector2D(IconSide, IconSide);
				IconBrushes.Add(Brush);
				TSharedRef<SOverlay> IconLayers = SNew(SOverlay);
				if (Line.IconRim != nullptr)
				{
					TSharedPtr<FSlateBrush> RimBrush = MakeShared<FSlateBrush>();
					RimBrush->SetResourceObject(Line.IconRim);
					RimBrush->ImageSize = FVector2D(IconSide, IconSide);
					IconBrushes.Add(RimBrush);
					// A rim that reaches past the icon's edge draws its material's Expand times the icon, centred.
					float Expand = 1.0f;
					Line.IconRim->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Expand")), Expand);
					IconLayers->AddSlot()
					[
						SNew(SImage)
						.Image(RimBrush.Get())
						.RenderTransform(FSlateRenderTransform(FScale2D(FMath::Max(1.0f, Expand))))
						.RenderTransformPivot(FVector2D(0.5, 0.5))
					];
				}
				IconLayers->AddSlot()[SNew(SImage).Image(Brush.Get())];
				Row->AddSlot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(FMargin(0.0f, 0.0f, AcUiKitMetrics::RichTooltipIconGap * TextScale, 0.0f))
					[
						SNew(SBox).WidthOverride(IconSide).HeightOverride(IconSide)
						[
							IconLayers
						]
					];
			}
			// A known fill width: the label takes what the icon leaves, shared with a value (SplitRowWidths).
			const bool bSplit = bFillsWidth && !Line.Value.IsEmpty();
			const float RowRoom = FillWidth -
				(Line.Icon ? IconSide + AcUiKitMetrics::RichTooltipIconGap * TextScale : 0.0f);
			const float SplitRoom = RowRoom - AcUiKitMetrics::RichTooltipColumnGap;
			FVector2f Widths(SplitRoom * 0.5f, SplitRoom * 0.5f);
			if (bSplit && bKnownFill)
			{
				Widths = SplitRowWidths(SplitRoom, RichTooltipTextWidth(Line.Text.ToString(), CaptionFont),
					RichTooltipTextWidth(Line.Value.ToString(), CaptionFont));
			}
			const auto WrapWidth = [bKnownFill](float Width)
			{
				return !bKnownFill ? 0.0f : FMath::Max(1.0f, FMath::FloorToFloat(Width));
			};
			Row->AddSlot()
				.FillWidth(bSplit ? FMath::Max(1.0f, Widths.X) : 1.0f)
				.VAlign(VAlign_Top)
				[
					SNew(STextBlock).Text(Line.Text).Font(CaptionFont).AutoWrapText(bFillsWidth)
					.WrapTextAt(WrapWidth(bSplit ? Widths.X : RowRoom))
					.ColorAndOpacity(FSlateColor(Palette(EAcPaletteRole::TextMuted)))
				];
			if (bSplit)
			{
				// In a frame of a set width the label and the value share it, each taking what it needs while both
				// fit (#7751: "Bludgeoning" and "Above average (528)" stay one line), so a long label never pushes a
				// long value off the edge (Text Scale 1.5). Fill weights in proportion to the widths split it exactly.
				Row->AddSlot()
					.FillWidth(FMath::Max(1.0f, Widths.Y))
					.VAlign(VAlign_Top)
					.Padding(FMargin(AcUiKitMetrics::RichTooltipColumnGap, 0.0f, 0.0f, 0.0f))
					[
						SNew(STextBlock).Text(Line.Value).Font(CaptionFont).ColorAndOpacity(ToneColor)
						.AutoWrapText(true).WrapTextAt(WrapWidth(Widths.Y)).Justification(ETextJustify::Right)
					];
			}
			else
			{
				Row->AddSlot()
					.AutoWidth()
					.VAlign(VAlign_Top)
					.Padding(FMargin(AcUiKitMetrics::RichTooltipColumnGap, 0.0f, 0.0f, 0.0f))
					[
						SNew(STextBlock).Text(Line.Value).Font(CaptionFont).ColorAndOpacity(ToneColor)
					];
			}
			Built = Row;
			break;
		}
		}
		// A badge line sits at the line's end, where a row's value does.
		Stack->AddSlot().AutoHeight().Padding(Padding)
			.HAlign(Line.Kind == EAcUiRichTooltipLineKind::Badges ? HAlign_Right : HAlign_Fill)[Built.ToSharedRef()];
	}
	// The columns bound their own widths; the box only keeps a lone short column readable.
	MyBox->SetMinDesiredWidth(bFillsWidth ? FOptionalSize() : FOptionalSize(ColumnMinWidth));
	MyBox->SetMaxDesiredWidth(FOptionalSize());
	MyBox->SetContent(Columns);
}

void UAcUiRichTooltip::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	RebuildLines();
}

void UAcUiRichTooltip::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	MyBox.Reset();
}

#if WITH_EDITOR
const FText UAcUiRichTooltip::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
