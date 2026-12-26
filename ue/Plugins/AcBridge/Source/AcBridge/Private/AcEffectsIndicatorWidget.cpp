#include "AcEffectsIndicatorWidget.h"

#include "AcEditHudDomain.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcMagicWidgetParts.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiHudZones.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiSkinBorder.h"

#include "Blueprint/WidgetTree.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "HAL/PlatformTime.h"

#define LOCTEXT_NAMESPACE "MattekarEffectsIndicator"

static const FName GAcEffectsFilterKey(TEXT("EffectsFilter"));
/** An indicator's size, the dot's diameter and its inset from the leading edge, and the gap between the two. */
static const FVector2D GAcEffectsIndicatorSize(72.0, 28.0);
static constexpr float GAcEffectsDotSize = 10.0f;
static constexpr float GAcEffectsDotInset = 9.0f;
static constexpr float GAcEffectsIndicatorGap = 6.0f;
/** The vitae chip's asterisk (#3311): a red disc this wide, crossed by three gold strokes this long and thick. */
static constexpr float GAcVitaeDiscSize = 16.0f;
static constexpr float GAcVitaeStrokeLength = 11.0f;
static constexpr float GAcVitaeStrokeWidth = 2.0f;

UAcEffectsIndicatorWidget::UAcEffectsIndicatorWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("Effects");
}

void UAcEffectsIndicatorWidget::SetMagicDomain(UAcMagicDomain* InDomain)
{
	if (Model)
	{
		Model->OnMagicChanged.RemoveDynamic(this, &UAcEffectsIndicatorWidget::HandleModelChanged);
	}
	Domain = InDomain;
	Model = Domain ? Domain->GetModel() : nullptr;
	if (Model)
	{
		Model->OnMagicChanged.AddUniqueDynamic(this, &UAcEffectsIndicatorWidget::HandleModelChanged);
	}
	Refresh();
}

void UAcEffectsIndicatorWidget::SetCharacterModel(UAcCharacterModel* InModel)
{
	if (CharacterModel)
	{
		CharacterModel->OnCharacterChanged.RemoveDynamic(this, &UAcEffectsIndicatorWidget::HandleCharacterChanged);
	}
	CharacterModel = InModel;
	if (CharacterModel)
	{
		CharacterModel->OnCharacterChanged.AddUniqueDynamic(this, &UAcEffectsIndicatorWidget::HandleCharacterChanged);
	}
	Refresh();
}

void UAcEffectsIndicatorWidget::HandleCharacterChanged()
{
	Refresh();
}

void UAcEffectsIndicatorWidget::NativeConstruct()
{
	Super::NativeConstruct();
	AcShellGamepad::FollowDevice(*this, [this]() { Paint(); });
	if (!PresentationRefreshHandle.IsValid())
	{
		// A contrast toggle or theme reload repaints the dots and the dimmed counts.
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { Paint(); });
	}
	if (!EditHudChangedHandle.IsValid())
	{
		// A collapsed panel does not tick: entering or leaving Edit HUD shows or drops the placeholder.
		EditHudChangedHandle = UAcEditHudDomain::OnEditHudChanged().AddWeakLambda(this, [this](const UWorld* World, bool bEditing)
		{
			(void)bEditing;
			if (World == GetWorld())
			{
				Refresh();
			}
		});
	}
	Refresh();
}

void UAcEffectsIndicatorWidget::NativeDestruct()
{
	if (PresentationRefreshHandle.IsValid())
	{
		AcTextStyle::OnPresentationRefresh().Remove(PresentationRefreshHandle);
		PresentationRefreshHandle.Reset();
	}
	if (EditHudChangedHandle.IsValid())
	{
		UAcEditHudDomain::OnEditHudChanged().Remove(EditHudChangedHandle);
		EditHudChangedHandle.Reset();
	}
	Super::NativeDestruct();
}

void UAcEffectsIndicatorWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	// The tooltips count the soonest-ending effect down once a second.
	if (Counts.SoonestBeneficial == INDEX_NONE && Counts.SoonestHarmful == INDEX_NONE)
	{
		return;
	}
	const int32 Second = FMath::FloorToInt(GetElapsedSeconds());
	if (Second != PaintedSecond)
	{
		Paint();
	}
}

TSharedRef<SWidget> UAcEffectsIndicatorWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		// The player column's Effects zone, under the vitals (ADR 0046 section 4). The frame passes the
		// pointer through between the indicators.
		FAcUiHudZoneSlot Zone;
		AcUiHudZones::FindSlot(GetHudPanelId(), AcUiHudZones::GReferenceViewport, Zone);
		USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("EffectsFrame"));
		Frame->SetHeightOverride(static_cast<float>(Zone.Reserved.Y));
		Frame->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			AcUiHudZones::ApplySlot(*FrameSlot, GetHudPanelId(), AcUiHudZones::GReferenceViewport);
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);

		UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("EffectsRow"));
		Row->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Frame->AddChild(Row);
		Row->AddChildToHorizontalBox(BuildIndicator(TEXT("EffectsBeneficial"), BeneficialFilter, BeneficialButton, BeneficialDot));
		if (UHorizontalBoxSlot* HarmfulSlot = Row->AddChildToHorizontalBox(
			BuildIndicator(TEXT("EffectsHarmful"), HarmfulFilter, HarmfulButton, HarmfulDot)))
		{
			HarmfulSlot->SetPadding(FMargin(GAcEffectsIndicatorGap, 0.0f, 0.0f, 0.0f));
		}
		if (UHorizontalBoxSlot* VitaeSlot = Row->AddChildToHorizontalBox(BuildVitaeIndicator()))
		{
			VitaeSlot->SetPadding(FMargin(GAcEffectsIndicatorGap, 0.0f, 0.0f, 0.0f));
		}
	}
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	Paint();
	return Built;
}

UWidget* UAcEffectsIndicatorWidget::BuildIndicator(FName Name, int32 Filter, TObjectPtr<UAcUiButton>& OutButton,
	TObjectPtr<UBorder>& OutDot)
{
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), *(Name.ToString() + TEXT("Box")));
	Box->SetWidthOverride(static_cast<float>(GAcEffectsIndicatorSize.X));
	Box->SetHeightOverride(static_cast<float>(GAcEffectsIndicatorSize.Y));
	Box->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	UOverlay* Overlay = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), *(Name.ToString() + TEXT("Overlay")));
	Overlay->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Box->AddChild(Overlay);

	OutButton = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), Name);
	OutButton->SetRole(EAcUiButtonRole::Secondary);
	OutButton->SetLabel(FText::AsNumber(0));
	FAcUiPayload Payload;
	Payload.Key = GAcEffectsFilterKey;
	Payload.Id = Filter;
	OutButton->SetPayload(Payload);
	OutButton->OnPayloadClicked().AddUObject(this, &UAcEffectsIndicatorWidget::HandleIndicatorClicked);
	// The count sits clear of the dot over the button's leading edge.
	OutButton->SetLabelRoom(FMargin(GAcEffectsDotInset + GAcEffectsDotSize - 4.0f, 0.0f, 0.0f, 0.0f));
	if (UOverlaySlot* ButtonSlot = Overlay->AddChildToOverlay(OutButton))
	{
		ButtonSlot->SetHorizontalAlignment(HAlign_Fill);
		ButtonSlot->SetVerticalAlignment(VAlign_Fill);
	}

	USizeBox* DotBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), *(Name.ToString() + TEXT("DotBox")));
	DotBox->SetWidthOverride(GAcEffectsDotSize);
	DotBox->SetHeightOverride(GAcEffectsDotSize);
	DotBox->SetVisibility(ESlateVisibility::HitTestInvisible);
	OutDot = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), *(Name.ToString() + TEXT("Dot")));
	OutDot->SetPadding(FMargin(0.0f));
	OutDot->SetVisibility(ESlateVisibility::HitTestInvisible);
	DotBox->AddChild(OutDot);
	if (UOverlaySlot* DotSlot = Overlay->AddChildToOverlay(DotBox))
	{
		DotSlot->SetHorizontalAlignment(HAlign_Left);
		DotSlot->SetVerticalAlignment(VAlign_Center);
		DotSlot->SetPadding(FMargin(GAcEffectsDotInset, 0.0f, 0.0f, 0.0f));
	}
	return Box;
}

UWidget* UAcEffectsIndicatorWidget::BuildVitaeIndicator()
{
	USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("EffectsVitaeBox"));
	Box->SetWidthOverride(static_cast<float>(GAcEffectsIndicatorSize.X));
	Box->SetHeightOverride(static_cast<float>(GAcEffectsIndicatorSize.Y));
	Box->SetVisibility(ESlateVisibility::Collapsed);
	VitaeBox = Box;

	// The plate takes the hover that shows the tooltip; nothing on it takes a click (#8689: ACUI thin_border).
	UAcUiSkinBorder* SkinVitaePlate = WidgetTree->ConstructWidget<UAcUiSkinBorder>(UAcUiSkinBorder::StaticClass(), TEXT("EffectsVitae"));
	SkinVitaePlate->SetThinBorder(true);
	VitaePlate = SkinVitaePlate;
	VitaePlate->SetVisibility(ESlateVisibility::Visible);
	VitaePlate->SetPadding(FMargin(GAcEffectsDotInset - 2.0f, 0.0f, 4.0f, 0.0f));
	VitaePlate->SetVerticalAlignment(VAlign_Center);
	Box->AddChild(VitaePlate);

	UHorizontalBox* Content = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("EffectsVitaeContent"));
	Content->SetVisibility(ESlateVisibility::HitTestInvisible);
	VitaePlate->SetContent(Content);

	USizeBox* DiscBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("EffectsVitaeDiscBox"));
	DiscBox->SetWidthOverride(GAcVitaeDiscSize);
	DiscBox->SetHeightOverride(GAcVitaeDiscSize);
	VitaeDisc = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("EffectsVitaeDisc"));
	VitaeDisc->SetPadding(FMargin(0.0f));
	VitaeDisc->SetHorizontalAlignment(HAlign_Center);
	VitaeDisc->SetVerticalAlignment(VAlign_Center);
	DiscBox->AddChild(VitaeDisc);
	// Retail's red-and-gold asterisk: three gold strokes crossing on the red disc, drawn rather than set in a
	// font, whose asterisk is a speck at HUD sizes and sits above the line's centre.
	UOverlay* Asterisk = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("EffectsVitaeAsterisk"));
	VitaeDisc->SetContent(Asterisk);
	VitaeStrokes.Reset();
	for (int32 Index = 0; Index < 3; ++Index)
	{
		USizeBox* StrokeBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),
			*FString::Printf(TEXT("EffectsVitaeStroke%d"), Index));
		StrokeBox->SetWidthOverride(GAcVitaeStrokeWidth);
		StrokeBox->SetHeightOverride(GAcVitaeStrokeLength);
		StrokeBox->SetRenderTransformPivot(FVector2D(0.5, 0.5));
		StrokeBox->SetRenderTransformAngle(60.0f * static_cast<float>(Index));
		UBorder* Stroke = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
		Stroke->SetPadding(FMargin(0.0f));
		StrokeBox->AddChild(Stroke);
		VitaeStrokes.Add(Stroke);
		if (UOverlaySlot* StrokeSlot = Asterisk->AddChildToOverlay(StrokeBox))
		{
			StrokeSlot->SetHorizontalAlignment(HAlign_Center);
			StrokeSlot->SetVerticalAlignment(VAlign_Center);
		}
	}
	if (UHorizontalBoxSlot* DiscSlot = Content->AddChildToHorizontalBox(DiscBox))
	{
		DiscSlot->SetVerticalAlignment(VAlign_Center);
	}

	VitaeLabel = AcTextStyle::MakeText(WidgetTree, TEXT("EffectsVitaeLabel"), FText::GetEmpty(),
		AcTextStyle::EAcTextRole::Button, AcTextStyle::EAcTextSurface::Hud);
	if (UHorizontalBoxSlot* LabelSlot = Content->AddChildToHorizontalBox(VitaeLabel))
	{
		LabelSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		LabelSlot->SetHorizontalAlignment(HAlign_Center);
		LabelSlot->SetVerticalAlignment(VAlign_Center);
	}
	return Box;
}

void UAcEffectsIndicatorWidget::HandleModelChanged()
{
	Refresh();
}

void UAcEffectsIndicatorWidget::HandleIndicatorClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	if (Domain && Payload.Key == GAcEffectsFilterKey)
	{
		Domain->ToggleEffects(static_cast<int32>(Payload.Id));
	}
}

void UAcEffectsIndicatorWidget::Refresh()
{
	const bool bValid = Model && Model->IsValid();
	Counts = bValid ? AcMagicEffectOrder::Count(Model->GetEffectValues()) : AcMagicEffectOrder::FCounts();
	Vitae = CharacterModel && CharacterModel->IsValid() ? CharacterModel->GetVitae() : FAcCharacterVitae();
	// Nothing to count until the spellbook arrives: hidden rather than showing zeroes, except as Edit HUD's
	// placeholder (ADR 0046 P5-1), at zero, so the player can place it, or while vitae is to be shown.
	SetVisibility(bValid || Vitae.bPresent || IsHudLayoutUnlocked()
		? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	Paint();
}

float UAcEffectsIndicatorWidget::GetElapsedSeconds() const
{
	return Model ? static_cast<float>(FMath::Max(0.0, FPlatformTime::Seconds() - Model->GetObservedSeconds())) : 0.0f;
}

UAcUiButton* UAcEffectsIndicatorWidget::GetIndicator(int32 Filter) const
{
	return Filter == BeneficialFilter ? BeneficialButton.Get() : Filter == HarmfulFilter ? HarmfulButton.Get() : nullptr;
}

UWidget* UAcEffectsIndicatorWidget::GetVitaeIndicator() const
{
	return VitaePlate;
}

bool UAcEffectsIndicatorWidget::IsVitaeIndicatorShown() const
{
	return VitaeBox && VitaeBox->GetVisibility() != ESlateVisibility::Collapsed;
}

FText UAcEffectsIndicatorWidget::GetVitaeLabel() const
{
	return Vitae.bPresent ? FText::Format(LOCTEXT("VitaeLabel", "-{0}%"), FText::AsNumber(Vitae.PercentLost)) : FText::GetEmpty();
}

FText UAcEffectsIndicatorWidget::GetVitaeTooltip() const
{
	if (!Vitae.bPresent)
	{
		return FText::GetEmpty();
	}
	// Retail's Vitae panel (gmVitaeUI), in a tooltip: there is nothing to click.
	const FText Percent = FText::AsNumber(Vitae.PercentLost);
	const FText Summary = FText::Format(LOCTEXT("VitaeSummary",
		"Vitae: {0}% lost\nDue to your recent death, your health, stamina, mana and skills are reduced by {0}%."), Percent);
	const FText Recovery = Vitae.XpToNextPercent > 0
		? FText::Format(LOCTEXT("VitaeRecovery", "You will regain 1% of your Vitae once you earn {0} more experience."),
			FText::AsNumber(Vitae.XpToNextPercent))
		: LOCTEXT("VitaeRecoveryNext", "You will regain 1% of your Vitae with the next experience you earn.");
	return FText::Format(LOCTEXT("VitaeTooltip", "{0}\n{1}"), Summary, Recovery);
}

bool UAcEffectsIndicatorWidget::IsIndicatorDimmed(int32 Filter) const
{
	return (Filter == BeneficialFilter ? Counts.Beneficial : Counts.Harmful) == 0;
}

FText UAcEffectsIndicatorWidget::GetIndicatorTooltip(int32 Filter) const
{
	const bool bBeneficial = Filter == BeneficialFilter;
	const int32 Count = bBeneficial ? Counts.Beneficial : Counts.Harmful;
	const int32 Soonest = bBeneficial ? Counts.SoonestBeneficial : Counts.SoonestHarmful;
	FText Summary;
	if (Count == 0)
	{
		Summary = bBeneficial ? LOCTEXT("NoBeneficial", "No beneficial effects") : LOCTEXT("NoHarmful", "No harmful effects");
	}
	else
	{
		Summary = FText::Format(bBeneficial
			? LOCTEXT("Beneficial", "{0} beneficial {0}|plural(one=effect,other=effects)")
			: LOCTEXT("Harmful", "{0} harmful {0}|plural(one=effect,other=effects)"), Count);
	}
	const FText Hint = AcShellGamepad::ForDevice(LOCTEXT("Hint", "Click to see your effects."),
		LOCTEXT("HintPad", "Press A to see your effects."));
	const TArray<FAcMagicEffectValue>* Effects = Model ? &Model->GetEffectValues() : nullptr;
	if (Effects && Effects->IsValidIndex(Soonest))
	{
		const FAcMagicEffectValue& Effect = (*Effects)[Soonest];
		return FText::Format(LOCTEXT("WithSoonest", "{0}\nEnds soonest: {1}, {2}\n{3}"), Summary,
			FText::FromString(Effect.Name),
			AcMagicWidgetParts::DurationText(Effect.RemainingSeconds - GetElapsedSeconds()), Hint);
	}
	return FText::Format(LOCTEXT("Summary", "{0}\n{1}"), Summary, Hint);
}

void UAcEffectsIndicatorWidget::Paint()
{
	PaintedSecond = FMath::FloorToInt(GetElapsedSeconds());
	struct FIndicatorParts
	{
		UAcUiButton* Button;
		UBorder* Dot;
		int32 Filter;
		int32 Count;
		AcTextStyle::EAcPaletteRole Role;
	};
	const FIndicatorParts Parts[] = {
		{BeneficialButton, BeneficialDot, BeneficialFilter, Counts.Beneficial, AcTextStyle::EAcPaletteRole::Positive},
		{HarmfulButton, HarmfulDot, HarmfulFilter, Counts.Harmful, AcTextStyle::EAcPaletteRole::Negative},
	};
	for (const FIndicatorParts& Part : Parts)
	{
		if (!Part.Button)
		{
			continue;
		}
		const bool bDimmed = Part.Count == 0;
		Part.Button->SetLabel(FText::AsNumber(Part.Count));
		// Retail's unlit indicator: at zero the dot and the count are muted.
		if (UTextBlock* Label = Part.Button->GetLabelText())
		{
			Label->SetColorAndOpacity(bDimmed ? FSlateColor(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::TextMuted))
				: FSlateColor::UseForeground());
		}
		Part.Button->SetAccessibleLabel(GetIndicatorTooltip(Part.Filter));
		if (Part.Dot)
		{
			const FLinearColor Color = AcTextStyle::Color(bDimmed ? AcTextStyle::EAcPaletteRole::TextMuted : Part.Role);
			Part.Dot->SetBrush(FSlateRoundedBoxBrush(Color, GAcEffectsDotSize * 0.5f,
				FVector2f(GAcEffectsDotSize, GAcEffectsDotSize)));
		}
	}
	PaintVitae();
}

void UAcEffectsIndicatorWidget::PaintVitae()
{
	if (!VitaeBox || !VitaePlate)
	{
		return;
	}
	VitaeBox->SetVisibility(Vitae.bPresent ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	// The beneficial and harmful buttons' Secondary plate at rest: the chip sits in their row as one of them.
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	VitaePlate->SetBrush(AcUiKitStyle::MakeButtonStyle(
		AcUiKitStyle::ResolveButton(EAcUiButtonRole::Secondary, bHighContrast), EAcUiButtonRole::Secondary).Normal);
	if (VitaeDisc)
	{
		VitaeDisc->SetBrush(FSlateRoundedBoxBrush(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Negative),
			GAcVitaeDiscSize * 0.5f, FVector2f(GAcVitaeDiscSize, GAcVitaeDiscSize)));
	}
	const FLinearColor Gold = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::AccentStrong);
	for (UBorder* Stroke : VitaeStrokes)
	{
		Stroke->SetBrush(FSlateRoundedBoxBrush(Gold, GAcVitaeStrokeWidth * 0.5f));
	}
	if (VitaeLabel)
	{
		VitaeLabel->SetText(GetVitaeLabel());
	}
	UAcTooltipWidget::Apply(VitaePlate, GetVitaeTooltip());
}

#undef LOCTEXT_NAMESPACE
