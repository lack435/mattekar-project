#include "AcVitalsHud.h"
#include "AcTextStyle.h"

#include "AcBridgeSubsystem.h"
#include "AcLegacyViewDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcCore/AcUiLayoutDat.h"
#include "AcRetailUiDomain.h"
#include "AcUiWindowManager.h"
#include "AcUiHudZones.h"
#include "AcBridgeLog.h"
#include "AcFrameContext.h"
#include "AcUiClassicArt.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Blueprint/WidgetTree.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Components/Border.h"
#include "Components/Image.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/ProgressBar.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/GridPanel.h"
#include "Components/GridSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScaleBox.h"
#include "Components/ScaleBoxSlot.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/IConsoleManager.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Styling/CoreStyle.h"

static TAutoConsoleVariable<int32> CVarVitalsHud(
	TEXT("ac.VitalsHud"), 1,
	TEXT("Show the native UMG vitals HUD. 0 disables it."),
	ECVF_Default);

/** #2402: the Layout option, `options.layout` in the layout profile (docs/ui/layout-profile-format.md). */
static const TCHAR* const GAcVitalsLayoutKey = TEXT("layout");
static const TCHAR* const GAcVitalsStackedValue = TEXT("stacked");
static const TCHAR* const GAcVitalsHorizontalValue = TEXT("horizontal");
/** The stacked frame's width (its zone reserves it, AcUiHudZones). */
static constexpr float GAcVitalsStackedWidth = 260.0f;
/** The gap between two vitals: above each stacked one's text, beside each one in the row. */
static constexpr float GAcVitalsStackedGap = 5.0f;
static constexpr float GAcVitalsRowGap = 8.0f;
/** #2454: the Style option, `options.style`. */
static const TCHAR* const GAcVitalsStyleKey = TEXT("style");
static const TCHAR* const GAcVitalsStandardValue = TEXT("standard");
static const TCHAR* const GAcVitalsCompactValue = TEXT("compact");
/** The plate's padding round the vitals: Standard, and Compact's tight one (#2465: a thin rim of plate round the bars). */
static constexpr float GAcVitalsPanelPadding = 10.0f;
static constexpr float GAcVitalsCompactPadding = 2.0f;
/** Compact: the gap between two bars, stacked or in the row (#2465: just enough to tell them apart). */
static constexpr float GAcVitalsCompactGap = 2.0f;
/** Compact: the room round the numbers inside a bar (a bar is its numbers' height plus twice the vertical room). */
static const FMargin GAcVitalsValuePadding(4.0f, 1.0f);
static constexpr uint32 GAcVitalsLayoutId = 0x2100006Cu;
/**
 * #5142: the floating Vitals layout's meter and label element ids, health, stamina, mana. The side-by-side window's
 * layout uses the same ids (re/wire/ui-vitals.md).
 */
static constexpr uint32 GAcVitalsRetailMeters[] = {0x100000E6u, 0x100000ECu, 0x100000EEu};
static constexpr uint32 GAcVitalsRetailLabels[] = {0x100000EBu, 0x100000EDu, 0x100000EFu};
static constexpr uint32 GAcVitalsRootKey = 0x100005F9u;
static constexpr uint32 GAcVitalsHideDetail = 0x10000006u;
static constexpr uint32 GAcVitalsShowDetail = 0x10000007u;
/** #5403: the side-by-side vitals window's layout and root, shown in place of the stacked one by player option 19. */
static constexpr uint32 GAcSideVitalsLayoutId = 0x21000075u;
static constexpr uint32 GAcSideVitalsRootKey = 0x100006D4u;
static constexpr uint32 GAcVitalMeterKeys[] = {0x100000E6u, 0x100000ECu, 0x100000EEu};

UAcVitalsWidget::UAcVitalsWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("Vitals");
}

void UAcVitalsWidget::NativeConstruct()
{
	Super::NativeConstruct();
	ApplyLayout();
	if (!PresentationRefreshHandle.IsValid())
	{
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
			{
				RefreshFonts();
			});
	}
	BoundModel = GetUiModel();
	if (BoundModel != nullptr)
	{
		BoundModel->OnVitalsChanged.AddUniqueDynamic(this, &UAcVitalsWidget::HandleVitalsChanged);
		ApplyVitals(BoundModel->GetVitals());
	}
	else
	{
		ApplyVitals(FAcUiVitals());
	}
}

void UAcVitalsWidget::NativeDestruct()
{
	if (BoundModel != nullptr)
	{
		BoundModel->OnVitalsChanged.RemoveDynamic(this, &UAcVitalsWidget::HandleVitalsChanged);
		BoundModel = nullptr;
	}
	if (PresentationRefreshHandle.IsValid())
	{
		AcTextStyle::OnPresentationRefresh().Remove(PresentationRefreshHandle);
		PresentationRefreshHandle.Reset();
	}
	// Gone, the column under it follows the stacked vitals again.
	SyncHudZoneOptions(false);
	Super::NativeDestruct();
}

void UAcVitalsWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	// The row's width first, so the frame is placed at the size it paints.
	SyncRowWidth(FVector2D(MyGeometry.GetLocalSize()));
	Super::NativeTick(MyGeometry, InDeltaTime);
}

void UAcVitalsWidget::GetElementOptions(TArray<FAcHudElementOption>& OutOptions) const
{
	FAcHudElementOption& Layout = OutOptions.AddDefaulted_GetRef();
	Layout.Key = GAcVitalsLayoutKey;
	Layout.Caption = NSLOCTEXT("MattekarVitals", "LayoutCaption", "Layout");
	Layout.Choices.Add({GAcVitalsStackedValue, NSLOCTEXT("MattekarVitals", "LayoutStacked", "Stacked")});
	Layout.Choices.Add({GAcVitalsHorizontalValue, NSLOCTEXT("MattekarVitals", "LayoutHorizontal", "Horizontal")});
	FAcHudElementOption& Style = OutOptions.AddDefaulted_GetRef();
	Style.Key = GAcVitalsStyleKey;
	Style.Caption = NSLOCTEXT("MattekarVitals", "StyleCaption", "Style");
	Style.Choices.Add({GAcVitalsStandardValue, NSLOCTEXT("MattekarVitals", "StyleStandard", "Standard")});
	Style.Choices.Add({GAcVitalsCompactValue, NSLOCTEXT("MattekarVitals", "StyleCompact", "Compact")});
}

bool UAcVitalsWidget::IsHorizontalLayout() const
{
	return GetElementOptionChoice(GAcVitalsLayoutKey) == 1;
}

bool UAcVitalsWidget::IsCompactStyle() const
{
	return GetElementOptionChoice(GAcVitalsStyleKey) == 1;
}

bool UAcVitalsWidget::IsHiddenForInvalidVitals() const
{
	return bHadValidVitals && !LastVitals.bValid;
}

void UAcVitalsWidget::OnElementOptionsChanged()
{
	ApplyLayout();
}

bool UAcVitalsWidget::TakesZoneWidth() const
{
	return VitalsGrid != nullptr && !OriginalViewAppearance && IsHorizontalLayout();
}

void UAcVitalsWidget::UpdateOriginalViewLayout(const AcCore::FUiLayoutDat* Layout,
	TSharedPtr<const IAcOriginalViewUiAppearance> Appearance, bool bSideBySide)
{
	if (!VitalsGrid)
	{
		return;
	}
	if (Layout && (!bOriginalViewLayoutResolved || OriginalViewLayoutAppearance.Pin() != Appearance))
	{
		bOriginalViewLayoutResolved = true;
		OriginalViewLayoutAppearance = Appearance;
		OriginalViewColumns.Reset();
		for (const AcCore::FUiLayoutElement& Root : Layout->Elements)
		{
			if (Root.Key != GAcVitalsRootKey)
			{
				continue;
			}
			TArray<TPair<FIntPoint, int32>, TInlineAllocator<3>> MeterPositions;
			for (const AcCore::FUiLayoutElement& Child : Root.Children)
			{
				for (int32 Index = 0; Index < UE_ARRAY_COUNT(GAcVitalMeterKeys); ++Index)
				{
					if (Child.Key == GAcVitalMeterKeys[Index] && Child.Type == 7)
					{
						MeterPositions.Emplace(FIntPoint(Child.X.value_or(0), Child.Y.value_or(0)), Index);
						break;
					}
				}
			}
			if (MeterPositions.Num() == UE_ARRAY_COUNT(GAcVitalMeterKeys))
			{
				MeterPositions.StableSort([](const TPair<FIntPoint, int32>& Left, const TPair<FIntPoint, int32>& Right)
				{
					return Left.Key.Y == Right.Key.Y ? Left.Key.X < Right.Key.X : Left.Key.Y < Right.Key.Y;
				});
				TStaticArray<int32, 3> Columns(-1, -1, -1);
				for (int32 Column = 0; Column < MeterPositions.Num(); ++Column)
				{
					Columns[MeterPositions[Column].Value] = Column;
				}
				if (Columns[0] >= 0 && Columns[1] >= 0 && Columns[2] >= 0)
				{
					OriginalViewColumns = Columns;
				}
			}
			break;
		}
	}
	if (!Layout || !OriginalViewColumns.IsSet())
	{
		Appearance.Reset();
	}
	// Player option 19 flipped while retail's window shows: the other window takes its place (re/wire/ui-vitals.md).
	const bool bSwapWindow = Appearance && OriginalViewAppearance == Appearance && bSideBySide != bRetailSideBySide;
	if (OriginalViewAppearance != Appearance || bSwapWindow)
	{
		if (bSwapWindow)
		{
			// The host lets go of the one window, with its bars, before the other is hosted under its own id.
			ReleaseHostedRetailWindow();
		}
		OriginalViewAppearance = MoveTemp(Appearance);
		bRetailSideBySide = OriginalViewAppearance && bSideBySide;
		RetailWindow = OriginalViewAppearance
			? OriginalViewAppearance->CreateRetailWindow(bRetailSideBySide ? GAcSideVitalsLayoutId : GAcVitalsLayoutId,
				bRetailSideBySide ? GAcSideVitalsRootKey : GAcVitalsRootKey)
			: nullptr;
		ApplyRetailWindow();
		RefreshFonts();
		ApplyLayout();
	}
}

void UAcVitalsWidget::SyncHudZoneOptions(bool bShown)
{
	UAcUiWindowManager* WindowManager = GetPresentingWindowManager();
	if (WindowManager == nullptr)
	{
		WindowManager = UAcUiWindowManager::Get(GetWorld());
	}
	if (WindowManager != nullptr)
	{
		FAcUiHudZoneOptions Options = WindowManager->GetHudZoneOptions();
		Options.bVitalsHorizontal = bShown && TakesZoneWidth();
		// #2454: a skin's own tree keeps its look, so the zones keep the Standard size for it.
		Options.bVitalsCompact = bShown && VitalsGrid != nullptr && !OriginalViewAppearance && IsCompactStyle();
		WindowManager->SetHudZoneOptions(Options);
	}
}

void UAcVitalsWidget::SyncRowWidth(const FVector2D& CanvasSize)
{
	if (VitalsFrame == nullptr)
	{
		return;
	}
	float Width = GAcVitalsStackedWidth;
	if (RetailWindow && RetailImage)
	{
		// One texel per screen pixel, whatever the viewport's UI scale.
		const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
		Width = static_cast<float>(RetailWindow->GetBrush().ImageSize.X) / (Scale > 0.0f ? Scale : 1.0f);
	}
	else if (TakesZoneWidth())
	{
		// Before its first paint only the reference viewport is known.
		const FVector2D Canvas = CanvasSize.X > 1.0 && CanvasSize.Y > 1.0 ? CanvasSize : AcUiHudZones::GReferenceViewport;
		FAcUiHudZoneOptions Options;
		Options.bVitalsHorizontal = true;
		Options.bVitalsCompact = IsCompactStyle();
		FAcUiHudZoneSlot Zone;
		if (AcUiHudZones::FindSlot(GetHudPanelId(), Canvas, Zone, Options))
		{
			Width = static_cast<float>(Zone.Reserved.X);
		}
	}
	if (!FMath::IsNearlyEqual(VitalsFrame->GetWidthOverride(), Width, 0.01f))
	{
		VitalsFrame->SetWidthOverride(Width);
	}
}

void UAcVitalsWidget::ApplyLayout()
{
	if (VitalsGrid != nullptr)
	{
		const bool bOriginalViewActive = OriginalViewAppearance.IsValid();
		const bool bHorizontal = bOriginalViewActive || IsHorizontalLayout();
		const bool bCompact = !bOriginalViewActive && IsCompactStyle();
		const float StackedGap = bCompact ? GAcVitalsCompactGap : GAcVitalsStackedGap;
		const float RowGap = bCompact ? GAcVitalsCompactGap : GAcVitalsRowGap;
		if (VitalsPanel != nullptr)
		{
			VitalsPanel->SetPadding(FMargin(bCompact ? GAcVitalsCompactPadding : GAcVitalsPanelPadding));
		}
		// #2454: Compact drops the name row and shows the numbers inside the bar, which then has no gap under it.
		for (int32 Index = 0; Index < ValueFits.Num(); ++Index)
		{
			if (LabelFits.IsValidIndex(Index) && LabelFits[Index] != nullptr)
			{
				LabelFits[Index]->SetVisibility(bCompact ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
			}
			if (ValueFits[Index] != nullptr)
			{
				ValueFits[Index]->SetVisibility(bCompact || bOriginalViewActive
					? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
			}
			if (MeterSizes.IsValidIndex(Index) && MeterSizes[Index])
			{
				USizeBox* Size = MeterSizes[Index];
				if (bOriginalViewActive)
				{
					Size->SetHeightOverride(42.0f);
				}
				else
				{
					Size->ClearHeightOverride();
				}
				if (UVerticalBoxSlot* MeterSlot = Cast<UVerticalBoxSlot>(Size->Slot))
				{
					MeterSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, bCompact ? 0.0f : 2.0f));
				}
			}
		}
		for (UProgressBar* Bar : {HealthBar.Get(), StaminaBar.Get(), ManaBar.Get()})
		{
			if (Bar)
			{
				Bar->SetBarFillType(bOriginalViewActive ? EProgressBarFillType::BottomToTop
					: EProgressBarFillType::LeftToRight);
			}
		}
		const TArray<UWidget*> Cells = VitalsGrid->GetAllChildren();
		for (int32 Index = 0; Index < Cells.Num(); ++Index)
		{
			UGridSlot* CellSlot = Cells[Index] ? Cast<UGridSlot>(Cells[Index]->Slot) : nullptr;
			if (CellSlot == nullptr)
			{
				continue;
			}
			// Stacked: one under another; Horizontal: side by side, each a third of the row, the gaps split so the
			// three bars are as wide.
			CellSlot->SetRow(bHorizontal ? 0 : Index);
			const int32 Column = bOriginalViewActive ? OriginalViewColumns.GetValue()[Index] : Index;
			CellSlot->SetColumn(bHorizontal ? Column : 0);
			const float Count = static_cast<float>(Cells.Num());
			CellSlot->SetPadding(bHorizontal
				? FMargin(RowGap * Column / Count, 0.0f, RowGap * (Count - 1.0f - Column) / Count, 0.0f)
				: FMargin(0.0f, Index > 0 ? StackedGap : 0.0f, 0.0f, 0.0f));
			VitalsGrid->SetColumnFill(Index, bHorizontal || Index == 0 ? 1.0f : 0.0f);
		}
		SyncRowWidth(FVector2D(GetCachedGeometry().GetLocalSize()));
	}
	SyncHudZoneOptions(!IsHiddenForInvalidVitals());
	// The text says it the layout's way.
	if (LastVitals.bValid)
	{
		ApplyVitals(LastVitals);
	}
}

void UAcVitalsWidget::HandleVitalsChanged(const FAcUiVitals& InVitals)
{
	ApplyVitals(InVitals);
}

void UAcVitalsWidget::ApplyOne(int32 Index, UProgressBar* Bar, UTextBlock* Text, const FText& Label, int32 Current,
	int32 Maximum) const
{
	// #2454: Compact's numbers inside the bar, "50/100" (kept current whatever the style, so a switch shows them).
	if (ValueTexts.IsValidIndex(Index) && ValueTexts[Index] != nullptr)
	{
		ValueTexts[Index]->SetText(FText::FromString(FString::Printf(TEXT("%d/%d"), Current, Maximum)));
	}
	if (Bar != nullptr)
	{
		Bar->SetPercent(Maximum > 0
			? FMath::Clamp(static_cast<float>(Current) / static_cast<float>(Maximum), 0.0f, 1.0f)
			: 0.0f);
	}
	if (Text != nullptr)
	{
		// Stacked: "Health  120 / 120" on one line; the row: the name over the numbers, so a bar a third as wide
		// still reads both.
		const FString Numbers = FString::Printf(TEXT("%d / %d"), Current, Maximum);
		const TCHAR* const Separator = VitalsGrid != nullptr && IsHorizontalLayout() ? TEXT("\n") : TEXT("  ");
		Text->SetText(OriginalViewAppearance ? Label : FText::FromString(Label.ToString() + Separator + Numbers));
	}
}

void UAcVitalsWidget::ApplyVitals(const FAcUiVitals& InVitals)
{
	const bool bWasHidden = IsHiddenForInvalidVitals();
	LastVitals = InVitals;
	bHadValidVitals = bHadValidVitals || InVitals.bValid;
	// Collapsed for invalid vitals, the column under them follows the Standard stacked vitals until they are back.
	if (IsHiddenForInvalidVitals() != bWasHidden)
	{
		SyncHudZoneOptions(!IsHiddenForInvalidVitals());
	}
	SetVisibility(InVitals.bValid ? ESlateVisibility::SelfHitTestInvisible
		: ESlateVisibility::Collapsed);
	if (RetailHostedOn && RetailImage)
	{
		// On the retail UI host the image stands apart from this widget, so it hides with invalid vitals itself.
		RetailImage->SetVisibility(InVitals.bValid ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	if (!InVitals.bValid)
	{
		return;
	}
	ApplyOne(0, HealthBar, HealthText, NSLOCTEXT("MattekarVitals", "Health", "Health"), InVitals.HealthCurrent,
		InVitals.HealthMax);
	ApplyOne(1, StaminaBar, StaminaText, NSLOCTEXT("MattekarVitals", "Stamina", "Stamina"), InVitals.StaminaCurrent,
		InVitals.StaminaMax);
	ApplyOne(2, ManaBar, ManaText, NSLOCTEXT("MattekarVitals", "Mana", "Mana"), InVitals.ManaCurrent, InVitals.ManaMax);
	ApplyRetailVitals(InVitals);
}

void UAcVitalsWidget::ApplyRetailWindow()
{
	if (VitalsFrame == nullptr || VitalsPanel == nullptr)
	{
		return;
	}
	if (RetailWindow)
	{
		if (RetailImage == nullptr)
		{
			RetailImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("RetailWindow"));
			RetailImage->OnMouseButtonDownEvent.BindDynamic(this, &UAcVitalsWidget::HandleRetailVitalsPress);
		}
		if (RetailUiHost && RetailUiHost->IsHosting())
		{
			// Retail's Vitals on Original View's retail UI host, at its own box (#5387); the frame keeps its panel.
			RetailHostedOn = RetailUiHost;
			ApplyRetailVitals(LastVitals);
			RetailImage->SetVisibility(LastVitals.bValid ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
			RetailHostedOn->HostWindow(GetRetailElementId(), *RetailImage, RetailWindow);
			RegisterRetailPointerBlocker(RetailImage);
			return;
		}
		// In the frame the widget's own visibility hides it with invalid vitals.
		RetailImage->SetVisibility(ESlateVisibility::HitTestInvisible);
		VitalsFrame->SetContent(RetailImage);
	}
	else if (RetailHostedOn)
	{
		ReleaseHostedRetailWindow();
	}
	else if (VitalsFrame->GetContent() != VitalsPanel)
	{
		VitalsFrame->SetContent(VitalsPanel);
	}
}

void UAcVitalsWidget::ReleaseHostedRetailWindow()
{
	if (RetailHostedOn && RetailImage)
	{
		UnregisterRetailPointerBlocker(RetailImage);
		RetailHostedOn->ReleaseWindow(*RetailImage);
	}
	RetailHostedOn = nullptr;
}

uint32 UAcVitalsWidget::GetRetailElementId() const
{
	return bRetailSideBySide ? AcRetailUiWindow::SideBySideVitals : AcRetailUiWindow::StackedVitals;
}

// Retail's integer formatting for English: digits grouped by three with commas.
static FString FormatRetailNumber(int32 Value)
{
	const FString Digits = FString::FromInt(FMath::Abs(Value));
	FString Result;
	for (int32 Index = 0; Index < Digits.Len(); ++Index)
	{
		if (Index > 0 && (Digits.Len() - Index) % 3 == 0)
		{
			Result.AppendChar(TEXT(','));
		}
		Result.AppendChar(Digits[Index]);
	}
	return Value < 0 ? TEXT("-") + Result : Result;
}

void UAcVitalsWidget::ApplyRetailVitals(const FAcUiVitals& InVitals)
{
	if (!RetailWindow || RetailImage == nullptr || !InVitals.bValid)
	{
		return;
	}
	const uint32 DisplayState = bRetailSideBySide ? SideVitalsDisplayState : StackedVitalsDisplayState;
	RetailWindow->SetState(bRetailSideBySide ? GAcSideVitalsRootKey : GAcVitalsRootKey,
		DisplayState);
	const int32 Current[] = {InVitals.HealthCurrent, InVitals.StaminaCurrent, InVitals.ManaCurrent};
	const int32 Maximum[] = {InVitals.HealthMax, InVitals.StaminaMax, InVitals.ManaMax};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(GAcVitalsRetailMeters); ++Index)
	{
		// Retail divides the two values as floats, unclamped; a zero maximum leaves the meter empty.
		RetailWindow->SetMeterValue(GAcVitalsRetailMeters[Index],
			static_cast<float>(Current[Index]) / static_cast<float>(Maximum[Index]));
		RetailWindow->SetText(GAcVitalsRetailLabels[Index],
			FormatRetailNumber(Current[Index]) + TEXT("/") + FormatRetailNumber(Maximum[Index]));
	}
	const FSlateBrush& Brush = RetailWindow->GetBrush();
	RetailImage->SetBrush(Brush);
	// One texel per screen pixel, whatever the viewport's UI scale.
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
	RetailImage->SetDesiredSizeOverride(Brush.ImageSize / (Scale > 0.0f ? Scale : 1.0f));
	SyncRowWidth(FVector2D(GetCachedGeometry().GetLocalSize()));
}

FEventReply UAcVitalsWidget::HandleRetailVitalsPress(FGeometry, const FPointerEvent& MouseEvent)
{
	if (RetailWindow && LastVitals.bValid && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		uint32& DisplayState = bRetailSideBySide ? SideVitalsDisplayState : StackedVitalsDisplayState;
		// Retail starts at state zero: the first click selects numbers, the next selects glyphs.
		DisplayState = DisplayState == GAcVitalsHideDetail ? GAcVitalsShowDetail : GAcVitalsHideDetail;
		ApplyRetailVitals(LastVitals);
	}
	return FEventReply(true);
}

void UAcVitalsWidget::RefreshFonts()
{
	if (!VitalsGrid)
	{
		return;
	}
	const auto Resolve = [this](const UTextBlock& Block, AcTextStyle::EAcTextRole Role)
	{
		const FSlateFontInfo StockFont = AcTextStyle::Font(Role, AcTextStyle::EAcTextSurface::Hud);
		return OriginalViewAppearance ? OriginalViewAppearance->ResolveFont(Block.GetFName(), StockFont) : StockFont;
	};
	// #7636: Mattekar sets each vital's words in its meter's colour, as retail's vitals did. Classic keeps them plain.
	const bool bMeterColors = AcUiTheme::GetStyle() != EAcUiStyle::Classic;
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const TPair<UTextBlock*, const TCHAR*> Labels[] = {{HealthText.Get(), TEXT("meter.health")},
		{StaminaText.Get(), TEXT("meter.stamina")}, {ManaText.Get(), TEXT("meter.mana")}};
	for (const TPair<UTextBlock*, const TCHAR*>& Label : Labels)
	{
		if (Label.Key)
		{
			Label.Key->SetFont(Resolve(*Label.Key, AcTextStyle::EAcTextRole::Body));
			Label.Key->SetColorAndOpacity(FSlateColor(bMeterColors ? AcUiTheme::Get().Get(Label.Value, bHighContrast)
				: AcTextStyle::Text()));
		}
	}
	for (UTextBlock* Value : ValueTexts)
	{
		if (Value != nullptr)
		{
			// A dark outline keeps the numbers readable over any fill and the empty track, in both contrasts.
			FSlateFontInfo Font = Resolve(*Value, AcTextStyle::EAcTextRole::Badge);
			Font.OutlineSettings.OutlineSize = 1;
			Font.OutlineSettings.OutlineColor = FLinearColor(0.0f, 0.0f, 0.0f, 0.9f);
			Value->SetFont(Font);
		}
	}
	// #7636: the Classic theme draws each bar in retail's own meter art from the player's DATs; any other theme gives
	// the stock style back, and the bar's registered fill colour repaints it.
	const TPair<UProgressBar*, AcUiClassicArt::EVital> Meters[] = {{HealthBar.Get(), AcUiClassicArt::EVital::Health},
		{StaminaBar.Get(), AcUiClassicArt::EVital::Stamina}, {ManaBar.Get(), AcUiClassicArt::EVital::Mana}};
	for (const TPair<UProgressBar*, AcUiClassicArt::EVital>& Meter : Meters)
	{
		if (Meter.Key)
		{
			AcUiClassicArt::ApplyMeterStyle(*Meter.Key, Meter.Value, StockMeterStyles);
		}
	}
}

TSharedRef<SWidget> UAcVitalsWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(
			UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		USizeBox* Frame = WidgetTree->ConstructWidget<USizeBox>(
			USizeBox::StaticClass(), TEXT("VitalsFrame"));
		Frame->SetWidthOverride(GAcVitalsStackedWidth);
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// ADR 0046 P4: its zone's slot (the panel places it for the live viewport each tick).
			AcUiHudZones::ApplySlot(*FrameSlot, GetHudPanelId(), AcUiHudZones::GReferenceViewport);
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		VitalsFrame = Frame;

		UBorder* Panel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("Panel"));
		Panel->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		AcTextStyle::RegisterBrushColor(Panel, AcTextStyle::EAcPaletteRole::PanelInset, 0.90f);
		Panel->SetPadding(FMargin(GAcVitalsPanelPadding));
		Frame->AddChild(Panel);
		VitalsPanel = Panel;
		LabelFits.Reset();
		ValueFits.Reset();
		ValueTexts.Reset();
		MeterSizes.Reset();

		// #2402: one cell per vital in a grid, stacked or in a row (ApplyLayout).
		VitalsGrid = WidgetTree->ConstructWidget<UGridPanel>(UGridPanel::StaticClass(), TEXT("Stack"));
		VitalsGrid->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Panel->AddChild(VitalsGrid);

		auto AddVital = [&](const TCHAR* Name, AcTextStyle::EAcPaletteRole FillRole,
			TObjectPtr<UTextBlock>& OutText, TObjectPtr<UProgressBar>& OutBar)
		{
			UVerticalBox* Cell = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
				FName(FString::Printf(TEXT("%sCell"), Name)));
			Cell->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
			if (UGridSlot* CellSlot = VitalsGrid->AddChildToGrid(Cell, VitalsGrid->GetChildrenCount(), 0))
			{
				CellSlot->SetHorizontalAlignment(HAlign_Fill);
				CellSlot->SetVerticalAlignment(VAlign_Top);
			}
			OutText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(),
				FName(FString::Printf(TEXT("%sText"), Name)));
			OutText->SetVisibility(ESlateVisibility::HitTestInvisible);
			OutText->SetColorAndOpacity(FSlateColor(AcTextStyle::Text()));
			AcTextStyle::RegisterText(OutText, AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
			// A text wider than its bar (a narrow row, Text Scale 1.5) shrinks to fit, as a kit label does.
			UScaleBox* Fit = WidgetTree->ConstructWidget<UScaleBox>(UScaleBox::StaticClass(),
				FName(FString::Printf(TEXT("%sTextFit"), Name)));
			Fit->SetVisibility(ESlateVisibility::HitTestInvisible);
			Fit->SetStretch(EStretch::ScaleToFit);
			Fit->SetStretchDirection(EStretchDirection::DownOnly);
			if (UScaleBoxSlot* TextSlot = Cast<UScaleBoxSlot>(Fit->AddChild(OutText)))
			{
				TextSlot->SetHorizontalAlignment(HAlign_Left);
			}
			if (UVerticalBoxSlot* FitSlot = Cell->AddChildToVerticalBox(Fit))
			{
				// No panel header, so the first row starts flush with the panel padding.
				FitSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 1.0f));
				FitSlot->SetHorizontalAlignment(HAlign_Fill);
			}
			LabelFits.Add(Fit);
			// The bar with Compact's numbers over it (#2454): collapsed, the numbers leave the bar its own height;
			// shown, the bar is as tall as they are.
			UOverlay* Meter = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(),
				FName(FString::Printf(TEXT("%sMeter"), Name)));
			Meter->SetVisibility(ESlateVisibility::HitTestInvisible);
			USizeBox* MeterSize = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),
				FName(FString::Printf(TEXT("%sMeterSize"), Name)));
			MeterSize->SetVisibility(ESlateVisibility::HitTestInvisible);
			MeterSize->AddChild(Meter);
			MeterSizes.Add(MeterSize);
			if (UVerticalBoxSlot* MeterSlot = Cell->AddChildToVerticalBox(MeterSize))
			{
				MeterSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 2.0f));
			}
			OutBar = WidgetTree->ConstructWidget<UProgressBar>(UProgressBar::StaticClass(),
				FName(FString::Printf(TEXT("%sBar"), Name)));
			OutBar->SetVisibility(ESlateVisibility::HitTestInvisible);
			AcTextStyle::RegisterFill(OutBar, FillRole);
			if (UOverlaySlot* BarSlot = Meter->AddChildToOverlay(OutBar))
			{
				BarSlot->SetHorizontalAlignment(HAlign_Fill);
				BarSlot->SetVerticalAlignment(VAlign_Fill);
			}
			UTextBlock* Value = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(),
				FName(FString::Printf(TEXT("%sValue"), Name)));
			Value->SetVisibility(ESlateVisibility::HitTestInvisible);
			Value->SetColorAndOpacity(FSlateColor(AcTextStyle::Text()));
			AcTextStyle::RegisterText(Value, AcTextStyle::EAcTextRole::Badge, AcTextStyle::EAcTextSurface::Hud);
			UScaleBox* ValueFit = WidgetTree->ConstructWidget<UScaleBox>(UScaleBox::StaticClass(),
				FName(FString::Printf(TEXT("%sValueFit"), Name)));
			ValueFit->SetVisibility(ESlateVisibility::Collapsed);
			ValueFit->SetStretch(EStretch::ScaleToFit);
			ValueFit->SetStretchDirection(EStretchDirection::DownOnly);
			if (UScaleBoxSlot* ValueSlot = Cast<UScaleBoxSlot>(ValueFit->AddChild(Value)))
			{
				ValueSlot->SetHorizontalAlignment(HAlign_Center);
				ValueSlot->SetVerticalAlignment(VAlign_Center);
			}
			if (UOverlaySlot* ValueFitSlot = Meter->AddChildToOverlay(ValueFit))
			{
				ValueFitSlot->SetHorizontalAlignment(HAlign_Fill);
				ValueFitSlot->SetVerticalAlignment(VAlign_Center);
				ValueFitSlot->SetPadding(GAcVitalsValuePadding);
			}
			ValueFits.Add(ValueFit);
			ValueTexts.Add(Value);
		};
		AddVital(TEXT("Health"), AcTextStyle::EAcPaletteRole::VitalHealth, HealthText, HealthBar);
		AddVital(TEXT("Stamina"), AcTextStyle::EAcPaletteRole::VitalStamina, StaminaText, StaminaBar);
		AddVital(TEXT("Mana"), AcTextStyle::EAcPaletteRole::VitalMana, ManaText, ManaBar);
		RefreshFonts();
		ApplyLayout();
	}
	return Super::RebuildWidget();
}

void UAcVitalsDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	ResolvedHudClass = nullptr;
	bHudClassResolved = false;
}

void UAcVitalsDomain::Deinitialize()
{
	TeardownHud();
	ResolvedHudClass = nullptr;
	bHudClassResolved = false;
	Subsystem = nullptr;
}

void UAcVitalsDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (CVarVitalsHud.GetValueOnGameThread() == 0)
	{
		TeardownHud();
		return;
	}
	if (Ctx.bInWorld)
	{
		EnsureHud();
		const UAcLegacyViewDomain* LegacyView = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
		// Original View draws retail's Vitals on its retail UI host (#5142, #5387).
		const bool bPreview = LegacyView && LegacyView->IsRetailUiHosted();
		if (HudWidget)
		{
			UAcRetailUiDomain* RetailUi = bPreview ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
			HudWidget->RetailUiHost = RetailUi;
			// Player option 19 picks the stacked or the side-by-side window, checked each frame: a flip swaps them.
			const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
				bPreview ? LegacyView->GetNativeUiPreviewAppearance() : nullptr;
			HudWidget->UpdateOriginalViewLayout(Appearance ? Appearance->FindRetailLayout(GAcVitalsLayoutId) : nullptr,
				Appearance, RetailUi && RetailUi->IsSideBySideVitals());
		}
	}
}

void UAcVitalsDomain::OnBridgeLost()
{
	TeardownHud();
}

bool UAcVitalsDomain::IsHudVisible() const
{
	return HudWidget != nullptr && HudWidget->GetVisibility() != ESlateVisibility::Collapsed;
}

FString UAcVitalsDomain::GetResolvedHudClassPath() const
{
	return ResolvedHudClass ? ResolvedHudClass->GetPathName() : FString();
}

void UAcVitalsDomain::EnsureHud()
{
	if (HudWidget != nullptr)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr)
	{
		return;
	}
	HudWidget = CreateWidget<UAcVitalsWidget>(World, ResolveHudClass());
	if (HudWidget != nullptr)
	{
		// Vitals is created before every other shipped panel and may be saved beneath their
		// later full-screen hosts; its HUD row puts its small handle on top while editing.
		UAcUiWindowManager::PresentIn(Subsystem, HudWidget);
	}
}

TSubclassOf<UAcVitalsWidget> UAcVitalsDomain::ResolveHudClass()
{
	if (bHudClassResolved)
	{
		return ResolvedHudClass;
	}
	bHudClassResolved = true;
	ResolvedHudClass = UAcVitalsWidget::StaticClass();
	if (!HudWidgetClass.IsNull())
	{
		if (UClass* LoadedClass = HudWidgetClass.LoadSynchronous();
			LoadedClass != nullptr && LoadedClass->IsChildOf(UAcVitalsWidget::StaticClass()))
		{
			ResolvedHudClass = LoadedClass;
		}
		else
		{
			UE_LOG(LogAcBridge, Warning, TEXT("Vitals skin %s did not load as a UAcVitalsWidget; using the native HUD."),
				*HudWidgetClass.ToString());
		}
	}
	return ResolvedHudClass;
}

void UAcVitalsDomain::TeardownHud()
{
	if (HudWidget != nullptr)
	{
		HudWidget->ReleaseHostedRetailWindow();
		HudWidget->RemoveFromParent();
		HudWidget = nullptr;
	}
}
