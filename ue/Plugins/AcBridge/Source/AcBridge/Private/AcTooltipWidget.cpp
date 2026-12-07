#include "AcTooltipWidget.h"
#include "AcUiZBands.h"

#include "AcHudVisibility.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Engine/GameViewportClient.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiRichTooltip.h"
#include "Layout/WidgetPath.h"
#include "MattekarPlayerSettings.h"
#include "Templates/UnrealTemplate.h"

namespace
{
	constexpr float TooltipHideGraceSeconds = 0.075f;
	/** The panel's padding around its body, and the least room kept between it and the screen's edge. */
	constexpr float TooltipPanelPadding = 8.0f;
	constexpr float TooltipScreenMargin = 8.0f;
	/** How often a shown rich tooltip asks its provider again, so data that arrives appears. */
	constexpr float RichTooltipRefreshSeconds = 0.25f;

	TMap<TWeakObjectPtr<UWorld>, TWeakObjectPtr<UAcTooltipWidget>>& SharedTooltips()
	{
		static TMap<TWeakObjectPtr<UWorld>, TWeakObjectPtr<UAcTooltipWidget>> Instances;
		return Instances;
	}

	UAcTooltipWidget* FindSharedTooltip(const UWidget* Target)
	{
		UWorld* World = Target != nullptr ? Target->GetWorld() : nullptr;
		if (World == nullptr)
		{
			return nullptr;
		}
		if (const TWeakObjectPtr<UAcTooltipWidget>* Existing =
			SharedTooltips().Find(World))
		{
			return Existing->Get();
		}
		return nullptr;
	}

	UAcTooltipWidget* FindOrCreateSharedTooltip(UWidget* Target)
	{
		UWorld* World = Target != nullptr ? Target->GetWorld() : nullptr;
		if (World == nullptr)
		{
			return nullptr;
		}
		if (World->GetGameViewport() == nullptr)
		{
			return nullptr;
		}

		TMap<TWeakObjectPtr<UWorld>, TWeakObjectPtr<UAcTooltipWidget>>& Instances =
			SharedTooltips();
		for (auto It = Instances.CreateIterator(); It; ++It)
		{
			if (!It.Key().IsValid() || !It.Value().IsValid())
			{
				It.RemoveCurrent();
			}
		}

		if (const TWeakObjectPtr<UAcTooltipWidget>* Existing = Instances.Find(World))
		{
			return Existing->Get();
		}

		UAcTooltipWidget* Tooltip = CreateWidget<UAcTooltipWidget>(
			World, UAcTooltipWidget::StaticClass());
		if (Tooltip != nullptr)
		{
			Tooltip->AddToViewport(AcUiZBands::Tooltip);
			if (Tooltip->IsInViewport())
			{
				Instances.Add(World, Tooltip);
				return Tooltip;
			}
		}
		return nullptr;
	}
}

void UAcTooltipWidget::Apply(UWidget* Target, const FText& Text)
{
	ApplyPlain(Target, Text, false);
}

void UAcTooltipWidget::ApplyFitToText(UWidget* Target, const FText& Text)
{
	ApplyPlain(Target, Text, true);
}

bool UAcTooltipWidget::FitsToText(const UWidget* Target)
{
	const UAcTooltipWidget* Tooltip = Target != nullptr ? FindSharedTooltip(Target) : nullptr;
	return Tooltip != nullptr && Tooltip->FitToTextSources.Contains(Target);
}

void UAcTooltipWidget::ApplyPlain(UWidget* Target, const FText& Text, bool bFitToText)
{
	if (Target == nullptr)
	{
		return;
	}
	if (Text.IsEmpty())
	{
		if (UAcTooltipWidget* Existing = FindSharedTooltip(Target))
		{
			Existing->UnregisterSource(Target);
		}
		Target->SetToolTip(nullptr);
		Target->SetToolTipText(FText::GetEmpty());
		return;
	}
	UAcTooltipWidget* Tooltip = FindOrCreateSharedTooltip(Target);
	if (Tooltip == nullptr)
	{
		Target->SetToolTipText(Text);
		return;
	}
	Tooltip->RegisterSource(Target, Text, bFitToText);
	// The shared viewport surface owns presentation; sources carry data only.
	Target->SetToolTip(nullptr);
	Target->SetToolTipText(FText::GetEmpty());
}

void UAcTooltipWidget::ApplyRich(UWidget* Target, FAcUiRichTooltipProvider Provider)
{
	if (Target == nullptr)
	{
		return;
	}
	if (!Provider.IsBound())
	{
		Apply(Target, FText::GetEmpty());
		return;
	}
	UAcTooltipWidget* Tooltip = FindOrCreateSharedTooltip(Target);
	if (Tooltip == nullptr)
	{
		// No viewport (a test tree): the words as a plain Slate tooltip.
		Target->SetToolTipText(Provider.Execute().ToText());
		return;
	}
	Tooltip->RegisterRichSource(Target, MoveTemp(Provider));
	Target->SetToolTip(nullptr);
	Target->SetToolTipText(FText::GetEmpty());
}

bool UAcTooltipWidget::bBuildingFullDetail = false;
TOptional<FVector2D> UAcTooltipWidget::ViewportOverride;

void UAcTooltipWidget::SetViewportOverride(const TOptional<FVector2D>& ViewportUnits)
{
	ViewportOverride = ViewportUnits;
}

TOptional<FVector2D> UAcTooltipWidget::GetViewportOverride()
{
	return ViewportOverride;
}

FVector2D UAcTooltipWidget::GetRichTooltipRoom(const UWidget& Source)
{
	const FVector2D Viewport = GetTooltipViewport(Source);
	// The panel's padding and a margin, each side.
	const double Inset = 2.0 * (TooltipPanelPadding + TooltipScreenMargin);
	return FVector2D(FMath::Max(1.0, Viewport.X - Inset), FMath::Max(1.0, Viewport.Y - Inset));
}

bool UAcTooltipWidget::FitsOnScreen(const UWidget& Source, const FVector2D& PanelSize)
{
	const FVector2D Viewport = GetTooltipViewport(Source);
	return PanelSize.X <= Viewport.X - 2.0 * TooltipScreenMargin && PanelSize.Y <= Viewport.Y - 2.0 * TooltipScreenMargin;
}

FVector2D UAcTooltipWidget::GetTooltipViewport(const UWidget& Source)
{
	FVector2D Viewport = ViewportOverride.Get(FVector2D::ZeroVector);
	if (Viewport.X <= 0.0 || Viewport.Y <= 0.0)
	{
		if (const UAcTooltipWidget* Shared = FindSharedTooltip(&Source))
		{
			Viewport = Shared->LayerSize;
		}
	}
	if (Viewport.X <= 0.0 || Viewport.Y <= 0.0)
	{
		const UWorld* World = Source.GetWorld();
		if (UGameViewportClient* Client = World != nullptr ? World->GetGameViewport() : nullptr)
		{
			FVector2D Pixels = FVector2D::ZeroVector;
			Client->GetViewportSize(Pixels);
			const float Scale = UWidgetLayoutLibrary::GetViewportScale(Client);
			Viewport = Scale > 0.0f ? Pixels / Scale : FVector2D::ZeroVector;
		}
	}
	if (Viewport.X <= 0.0 || Viewport.Y <= 0.0)
	{
		// No screen yet (a test tree): the design target, a 1920x1080 screen at UI Scale 1.0.
		Viewport = FVector2D(1920.0, 1080.0);
	}
	return Viewport;
}

bool UAcTooltipWidget::IsFullDetailHeld()
{
	return bBuildingFullDetail ||
		(FSlateApplication::IsInitialized() && FSlateApplication::Get().GetModifierKeys().IsControlDown());
}

FText UAcTooltipWidget::GetText(const UWidget* Target, bool bFullDetail)
{
	if (Target == nullptr)
	{
		return FText::GetEmpty();
	}
	if (const UAcTooltipWidget* Tooltip = FindSharedTooltip(Target))
	{
		if (const FText* SharedText = Tooltip->SourceTexts.Find(Target))
		{
			return *SharedText;
		}
		if (const FAcUiRichTooltipProvider* Provider = Tooltip->RichSources.Find(Target);
			Provider != nullptr && Provider->IsBound())
		{
			TGuardValue<bool> FullDetail(bBuildingFullDetail, bBuildingFullDetail || bFullDetail);
			return Provider->Execute().ToText();
		}
	}
	return Target->GetToolTipText();
}

FAcUiRichTooltipContent UAcTooltipWidget::GetRichContent(const UWidget* Target)
{
	const UAcTooltipWidget* Tooltip = Target != nullptr ? FindSharedTooltip(Target) : nullptr;
	const FAcUiRichTooltipProvider* Provider = Tooltip != nullptr ? Tooltip->RichSources.Find(Target) : nullptr;
	return Provider != nullptr && Provider->IsBound() ? Provider->Execute() : FAcUiRichTooltipContent();
}

UAcTooltipWidget* UAcTooltipWidget::CreatePreview(const UWidget& Source, bool bFullDetail)
{
	const UAcTooltipWidget* Shared = FindSharedTooltip(&Source);
	const FText* Text = Shared != nullptr ? Shared->SourceTexts.Find(&Source) : nullptr;
	const FAcUiRichTooltipProvider* Provider = Shared != nullptr ? Shared->RichSources.Find(&Source) : nullptr;
	const bool bRich = Provider != nullptr && Provider->IsBound();
	UWorld* World = Source.GetWorld();
	if ((!bRich && (Text == nullptr || Text->IsEmpty())) || World == nullptr)
	{
		return nullptr;
	}
	UAcTooltipWidget* Preview = CreateWidget<UAcTooltipWidget>(World, UAcTooltipWidget::StaticClass());
	if (Preview == nullptr)
	{
		return nullptr;
	}
	if (Preview->TooltipPanel == nullptr)
	{
		return nullptr;
	}
	Preview->bPreview = true;
	if (bRich)
	{
		TGuardValue<bool> FullDetail(bBuildingFullDetail, bBuildingFullDetail || bFullDetail);
		Preview->SetRichContent(Provider->Execute());
	}
	else
	{
		Preview->SetText(*Text, Shared->FitToTextSources.Contains(&Source));
	}
	Preview->TooltipPanel->SetVisibility(ESlateVisibility::HitTestInvisible);
	return Preview;
}

FVector2D UAcTooltipWidget::MeasurePreview()
{
	ForceLayoutPrepass();
	return TooltipPanel != nullptr ? FVector2D(TooltipPanel->GetDesiredSize()) : FVector2D::ZeroVector;
}

void UAcTooltipWidget::TrackSlateSource(UWidget* Source)
{
	LastNegativePath.Reset();
	for (auto It = SlateSources.CreateIterator(); It; ++It)
	{
		if (It.Value().Get() == Source)
		{
			It.RemoveCurrent();
		}
	}
	if (const TSharedPtr<SWidget> CachedWidget = Source->GetCachedWidget())
	{
		SlateSources.Add(CachedWidget.Get(), Source);
	}
}

void UAcTooltipWidget::RegisterSource(UWidget* Source, const FText& Text, bool bFitToText)
{
	if (Source != nullptr)
	{
		RichSources.Remove(Source);
		SourceTexts.FindOrAdd(Source) = Text;
		if (bFitToText)
		{
			FitToTextSources.Add(Source);
		}
		else
		{
			FitToTextSources.Remove(Source);
		}
		TrackSlateSource(Source);
	}
}

void UAcTooltipWidget::RegisterRichSource(UWidget* Source, FAcUiRichTooltipProvider Provider)
{
	if (Source != nullptr)
	{
		SourceTexts.Remove(Source);
		FitToTextSources.Remove(Source);
		RichSources.FindOrAdd(Source) = MoveTemp(Provider);
		// A shown tooltip for this source asks the new provider at once.
		if (ActiveSource.Get() == Source)
		{
			RichRefreshRemaining = 0.0f;
		}
		TrackSlateSource(Source);
	}
}

void UAcTooltipWidget::UnregisterSource(UWidget* Source)
{
	if (Source != nullptr)
	{
		SourceTexts.Remove(Source);
		RichSources.Remove(Source);
		FitToTextSources.Remove(Source);
		LastNegativePath.Reset();
		for (auto It = SlateSources.CreateIterator(); It; ++It)
		{
			if (It.Value().Get() == Source)
			{
				It.RemoveCurrent();
			}
		}
	}
}

bool UAcTooltipWidget::IsRegistered(const UWidget* Source) const
{
	return Source != nullptr && (SourceTexts.Contains(Source) || RichSources.Contains(Source));
}

FText UAcTooltipWidget::GetSourceText(const UWidget* Source) const
{
	if (Source != nullptr)
	{
		if (const FText* Text = SourceTexts.Find(Source))
		{
			return *Text;
		}
	}
	return FText::GetEmpty();
}

void UAcTooltipWidget::SetText(const FText& Text, bool bFitToText)
{
	TooltipText = Text;
	bShowingRich = false;
	if (bShowingFitToText != bFitToText)
	{
		bShowingFitToText = bFitToText;
		UpdateLayoutForTextScale();
	}
	if (TextBlock != nullptr)
	{
		TextBlock->SetText(TooltipText);
		TextBlock->SetVisibility(ESlateVisibility::HitTestInvisible);
	}
	if (RichBody != nullptr)
	{
		RichBody->SetVisibility(ESlateVisibility::Collapsed);
	}
}

void UAcTooltipWidget::SetRichContent(const FAcUiRichTooltipContent& Content)
{
	TooltipText = FText::GetEmpty();
	bShowingRich = true;
	if (TextBlock != nullptr)
	{
		TextBlock->SetVisibility(ESlateVisibility::Collapsed);
	}
	if (RichBody != nullptr)
	{
		RichBody->SetContent(Content);
		RichBody->SetVisibility(ESlateVisibility::HitTestInvisible);
	}
}

bool UAcTooltipWidget::Initialize()
{
	const bool bSuperInitialized = Super::Initialize();
	// Here, not in NativeOnInitialized: UE runs that only when the widget has a player context, and
	// the world's shared tooltip can be created before the world has a player controller (a
	// packaged game builds a kit window on its first frame). Created then, it never had a panel and
	// no tooltip in that world ever showed.
	BuildPanel();
	return bSuperInitialized;
}

void UAcTooltipWidget::BuildPanel()
{
	if (WidgetTree == nullptr || TooltipPanel != nullptr)
	{
		return;
	}
	UCanvasPanel* Layer = WidgetTree->ConstructWidget<UCanvasPanel>(
		UCanvasPanel::StaticClass(), TEXT("TooltipLayer"));
	Layer->SetVisibility(ESlateVisibility::HitTestInvisible);
	TooltipPanel = AcTextStyle::MakePanel(
		WidgetTree, TEXT("TooltipPanel"), AcTextStyle::Panel(), FMargin(TooltipPanelPadding));
	TextBlock = AcTextStyle::MakeText(
		WidgetTree, TEXT("TooltipText"), TooltipText,
		AcTextStyle::EAcTextRole::Caption,
		AcTextStyle::EAcTextSurface::Settings);
	TextBlock->SetAutoWrapText(false);
	// The panel holds the plain text or a rich body, whichever the hovered source registered.
	RichBody = WidgetTree->ConstructWidget<UAcUiRichTooltip>(
		UAcUiRichTooltip::StaticClass(), TEXT("TooltipRichBody"));
	RichBody->SetVisibility(ESlateVisibility::Collapsed);
	UVerticalBox* Body = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("TooltipBody"));
	Body->SetVisibility(ESlateVisibility::HitTestInvisible);
	Body->AddChildToVerticalBox(TextBlock);
	Body->AddChildToVerticalBox(RichBody);
	TooltipPanel->SetContent(Body);
	TooltipPanel->SetVisibility(ESlateVisibility::Collapsed);
	UCanvasPanelSlot* PanelSlot = Layer->AddChildToCanvas(TooltipPanel);
	PanelSlot->SetAutoSize(true);
	PanelSlot->SetPosition(FVector2D::ZeroVector);
	WidgetTree->RootWidget = Layer;
	UpdateLayoutForTextScale();
}

void UAcTooltipWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SetVisibility(ESlateVisibility::HitTestInvisible);
	ActiveSource.Reset();
	HideGraceRemaining = 0.0f;
	UpdateLayoutForTextScale();
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(
		this, [this]() { UpdateLayoutForTextScale(); });
}

void UAcTooltipWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	ActiveSource.Reset();
	HideGraceRemaining = 0.0f;
	Super::NativeDestruct();
}

void UAcTooltipWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (bPreview)
	{
		return;
	}
	// The room a provider fits a tall tooltip to (GetRichTooltipRoom).
	LayerSize = MyGeometry.GetLocalSize();
	// No tooltip while something is being dragged: the drag carries its own picture and hint, and a
	// tooltip beside it doubles the floating windows (ADR 0046 kit rule).
	const bool bDragging = FSlateApplication::Get().IsDragDropping();
	// Nor while a kit dropdown's list is open (#2467): it covers whatever registered a tooltip under
	// it. Asked of the kit, not the application's menu stack, so an editor menu during PIE hides
	// nothing; the kit context menu keeps its entries' tooltips.
	const bool bMenuOpen = UAcUiDropdown::IsAnyListOpen();
	const bool bSuppressTooltip = bDragging || bMenuOpen || AcHudVisibility::IsOriginalViewPresented(GetWorld());
	UWidget* HoveredSource = bSuppressTooltip ? nullptr : FindHoveredSource();
	if (TooltipPanel == nullptr)
	{
		return;
	}
	if (HoveredSource == nullptr)
	{
		HideGraceRemaining -= InDeltaTime;
		if (!bSuppressTooltip && HideGraceRemaining > 0.0f &&
			TooltipPanel->GetVisibility() != ESlateVisibility::Collapsed)
		{
			return;
		}
		HideGraceRemaining = 0.0f;
		ActiveSource.Reset();
		TooltipPanel->SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	HideGraceRemaining = TooltipHideGraceSeconds;

	// Ctrl pressed or released over a rich tooltip: its full detail comes or goes at once.
	const bool bFullDetail = IsFullDetailHeld();
	if (bFullDetail != bLastFullDetail)
	{
		bLastFullDetail = bFullDetail;
		RichRefreshRemaining = 0.0f;
	}
	const bool bNewSource = ActiveSource.Get() != HoveredSource;
	if (const FAcUiRichTooltipProvider* Provider = RichSources.Find(HoveredSource);
		Provider != nullptr && Provider->IsBound())
	{
		RichRefreshRemaining -= InDeltaTime;
		if (bNewSource || !bShowingRich || RichRefreshRemaining <= 0.0f)
		{
			RichRefreshRemaining = RichTooltipRefreshSeconds;
			ActiveSource = HoveredSource;
			SetRichContent(Provider->Execute());
			TooltipPanel->SetVisibility(ESlateVisibility::HitTestInvisible);
			ForceLayoutPrepass();
		}
	}
	else
	{
		const FText SourceText = GetSourceText(HoveredSource);
		const bool bFitToText = FitToTextSources.Contains(HoveredSource);
		if (bNewSource || bShowingRich || bShowingFitToText != bFitToText || !TooltipText.EqualTo(SourceText))
		{
			ActiveSource = HoveredSource;
			SetText(SourceText, bFitToText);
			TooltipPanel->SetVisibility(ESlateVisibility::HitTestInvisible);
			ForceLayoutPrepass();
		}
	}
	UpdateCursorPlacement(MyGeometry);
}

UWidget* UAcTooltipWidget::FindHoveredSource()
{
	FSlateApplication& SlateApplication = FSlateApplication::Get();
	const FWidgetPath WidgetsUnderCursor = SlateApplication.LocateWindowUnderMouse(
		SlateApplication.GetCursorPos(),
		SlateApplication.GetInteractiveTopLevelWindows(), true);

	bool bRemovedSource = false;
	for (auto It = SourceTexts.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
			bRemovedSource = true;
		}
	}
	for (auto It = RichSources.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
			bRemovedSource = true;
		}
	}
	for (auto It = FitToTextSources.CreateIterator(); It; ++It)
	{
		if (!It->IsValid())
		{
			It.RemoveCurrent();
		}
	}
	if (bRemovedSource)
	{
		LastNegativePath.Reset();
	}
	for (auto It = SlateSources.CreateIterator(); It; ++It)
	{
		UWidget* SourceWidget = It.Value().Get();
		if (!IsRegistered(SourceWidget))
		{
			It.RemoveCurrent();
		}
	}

	if (!WidgetsUnderCursor.IsValid())
	{
		LastNegativePath.Reset();
		return nullptr;
	}
	if (LastNegativePath.Num() == WidgetsUnderCursor.Widgets.Num())
	{
		bool bSamePath = true;
		for (int32 PathIndex = 0; PathIndex < WidgetsUnderCursor.Widgets.Num(); ++PathIndex)
		{
			const TSharedPtr<SWidget> CachedWidget = LastNegativePath[PathIndex].Pin();
			if (!CachedWidget.IsValid() || CachedWidget.Get() !=
				&WidgetsUnderCursor.Widgets[PathIndex].Widget.Get())
			{
				bSamePath = false;
				break;
			}
		}
		if (bSamePath)
		{
			return nullptr;
		}
	}
	// A source whose Slate widget was rebuilt since it registered is found by a walk over every
	// registered source, and remembered again.
	TArray<UWidget*> Registered;
	Registered.Reserve(SourceTexts.Num() + RichSources.Num());
	for (const TPair<TWeakObjectPtr<UWidget>, FText>& Source : SourceTexts)
	{
		Registered.Add(Source.Key.Get());
	}
	for (const TPair<TWeakObjectPtr<UWidget>, FAcUiRichTooltipProvider>& Source : RichSources)
	{
		Registered.Add(Source.Key.Get());
	}
	for (int32 PathIndex = WidgetsUnderCursor.Widgets.Num() - 1;
		PathIndex >= 0; --PathIndex)
	{
		const TSharedRef<SWidget>& SlateWidget =
			WidgetsUnderCursor.Widgets[PathIndex].Widget;
		if (const TWeakObjectPtr<UWidget>* CachedSource =
			SlateSources.Find(&SlateWidget.Get()))
		{
			UWidget* SourceWidget = CachedSource->Get();
			if (SourceWidget != nullptr &&
				SourceWidget->GetCachedWidget().Get() == &SlateWidget.Get())
			{
				LastNegativePath.Reset();
				return SourceWidget;
			}
			SlateSources.Remove(&SlateWidget.Get());
		}
		for (UWidget* SourceWidget : Registered)
		{
			if (SourceWidget != nullptr &&
				SourceWidget->GetCachedWidget().Get() == &SlateWidget.Get())
			{
				TrackSlateSource(SourceWidget);
				return SourceWidget;
			}
		}
	}
	LastNegativePath.Reset(WidgetsUnderCursor.Widgets.Num());
	for (int32 PathIndex = 0; PathIndex < WidgetsUnderCursor.Widgets.Num(); ++PathIndex)
	{
		LastNegativePath.Add(WidgetsUnderCursor.Widgets[PathIndex].Widget);
	}
	return nullptr;
}

void UAcTooltipWidget::UpdateCursorPlacement(const FGeometry& MyGeometry)
{
	if (!FSlateApplication::IsInitialized() || TooltipPanel == nullptr)
	{
		return;
	}
	UCanvasPanelSlot* PanelSlot = Cast<UCanvasPanelSlot>(TooltipPanel->Slot);
	if (PanelSlot == nullptr)
	{
		return;
	}

	FSlateApplication& SlateApplication = FSlateApplication::Get();
	const FVector2D CursorLocal =
		MyGeometry.AbsoluteToLocal(SlateApplication.GetCursorPos());
	const FVector2D TooltipSize = TooltipPanel->GetDesiredSize();
	const FVector2D RootSize = MyGeometry.GetLocalSize();
	const double MaxX = FMath::Max(0.0, RootSize.X - TooltipSize.X);
	const double MaxY = FMath::Max(0.0, RootSize.Y - TooltipSize.Y);
	const double AboveY = CursorLocal.Y - TooltipSize.Y - 8.0;
	const double BelowY = CursorLocal.Y + 12.0;
	PanelSlot->SetPosition(FVector2D(
		FMath::Clamp(CursorLocal.X + 12.0, 0.0, MaxX),
		FMath::Clamp(AboveY >= 0.0 ? AboveY : BelowY, 0.0, MaxY)));
}

void UAcTooltipWidget::UpdateLayoutForTextScale()
{
	if (TextBlock == nullptr)
	{
		return;
	}
	const float TextScale = FMath::Max(
		0.1f, AcUiPresentation::GetTextScale());
	// Keep the Latency tooltip's compact floor, but bound longer item and description
	// tooltips. Scaling the bounds with the font preserves the same readable line length.
	// A short label's tooltip (ApplyFitToText, #2318) has no floor: its panel fits its words.
	TextBlock->SetMinDesiredWidth(bShowingFitToText ? 0.0f : 220.0f * TextScale);
	TextBlock->SetWrapTextAt(360.0f * TextScale);
	if (TooltipPanel != nullptr &&
		TooltipPanel->GetVisibility() != ESlateVisibility::Collapsed)
	{
		ForceLayoutPrepass();
	}
}
