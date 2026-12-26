#include "AcExperienceBarWidget.h"

#include "AcCharacterDomain.h"
#include "AcCharacterModel.h"
#include "AcEditHudDomain.h"
#include "AcServerFeatures.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiHudZones.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiSkinBorder.h"
#include "Kit/AcUiSkinFrame.h"
#include "Kit/AcUiSkinMeter.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/ProgressBar.h"
#include "Components/SizeBox.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "InputCoreTypes.h"
#include "Styling/CoreStyle.h"

#define LOCTEXT_NAMESPACE "MattekarExperienceBar"

/** How fast the fill eases to a new share (FInterpTo's speed: most of the way in about half a second). */
static constexpr float GAcExperienceEaseSpeed = 6.0f;
/** #8324: the Mode option (the layout profile entry's `options`), its values in choice order. */
static const TCHAR* const GAcExperienceModeKey = TEXT("mode");
static const TCHAR* const GAcExperienceModeAuto = TEXT("auto");
static const TCHAR* const GAcExperienceModeXp = TEXT("xp");
static const TCHAR* const GAcExperienceModeLuminance = TEXT("luminance");
/** #8324: the bar menu's entries. */
static const FName GAcExperienceResetKey(TEXT("ResetTracking"));
static const FName GAcExperienceReportFellowshipKey(TEXT("ReportFellowship"));
static const FName GAcExperienceReportAllegianceKey(TEXT("ReportAllegiance"));
/** #8689: ACUI thin-border bottom XP strip: 10 crisp bubble segments inside a 2u thin border over a 45% black ground. */
static constexpr int32 GAcExperienceAcuiSegments = 10;
static constexpr float GAcExperienceAcuiBorderInset = 2.0f;
static constexpr float GAcExperienceAcuiGroundAlpha = 0.45f;
static constexpr float GAcExperienceAcuiHighContrastGroundAlpha = 0.85f;

UAcExperienceBarWidget::UAcExperienceBarWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("Experience");
}

void UAcExperienceBarWidget::SetCharacterModel(UAcCharacterModel* InModel)
{
	if (Model)
	{
		Model->OnCharacterChanged.RemoveDynamic(this, &UAcExperienceBarWidget::HandleCharacterChanged);
	}
	Model = InModel;
	bHasShown = false;
	if (Model)
	{
		Model->OnCharacterChanged.AddUniqueDynamic(this, &UAcExperienceBarWidget::HandleCharacterChanged);
	}
	Refresh();
}

void UAcExperienceBarWidget::SetCharacterDomain(UAcCharacterDomain* InDomain)
{
	Domain = InDomain;
}

void UAcExperienceBarWidget::NativeConstruct()
{
	Super::NativeConstruct();
	// The viewport-sized root passes the pointer through; only the bars take a hover (the tooltip) and a right-click.
	if (!PresentationRefreshHandle.IsValid())
	{
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { ApplyTheme(); });
	}
	if (!EditHudChangedHandle.IsValid())
	{
		// A collapsed panel does not tick: entering or leaving Edit HUD shows or drops the placeholder.
		EditHudChangedHandle = UAcEditHudDomain::OnEditHudChanged().AddWeakLambda(this, [this](const UWorld* World, bool bEditing)
		{
			(void)bEditing;
			if (World == GetWorld())
			{
				if (Menu)
				{
					Menu->Close();
				}
				Refresh();
			}
		});
	}
	Refresh();
}

void UAcExperienceBarWidget::NativeDestruct()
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
	if (Menu)
	{
		Menu->Close();
	}
	Super::NativeDestruct();
}

/** Ease Shown toward Target on Meter (snapping when within a thousandth). */
static void AcEaseMeter(UProgressBar* Meter, float& Shown, float Target, float DeltaTime)
{
	if (Meter && Shown != Target)
	{
		Shown = FMath::FInterpTo(Shown, Target, DeltaTime, GAcExperienceEaseSpeed);
		if (FMath::IsNearlyEqual(Shown, Target, 0.001f))
		{
			Shown = Target;
		}
		Meter->SetPercent(Shown);
	}
}

void UAcExperienceBarWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	// The width first, so the frame is placed at the size it paints.
	SyncWidth(FVector2D(MyGeometry.GetLocalSize()));
	Super::NativeTick(MyGeometry, InDeltaTime);
	AcEaseMeter(Bar, ShownFraction, static_cast<float>(Progress.Fraction), InDeltaTime);
	AcEaseMeter(LuminanceBar, ShownLuminanceFraction, static_cast<float>(Luminance.Fraction), InDeltaTime);
}

/** One kit meter: it takes the hover that shows the bar's tooltip and the right-click that opens its menu. */
static UAcUiSkinMeter* AcMakeExperienceMeter(UWidgetTree& Tree, const TCHAR* Name)
{
	UAcUiSkinMeter* Meter = Tree.ConstructWidget<UAcUiSkinMeter>(UAcUiSkinMeter::StaticClass(), Name);
	Meter->SetSkinFamily(NAME_None);
	Meter->SetVisibility(ESlateVisibility::Visible);
	Meter->SetPercent(0.0f);
	return Meter;
}

TSharedRef<SWidget> UAcExperienceBarWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		// Its zone at the very bottom, centred (ADR 0046 section 4); the width follows the viewport (SyncWidth).
		FAcUiHudZoneSlot Zone;
		AcUiHudZones::FindSlot(GetHudPanelId(), AcUiHudZones::GReferenceViewport, Zone);
		Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ExperienceFrame"));
		Frame->SetWidthOverride(static_cast<float>(Zone.Reserved.X));
		Frame->SetHeightOverride(static_cast<float>(Zone.Reserved.Y));
		Frame->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			AcUiHudZones::ApplySlot(*FrameSlot, GetHudPanelId(), AcUiHudZones::GReferenceViewport);
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		// #2660: the frame is its own resizable root; SnapResizeSize keeps the width's bounds and the height.
		SetHudResizableRoot(Frame, FVector2D(1.0, Zone.Reserved.Y));

		// #8689: ACUI HUD thin border + 45% black ground around the bars (invisible with 0 padding under Mattekar/Classic).
		Plate = WidgetTree->ConstructWidget<UAcUiSkinBorder>(UAcUiSkinBorder::StaticClass(), TEXT("ExperiencePlate"));
		Plate->SetThinBorder(true);
		Plate->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Plate->SetBrushColor(FLinearColor::White);
		Plate->SetPadding(FMargin(0.0f));
		Frame->AddChild(Plate);

		// #8324: luminance over XP, each filling its share of the frame's height (ApplyShape shows one or both).
		Bars = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ExperienceBars"));
		Bars->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Plate->AddChild(Bars);
		LuminanceBar = AcMakeExperienceMeter(*WidgetTree, TEXT("LuminanceMeter"));
		SplitDividerBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ExperienceSplitDividerBox"));
		SplitDividerBox->SetHeightOverride(1.0f);
		SplitDividerBox->SetVisibility(ESlateVisibility::Collapsed);
		SplitDivider = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("ExperienceSplitDivider"));
		if (const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		{
			SplitDivider->SetBrush(*WhiteBrush);
		}
		SplitDivider->SetPadding(FMargin(0.0f));
		SplitDivider->SetVisibility(ESlateVisibility::HitTestInvisible);
		SplitDividerBox->AddChild(SplitDivider);
		Bar = AcMakeExperienceMeter(*WidgetTree, TEXT("ExperienceMeter"));

		if (UVerticalBoxSlot* LumSlot = Bars->AddChildToVerticalBox(LuminanceBar))
		{
			LumSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		if (UVerticalBoxSlot* DivSlot = Bars->AddChildToVerticalBox(SplitDividerBox))
		{
			DivSlot->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
		}
		if (UVerticalBoxSlot* XpSlot = Bars->AddChildToVerticalBox(Bar))
		{
			XpSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		for (UAcUiSkinMeter* Meter : {LuminanceBar.Get(), Bar.Get()})
		{
			UAcTooltipWidget::ApplyRich(Meter, FAcUiRichTooltipProvider::CreateWeakLambda(this, [this]()
			{
				return GetTooltipContent();
			}));
		}
		Bar->SetPercent(ShownFraction);
		LuminanceBar->SetPercent(ShownLuminanceFraction);

		Menu = WidgetTree->ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("ExperienceMenu"));
		Menu->OnItemChosen().AddUObject(this, &UAcExperienceBarWidget::HandleMenuChosen);
		if (UCanvasPanelSlot* MenuSlot = Canvas->AddChildToCanvas(Menu))
		{
			MenuSlot->SetAutoSize(false);
			MenuSlot->SetSize(FVector2D::ZeroVector);
		}
	}
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	ApplyShape();
	ApplyTheme();
	return Built;
}

void UAcExperienceBarWidget::GetElementOptions(TArray<FAcHudElementOption>& OutOptions) const
{
	FAcHudElementOption& Mode = OutOptions.AddDefaulted_GetRef();
	Mode.Key = GAcExperienceModeKey;
	Mode.Caption = LOCTEXT("ModeCaption", "Mode");
	Mode.Choices.Add({GAcExperienceModeAuto, LOCTEXT("ModeAuto", "Auto")});
	Mode.Choices.Add({GAcExperienceModeXp, LOCTEXT("ModeXp", "XP")});
	// The last choice: a saved Luminance reads as Auto on a server without it.
	if (AcServerFeatures::IsSupportedIn(*this, AcCore::EServerFeature::LaterAdvancement))
	{
		Mode.Choices.Add({GAcExperienceModeLuminance, LOCTEXT("ModeLuminance", "Luminance")});
	}
}

EAcExperienceBarMode UAcExperienceBarWidget::GetMode() const
{
	switch (GetElementOptionChoice(GAcExperienceModeKey))
	{
	case 1:
		return EAcExperienceBarMode::Experience;
	case 2:
		return EAcExperienceBarMode::Luminance;
	default:
		return EAcExperienceBarMode::Auto;
	}
}

void UAcExperienceBarWidget::OnElementOptionsChanged()
{
	Refresh();
}

FAcUiRichTooltipContent UAcExperienceBarWidget::GetTooltipContent() const
{
	if (!Model || !Model->IsValid())
	{
		return FAcUiRichTooltipContent();
	}
	const FAcProgressRates Rates = Domain ? Domain->GetProgressRates() : FAcProgressRates();
	return AcExperienceProgress::BuildBarTooltip(Progress, Luminance, Domain ? &Rates : nullptr,
		UAcTooltipWidget::IsFullDetailHeld());
}

FLinearColor UAcExperienceBarWidget::GetFillColorForDiagnostics() const
{
	const FAcUiResolvedTheme& Theme = AcUiTheme::Get();
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	if (Progress.State == EAcExperienceState::HighestLevel)
	{
		return Theme.Get(TEXT("color.positive"), bHighContrast);
	}
	// #8689: preserve legacy color.accent mapping for older themes (v1-v14) or overlays that customize
	// color.accent without explicitly supplying meter.xp.
	const auto VariantSource = [&Theme, bHighContrast](FName Token) -> FStringView
	{
		const FAcUiTokenSources* Sources = Theme.ColorSources.Find(Token);
		return Sources ? FStringView(bHighContrast ? Sources->HighContrast : Sources->Normal) : FStringView();
	};
	const FStringView XpSource = VariantSource(TEXT("meter.xp"));
	const FStringView AccentSource = VariantSource(TEXT("color.accent"));
	const bool bHasExplicitXp = !XpSource.IsEmpty() && XpSource != TEXT("built-in");
	const bool bOverlayOverridesAccentOnly = !AccentSource.IsEmpty()
		&& Theme.Overlays.Contains(FString(AccentSource))
		&& !Theme.Overlays.Contains(FString(XpSource));
	if (!bHasExplicitXp || bOverlayOverridesAccentOnly)
	{
		return Theme.Get(TEXT("color.accent"), bHighContrast);
	}
	return Theme.Get(TEXT("meter.xp"), bHighContrast);
}

FLinearColor UAcExperienceBarWidget::GetLuminanceFillColorForDiagnostics() const
{
	return AcUiTheme::Get().Get(Luminance.IsFull() ? TEXT("color.warning") : TEXT("color.info"),
		AcUiPresentation::IsHighContrast());
}

void UAcExperienceBarWidget::HandleCharacterChanged()
{
	Refresh();
}

void UAcExperienceBarWidget::Refresh()
{
	const bool bValid = Model && Model->IsValid();
	const FAcExperienceProgress Previous = Progress;
	const FAcLuminanceProgress PreviousLuminance = Luminance;
	Progress = bValid ? AcExperienceProgress::Compute(Model->GetLevel(), Model->GetTotalXp(), Model->GetAvailableXp(),
		Model->GetLevelThresholds()) : FAcExperienceProgress();
	Luminance = bValid ? AcExperienceProgress::ComputeLuminance(Model->GetAvailableLuminance(),
		Model->GetMaximumLuminance()) : FAcLuminanceProgress();
	// No character: hidden, except as Edit HUD's placeholder (its empty track).
	SetVisibility(bValid || IsHudLayoutUnlocked() ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	// A first paint, a level gained or lost, or a new state shows at once; more XP in the same level eases there.
	if (!bValid || !bHasShown || Previous.Level != Progress.Level || Previous.State != Progress.State)
	{
		ShownFraction = static_cast<float>(Progress.Fraction);
		if (Bar)
		{
			Bar->SetPercent(ShownFraction);
		}
	}
	// The bank shows at once on a first paint or when it unlocks or locks; a gain or a spend eases.
	if (!bValid || !bHasShown || PreviousLuminance.bUnlocked != Luminance.bUnlocked)
	{
		ShownLuminanceFraction = static_cast<float>(Luminance.Fraction);
		if (LuminanceBar)
		{
			LuminanceBar->SetPercent(ShownLuminanceFraction);
		}
	}
	bHasShown = bValid;
	ApplyShape();
	if (Previous.State != Progress.State || PreviousLuminance.IsFull() != Luminance.IsFull())
	{
		ApplyTheme();
	}
}

double UAcExperienceBarWidget::GetFrameHeight() const
{
	// #8689: ACUI matches Mattekar and Classic (8u single, 12u split sharing one thin border) so it stays clear of
	// Chat's bottom inset without adding vertical weight.
	return Shape.IsSplit() ? AcUiHudZones::GExperienceSplitHeight : AcUiHudZones::GExperienceHeight;
}

void UAcExperienceBarWidget::ApplyShape()
{
	Shape = AcExperienceProgress::ResolveShape(GetMode(), Progress, Luminance);
	const bool bAcui = AcUiSkinFrame::IsShown();
	if (SplitDividerBox)
	{
		SplitDividerBox->SetVisibility(bAcui && Shape.IsSplit() ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
	if (Bar && LuminanceBar)
	{
		Bar->SetVisibility(Shape.bShowXp ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		LuminanceBar->SetVisibility(Shape.bShowLuminance ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		if (UVerticalBoxSlot* LumSlot = Cast<UVerticalBoxSlot>(LuminanceBar->Slot))
		{
			FSlateChildSize LumSize(ESlateSizeRule::Fill);
			LumSize.Value = (bAcui && Shape.IsSplit()) ? 3.0f : 1.0f;
			LumSlot->SetSize(LumSize);
		}
		if (UVerticalBoxSlot* XpSlot = Cast<UVerticalBoxSlot>(Bar->Slot))
		{
			FSlateChildSize XpSize(ESlateSizeRule::Fill);
			XpSize.Value = (bAcui && Shape.IsSplit()) ? 4.0f : 1.0f;
			XpSlot->SetSize(XpSize);
			XpSlot->SetPadding(FMargin(0.0f,
				(!bAcui && Shape.IsSplit()) ? static_cast<float>(AcUiHudZones::GExperienceSplitGap) : 0.0f,
				0.0f, 0.0f));
		}
	}
	const float Height = static_cast<float>(GetFrameHeight());
	if (Frame && !FMath::IsNearlyEqual(Frame->GetHeightOverride(), Height, 0.01f))
	{
		Frame->SetHeightOverride(Height);
	}
	UAcUiWindowManager* WindowManager = GetPresentingWindowManager();
	if (!WindowManager)
	{
		WindowManager = UAcUiWindowManager::Get(GetWorld());
	}
	if (WindowManager && WindowManager->GetHudZoneOptions().bExperienceSplit != Shape.IsSplit())
	{
		FAcUiHudZoneOptions Options = WindowManager->GetHudZoneOptions();
		Options.bExperienceSplit = Shape.IsSplit();
		WindowManager->SetHudZoneOptions(Options);
	}
}

void UAcExperienceBarWidget::ApplyTheme()
{
	if (!Bar || !LuminanceBar)
	{
		return;
	}
	// The kit meter's track and edge (as a vital meter's); XP in meter.xp, or positive at the highest level; the bank in
	// the info tone, or the warning tone while it is full. Under ACUI, Plate draws the thin border and 45% black ground
	// while each bar paints a crisp 10-segment token gradient inside it.
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const bool bAcui = AcUiSkinFrame::IsShown();
	if (Plate)
	{
		FSlateBrush PlateBrush;
		if (bAcui)
		{
			PlateBrush.DrawAs = ESlateBrushDrawType::Image;
			PlateBrush.TintColor = FSlateColor(FLinearColor(0.0f, 0.0f, 0.0f,
				bHighContrast ? GAcExperienceAcuiHighContrastGroundAlpha : GAcExperienceAcuiGroundAlpha));
			Plate->SetPadding(FMargin(GAcExperienceAcuiBorderInset));
		}
		else
		{
			PlateBrush.DrawAs = ESlateBrushDrawType::NoDrawType;
			Plate->SetPadding(FMargin(0.0f));
		}
		Plate->SetBrush(PlateBrush);
	}
	if (SplitDivider)
	{
		FLinearColor DividerColor = AcUiTheme::Get().Get(TEXT("control.fieldEdge"), bHighContrast);
		DividerColor.A *= bHighContrast ? 0.85f : 0.55f;
		SplitDivider->SetBrushColor(DividerColor);
	}
	const auto Paint = [bHighContrast](UAcUiSkinMeter& Meter, const FLinearColor& Fill)
	{
		AcUiKitStyle::FVitalMeterPaint MeterPaint = AcUiKitStyle::ResolveVitalMeter(EAcUiVital::Health, bHighContrast);
		MeterPaint.Fill = Fill;
		Meter.SetWidgetStyle(AcUiKitStyle::MakeVitalMeterStyle(MeterPaint));
		Meter.SetFillColorAndOpacity(FLinearColor::White);
		Meter.SetBorderPadding(FVector2D(AcUiKitMetrics::VitalMeterEdgeWidth, AcUiKitMetrics::VitalMeterEdgeWidth));
		Meter.SetSegmentedHudFill(GAcExperienceAcuiSegments, Fill);
	};
	Paint(*Bar, GetFillColorForDiagnostics());
	Paint(*LuminanceBar, GetLuminanceFillColorForDiagnostics());
	ApplyShape();
}

FReply UAcExperienceBarWidget::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// The right button on a bar is the bar's: its press is taken here, so it never reaches the game (Mouse Look).
	if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton && !IsHudLayoutUnlocked())
	{
		const FVector2D Point = InMouseEvent.GetScreenSpacePosition();
		for (const UProgressBar* Meter : {Bar.Get(), LuminanceBar.Get()})
		{
			if (Meter && Meter->IsVisible() && Meter->GetCachedGeometry().IsUnderLocation(Point))
			{
				OpenBarMenu(Point);
				return FReply::Handled();
			}
		}
	}
	return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

bool UAcExperienceBarWidget::OpenBarMenu(const FVector2D& ScreenPosition)
{
	if (!Menu || IsHudLayoutUnlocked() || !Model || !Model->IsValid())
	{
		return false;
	}
	const FText NoSession = LOCTEXT("NoSession", "Tracking isn't available right now.");
	FAcUiMenuItem Reset;
	Reset.Label = LOCTEXT("ResetTracking", "Reset Tracking");
	Reset.Payload.Key = GAcExperienceResetKey;
	Reset.bEnabled = Domain != nullptr;
	Reset.DisabledReason = Domain ? FText::GetEmpty() : NoSession;
	FAcUiMenuItem Fellowship;
	Fellowship.Label = LOCTEXT("ReportFellowship", "Report to Fellowship");
	Fellowship.Payload.Key = GAcExperienceReportFellowshipKey;
	Fellowship.bEnabled = Domain != nullptr;
	Fellowship.DisabledReason = Reset.DisabledReason;
	Fellowship.bSeparatorBefore = true;
	FAcUiMenuItem Allegiance;
	Allegiance.Label = LOCTEXT("ReportAllegiance", "Report to Allegiance");
	Allegiance.Payload.Key = GAcExperienceReportAllegianceKey;
	Allegiance.bEnabled = Domain != nullptr;
	Allegiance.DisabledReason = Reset.DisabledReason;
	Menu->SetItems({Reset, Fellowship, Allegiance});
	Menu->OpenAt(ScreenPosition);
	return true;
}

void UAcExperienceBarWidget::HandleMenuChosen(UAcUiContextMenu& ChosenMenu, const FAcUiPayload& Payload)
{
	ChosenMenu.Close();
	if (!Domain)
	{
		return;
	}
	if (Payload.Key == GAcExperienceResetKey)
	{
		Domain->ResetProgressTracking();
	}
	else if (Payload.Key == GAcExperienceReportFellowshipKey || Payload.Key == GAcExperienceReportAllegianceKey)
	{
		Domain->ReportProgress(Payload.Key == GAcExperienceReportFellowshipKey);
	}
}

/** #2660: Width's share of CanvasWidth in whole percents, as the profile keeps it (two decimals). */
static double AcExperienceShareForWidth(double Width, double CanvasWidth)
{
	return CanvasWidth > 1.0 ? FMath::RoundToDouble(Width / CanvasWidth * 100.0) / 100.0
		: AcUiHudZones::GExperienceDefaultWidthShare;
}

void UAcExperienceBarWidget::SyncWidth(const FVector2D& CanvasSize)
{
	// Before its first paint only the reference viewport is known.
	if (CanvasSize.X > 1.0 && CanvasSize.Y > 1.0)
	{
		LastCanvas = CanvasSize;
	}
	if (!Frame || bLayoutCaptured)
	{
		return;
	}
	if (bLayoutCaptureEnded)
	{
		// A resize released sets the share; one given up (or a move) left the width the share already gives.
		bLayoutCaptureEnded = false;
		const double Width = Frame->GetWidthOverride();
		if (!FMath::IsNearlyEqual(Width, AcUiHudZones::GetExperienceWidth(WidthShare, LastCanvas.X), 0.5))
		{
			WidthShare = AcExperienceShareForWidth(Width, LastCanvas.X);
		}
	}
	ApplyWidthShare(LastCanvas);
}

void UAcExperienceBarWidget::ApplyWidthShare(const FVector2D& Canvas)
{
	UAcUiWindowManager* WindowManager = GetPresentingWindowManager();
	if (!WindowManager)
	{
		WindowManager = UAcUiWindowManager::Get(GetWorld());
	}
	if (WindowManager && WindowManager->GetHudZoneOptions().ExperienceWidthShare != WidthShare)
	{
		FAcUiHudZoneOptions Options = WindowManager->GetHudZoneOptions();
		Options.ExperienceWidthShare = WidthShare;
		WindowManager->SetHudZoneOptions(Options);
	}
	if (!Frame)
	{
		return;
	}
	const float Width = static_cast<float>(AcUiHudZones::GetExperienceWidth(WidthShare, Canvas.X));
	if (!FMath::IsNearlyEqual(Frame->GetWidthOverride(), Width, 0.01f))
	{
		Frame->SetWidthOverride(Width);
	}
	// #8324: the height is the shape's whatever a resize or a reset left (they keep the size they captured).
	const float Height = static_cast<float>(GetFrameHeight());
	if (!FMath::IsNearlyEqual(Frame->GetHeightOverride(), Height, 0.01f))
	{
		Frame->SetHeightOverride(Height);
	}
}

FVector2D UAcExperienceBarWidget::SnapResizeSize(const FVector2D& Desired, const FVector2D& Maximum) const
{
	const double CanvasWidth = FMath::Max(1.0, LastCanvas.X);
	// Whole percents of the width, from the least share to the most that fits the canvas as painted (Size % scales it:
	// a margin clear at either end) and the room the press has.
	const double Scale = FMath::Max(0.01, GetAppliedElementScale());
	double Widest = AcUiHudZones::ClampExperienceWidthShare(1.0, CanvasWidth) / Scale;
	FBox2D Painted(ForceInit);
	if (GetFrameCanvasRect(Painted))
	{
		// About its centre (a moved bar's too): the margin kept on the nearer side.
		const double Margin = (CanvasWidth - AcUiHudZones::ClampExperienceWidthShare(1.0, CanvasWidth) * CanvasWidth) * 0.5;
		const double Centre = Painted.GetCenter().X;
		const double Room = 2.0 * FMath::Min(Centre - Margin, CanvasWidth - Margin - Centre);
		Widest = FMath::Min(Widest, FMath::Max(0.0, Room) / Scale / CanvasWidth);
	}
	const int32 Least = FMath::CeilToInt32(AcUiHudZones::GExperienceMinimumWidthShare * 100.0 - 0.001);
	const int32 Most = FMath::Min(FMath::FloorToInt32(Widest * 100.0 + 0.001),
		FMath::FloorToInt32(Maximum.X / CanvasWidth * 100.0 + 0.001));
	const int32 Percent = FMath::Clamp(FMath::RoundToInt32(Desired.X / CanvasWidth * 100.0), Least, FMath::Max(Least, Most));
	const double Width = FMath::Min(AcUiHudZones::GetExperienceWidth(Percent / 100.0, CanvasWidth), Maximum.X);
	return FVector2D(Width, GetFrameHeight());
}

FVector2D UAcExperienceBarWidget::ToProfileResizableSize(const FVector2D& Size, const FVector2D& Canvas) const
{
	const double CanvasWidth = Canvas.X > 1.0 ? Canvas.X : LastCanvas.X;
	// Still at the default share (a move, never resized): no `size`, so the bar keeps exactly two thirds.
	if (WidthShare == AcUiHudZones::GExperienceDefaultWidthShare &&
		FMath::IsNearlyEqual(Size.X, AcUiHudZones::GetExperienceWidth(WidthShare, CanvasWidth), 0.5))
	{
		return FVector2D::ZeroVector;
	}
	// The height is the shape's (8, or 12 split: #8324), never the player's, so the saved one is always the single bar's.
	return FVector2D(AcExperienceShareForWidth(Size.X, CanvasWidth), AcUiHudZones::GExperienceHeight);
}

bool UAcExperienceBarWidget::TakeProfileResizableSize(const FVector2D& Saved)
{
	// A width over 1 is no share (nothing writes one): the default, as with none.
	WidthShare = Saved.X > 0.0 && Saved.X <= 1.0 ? Saved.X : AcUiHudZones::GExperienceDefaultWidthShare;
	bLayoutCaptureEnded = false;
	ApplyWidthShare(LastCanvas);
	return true;
}

void UAcExperienceBarWidget::OnHudLayoutPointerCaptureChanged(bool bActive)
{
	bLayoutCaptured = bActive;
	if (!bActive)
	{
		bLayoutCaptureEnded = true;
	}
}

#undef LOCTEXT_NAMESPACE
