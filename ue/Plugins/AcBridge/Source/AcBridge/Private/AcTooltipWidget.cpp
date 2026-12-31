#include "AcTooltipWidget.h"
#include "AcUiZBands.h"

#include "AcHoverCardPin.h"
#include "AcHudVisibility.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Engine/GameViewportClient.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiRichTooltip.h"
#include "Layout/WidgetPath.h"
#include "Kit/AcUiSkinBorder.h"
#include "MattekarPlayerSettings.h"
#include "Templates/UnrealTemplate.h"

namespace
{
	constexpr float TooltipHideGraceSeconds = 0.075f;
	/** The panel's padding around its body, and the least room kept between it and the screen's edge. */
	constexpr float TooltipPanelPadding = 8.0f;
	constexpr float TooltipScreenMargin = 8.0f;
	/** ACUI plain tooltip target line height at Text Scale 1.0 (standards/windows/tooltip.md: 13 regular on 19 line). */
	constexpr float AcUiPlainTooltipLineHeight = 19.0f;
	/** ACUI plain tooltip padding: 9 horizontal, 3 inside the 2-unit frame (= 10 total vertical, 7 top / 3 bottom to counter Slate's bottom line-height leading so glyphs centre in the 29-unit box). */
	constexpr float AcUiPlainTooltipPadX = 9.0f;
	constexpr float AcUiPlainTooltipPadTop = 7.0f;
	constexpr float AcUiPlainTooltipPadBottom = 3.0f;
	/** How often a shown rich tooltip asks its provider again, so data that arrives appears. */
	constexpr float RichTooltipRefreshSeconds = 0.25f;
	/** #8750: how often a held card checks its slot and item (hover_descriptions.md: five times a second). */
	constexpr float HeldCardCheckSeconds = 0.2f;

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

void UAcTooltipWidget::ApplyRichBeside(UWidget* Target, FAcUiRichTooltipProvider Provider)
{
	const bool bBound = Provider.IsBound();
	ApplyRich(Target, MoveTemp(Provider));
	UAcTooltipWidget* const Tooltip = Target && bBound ? FindSharedTooltip(Target) : nullptr;
	if (Tooltip)
	{
		Tooltip->BesideSources.Add(Target);
	}
}

bool UAcTooltipWidget::bBuildingFullDetail = false;
TOptional<FVector2D> UAcTooltipWidget::ViewportOverride;
TOptional<FVector2D> UAcTooltipWidget::PointerOverride;
bool UAcTooltipWidget::bPointerOverrideShift = false;

void UAcTooltipWidget::SetPointerOverride(const TOptional<FVector2D>& Point, bool bShiftHeld)
{
	PointerOverride = Point;
	bPointerOverrideShift = Point.IsSet() && bShiftHeld;
}

bool UAcTooltipWidget::IsHoverCardHeld(const UWorld* World, FAcUiHoverCardHot* OutSide)
{
	const TWeakObjectPtr<UAcTooltipWidget>* Found = World != nullptr
		? SharedTooltips().Find(const_cast<UWorld*>(World)) : nullptr;
	const UAcTooltipWidget* Tooltip = Found != nullptr ? Found->Get() : nullptr;
	if (OutSide)
	{
		*OutSide = Tooltip != nullptr && Tooltip->bHeld ? Tooltip->HeldSide : FAcUiHoverCardHot();
	}
	return Tooltip != nullptr && Tooltip->bHeld;
}

FVector2D UAcTooltipWidget::GetPointerPosition(const FGeometry& LayerGeometry)
{
	if (PointerOverride.IsSet())
	{
		// Layout units on the viewport, as the shared layer lays out.
		return LayerGeometry.LocalToAbsolute(PointerOverride.GetValue());
	}
	return FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetCursorPos() : FVector2D::ZeroVector;
}

bool UAcTooltipWidget::IsShiftHeld()
{
	if (PointerOverride.IsSet())
	{
		return bPointerOverrideShift;
	}
	return FSlateApplication::IsInitialized() && FSlateApplication::Get().GetModifierKeys().IsShiftDown();
}

bool UAcTooltipWidget::IsGameFocused()
{
	return PointerOverride.IsSet() || (FSlateApplication::IsInitialized() && FSlateApplication::Get().IsActive());
}

#if !UE_BUILD_SHIPPING
// #8750 tooling: `ac.Ui.TooltipPointer <x> <y> [shift]` reads that point (layout units on the viewport) as the pointer
// for the shared tooltips, Shift held when `shift` is given; `ac.Ui.TooltipPointer off` hands back the OS cursor.
static FAutoConsoleCommand GAcTooltipPointerCommand(
	TEXT("ac.Ui.TooltipPointer"),
	TEXT("ac.Ui.TooltipPointer <x> <y> [shift] | off: drive the shared tooltips from a point in layout units (and Shift)"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (Args.Num() >= 2)
		{
			const bool bShift = Args.Num() >= 3 && Args[2].Equals(TEXT("shift"), ESearchCase::IgnoreCase);
			UAcTooltipWidget::SetPointerOverride(FVector2D(FCString::Atod(*Args[0]), FCString::Atod(*Args[1])), bShift);
			UE_LOG(LogTemp, Display, TEXT("ac.Ui.TooltipPointer %s %s%s"), *Args[0], *Args[1], bShift ? TEXT(" shift") : TEXT(""));
			return;
		}
		UAcTooltipWidget::SetPointerOverride(TOptional<FVector2D>(), false);
		UE_LOG(LogTemp, Display, TEXT("ac.Ui.TooltipPointer off"));
	}));
#endif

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
	// The panel's padding (0 on hover cards, which own their own side margin) and a screen margin, each side.
	const double PanelPad = AcUiTheme::UsesHoverCardLayout() ? 0.0 : TooltipPanelPadding;
	const double Inset = 2.0 * (PanelPad + TooltipScreenMargin);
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

static UAcTooltipWidget::FGamepadView GGamepadView;

void UAcTooltipWidget::SetGamepadView(const FGamepadView& View)
{
	GGamepadView = View;
}

bool UAcTooltipWidget::IsFullDetailHeld()
{
	return bBuildingFullDetail || GGamepadView.bFullDetail ||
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
		BesideSources.Remove(Source);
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
		BesideSources.Remove(Source);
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
		BesideSources.Remove(Source);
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
	ShownCard.Reset();
	const bool bModeChanged = bShowingRich || bShowingHoverCard || bShowingFitToText != bFitToText;
	bShowingRich = false;
	bShowingHoverCard = false;
	bShowingFitToText = bFitToText;
	if (bModeChanged)
	{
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
	const bool bHoverCard = Content.HoverCard.IsValid();
	ShownCard = Content.HoverCard;
	const bool bModeChanged = !bShowingRich || bShowingHoverCard != bHoverCard;
	bShowingRich = true;
	bShowingHoverCard = bHoverCard;
	if (bModeChanged)
	{
		UpdateLayoutForTextScale();
	}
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
	// #8750: only a held card (and its side window) takes the pointer; everything else on the layer lets it through.
	Layer->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	// #8689: it stands on an interface skin's tooltip piece while the skin has one (ACUI's), else the kit's panel.
	UAcUiSkinBorder* SkinPanel = Cast<UAcUiSkinBorder>(AcTextStyle::MakePanel(WidgetTree, TEXT("TooltipPanel"),
		AcTextStyle::Panel(), FMargin(TooltipPanelPadding), UAcUiSkinBorder::StaticClass()));
	SkinPanel->SetSkinFamily(FName(TEXT("tooltip")));
	TooltipPanel = SkinPanel;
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
	TooltipPanel->OnMouseButtonDownEvent.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UAcTooltipWidget, HandleHeldPanelPress));
	BuildSidePanel(*Layer);
	WidgetTree->RootWidget = Layer;
	UpdateLayoutForTextScale();
}

void UAcTooltipWidget::BuildSidePanel(UCanvasPanel& Layer)
{
	UAcUiSkinBorder* SkinPanel = Cast<UAcUiSkinBorder>(AcTextStyle::MakePanel(WidgetTree, TEXT("TooltipSidePanel"),
		AcTextStyle::Panel(), FMargin(0.0f), UAcUiSkinBorder::StaticClass()));
	SkinPanel->SetSkinFamily(FName(TEXT("tooltip")));
	SkinPanel->SetThinBorder(true);
	SidePanel = SkinPanel;
	SideBody = WidgetTree->ConstructWidget<UAcUiRichTooltip>(UAcUiRichTooltip::StaticClass(), TEXT("TooltipSideBody"));
	SideBody->SetVisibility(ESlateVisibility::HitTestInvisible);
	SidePanel->SetContent(SideBody);
	SidePanel->SetVisibility(ESlateVisibility::Collapsed);
	SidePanel->OnMouseButtonDownEvent.BindUFunction(this, GET_FUNCTION_NAME_CHECKED(UAcTooltipWidget, HandleHeldPanelPress));
	UCanvasPanelSlot* SideSlot = Layer.AddChildToCanvas(SidePanel);
	SideSlot->SetAutoSize(true);
	SideSlot->SetPosition(FVector2D::ZeroVector);
}

FEventReply UAcTooltipWidget::HandleHeldPanelPress(FGeometry MyGeometry, const FPointerEvent& MouseEvent)
{
	(void)MyGeometry;
	(void)MouseEvent;
	if (!bHeld)
	{
		return FEventReply(false);
	}
	// The press closes the card (UpdateHeldCard sees it next frame); it reaches nothing under the card.
	return FEventReply(true);
}

void UAcTooltipWidget::NativeConstruct()
{
	Super::NativeConstruct();
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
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
	EndHold(true);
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
	const bool bSuppressTooltip = bDragging || bMenuOpen || GGamepadView.bHidden ||
		AcHudVisibility::IsOriginalViewPresented(GetWorld());
	if (TooltipPanel == nullptr)
	{
		return;
	}
	// #8750: a Shift-held item card stays where it is and is driven by the hold, not by the hover.
	if (UpdateHeldCard(MyGeometry, InDeltaTime, bSuppressTooltip))
	{
		return;
	}
	const FVector2D Pointer = GetPointerPosition(MyGeometry);
	UWidget* const Focused = FindFocusSource(Pointer);
	UWidget* HoveredSource = bSuppressTooltip ? nullptr : Focused ? Focused : FindHoveredSource(Pointer);
	// After a press closed a held card, its slot shows no card until the pointer leaves it.
	if (HoveredSource != nullptr && HoveredSource == DismissedSource.Get())
	{
		HoveredSource = nullptr;
	}
	else
	{
		DismissedSource.Reset();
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
	const bool bBeside = HoveredSource == Focused || BesideSources.Contains(HoveredSource);
	if (UCanvasPanelSlot* const PanelSlot = bBeside ? Cast<UCanvasPanelSlot>(TooltipPanel->Slot) : nullptr)
	{
		const FGeometry& Place = HoveredSource->GetCachedGeometry();
		PanelSlot->SetPosition(FindPlaceBeside(FBox2D(FVector2D(MyGeometry.AbsoluteToLocal(Place.GetAbsolutePosition())),
			FVector2D(MyGeometry.AbsoluteToLocal(Place.GetAbsolutePosition() + Place.GetAbsoluteSize()))),
			TooltipPanel->GetDesiredSize(), MyGeometry.GetLocalSize()));
		return;
	}
	UpdateCursorPlacement(MyGeometry, Pointer);
}

void UAcTooltipWidget::ShowForFocus(const UWidget& Context, UWidget* Source)
{
	UAcTooltipWidget* const Tooltip = FindSharedTooltip(&Context);
	if (Tooltip && Tooltip->FocusSource.Get() != Source)
	{
		Tooltip->FocusSource = Source;
		Tooltip->FocusPointer.Reset();
		Tooltip->bFocusSourceNew = Source != nullptr;
	}
}

UWidget* UAcTooltipWidget::FindFocusSource(const FVector2D& Pointer)
{
	static constexpr double StillPixels = 4.0;
	UWidget* const Source = FocusSource.Get();
	if (!Source || !IsRegistered(Source) || !Source->GetCachedWidget())
	{
		return nullptr;
	}
	if (bFocusSourceNew)
	{
		bFocusSourceNew = false;
		FocusPointer = Pointer;
	}
	if (FocusPointer && FVector2D::Distance(*FocusPointer, Pointer) > StillPixels)
	{
		FocusPointer.Reset();
	}
	return FocusPointer ? Source : nullptr;
}

FVector2D UAcTooltipWidget::FindPlaceBeside(const FBox2D& Source, const FVector2D& TooltipSize, const FVector2D& ScreenSize)
{
	static constexpr double Gap = 10.0;
	const FVector2D Last = FVector2D::Max(ScreenSize - TooltipSize, FVector2D::ZeroVector);
	const double Right = Source.Max.X + Gap;
	const double Left = Source.Min.X - Gap - TooltipSize.X;
	if (Right <= Last.X || Left >= 0.0)
	{
		return FVector2D(Right <= Last.X ? Right : Left, FMath::Clamp(Source.Min.Y, 0.0, Last.Y));
	}
	const double Under = Source.Max.Y + Gap;
	return FVector2D(FMath::Clamp(Source.Min.X, 0.0, Last.X), Under <= Last.Y ? Under
		: FMath::Max(0.0, Source.Min.Y - Gap - TooltipSize.Y));
}

UWidget* UAcTooltipWidget::FindHoveredSource(const FVector2D& Pointer)
{
	FSlateApplication& SlateApplication = FSlateApplication::Get();
	const FWidgetPath WidgetsUnderCursor = SlateApplication.LocateWindowUnderMouse(
		Pointer, SlateApplication.GetInteractiveTopLevelWindows(), true);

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

void UAcTooltipWidget::UpdateCursorPlacement(const FGeometry& MyGeometry, const FVector2D& Pointer)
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

	const FVector2D CursorLocal = MyGeometry.AbsoluteToLocal(Pointer);
	const FVector2D TooltipSize = TooltipPanel->GetDesiredSize();
	const FVector2D RootSize = MyGeometry.GetLocalSize();
	const double MaxX = FMath::Max(0.0, RootSize.X - TooltipSize.X);
	const double MaxY = FMath::Max(0.0, RootSize.Y - TooltipSize.Y);
	if (GGamepadView.Windows.bIsValid)
	{
		constexpr double Gap = 10.0;
		const double Left = MyGeometry.AbsoluteToLocal(GGamepadView.Windows.Min).X - Gap - TooltipSize.X;
		const double Right = MyGeometry.AbsoluteToLocal(GGamepadView.Windows.Max).X + Gap;
		if (Right <= MaxX || Left >= 0.0)
		{
			const double X = Right <= MaxX ? Right : Left;
			double Lowest = MaxY;
			if (GGamepadView.Hints.bIsValid && X < MyGeometry.AbsoluteToLocal(GGamepadView.Hints.Max).X)
			{
				Lowest = FMath::Clamp(MyGeometry.AbsoluteToLocal(GGamepadView.Hints.Min).Y - Gap - TooltipSize.Y, 0.0, MaxY);
			}
			PanelSlot->SetPosition(FVector2D(X, FMath::Clamp(CursorLocal.Y - 24.0, 0.0, Lowest)));
			return;
		}
	}
	const FBox2D& Marked = GGamepadView.Mark;
	PanelSlot->SetPosition(FindPlaceByPointer(CursorLocal, TooltipSize, RootSize, Marked.bIsValid
		? FBox2D(FVector2D(MyGeometry.AbsoluteToLocal(Marked.Min)), FVector2D(MyGeometry.AbsoluteToLocal(Marked.Max)))
		: FBox2D(ForceInit)));
}

FVector2D UAcTooltipWidget::FindPlaceByPointer(const FVector2D& Pointer, const FVector2D& TooltipSize, const FVector2D& ScreenSize,
	const FBox2D& Mark)
{
	const double MaxX = FMath::Max(0.0, ScreenSize.X - TooltipSize.X);
	const double MaxY = FMath::Max(0.0, ScreenSize.Y - TooltipSize.Y);
	double AboveY = Pointer.Y - TooltipSize.Y - 8.0;
	double BelowY = Pointer.Y + 12.0;
	if (Mark.bIsValid)
	{
		// The mark reaches a little past what it is around.
		constexpr double MarkGap = 12.0;
		const double OverMark = Mark.Min.Y - MarkGap - TooltipSize.Y;
		const double UnderMark = Mark.Max.Y + MarkGap;
		if (OverMark >= 0.0 || UnderMark <= MaxY)
		{
			AboveY = OverMark;
			BelowY = UnderMark;
		}
	}
	return FVector2D(FMath::Clamp(Pointer.X + 12.0, 0.0, MaxX), FMath::Clamp(AboveY >= 0.0 ? AboveY : BelowY, 0.0, MaxY));
}

bool UAcTooltipWidget::UpdateHeldCard(const FGeometry& MyGeometry, float InDeltaTime, bool bSuppressTooltip)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	const bool bMouseDown = !FSlateApplication::Get().GetPressedMouseButtons().IsEmpty();
	const bool bPressed = bMouseDown && !bLastMouseDown;
	bLastMouseDown = bMouseDown;
	// Only where the theme lays tooltips out as hover cards (ACUI today), and only item cards.
	const bool bCardLayout = AcUiTheme::UsesHoverCardLayout();
	if (!bHeld && (!bCardLayout || !IsShiftHeld()))
	{
		return false;
	}

	UWidget* Source = ActiveSource.Get();
	const FVector2D Pointer = GetPointerPosition(MyGeometry);
	AcHoverCardPin::FInput Input;
	Input.bShiftDown = IsShiftHeld();
	Input.bAppActive = IsGameFocused();
	Input.bPressed = bPressed;
	Input.bItemCardShown = bCardLayout && !bSuppressTooltip && Source != nullptr && ShownCard.IsValid() &&
		ShownCard->HeldItemId != 0 && TooltipPanel->GetVisibility() != ESlateVisibility::Collapsed;
	if (bHeld)
	{
		bool bAlive = bCardLayout && !bSuppressTooltip && Source != nullptr;
		HeldCheckRemaining -= InDeltaTime;
		if (bAlive && HeldCheckRemaining <= 0.0f)
		{
			HeldCheckRemaining = HeldCardCheckSeconds;
			bAlive = RefreshHeldSource();
		}
		Input.bSourceAlive = bAlive;
		Input.bPointerOnSource = Source != nullptr && Source->GetCachedGeometry().IsUnderLocation(Pointer);
		Input.Hot = RichBody != nullptr ? AcUiHoverCard::FindHotAt(RichBody->GetHoverCardHotRows(), Pointer)
			: FAcUiHoverCardHot();
	}
	AcHoverCardPin::FState State;
	State.bHeld = bHeld;
	State.Side = HeldSide;
	const AcHoverCardPin::EOutcome Outcome = AcHoverCardPin::Step(State, Input);
	bHeld = State.bHeld;
	HeldSide = State.Side;
	switch (Outcome)
	{
	case AcHoverCardPin::EOutcome::Held:
		HeldCheckRemaining = HeldCardCheckSeconds;
		// The pointer can now rest on the card: it takes the pointer, so nothing under it is hovered or clicked.
		TooltipPanel->SetVisibility(ESlateVisibility::Visible);
		UpdateSideWindow(MyGeometry);
		return true;
	case AcHoverCardPin::EOutcome::StaysHeld:
		UpdateSideWindow(MyGeometry);
		return true;
	case AcHoverCardPin::EOutcome::Released:
		EndHold(false);
		return false;
	case AcHoverCardPin::EOutcome::Close:
		if (bPressed)
		{
			DismissedSource = Source;
		}
		EndHold(true);
		return true;
	case AcHoverCardPin::EOutcome::None:
	default:
		return false;
	}
}

bool UAcTooltipWidget::RefreshHeldSource()
{
	UWidget* Source = ActiveSource.Get();
	const FAcUiRichTooltipProvider* Provider = Source != nullptr ? RichSources.Find(Source) : nullptr;
	if (Provider == nullptr || !Provider->IsBound())
	{
		return false;
	}
	// The slot is still on screen: its window open, nothing over it collapsed or hidden.
	const TSharedPtr<SWidget> SlateSource = Source->GetCachedWidget();
	FWidgetPath Path;
	if (!SlateSource.IsValid() ||
		!FSlateApplication::Get().GeneratePathToWidgetUnchecked(SlateSource.ToSharedRef(), Path, EVisibility::Visible))
	{
		return false;
	}
	// And its card still describes the held item (not one moved into its place, nor none).
	const int64 HeldItem = ShownCard.IsValid() ? ShownCard->HeldItemId : 0;
	const FAcUiRichTooltipContent Content = Provider->Execute();
	if (HeldItem == 0 || !Content.HoverCard.IsValid() || Content.HoverCard->HeldItemId != HeldItem)
	{
		return false;
	}
	SetRichContent(Content);
	return true;
}

void UAcTooltipWidget::UpdateSideWindow(const FGeometry& MyGeometry)
{
	const FAcUiHoverCardHotRows* Rows = RichBody != nullptr ? &RichBody->GetHoverCardHotRows() : nullptr;
	if (Rows != nullptr)
	{
		AcUiHoverCard::ShowHotBand(*Rows, HeldSide);
	}
	const TSharedPtr<const FAcUiHoverCardData> Side = ShownCard.IsValid()
		? AcUiHoverCard::MakeSideCard(*ShownCard, HeldSide) : nullptr;
	UCanvasPanelSlot* CardSlot = Cast<UCanvasPanelSlot>(TooltipPanel->Slot);
	UCanvasPanelSlot* SideSlot = SidePanel != nullptr ? Cast<UCanvasPanelSlot>(SidePanel->Slot) : nullptr;
	if (!Side.IsValid() || SideBody == nullptr || CardSlot == nullptr || SideSlot == nullptr)
	{
		if (SidePanel != nullptr)
		{
			SidePanel->SetVisibility(ESlateVisibility::Collapsed);
		}
		return;
	}
	FAcUiRichTooltipContent Content;
	Content.HoverCard = Side;
	SideBody->SetContent(Content);
	SidePanel->SetVisibility(ESlateVisibility::Visible);
	ForceLayoutPrepass();

	const FVector2D CardPosition = CardSlot->GetPosition();
	const FBox2D Card(CardPosition, CardPosition + FVector2D(TooltipPanel->GetDesiredSize()));
	const FAcUiThemeHoverCardLayout& Layout = AcUiTheme::Get().Refs.HoverCardLayout;
	const double TextScale = FMath::Max(0.1f, AcUiPresentation::GetTextScale());
	const bool bAlignFoot = HeldSide.Kind == EAcUiHoverCardHotKind::Enchantments;
	double AnchorTop = Card.Min.Y;
	if (const TSharedPtr<SBorder> Row = Rows != nullptr ? AcUiHoverCard::FindHotRow(*Rows, HeldSide) : nullptr)
	{
		const FGeometry& RowGeometry = Row->GetTickSpaceGeometry();
		if (RowGeometry.GetLocalSize().Y > 0.0)
		{
			AnchorTop = MyGeometry.AbsoluteToLocal(RowGeometry.GetAbsolutePosition()).Y - Layout.SideSpellRise * TextScale;
		}
	}
	SideSlot->SetPosition(AcHoverCardPin::PlaceSideWindow(Card, FVector2D(SidePanel->GetDesiredSize()),
		MyGeometry.GetLocalSize(), Layout.SideGap * TextScale, bAlignFoot, AnchorTop));
}

void UAcTooltipWidget::EndHold(bool bCloseCard)
{
	if (RichBody != nullptr)
	{
		AcUiHoverCard::ShowHotBand(RichBody->GetHoverCardHotRows(), FAcUiHoverCardHot());
	}
	bHeld = false;
	HeldSide = FAcUiHoverCardHot();
	if (SidePanel != nullptr)
	{
		SidePanel->SetVisibility(ESlateVisibility::Collapsed);
	}
	if (TooltipPanel != nullptr)
	{
		TooltipPanel->SetVisibility(bCloseCard ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	}
	if (bCloseCard)
	{
		ActiveSource.Reset();
		HideGraceRemaining = 0.0f;
	}
}

void UAcTooltipWidget::UpdateLayoutForTextScale()
{
	if (TextBlock == nullptr)
	{
		return;
	}
	const float TextScale = FMath::Max(
		0.1f, AcUiPresentation::GetTextScale());
	UAcUiSkinBorder* SkinPanel = Cast<UAcUiSkinBorder>(TooltipPanel);
	if (SkinPanel != nullptr)
	{
		// #8689: rich hover cards wear ACUI's thin border over the tooltip ground; plain tooltips keep the 2px bevel frame.
		SkinPanel->SetThinBorder(bShowingRich);
	}
	const bool bSkinnedTooltip = SkinPanel != nullptr && SkinPanel->IsSkinDrawn();
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	// #8689: a skinned tooltip (ACUI) sets plain text in full ink, fits short labels without a 220 px floor,
	// wraps at 320, and uses 9x5 padding + 19-unit line height around plain labels while keeping 8 px around rich hover cards.
	TextBlock->SetColorAndOpacity(FSlateColor(AcTextStyle::PaletteColor(
		bSkinnedTooltip ? AcTextStyle::EAcPaletteRole::Text : AcTextStyle::EAcPaletteRole::TextMuted, bHighContrast)));
	if (TooltipPanel != nullptr)
	{
		TooltipPanel->SetPadding(bShowingHoverCard
			? FMargin(0.0f)
			: bSkinnedTooltip && !bShowingRich
				? FMargin(AcUiPlainTooltipPadX, AcUiPlainTooltipPadTop, AcUiPlainTooltipPadX, AcUiPlainTooltipPadBottom)
				: FMargin(TooltipPanelPadding));
	}
	if (bShowingRich)
	{
		RichRefreshRemaining = 0.0f;
	}
	if (bSkinnedTooltip && !bShowingRich)
	{
		float BaseLineHeight = 15.0f * TextScale;
		if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer() != nullptr)
		{
			const FSlateFontInfo& Font = TextBlock->GetFont();
			const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
			// FSlateTextRun::GetMaxHeight includes ShadowOffset.Y and OutlineSize even when the shadow is transparent.
			const float Measured = static_cast<float>(FontMeasure->GetMaxCharacterHeight(Font, 1.0f)) +
				FMath::Abs(static_cast<float>(TextBlock->GetShadowOffset().Y)) +
				static_cast<float>(Font.OutlineSettings.OutlineSize);
			if (Measured > 1.0f)
			{
				BaseLineHeight = Measured;
			}
		}
		TextBlock->SetLineHeightPercentage(FMath::Max(1.0f, (AcUiPlainTooltipLineHeight * TextScale) / BaseLineHeight));
	}
	else
	{
		TextBlock->SetLineHeightPercentage(1.0f);
	}
	// Keep the Latency tooltip's compact floor on unskinned themes, but bound longer item and description
	// tooltips. Scaling the bounds with the font preserves the same readable line length.
	// A short label's tooltip (ApplyFitToText, #2318) has no floor: its panel fits its words.
	TextBlock->SetMinDesiredWidth((bSkinnedTooltip || bShowingFitToText) ? 0.0f : 220.0f * TextScale);
	TextBlock->SetWrapTextAt((bSkinnedTooltip ? 320.0f : 360.0f) * TextScale);
	if (TooltipPanel != nullptr &&
		TooltipPanel->GetVisibility() != ESlateVisibility::Collapsed)
	{
		ForceLayoutPrepass();
	}
}
