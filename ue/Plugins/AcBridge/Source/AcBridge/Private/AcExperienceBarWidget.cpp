#include "AcExperienceBarWidget.h"

#include "AcCharacterModel.h"
#include "AcEditHudDomain.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiHudZones.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/ProgressBar.h"
#include "Components/SizeBox.h"

/** How fast the fill eases to a new share (FInterpTo's speed: most of the way in about half a second). */
static constexpr float GAcExperienceEaseSpeed = 6.0f;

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

void UAcExperienceBarWidget::NativeConstruct()
{
	Super::NativeConstruct();
	// The viewport-sized root passes the pointer through; only the bar takes a hover (its tooltip).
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
	Super::NativeDestruct();
}

void UAcExperienceBarWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	// The width first, so the frame is placed at the size it paints.
	SyncWidth(FVector2D(MyGeometry.GetLocalSize()));
	Super::NativeTick(MyGeometry, InDeltaTime);
	const float Target = static_cast<float>(Progress.Fraction);
	if (Bar && ShownFraction != Target)
	{
		ShownFraction = FMath::FInterpTo(ShownFraction, Target, InDeltaTime, GAcExperienceEaseSpeed);
		if (FMath::IsNearlyEqual(ShownFraction, Target, 0.001f))
		{
			ShownFraction = Target;
		}
		Bar->SetPercent(ShownFraction);
	}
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

		Bar = WidgetTree->ConstructWidget<UProgressBar>(UProgressBar::StaticClass(), TEXT("ExperienceMeter"));
		// The bar takes the hover that shows its tooltip; it takes no click.
		Bar->SetVisibility(ESlateVisibility::Visible);
		Bar->SetPercent(ShownFraction);
		Frame->AddChild(Bar);
		UAcTooltipWidget::ApplyRich(Bar, FAcUiRichTooltipProvider::CreateWeakLambda(this, [this]()
		{
			return GetTooltipContent();
		}));
	}
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	ApplyTheme();
	return Built;
}

FAcUiRichTooltipContent UAcExperienceBarWidget::GetTooltipContent() const
{
	return Model && Model->IsValid() ? AcExperienceProgress::BuildTooltip(Progress) : FAcUiRichTooltipContent();
}

FLinearColor UAcExperienceBarWidget::GetFillColorForDiagnostics() const
{
	return AcUiTheme::Get().Get(Progress.State == EAcExperienceState::HighestLevel ? TEXT("color.positive")
		: TEXT("color.accent"), AcUiPresentation::IsHighContrast());
}

void UAcExperienceBarWidget::HandleCharacterChanged()
{
	Refresh();
}

void UAcExperienceBarWidget::Refresh()
{
	const bool bValid = Model && Model->IsValid();
	const FAcExperienceProgress Previous = Progress;
	Progress = bValid ? AcExperienceProgress::Compute(Model->GetLevel(), Model->GetTotalXp(), Model->GetAvailableXp(),
		Model->GetLevelThresholds()) : FAcExperienceProgress();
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
	bHasShown = bValid;
	if (Previous.State != Progress.State)
	{
		ApplyTheme();
	}
}

void UAcExperienceBarWidget::ApplyTheme()
{
	if (!Bar)
	{
		return;
	}
	// The kit meter's track and edge (as a vital meter's); the fill in horn, or positive at the highest level.
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	AcUiKitStyle::FVitalMeterPaint Paint = AcUiKitStyle::ResolveVitalMeter(EAcUiVital::Health, bHighContrast);
	Paint.Fill = GetFillColorForDiagnostics();
	Bar->SetWidgetStyle(AcUiKitStyle::MakeVitalMeterStyle(Paint));
	Bar->SetFillColorAndOpacity(FLinearColor::White);
	Bar->SetBorderPadding(FVector2D(AcUiKitMetrics::VitalMeterEdgeWidth, AcUiKitMetrics::VitalMeterEdgeWidth));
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
}

FVector2D UAcExperienceBarWidget::SnapResizeSize(const FVector2D& Desired, const FVector2D& Maximum) const
{
	FAcUiHudZoneSlot Zone;
	AcUiHudZones::FindSlot(GetHudPanelId(), LastCanvas, Zone);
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
	return FVector2D(Width, Zone.Reserved.Y);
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
	return FVector2D(AcExperienceShareForWidth(Size.X, CanvasWidth), Size.Y);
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
