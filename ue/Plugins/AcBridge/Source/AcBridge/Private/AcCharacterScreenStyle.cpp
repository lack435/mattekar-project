#include "AcCharacterScreenStyle.h"

#include "AcCharacterScreenScrim.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiLevelFrame.h"
#include "MattekarPlayerSettings.h"

#include "Blueprint/WidgetTree.h"
#include "Brushes/SlateDynamicImageBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Containers/StringView.h"
#include "Misc/Char.h"

FString AcCharacterScreenStyle::TidyWords(const FString& Passage)
{
	const auto IsWordPart = [](TCHAR Character) { return FChar::IsAlpha(Character) || Character == TEXT('\'') || Character == 0x2019; };
	FString Tidy;
	Tidy.Reserve(Passage.Len());
	for (int32 Index = 0; Index < Passage.Len();)
	{
		if (!FChar::IsAlpha(Passage[Index]))
		{
			if (Passage[Index] != TEXT(' ') || !Tidy.EndsWith(TEXT(" ")))
			{
				Tidy.AppendChar(Passage[Index]);
			}
			++Index;
			continue;
		}
		int32 End = Index;
		int32 Capitals = 0;
		bool bNumeral = true;
		bool bAllCapitals = true;
		for (; End < Passage.Len() && IsWordPart(Passage[End]); ++End)
		{
			const TCHAR Character = Passage[End];
			Capitals += FChar::IsUpper(Character) ? 1 : 0;
			bAllCapitals &= !FChar::IsLower(Character);
			int32 Found = INDEX_NONE;
			bNumeral &= FStringView(TEXT("IVXLCDM")).FindChar(Character, Found);
		}
		FString Word = Passage.Mid(Index, End - Index);
		// Two letters are initials, and a king keeps his numeral.
		if (bAllCapitals && Capitals > 2 && !bNumeral)
		{
			Word = Word.Left(1) + Word.Mid(1).ToLower();
		}
		Tidy += Word;
		Index = End;
	}
	return Tidy;
}

float AcCharacterScreenStyle::MarginFor(const FVector2D& ViewSize)
{
	return ViewSize.X < 1400.0 || ViewSize.Y < 760.0 ? SmallMargin : Margin;
}

float AcCharacterScreenStyle::PanelWidthFor(const FVector2D& ViewSize)
{
	const float Wanted = PanelWidth * FMath::Clamp(AcUiPresentation::GetTextScale(), 1.0f, 1.3f);
	return FMath::Max(PanelMinimumWidth, FMath::Min(Wanted, static_cast<float>(ViewSize.X) * 0.34f));
}

AcCharacterScreenStyle::FColumns AcCharacterScreenStyle::FindColumns(const FVector2D& ViewSize, const FVector2D& Utilities,
	bool bPanel)
{
	FColumns Columns;
	Columns.Edge = MarginFor(ViewSize);
	Columns.PanelWidth = PanelWidthFor(ViewSize);
	const float Edge = Columns.Edge;
	const float Free = static_cast<float>(ViewSize.X) - (bPanel ? Edge + Columns.PanelWidth : 0.0f);
	// The name keeps clear of the quiet actions beside it: in a narrow view it moves off the middle, the figure over
	// it, and with no room beside them it goes above them instead. Reserve at least TipWidth beside a panel so showing
	// or hiding a bottom-left notice or tip never shifts the figure horizontally (#9909).
	static constexpr float WidestCentre = 640.0f;
	static constexpr float NarrowestCentre = 440.0f;
	static constexpr float SmallestCentre = PrimaryWidth + 40.0f;
	const float QuietWidth = TipWidth * FMath::Max(1.0f, AcUiPresentation::GetTextScale());
	const float UtilitiesWidth = bPanel ? FMath::Max(static_cast<float>(Utilities.X), QuietWidth)
		: static_cast<float>(Utilities.X);
	const float Room = Free - Edge - UtilitiesWidth - 40.0f;
	const float Beside = Edge + UtilitiesWidth + 20.0f;
	Columns.Centre = Free * 0.5f;
	Columns.CentreWidth = FMath::Min(WidestCentre, 2.0f * (Columns.Centre - Beside));
	// With no panel it never leaves the middle.
	Columns.bLifted = (bPanel ? Room : Columns.CentreWidth) < SmallestCentre;
	if (Columns.bLifted)
	{
		Columns.CentreWidth = FMath::Min(WidestCentre, Free - Edge * 2.0f);
	}
	else if (bPanel && Columns.CentreWidth < NarrowestCentre)
	{
		Columns.CentreWidth = FMath::Min(NarrowestCentre, Room);
		Columns.Centre = Beside + Columns.CentreWidth * 0.5f;
	}
	return Columns;
}

static void PaintCharacterScreenPanel(UBorder& Panel, bool bInUse = false)
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	FSlateBrush Brush;
	Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
	Brush.TintColor = FSlateColor(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Panel, bHighContrast ? 1.0f : 0.84f));
	Brush.OutlineSettings.Color = FSlateColor(
		AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, bHighContrast || bInUse ? 1.0f : 0.22f));
	Brush.OutlineSettings.Width = bInUse ? 2.0f : 1.0f;
	Brush.OutlineSettings.CornerRadii = FVector4(4.0f, 4.0f, 4.0f, 4.0f);
	Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
	Panel.SetBrush(Brush);
}

void AcCharacterScreenStyle::PaintPanel(UBorder& Panel, bool bInUse)
{
	PaintCharacterScreenPanel(Panel, bInUse);
}

void AcCharacterScreenStyle::PaintVeil(UBorder& Veil)
{
	FSlateBrush Brush;
	Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
	Brush.TintColor = FSlateColor(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Panel, 1.0f));
	Brush.OutlineSettings.CornerRadii = FVector4(4.0f, 4.0f, 4.0f, 4.0f);
	Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
	Veil.SetBrush(Brush);
}

UBorder* AcCharacterScreenStyle::MakePanel(UWidgetTree& Tree, FName Name)
{
	UBorder* Panel = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), Name);
	Panel->SetPadding(FMargin(PanelPadding));
	PaintCharacterScreenPanel(*Panel);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(Panel, [Panel]()
	{
		// Its edge says whether it is in use, and stays so.
		PaintCharacterScreenPanel(*Panel, Panel->Background.OutlineSettings.Width > 1.0f);
	});
	return Panel;
}

UVerticalBox* AcCharacterScreenStyle::MakeHeading(UWidgetTree& Tree, FName Name, const FText& Title, UTextBlock*& OutNote)
{
	const FString Stem = Name.ToString();
	UVerticalBox* Heading = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), Name);
	UHorizontalBox* Line = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), FName(Stem + TEXT("Line")));
	UTextBlock* TitleText = AcTextStyle::MakeText(&Tree, FName(Stem + TEXT("Title")), Title,
		AcTextStyle::EAcTextRole::WindowTitle, AcTextStyle::EAcTextSurface::Shell, HeadingSize);
	UHorizontalBoxSlot* TitleSlot = Line->AddChildToHorizontalBox(TitleText);
	TitleSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	TitleSlot->SetVerticalAlignment(VAlign_Bottom);
	OutNote = AcTextStyle::MakeText(&Tree, FName(Stem + TEXT("Note")), FText(),
		AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Shell, CaptionSize);
	OutNote->SetAutoWrapText(false);
	AcTextStyle::RegisterTextColor(OutNote, AcTextStyle::EAcPaletteRole::TextMuted);
	UHorizontalBoxSlot* NoteSlot = Line->AddChildToHorizontalBox(OutNote);
	NoteSlot->SetVerticalAlignment(VAlign_Bottom);
	NoteSlot->SetPadding(FMargin(12.0f, 0.0f, 0.0f, 3.0f));
	Heading->AddChildToVerticalBox(Line)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 8.0f));
	UBorder* Rule = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), FName(Stem + TEXT("Rule")));
	Rule->SetPadding(FMargin(0.0f));
	AcTextStyle::RegisterBrushColor(Rule, AcTextStyle::EAcPaletteRole::Accent, 0.35f);
	USizeBox* RuleHeight = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(Stem + TEXT("RuleHeight")));
	RuleHeight->SetHeightOverride(1.0f);
	Rule->SetContent(RuleHeight);
	Heading->AddChildToVerticalBox(Rule);
	return Heading;
}

void AcCharacterScreenStyle::ShadeOverScene(UTextBlock& Text)
{
	Text.SetShadowOffset(FVector2D(0.0, 1.5));
	Text.SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.75f));
}

UWidget* AcCharacterScreenStyle::ShadeBehind(UWidgetTree& Tree, UWidget& Content, float Strength,
	EAcCharacterScreenEdge Shape)
{
	const FString Stem = Content.GetName();
	UOverlay* Stack = Tree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), FName(Stem + TEXT("Shaded")));
	Stack->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	UOverlaySlot* ShadeSlot = Stack->AddChildToOverlay(
		MakeScrim(Tree, FName(Stem + TEXT("Shade")), Shape, Strength));
	ShadeSlot->SetHorizontalAlignment(HAlign_Fill);
	ShadeSlot->SetVerticalAlignment(VAlign_Fill);
	Stack->AddChildToOverlay(&Content);
	return Stack;
}

/** The soft end of a scroll with more past it: a line and a little, so that no half line stands at the edge. */
static constexpr float ScrollFadeHeight = 40.0f;

/** White, from nothing at the top to whole at the bottom. Null with nothing to draw with. */
static TSharedPtr<FSlateDynamicImageBrush> FindScrollFade()
{
	static TSharedPtr<FSlateDynamicImageBrush> Fade;
	if (!Fade)
	{
		static constexpr int32 Steps = 32;
		TArray<uint8> Pixels;
		for (int32 Index = 0; Index < Steps; ++Index)
		{
			// Whole well before the edge, where half of a line would show.
			const float Alpha = FMath::SmoothStep(0.0f, 0.75f, (Index + 0.5f) / Steps);
			Pixels.Append({255, 255, 255, static_cast<uint8>(FMath::RoundToInt32(Alpha * 255.0f))});
		}
		Fade = FSlateDynamicImageBrush::CreateWithImageData(
			TEXT("AcCharacterScreenScrollFade"), FVector2D(1.0, Steps), Pixels);
	}
	return Fade;
}

static void FadeScrollEnds(UScrollBox& Scroll)
{
	const TSharedPtr<FSlateDynamicImageBrush> Fade = FindScrollFade();
	if (!Fade)
	{
		return;
	}
	FSlateBrush Brush = *Fade;
	Brush.ImageSize = FVector2D(16.0, ScrollFadeHeight);
	Brush.TintColor = FSlateColor(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Panel));
	FScrollBoxStyle Style = Scroll.GetWidgetStyle();
	Style.SetBottomShadowBrush(Brush);
	Brush.Mirroring = ESlateBrushMirrorType::Vertical;
	Style.SetTopShadowBrush(Brush);
	Scroll.SetWidgetStyle(Style);
}

void AcCharacterScreenStyle::ScrollIntoView(UScrollBox& Scroll, UWidget& Widget, bool bAnimate)
{
	const bool bFades = Scroll.GetWidgetStyle().BottomShadowBrush.ImageSize.Y == ScrollFadeHeight;
	Scroll.ScrollWidgetIntoView(&Widget, bAnimate, EDescendantScrollDestination::IntoView, bFades ? ScrollFadeHeight : 0.0f);
}

void AcCharacterScreenStyle::StyleScroll(UScrollBox& Scroll)
{
	FadeScrollEnds(Scroll);
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	AcUiKitStyle::ApplyScrollBar(Scroll, bHighContrast);
	if (bHighContrast || AcUiTheme::GetStyle() != EAcUiStyle::Mattekar)
	{
		return;
	}
	static constexpr float Thickness = 4.0f;
	const auto Thumb = [](float Alpha)
	{
		return FSlateRoundedBoxBrush(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, Alpha), Thickness * 0.5f);
	};
	FScrollBarStyle Style = Scroll.GetWidgetBarStyle();
	Style.SetNormalThumbImage(Thumb(0.32f));
	Style.SetHoveredThumbImage(Thumb(0.6f));
	Style.SetDraggedThumbImage(Thumb(0.85f));
	Style.SetThickness(Thickness);
	Scroll.SetWidgetBarStyle(Style);
	Scroll.SetScrollbarThickness(FVector2D(Thickness));
}

USizeBox* AcCharacterScreenStyle::FramePrimary(UWidgetTree& Tree, UAcUiButton& Button)
{
	Button.SetLuminous(true, UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion());
	Button.SetLabelSize(PrimaryLabelSize);
	USizeBox* Box = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(Button.GetName() + TEXT("Frame")));
	Box->SetWidthOverride(PrimaryWidth);
	Box->SetMinDesiredHeight(PrimaryHeight);
	Box->SetContent(&Button);
	return Box;
}

UAcCharacterScreenScrim* AcCharacterScreenStyle::MakeScrim(UWidgetTree& Tree, FName Name, EAcCharacterScreenEdge Edge,
	float Strength)
{
	UAcCharacterScreenScrim* Scrim = Tree.ConstructWidget<UAcCharacterScreenScrim>(
		UAcCharacterScreenScrim::StaticClass(), Name);
	Scrim->Configure(Edge, Strength);
	return Scrim;
}

void AcCharacterScreenStyle::ShowLayer(UWidget& Layer, float Opacity)
{
	static constexpr double OutsideView = 100000.0;
	Layer.SetRenderOpacity(Opacity);
	Layer.SetRenderTranslation(FVector2D(0.0, Opacity > 0.0f ? 0.0 : OutsideView));
}

bool AcCharacterScreenStyle::FadeEdges(UWidget& Root, float& InOutShown, float Share)
{
	if (FMath::IsNearlyEqual(InOutShown, Share, 0.002f) && (Share < 1.0f || InOutShown >= 1.0f))
	{
		return false;
	}
	InOutShown = Share;
	UWidgetTree::ForWidgetAndChildren(&Root, [Share](UWidget* Widget)
	{
		if (UAcUiButton* Button = Cast<UAcUiButton>(Widget))
		{
			Button->SetEdgeShare(Share);
		}
		else if (UAcUiLevelFrame* Level = Cast<UAcUiLevelFrame>(Widget))
		{
			Level->SetEdgeShare(Share);
		}
	});
	return true;
}

UOverlay* AcCharacterScreenStyle::AddLayer(UWidgetTree& Tree, UOverlay& Frame, FName Name)
{
	UOverlay* Layer = Tree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), Name);
	UOverlaySlot* LayerSlot = Frame.AddChildToOverlay(Layer);
	LayerSlot->SetHorizontalAlignment(HAlign_Fill);
	LayerSlot->SetVerticalAlignment(VAlign_Fill);
	return Layer;
}

UWidget* AcCharacterScreenStyle::AddScrim(UWidgetTree& Tree, UOverlay& Shade, FName Name, EAcCharacterScreenEdge Edge,
	float Strength, float Height)
{
	UWidget* Scrim = MakeScrim(Tree, Name, Edge, Strength);
	USizeBox* Box = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(Name.ToString() + TEXT("Height")));
	Box->SetHeightOverride(Height);
	Box->SetContent(Scrim);
	UOverlaySlot* ScrimSlot = Shade.AddChildToOverlay(Box);
	ScrimSlot->SetHorizontalAlignment(HAlign_Fill);
	ScrimSlot->SetVerticalAlignment(Edge == EAcCharacterScreenEdge::Top ? VAlign_Top : VAlign_Bottom);
	return Scrim;
}
