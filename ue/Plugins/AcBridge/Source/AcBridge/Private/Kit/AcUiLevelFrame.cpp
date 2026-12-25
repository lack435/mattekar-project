#include "Kit/AcUiLevelFrame.h"

#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

UAcUiLevelFrame::UAcUiLevelFrame(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// A level shows; the frame or row around it takes the clicks. Collapsed until a level is set.
	SetVisibilityInternal(ESlateVisibility::Collapsed);
}

FText UAcUiLevelFrame::FormatLevel(int32 InLevel)
{
	return FText::AsNumber(InLevel);
}

void UAcUiLevelFrame::SetLevel(int32 InLevel)
{
	if (Level != InLevel || bUnknown)
	{
		Level = InLevel;
		bUnknown = false;
		ApplyTheme();
	}
}

void UAcUiLevelFrame::SetUnknown()
{
	if (!bUnknown || Level != 0)
	{
		Level = 0;
		bUnknown = true;
		ApplyTheme();
	}
}

void UAcUiLevelFrame::SetCaption(const FText& InCaption)
{
	if (!Caption.IdenticalTo(InCaption))
	{
		Caption = InCaption;
		ApplyTheme();
	}
}

void UAcUiLevelFrame::SetUnknownText(const FText& InUnknownText)
{
	if (!UnknownText.IdenticalTo(InUnknownText))
	{
		UnknownText = InUnknownText;
		ApplyTheme();
	}
}

void UAcUiLevelFrame::SetEdgeShare(float Share)
{
	if (EdgeShare != Share)
	{
		EdgeShare = Share;
		ApplyTheme();
	}
}

void UAcUiLevelFrame::SetFrameSize(EAcUiLevelFrameSize InFrameSize)
{
	if (FrameSize != InFrameSize)
	{
		FrameSize = InFrameSize;
		ApplyTheme();
	}
}

TSharedRef<SWidget> UAcUiLevelFrame::RebuildWidget()
{
	TSharedRef<SBox> Root = SAssignNew(SizeBox, SBox)
		[
			SAssignNew(Plate, SBorder)
			.BorderImage(&PlateBrush)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				[
					SAssignNew(CaptionBlock, STextBlock)
					.Justification(ETextJustify::Center)
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.HAlign(HAlign_Center)
				[
					SAssignNew(NumberBox, SBox)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SAssignNew(NumberBlock, STextBlock)
					]
				]
			]
		];
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint it (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	ApplyTheme();
	return Root;
}

void UAcUiLevelFrame::ApplyTheme()
{
	// Its own visibility (not its Slate root's, which UWidget keeps in step with this): collapsed, a row's
	// slot around it leaves no room.
	const ESlateVisibility Wanted = IsShowingLevel() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed;
	if (GetVisibility() != Wanted)
	{
		SetVisibility(Wanted);
	}
	if (!SizeBox.IsValid())
	{
		return;
	}
	using namespace AcUiKitMetrics;
	const bool bCompact = FrameSize == EAcUiLevelFrameSize::Compact;
	const bool bLarge = FrameSize == EAcUiLevelFrameSize::Large;
	const AcUiKitStyle::FLevelFramePaint Paint = AcUiKitStyle::ResolveLevelFrame(AcUiPresentation::IsHighContrast());
	PlateBrush = AcUiKitStyle::MakeLevelFramePlate(Paint);
	AcUiKitStyle::FadeEdge(PlateBrush, EdgeShare);
	Plate->SetBorderImage(&PlateBrush);
	Plate->SetPadding(bCompact ? FMargin(LevelFrameCompactPaddingX, LevelFrameCompactPaddingY)
		: bLarge ? FMargin(LevelFrameLargePaddingX, LevelFrameLargePaddingY) : FMargin(LevelFramePaddingX, LevelFramePaddingY));
	SizeBox->SetMinDesiredWidth(bCompact ? LevelFrameCompactMinWidth : bLarge ? LevelFrameLargeMinWidth : LevelFrameMinWidth);
	CaptionBlock->SetText(Caption.IsEmpty() ? LOCTEXT("LevelFrameCaption", "Level") : Caption);
	CaptionBlock->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud));
	CaptionBlock->SetColorAndOpacity(FSlateColor(Paint.Caption));
	FSlateFontInfo NumberFont = AcTextStyle::Font(bCompact ? AcTextStyle::EAcTextRole::Heading : AcTextStyle::EAcTextRole::Title,
		AcTextStyle::EAcTextSurface::Hud);
	NumberBox->SetMinDesiredHeight(FOptionalSize());
	if (bLarge)
	{
		// Sized by its digits (unknown reads "???", three characters), in a line kept at the largest size's height.
		const int32 Digits = bUnknown || Level <= 0 ? 3 : FString::FromInt(Level).Len();
		const float BaseSize = NumberFont.Size;
		NumberFont.Size = FMath::RoundToFloat(BaseSize * (Digits <= 2 ? LevelFrameLargeNumberScaleShort
			: Digits == 3 ? LevelFrameLargeNumberScaleThree : LevelFrameLargeNumberScaleLong));
		FSlateFontInfo TallestFont = NumberFont;
		TallestFont.Size = FMath::RoundToFloat(BaseSize * LevelFrameLargeNumberScaleShort);
		if (FSlateRenderer* Renderer = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer() : nullptr)
		{
			NumberBox->SetMinDesiredHeight(Renderer->GetFontMeasureService()->GetMaxCharacterHeight(TallestFont));
		}
	}
	NumberBlock->SetFont(NumberFont);
	// Unknown reads "???" muted, as retail's examine panel prints a value it lacks (an attribute's row).
	NumberBlock->SetColorAndOpacity(FSlateColor(bUnknown ? Paint.Caption : Paint.Number));
	NumberBlock->SetText(!bUnknown ? FormatLevel(Level)
		: UnknownText.IsEmpty() ? LOCTEXT("LevelFrameUnknown", "???") : UnknownText);
}

void UAcUiLevelFrame::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	// A designer edit to the level or size reaches a built control here.
	ApplyTheme();
}

void UAcUiLevelFrame::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	SizeBox.Reset();
	Plate.Reset();
	CaptionBlock.Reset();
	NumberBlock.Reset();
	NumberBox.Reset();
}

#if WITH_EDITOR
const FText UAcUiLevelFrame::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
