#include "Kit/AcUiCurrency.h"

#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Engine/Texture2D.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

UAcUiCurrency::UAcUiCurrency(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Money shows; a row or button around it takes the clicks.
	SetVisibilityInternal(ESlateVisibility::HitTestInvisible);
	IconBrush.DrawAs = ESlateBrushDrawType::NoDrawType;
}

FText UAcUiCurrency::FormatAmount(int64 InAmount)
{
	return FText::AsNumber(InAmount);
}

void UAcUiCurrency::SetAmount(int64 InAmount)
{
	if (Amount != InAmount)
	{
		Amount = InAmount;
		ApplyTheme();
	}
}

void UAcUiCurrency::SetIcon(UTexture2D* InIcon)
{
	if (IconBrush.GetResourceObject() == InIcon && (InIcon != nullptr || IconBrush.DrawAs == ESlateBrushDrawType::NoDrawType))
	{
		return;
	}
	IconBrush = FSlateBrush();
	if (InIcon != nullptr)
	{
		IconBrush.SetResourceObject(InIcon);
		IconBrush.ImageSize = FVector2D(AcUiKitMetrics::CurrencyIconSize, AcUiKitMetrics::CurrencyIconSize);
	}
	else
	{
		IconBrush.DrawAs = ESlateBrushDrawType::NoDrawType;
	}
	ApplyTheme();
}

UTexture2D* UAcUiCurrency::GetIcon() const
{
	return Cast<UTexture2D>(IconBrush.GetResourceObject());
}

void UAcUiCurrency::SetUnitLabel(const FText& InUnitLabel)
{
	UnitLabel = InUnitLabel;
	ApplyTheme();
}

void UAcUiCurrency::SetCurrencyName(const FText& InCurrencyName)
{
	CurrencyName = InCurrencyName;
	if (!IsTemplate())
	{
		UAcTooltipWidget::Apply(this, CurrencyName);
	}
}

void UAcUiCurrency::SetTone(EAcUiTone InTone)
{
	if (Tone != InTone)
	{
		Tone = InTone;
		ApplyTheme();
	}
}

TSharedRef<SWidget> UAcUiCurrency::RebuildWidget()
{
	const float Icon = AcUiKitMetrics::CurrencyIconSize;
	TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SAssignNew(AmountBlock, STextBlock)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(AcUiKitMetrics::CurrencyIconGap, 0.0f, 0.0f, 0.0f))
		[
			SAssignNew(IconBox, SBox)
			.WidthOverride(Icon)
			.HeightOverride(Icon)
			[
				SAssignNew(IconImage, SImage)
				.Image(&IconBrush)
			]
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(AcUiKitMetrics::CurrencyIconGap + 1.0f, 0.0f, 0.0f, 0.0f))
		[
			SAssignNew(UnitBlock, STextBlock)
		];
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint it (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	ApplyTheme();
	return Row;
}

void UAcUiCurrency::ApplyTheme()
{
	if (!AmountBlock.IsValid())
	{
		return;
	}
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
	AmountBlock->SetFont(Font);
	AmountBlock->SetColorAndOpacity(FSlateColor(AcUiKitStyle::ToneColor(Tone, bHighContrast)));
	AmountBlock->SetText(FormatAmount(Amount));
	const bool bIcon = GetIcon() != nullptr;
	IconImage->SetImage(&IconBrush);
	IconBox->SetVisibility(bIcon ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
	UnitBlock->SetFont(Font);
	UnitBlock->SetColorAndOpacity(FSlateColor(AcUiKitStyle::ToneColor(EAcUiTone::Muted, bHighContrast)));
	UnitBlock->SetText(UnitLabel);
	UnitBlock->SetVisibility(IsShowingUnitLabel() ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
}

void UAcUiCurrency::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	// A designer edit to the amount, label or tone reaches a built control here.
	ApplyTheme();
}

void UAcUiCurrency::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	AmountBlock.Reset();
	IconBox.Reset();
	IconImage.Reset();
	UnitBlock.Reset();
}

#if WITH_EDITOR
const FText UAcUiCurrency::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
