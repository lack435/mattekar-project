#include "Kit/AcUiTabStrip.h"

#include "AcAudioDomain.h"
#include "AcBridgeLog.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiClassicArt.h"
#include "AcUiPresentation.h"
#include "AcUiSkin.h"
#include "AcUiTheme.h"
#include "Kit/AcUiKitButton.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiSkinTab.h"
#include "Kit/SAcUiTabButton.h"
#include "Kit/SAcUiTabRow.h"

#include "Components/Border.h"
#include "Components/ButtonSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "UObject/UObjectGlobals.h"
#include "Styling/SlateBrush.h"
#include "UObject/Package.h"
#include "Widgets/Layout/SBorder.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

// The selected tab's rule under its label, and the gap above it.
static constexpr float GAcUiTabRuleHeight = 2.0f;
static constexpr float GAcUiTabRuleGap = 3.0f;
// Classic's room above its page tabs, between their tops and whatever sits over the strip.
static constexpr float GAcUiClassicTabHeadroom = 5.0f;
// A tab's count and alert mark beside its label: the gaps before them, and the mark's size.
static constexpr float GAcUiTabCountGap = 5.0f;
static constexpr float GAcUiTabAlertGap = 4.0f;
static constexpr float GAcUiTabAlertSize = 6.0f;
// #8689: the interface skin's page-tab family and the line its row stands on.
static const FName GAcUiSkinTabFamily(TEXT("tab"));
static const FName GAcUiSkinTabLine(TEXT("tab_line"));

/**
 * A tab's plate: nothing at rest, the raised plate under the pointer or while pressed. Its padding
 * is the compressed one; the strip's row gives each tab its spare width back while they all fit.
 */
static FButtonStyle MakeAcUiTabButtonStyle(bool bSelected, bool bFilledOpenTab)
{
	const FLinearColor Raised = AcTextStyle::Color(AcTextStyle::EAcPaletteRole::PanelRaised);
	auto Plate = [](const FLinearColor& Tint)
	{
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.TintColor = FSlateColor(Tint);
		Brush.OutlineSettings.CornerRadii = FVector4(2.0f, 2.0f, 2.0f, 2.0f);
		Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
		return Brush;
	};
	FSlateBrush None;
	None.DrawAs = ESlateBrushDrawType::NoDrawType;
	FButtonStyle Style;
	Style.SetNormal(None);
	Style.SetHovered(Plate(Raised));
	Style.SetPressed(Plate(FLinearColor(Raised.R * 0.85f, Raised.G * 0.85f, Raised.B * 0.85f, Raised.A)));
	Style.SetDisabled(None);
	if (const FSlateBrush* Tab = AcUiClassicArt::FindTab(bSelected && !bFilledOpenTab))
	{
		// #7636 Classic: retail's open tab for the selected one, its closed tab for the rest. A strip whose tabs stand
		// over the world (Chat's) fills its open tab too, so the world does not show through it.
		const FSlateBrush* Open = bFilledOpenTab ? Tab : AcUiClassicArt::FindTab(true);
		Style.SetNormal(*Tab);
		Style.SetHovered(*Tab);
		Style.SetPressed(Open ? *Open : *Tab);
		Style.SetDisabled(*Tab);
	}
	const FMargin Padding(AcUiKitMetrics::TabCompactPaddingX, AcUiKitMetrics::TabPaddingTop,
		AcUiKitMetrics::TabCompactPaddingX, 0.0f);
	Style.SetNormalPadding(Padding);
	Style.SetPressedPadding(Padding);
	return Style;
}

/** Move a tab the strip dropped out of its way, under a fresh name, until GC takes it. */
static void RetireTabObject(UObject& Tab)
{
	UPackage* Transient = GetTransientPackage();
	Tab.Rename(*MakeUniqueObjectName(Transient, Tab.GetClass(), TEXT("DroppedTab")).ToString(), Transient,
		REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional);
}

//~ UAcUiKitButton (Private/Kit/AcUiKitButton.h)

UAcUiKitButton::UAcUiKitButton(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Kit controls never take the keyboard: in-world it stays with the game (ADR 0046 section 6). A
	// shell-focusable strip's tabs are the exception, set as each is built (RebuildWidget).
	InitIsFocusable(false);
}

void UAcUiKitButton::InitializeTab(UAcUiTabStrip& InStrip, int32 InIndex, const FText& Label)
{
	Strip = &InStrip;
	TabIndex = InIndex;
	OnClicked.AddUniqueDynamic(this, &UAcUiKitButton::HandleClicked);

	UVerticalBox* Content = NewObject<UVerticalBox>(this, TEXT("TabContent"), RF_Transient);
	// The label, then its count and its alert mark, each collapsed while the tab has none.
	LabelRow = NewObject<UHorizontalBox>(this, TEXT("TabLabelRow"), RF_Transient);
	LabelText = NewObject<UTextBlock>(this, TEXT("TabLabel"), RF_Transient);
	LabelText->SetText(Label);
	LabelText->SetJustification(ETextJustify::Center);
	if (UHorizontalBoxSlot* TextSlot = LabelRow->AddChildToHorizontalBox(LabelText))
	{
		TextSlot->SetVerticalAlignment(VAlign_Center);
	}
	CountText = NewObject<UTextBlock>(this, TEXT("TabCount"), RF_Transient);
	CountText->SetVisibility(ESlateVisibility::Collapsed);
	if (UHorizontalBoxSlot* CountSlot = LabelRow->AddChildToHorizontalBox(CountText))
	{
		CountSlot->SetPadding(FMargin(GAcUiTabCountGap, 0.0f, 0.0f, 0.0f));
		CountSlot->SetVerticalAlignment(VAlign_Center);
	}
	AlertBox = NewObject<USizeBox>(this, TEXT("TabAlertBox"), RF_Transient);
	AlertBox->SetWidthOverride(GAcUiTabAlertSize);
	AlertBox->SetHeightOverride(GAcUiTabAlertSize);
	AlertBox->SetVisibility(ESlateVisibility::Collapsed);
	AlertMark = NewObject<UBorder>(this, TEXT("TabAlert"), RF_Transient);
	AlertBox->AddChild(AlertMark);
	if (UHorizontalBoxSlot* AlertSlot = LabelRow->AddChildToHorizontalBox(AlertBox))
	{
		AlertSlot->SetPadding(FMargin(GAcUiTabAlertGap, 0.0f, 0.0f, 0.0f));
		AlertSlot->SetVerticalAlignment(VAlign_Center);
	}
	if (UVerticalBoxSlot* LabelSlot = Content->AddChildToVerticalBox(LabelRow))
	{
		LabelSlot->SetHorizontalAlignment(HAlign_Center);
	}
	RuleBox = NewObject<USizeBox>(this, TEXT("TabRuleBox"), RF_Transient);
	RuleBox->SetHeightOverride(GAcUiTabRuleHeight);
	SelectedRule = NewObject<UBorder>(this, TEXT("TabRule"), RF_Transient);
	SelectedRule->SetVisibility(ESlateVisibility::HitTestInvisible);
	RuleBox->AddChild(SelectedRule);
	if (UVerticalBoxSlot* RuleSlot = Content->AddChildToVerticalBox(RuleBox))
	{
		RuleSlot->SetHorizontalAlignment(HAlign_Fill);
		RuleSlot->SetPadding(FMargin(0.0f, GAcUiTabRuleGap, 0.0f, 0.0f));
	}
	SetContent(Content);
}

bool UAcUiKitButton::IsShellFocusable() const
{
	const UAcUiTabStrip* Owner = Strip.Get();
	return Owner != nullptr && Owner->IsShellFocusable();
}

/**
 * A shell-focusable tab's plate: an inset under its content (so the focus edge clears a page tab's
 * rule) and, while it holds the keyboard, the shell focus edge. A window's tab never gets here.
 */
/** The plate is art (Classic's bar or tab image, #7687), which a rounded box's outline would replace. */
static bool IsArtPlate(const FSlateBrush& Brush)
{
	return Brush.DrawAs == ESlateBrushDrawType::Box || Brush.DrawAs == ESlateBrushDrawType::Image ||
		Brush.DrawAs == ESlateBrushDrawType::Border;
}

/** A clear rounded box carrying only an edge, drawn over a tab's art. */
static FSlateBrush MakeTabOutline(const FLinearColor& Edge, float Width, float Radius)
{
	FSlateBrush Brush;
	Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
	Brush.TintColor = FSlateColor(FLinearColor::Transparent);
	Brush.OutlineSettings.CornerRadii = FVector4(Radius, Radius, Radius, Radius);
	Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
	Brush.OutlineSettings.Width = Width;
	Brush.OutlineSettings.Color = FSlateColor(Edge);
	return Brush;
}

static void ApplyShellTabChrome(FButtonStyle& Style, bool bPageTab, bool bShowsFocus, bool bHighContrast,
	TOptional<FSlateBrush>& OutArtOutline)
{
	if (bPageTab)
	{
		FMargin Normal = Style.NormalPadding;
		Normal.Bottom += AcUiKitMetrics::ShellTabPaddingBottom;
		FMargin Pressed = Style.PressedPadding;
		Pressed.Bottom += AcUiKitMetrics::ShellTabPaddingBottom;
		Style.SetNormalPadding(Normal);
		Style.SetPressedPadding(Pressed);
	}
	if (bShowsFocus && IsArtPlate(Style.Normal))
	{
		// Over art the edge is drawn on top, so the art stays.
		OutArtOutline = MakeTabOutline(AcUiKitStyle::ShellFocusEdge(bHighContrast), AcUiKitMetrics::ShellFocusEdgeWidth,
			AcUiKitMetrics::ButtonRadius);
	}
	else if (bShowsFocus)
	{
		AcUiKitStyle::ApplyShellFocusEdge(Style, bHighContrast);
	}
}

/** A tab's drop-verdict ring (#2196): 2 px in horn for a drop that lands, notification red for a refusal. */
static constexpr float GAcUiTabDropRingWidth = 2.0f;

static void ApplyTabDropRing(FButtonStyle& Style, EAcUiItemSlotDrop Verdict, bool bHighContrast,
	TOptional<FSlateBrush>& OutArtOutline)
{
	const bool bAccept = Verdict == EAcUiItemSlotDrop::Accept || Verdict == EAcUiItemSlotDrop::Into;
	if (!bAccept && Verdict != EAcUiItemSlotDrop::Reject)
	{
		return;
	}
	const FLinearColor Ring = bAccept ? AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Accent, bHighContrast)
		: AcUiKitStyle::ToneColor(EAcUiTone::Negative, bHighContrast);
	if (IsArtPlate(Style.Normal))
	{
		// Over art the ring is drawn on top, so the art stays (and the verdict wins over a focus edge).
		OutArtOutline = MakeTabOutline(Ring, GAcUiTabDropRingWidth, 2.0f);
		return;
	}
	auto Ringed = [&Ring](FSlateBrush Brush)
	{
		if (Brush.DrawAs != ESlateBrushDrawType::RoundedBox)
		{
			// A plate drawn as nothing at rest (a page tab's) is drawn as a clear box to carry the ring.
			Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
			Brush.TintColor = FSlateColor(FLinearColor::Transparent);
			Brush.OutlineSettings.CornerRadii = FVector4(2.0f, 2.0f, 2.0f, 2.0f);
			Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
		}
		Brush.OutlineSettings.Width = GAcUiTabDropRingWidth;
		Brush.OutlineSettings.Color = FSlateColor(Ring);
		return Brush;
	};
	Style.SetNormal(Ringed(Style.Normal));
	Style.SetHovered(Ringed(Style.Hovered));
	Style.SetPressed(Ringed(Style.Pressed));
}

void UAcUiKitButton::ApplyTabTheme(bool bSelected, EAcUiTabStripStyle StripStyle)
{
	using AcTextStyle::EAcPaletteRole;
	bLastSelected = bSelected;
	LastStripStyle = StripStyle;
	ArtOutline.Reset();
	SetBackgroundColor(FLinearColor::White);
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const bool bShell = IsShellFocusable();
	// An off tab (SetTabEnabled) draws the kit's disabled look.
	const bool bOff = !GetIsEnabled();
	// A shell tab's text is its shell's size (the pre-world's, or Settings'); a window's is the HUD's.
	const AcTextStyle::EAcTextSurface Surface = bShell && Strip.IsValid() ? Strip->GetShellSurface()
		: AcTextStyle::EAcTextSurface::Hud;
	if (CountText != nullptr)
	{
		// The count reads as a number, in the functional face, a quieter step than the label.
		CountText->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::Button, Surface));
		CountText->SetColorAndOpacity(FSlateColor(AcTextStyle::PaletteColor(
			bSelected ? EAcPaletteRole::Accent : EAcPaletteRole::TextMuted, bHighContrast)));
	}
	if (AlertMark != nullptr)
	{
		// ADR 0046 section 3: the eye's red marks a notification (the Negative tone's colour).
		FSlateBrush Mark;
		Mark.DrawAs = ESlateBrushDrawType::RoundedBox;
		Mark.TintColor = FSlateColor(AcUiKitStyle::ToneColor(EAcUiTone::Negative, bHighContrast));
		const float Radius = GAcUiTabAlertSize * 0.5f;
		Mark.OutlineSettings.CornerRadii = FVector4(Radius, Radius, Radius, Radius);
		Mark.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
		AlertMark->SetBrush(Mark);
	}
	if (StripStyle == EAcUiTabStripStyle::Segmented)
	{
		// A segment: the selection plate and its edge mark the choice, so no rule under the label.
		static const FName SegmentSelectedFamily(TEXT("button_red_low"));
		static const FName SegmentIdleFamily(TEXT("button_grey_low"));
		const bool bSkinSegment = AcUiKitSkin::HasFamily(SegmentSelectedFamily) &&
			AcUiKitSkin::HasFamily(SegmentIdleFamily);
		const AcUiKitStyle::FSegmentPaint Paint = AcUiKitStyle::ResolveSegments(bHighContrast);
		FButtonStyle SegmentStyle = AcUiKitStyle::MakeSegmentStyle(Paint, bSelected);
		if (bSkinSegment)
		{
			// #8689: ACUI segmented strips draw button_red_low (selected) and button_grey_low (idle).
			const FSlateBrush None = AcUiKitSkin::MakeNoDrawBrush();
			SegmentStyle.SetNormal(None);
			SegmentStyle.SetHovered(None);
			SegmentStyle.SetPressed(None);
			SegmentStyle.SetDisabled(None);
			// The compact padding; the row adds the skin's button side room while the strip fits
			// (SkinSegmentSpareWidth).
			const FMargin SkinSegmentPadding(AcUiKitMetrics::TabCompactPaddingX, 0.0f);
			SegmentStyle.SetNormalPadding(SkinSegmentPadding);
			SegmentStyle.SetPressedPadding(SkinSegmentPadding);
		}
		else if (bOff)
		{
			SegmentStyle.SetDisabled(AcUiKitStyle::MakeSegmentDisabledPlate(Paint));
		}
		if (UButtonSlot* ContentSlot = Cast<UButtonSlot>(GetContentSlot()))
		{
			ContentSlot->SetPadding(bSkinSegment ? FMargin(0.0f) : FMargin(4.0f, 2.0f));
		}
		if (bShell && !bSkinSegment)
		{
			// While focused, the focus edge stands in for the selected segment's edge.
			ApplyShellTabChrome(SegmentStyle, false, bShowsShellFocus, bHighContrast, ArtOutline);
		}
		ApplyTabDropRing(SegmentStyle, DropVerdict, bHighContrast, ArtOutline);
		SetStyle(SegmentStyle);
		// #7687 Classic: a segment on bar art lights its middle under the pointer, as a bar button does; not the chosen one,
		// which a click leaves as it is.
		bArtHoverGlow = !bSkinSegment && !bSelected &&
			AcUiClassicArt::FindBarButton(AcUiClassicArt::EControlState::Normal, false) != nullptr;
		if (const TSharedPtr<SAcUiTabButton> Slate = TabSlateButton.Pin())
		{
			Slate->SetOutline(ArtOutline);
			Slate->SetHoverGlow(bArtHoverGlow ? TOptional<FLinearColor>(AcUiHoverGlow::BarLight(false)) : TOptional<FLinearColor>());
			if (bSkinSegment)
			{
				Slate->SetSkinSegment(SegmentSelectedFamily, SegmentIdleFamily, bSelected);
				Slate->SetShellFocused(bShowsShellFocus);
				Slate->SetMinHeight(AcUiTheme::Get().Refs.Size.ButtonLowHeight);
			}
			else
			{
				Slate->SetSkinTab(NAME_None, false, false);
				Slate->SetShellFocused(false);
				Slate->SetMinHeight(0.0f);
			}
		}
		if (LabelText != nullptr)
		{
			LabelText->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::Button, Surface));
			if (bSkinSegment)
			{
				AcTextStyle::ApplyTextShadow(LabelText, AcTextStyle::EAcTextRole::Button, Surface);
				LabelText->SetColorAndOpacity(FSlateColor(bOff ? Paint.DisabledLabel
					: bSelected ? AcTextStyle::PaletteColor(EAcPaletteRole::Accent, bHighContrast)
					: AcTextStyle::PaletteColor(EAcPaletteRole::Text, bHighContrast)));
			}
			else
			{
				LabelText->SetShadowColorAndOpacity(FLinearColor::Transparent);
				LabelText->SetColorAndOpacity(FSlateColor(bOff ? Paint.DisabledLabel
					: bSelected ? Paint.SelectedLabel : Paint.Label));
			}
		}
		if (LabelRow != nullptr)
		{
			const float CapNudge = bSkinSegment && LabelText != nullptr
				? AcTextStyle::CapHeightOffsetY(LabelText->GetFont()) : 0.0f;
			LabelRow->SetRenderTransform(CapNudge != 0.0f
				? FWidgetTransform(FVector2D(0.0, static_cast<double>(CapNudge)), FVector2D::UnitVector,
					FVector2D::ZeroVector, 0.0f)
				: FWidgetTransform());
		}
		if (RuleBox != nullptr)
		{
			RuleBox->SetVisibility(ESlateVisibility::Collapsed);
		}
		return;
	}
	const bool bFilledOpenTab = Strip.IsValid() && Strip->bClassicFilledOpenTab;
	FButtonStyle TabStyle = MakeAcUiTabButtonStyle(bSelected, bFilledOpenTab);
	// #8689: an interface skin's tab pictures draw the plate (SAcUiTabButton), so the style's stays clear.
	const bool bSkinTab = AcUiSkinTab::IsShown(GAcUiSkinTabFamily);
	const float ThemeTabHeight = bSkinTab ? AcUiTheme::Get().Refs.Size.TabHeight : 0.0f;
	if (bSkinTab)
	{
		const FSlateBrush None = AcUiKitSkin::MakeNoDrawBrush();
		TabStyle.SetNormal(None);
		TabStyle.SetHovered(None);
		TabStyle.SetPressed(None);
		TabStyle.SetDisabled(None);
		// #8689: symmetric vertical padding centres capitals against the tab interior and keeps descenders
		// clear of tab_line at every surface and text scale; horizontal padding clears the frame's side bevels.
		const FMargin SkinTabPadding(AcUiKitMetrics::SkinTabCompactPaddingX, AcUiKitMetrics::SkinTabPaddingY,
			AcUiKitMetrics::SkinTabCompactPaddingX, AcUiKitMetrics::SkinTabPaddingY);
		TabStyle.SetNormalPadding(SkinTabPadding);
		TabStyle.SetPressedPadding(SkinTabPadding);
	}
	if (UButtonSlot* ContentSlot = Cast<UButtonSlot>(GetContentSlot()))
	{
		// #8689: clear UButtonSlot's default (4, 2) padding when skin-drawn so capitals centre against the full tab.
		ContentSlot->SetPadding(bSkinTab ? FMargin(0.0f) : FMargin(4.0f, 2.0f));
	}
	// Retail's tab art, or the skin's, marks the open tab itself: no rule under it.
	const bool bRetailTab = bSkinTab || AcUiClassicArt::FindTab(bSelected) != nullptr;
	if (bShell && !bSkinTab)
	{
		ApplyShellTabChrome(TabStyle, true, bShowsShellFocus, bHighContrast, ArtOutline);
	}
	ApplyTabDropRing(TabStyle, DropVerdict, bHighContrast, ArtOutline);
	SetStyle(TabStyle);
	bArtHoverGlow = false;
	if (const TSharedPtr<SAcUiTabButton> Slate = TabSlateButton.Pin())
	{
		Slate->SetOutline(ArtOutline);
		Slate->SetHoverGlow(TOptional<FLinearColor>());
		Slate->SetSkinTab(bSkinTab ? GAcUiSkinTabFamily : NAME_None, bSelected, bFilledOpenTab);
		Slate->SetShellFocused(bSkinTab && bShowsShellFocus);
		Slate->SetMinHeight(ThemeTabHeight);
	}
	if (LabelText != nullptr)
	{
		LabelText->SetFont(AcTextStyle::Font(AcTextStyle::EAcTextRole::Tab, Surface));
		AcTextStyle::ApplyTextShadow(LabelText, AcTextStyle::EAcTextRole::Tab, Surface);
		// Selected is horn; an idle tab is muted text, which stays legible on the hover plate.
		LabelText->SetColorAndOpacity(FSlateColor(AcTextStyle::Color(
			bSelected && !bOff ? EAcPaletteRole::Accent : EAcPaletteRole::TextMuted)));
	}
	if (LabelRow != nullptr)
	{
		const float CapNudge = bSkinTab && LabelText != nullptr
			? AcTextStyle::CapHeightOffsetY(LabelText->GetFont()) : 0.0f;
		LabelRow->SetRenderTransform(CapNudge != 0.0f
			? FWidgetTransform(FVector2D(0.0, static_cast<double>(CapNudge)), FVector2D::UnitVector,
				FVector2D::ZeroVector, 0.0f)
			: FWidgetTransform());
	}
	if (RuleBox != nullptr)
	{
		RuleBox->SetVisibility(bRetailTab ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	}
	if (SelectedRule != nullptr)
	{
		SelectedRule->SetBrushColor(bSelected ? AcTextStyle::Color(EAcPaletteRole::Accent)
			: FLinearColor::Transparent);
	}
}

void UAcUiKitButton::SetTabLabel(const FText& Label)
{
	if (LabelText != nullptr && !LabelText->GetText().EqualTo(Label))
	{
		LabelText->SetText(Label);
	}
}

void UAcUiKitButton::SetCount(int32 InCount)
{
	if (CountText == nullptr)
	{
		return;
	}
	CountText->SetVisibility(InCount >= 0 ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	if (InCount >= 0)
	{
		CountText->SetText(FText::AsNumber(InCount));
	}
}

void UAcUiKitButton::SetAlert(bool bInAlert)
{
	if (AlertBox != nullptr)
	{
		AlertBox->SetVisibility(bInAlert ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
}

void UAcUiKitButton::RefreshTooltip()
{
	const FText Desired = GetIsEnabled() ? TabTooltip : DisabledReason;
	if (ShownTooltip.EqualTo(Desired))
	{
		return;
	}
	ShownTooltip = Desired;
	UAcTooltipWidget::ApplyFitToText(this, Desired);
}

void UAcUiKitButton::SetTabEnabled(bool bInEnabled, const FText& Reason)
{
	const FText NewDisabledReason = bInEnabled ? FText::GetEmpty() : Reason;
	if (GetIsEnabled() == bInEnabled && DisabledReason.EqualTo(NewDisabledReason))
	{
		return;
	}
	// Disabled, Slate's button takes no click or key and its keyboard navigation skips it; the strip repaints it.
	SetIsEnabled(bInEnabled);
	DisabledReason = NewDisabledReason;
	RefreshTooltip();
}

void UAcUiKitButton::SetTabTooltip(const FText& Tooltip)
{
	if (TabTooltip.EqualTo(Tooltip))
	{
		return;
	}
	TabTooltip = Tooltip;
	RefreshTooltip();
}

void UAcUiKitButton::DetachFromStrip()
{
	Strip.Reset();
	TabIndex = INDEX_NONE;
}

void UAcUiKitButton::HandleClicked()
{
	if (UAcUiTabStrip* Owner = Strip.Get())
	{
		Owner->HandleTabClicked(TabIndex);
	}
}

TSharedRef<SWidget> UAcUiKitButton::RebuildWidget()
{
	// Only a shell-focusable strip's tab takes the keyboard (ADR 0046 section 6); SButton reads this
	// as it is built, and the strip is fixed before its tabs exist (SetShellFocusable).
	InitIsFocusable(IsShellFocusable());
	if (IsShellFocusable())
	{
		// The shell tab owns these two single-cast delegates: they draw and clear its focus edge.
		OnReceivedFocus.BindUObject(this, &UAcUiKitButton::HandleShellFocusChanged, true);
		OnLostFocus.BindUObject(this, &UAcUiKitButton::HandleShellFocusChanged, false);
	}
	// UButton::RebuildWidget's button, argument for argument (as UAcUiListRow's), as an SAcUiTabButton
	// that offers its strip a right press and a drag out of it.
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	SButton::FArguments Args;
	Args.OnClicked(BIND_UOBJECT_DELEGATE(FOnClicked, SlateHandleClicked))
		.OnPressed(BIND_UOBJECT_DELEGATE(FSimpleDelegate, SlateHandlePressed))
		.OnReleased(BIND_UOBJECT_DELEGATE(FSimpleDelegate, SlateHandleReleased))
		.OnHovered_UObject(this, &ThisClass::SlateHandleHovered)
		.OnUnhovered_UObject(this, &ThisClass::SlateHandleUnhovered)
		.OnReceivedFocus_UObject(this, &ThisClass::SlateHandleOnReceivedFocus)
		.OnLostFocus_UObject(this, &ThisClass::SlateHandleOnLostFocus)
		.OnSlateButtonDragDetected(BIND_UOBJECT_DELEGATE(FOnDragDetected, SlateHandleDragDetected))
		.OnSlateButtonDragEnter(BIND_UOBJECT_DELEGATE(FOnDragEnter, SlateHandleDragEnter))
		.OnSlateButtonDragLeave(BIND_UOBJECT_DELEGATE(FOnDragLeave, SlateHandleDragLeave))
		.OnSlateButtonDragOver(BIND_UOBJECT_DELEGATE(FOnDragOver, SlateHandleDragOver))
		.OnSlateButtonDrop(BIND_UOBJECT_DELEGATE(FOnDrop, SlateHandleDrop))
		.ButtonStyle(&WidgetStyle)
		.ClickMethod(ClickMethod)
		.TouchMethod(TouchMethod)
		.PressMethod(PressMethod)
		.IsFocusable(IsFocusable)
		.AllowDragDrop(bAllowDragDrop);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	FAcUiTabDragHandlers Drag;
	Drag.Started = FPointerEventHandler::CreateUObject(this, &ThisClass::HandleSlateDragStarted);
	Drag.Moved = FPointerEventHandler::CreateUObject(this, &ThisClass::HandleSlateDragMoved);
	Drag.Released = FPointerEventHandler::CreateUObject(this, &ThisClass::HandleSlateDragReleased);
	Drag.Cancelled = FSimpleDelegate::CreateUObject(this, &ThisClass::HandleSlateDragCancelled);
	TFunction<bool()> IsDraggable = [WeakThis = TWeakObjectPtr<UAcUiKitButton>(this)]()
	{
		return WeakThis.IsValid() && WeakThis->IsTabDraggable();
	};
	// Built as SNew builds a widget (#2508, as the item slot since #2427): only a widget Slate has marked constructed
	// invalidates itself, and under an invalidation box a tab that did not would keep painting its last state.
	TSharedRef<SAcUiTabButton> SlateButton = SArgumentNew(Args, SAcUiTabButton,
		FPointerEventHandler::CreateUObject(this, &ThisClass::HandleSlateRightPressed), MoveTemp(Drag), MoveTemp(IsDraggable));
	MyButton = SlateButton;
	TabSlateButton = SlateButton;
	if (IsShellFocusable())
	{
		// A key on a tab a click focused: the keyboard has it now, so its edge shows (#7714).
		SlateButton->SetOnKeyboardTookFocus(FSimpleDelegate::CreateUObject(this, &UAcUiKitButton::HandleShellFocusChanged,
			true));
	}
	SlateButton->SetOutline(ArtOutline);
	SlateButton->SetHoverGlow(bArtHoverGlow ? TOptional<FLinearColor>(AcUiHoverGlow::BarLight(false)) : TOptional<FLinearColor>());
	if (GetChildrenCount() > 0)
	{
		CastChecked<UButtonSlot>(GetContentSlot())->BuildSlot(MyButton.ToSharedRef());
	}
	// The kit control carries its own interface cue, however late its strip adds it (#2424).
	UAcAudioDomain::BindInterfaceControlInWorld(*this);
	return MyButton.ToSharedRef();
}

FReply UAcUiKitButton::HandleSlateRightPressed(const FGeometry& Geometry, const FPointerEvent& MouseEvent)
{
	(void)Geometry;
	UAcUiTabStrip* Owner = Strip.Get();
	return Owner != nullptr && Owner->HandleTabRightPressed(TabIndex, MouseEvent.GetScreenSpacePosition())
		? FReply::Handled() : FReply::Unhandled();
}

FReply UAcUiKitButton::HandleSlateDragStarted(const FGeometry& Geometry, const FPointerEvent& MouseEvent)
{
	(void)Geometry;
	if (UAcUiTabStrip* Owner = Strip.Get())
	{
		Owner->HandleTabDragStarted(TabIndex, MouseEvent.GetScreenSpacePosition());
	}
	return FReply::Handled();
}

FReply UAcUiKitButton::HandleSlateDragMoved(const FGeometry& Geometry, const FPointerEvent& MouseEvent)
{
	(void)Geometry;
	if (UAcUiTabStrip* Owner = Strip.Get())
	{
		Owner->HandleTabDragMoved(TabIndex, MouseEvent.GetScreenSpacePosition());
	}
	return FReply::Handled();
}

FReply UAcUiKitButton::HandleSlateDragReleased(const FGeometry& Geometry, const FPointerEvent& MouseEvent)
{
	(void)Geometry;
	if (UAcUiTabStrip* Owner = Strip.Get())
	{
		Owner->HandleTabDragReleased(TabIndex, MouseEvent.GetScreenSpacePosition());
	}
	return FReply::Handled();
}

void UAcUiKitButton::HandleSlateDragCancelled()
{
	if (UAcUiTabStrip* Owner = Strip.Get())
	{
		Owner->HandleTabDragCancelled(TabIndex);
	}
}

bool UAcUiKitButton::IsTabDraggable() const
{
	const UAcUiTabStrip* Owner = Strip.Get();
	return Owner != nullptr && Owner->AreTabsDraggable();
}

void UAcUiKitButton::HandleShellFocusChanged(bool bFocused)
{
	// A click focuses the tab too, and shows no edge: the edge says where the keyboard is (#7714).
	const TSharedPtr<SAcUiTabButton> TabButton = TabSlateButton.Pin();
	const bool bShow = bFocused && !(TabButton && TabButton->WasFocusedByPointer());
	if (bShowsShellFocus == bShow)
	{
		return;
	}
	bShowsShellFocus = bShow;
	ApplyTabTheme(bLastSelected, LastStripStyle);
}

//~ UAcUiTabStrip

UAcUiTabStrip::UAcUiTabStrip(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	SetVisibilityInternal(ESlateVisibility::SelfHitTestInvisible);
}

void UAcUiTabStrip::SetLabels(const TArray<FText>& InLabels)
{
	Labels = InLabels;
	if (!Labels.IsValidIndex(SelectedIndex))
	{
		SelectedIndex = 0;
	}
	// A tab keeps its count and alert by index; a new tab has none.
	const int32 PriorCounts = Counts.Num();
	Counts.SetNum(Labels.Num());
	for (int32 Index = PriorCounts; Index < Counts.Num(); ++Index)
	{
		Counts[Index] = -1;
	}
	Alerts.SetNum(Labels.Num());
	// A new tab is on.
	Disabled.SetNum(Labels.Num());
	DisabledReasons.SetNum(Labels.Num());
	Hidden.SetNum(Labels.Num());
	TabTooltips.SetNum(Labels.Num());
	SyncTabs();
}

void UAcUiTabStrip::SetSelectedIndex(int32 Index)
{
	if (!Labels.IsValidIndex(Index) || !IsTabEnabled(Index) || (Index == SelectedIndex && !bSelectionCleared))
	{
		return;
	}
	SelectedIndex = Index;
	bSelectionCleared = false;
	ApplyTheme();
}

void UAcUiTabStrip::ClearSelection()
{
	if (bSelectionCleared)
	{
		return;
	}
	bSelectionCleared = true;
	ApplyTheme();
}

void UAcUiTabStrip::SelectTab(int32 Index)
{
	// An off tab is not a choice (SetTabEnabled): nothing moves and nothing is reported.
	if (!IsTabEnabled(Index))
	{
		return;
	}
	const bool bChanged = Index != SelectedIndex || bSelectionCleared;
	SelectedIndex = Index;
	bSelectionCleared = false;
	if (bChanged)
	{
		ApplyTheme();
	}
	// A click on the selected tab still reports it: the owner may have drifted (a tab it
	// showed itself without telling the strip), and the event is idempotent for it.
	{
		// A handler may relabel the strip (tab counts): that waits until the broadcast, and the
		// clicked button's own click handler, have returned.
		TGuardValue<bool> Broadcasting(bBroadcastingSelection, true);
		OnTabSelected.Broadcast(SelectedIndex);
	}
	if (bSyncPending && !bBroadcastingSelection)
	{
		bSyncPending = false;
		SyncTabs();
	}
}

void UAcUiTabStrip::SetTabCount(int32 Index, int32 Count)
{
	if (!Labels.IsValidIndex(Index))
	{
		return;
	}
	Counts.SetNum(Labels.Num());
	Counts[Index] = FMath::Max(Count, -1);
	// Only the tab's own count changes: safe from an OnTabSelected handler, like SetSelectedIndex.
	if (TabButtons.IsValidIndex(Index) && TabButtons[Index] != nullptr)
	{
		TabButtons[Index]->SetCount(Counts[Index]);
	}
}

int32 UAcUiTabStrip::GetTabItemCount(int32 Index) const
{
	return Counts.IsValidIndex(Index) ? Counts[Index] : -1;
}

void UAcUiTabStrip::SetTabAlert(int32 Index, bool bAlert)
{
	if (!Labels.IsValidIndex(Index))
	{
		return;
	}
	Alerts.SetNum(Labels.Num());
	Alerts[Index] = bAlert;
	if (TabButtons.IsValidIndex(Index) && TabButtons[Index] != nullptr)
	{
		TabButtons[Index]->SetAlert(bAlert);
	}
}

bool UAcUiTabStrip::IsTabAlerted(int32 Index) const
{
	return Alerts.IsValidIndex(Index) && Alerts[Index];
}

void UAcUiTabStrip::SetTabEnabled(int32 Index, bool bEnabled, const FText& DisabledReason)
{
	if (!Labels.IsValidIndex(Index))
	{
		return;
	}
	Disabled.SetNum(Labels.Num());
	DisabledReasons.SetNum(Labels.Num());
	Disabled[Index] = !bEnabled;
	DisabledReasons[Index] = DisabledReason;
	// Only the tab's own state changes: safe from an OnTabSelected handler, like SetTabCount.
	if (UAcUiKitButton* Button = TabButtons.IsValidIndex(Index) ? TabButtons[Index].Get() : nullptr)
	{
		Button->SetTabEnabled(bEnabled, DisabledReason);
		Button->ApplyTabTheme(Index == GetSelectedIndex(), Style);
	}
}

bool UAcUiTabStrip::IsTabEnabled(int32 Index) const
{
	return IsTabShown(Index) && !(Disabled.IsValidIndex(Index) && Disabled[Index]);
}

void UAcUiTabStrip::SetTabShown(int32 Index, bool bShown)
{
	if (!Labels.IsValidIndex(Index) || IsTabShown(Index) == bShown)
	{
		return;
	}
	Hidden.SetNum(Labels.Num());
	Hidden[Index] = !bShown;
	bRowRestylePending = true;
	SyncTabs();
}

bool UAcUiTabStrip::IsTabShown(int32 Index) const
{
	return Labels.IsValidIndex(Index) && !(Hidden.IsValidIndex(Index) && Hidden[Index]);
}

void UAcUiTabStrip::SetTabTooltip(int32 Index, const FText& Tooltip)
{
	if (!Labels.IsValidIndex(Index))
	{
		return;
	}
	TabTooltips.SetNum(Labels.Num());
	TabTooltips[Index] = Tooltip;
	if (UAcUiKitButton* Button = TabButtons.IsValidIndex(Index) ? TabButtons[Index].Get() : nullptr)
	{
		Button->SetTabTooltip(Tooltip);
	}
}

void UAcUiTabStrip::SetStyle(EAcUiTabStripStyle InStyle)
{
	if (Style == InStyle)
	{
		return;
	}
	Style = InStyle;
	bRowRestylePending = true;
	SyncTabs();
}

void UAcUiTabStrip::SetShellFocusable(bool bInShellFocusable)
{
	if (MyTabRow.IsValid())
	{
		// Focusability is each built Slate button's (SButton reads it once, at construction).
		UE_LOG(LogAcUi, Warning, TEXT("Kit: %s is already built; SetShellFocusable is build time only and was "
			"refused"), *GetPathName());
		return;
	}
	bShellFocusable = bInShellFocusable;
}

void UAcUiTabStrip::SetShellFocusable(bool bInShellFocusable, AcTextStyle::EAcTextSurface Surface)
{
	if (MyTabRow.IsValid())
	{
		// Refused with SetShellFocusable's own warning.
		SetShellFocusable(bInShellFocusable);
		return;
	}
	SetShellFocusable(bInShellFocusable);
	ShellSurface = Surface;
}

void UAcUiTabStrip::HandleTabClicked(int32 Index)
{
	SelectTab(Index);
}

bool UAcUiTabStrip::HandleTabRightPressed(int32 Index, const FVector2D& ScreenPosition)
{
	if (!Labels.IsValidIndex(Index) || !TabContextRequested.IsBound())
	{
		return false;
	}
	TabContextRequested.Broadcast(Index, ScreenPosition);
	return true;
}

void UAcUiTabStrip::HandleTabDragStarted(int32 Index, const FVector2D& ScreenPosition)
{
	if (!bTabsDraggable || !Labels.IsValidIndex(Index))
	{
		return;
	}
	BeginTabDragFeedback(Index);
	TabDragStarted.Broadcast(Index, ScreenPosition);
}

void UAcUiTabStrip::HandleTabDragMoved(int32 Index, const FVector2D& ScreenPosition)
{
	if (bTabsDraggable && Labels.IsValidIndex(Index))
	{
		TabDragMoved.Broadcast(Index, ScreenPosition);
	}
}

void UAcUiTabStrip::HandleTabDragReleased(int32 Index, const FVector2D& ScreenPosition)
{
	const int32 InsertIndex = FindInsertIndex(ScreenPosition);
	EndTabDragFeedback();
	if (bTabsDraggable && Labels.IsValidIndex(Index))
	{
		TabDragReleased.Broadcast(Index, ScreenPosition, InsertIndex);
	}
}

void UAcUiTabStrip::HandleTabDragCancelled(int32 Index)
{
	EndTabDragFeedback();
	if (Labels.IsValidIndex(Index))
	{
		TabDragCancelled.Broadcast(Index);
	}
}

void UAcUiTabStrip::BeginTabDragFeedback(int32 Index)
{
	DraggedTabIndex = Labels.IsValidIndex(Index) ? Index : INDEX_NONE;
	ApplyDragDim();
}

void UAcUiTabStrip::EndTabDragFeedback()
{
	DraggedTabIndex = INDEX_NONE;
	ApplyDragDim();
	ClearInsertMarker();
}

void UAcUiTabStrip::ApplyDragDim()
{
	// The tab being dragged stays in its place, faded, until the drag ends: the owner shows where it goes.
	constexpr float DraggedTabOpacity = 0.4f;
	for (int32 Index = 0; Index < TabButtons.Num(); ++Index)
	{
		if (UAcUiKitButton* Button = TabButtons[Index])
		{
			Button->SetRenderOpacity(Index == DraggedTabIndex ? DraggedTabOpacity : 1.0f);
		}
	}
}

bool UAcUiTabStrip::IsPointOnStrip(const FVector2D& ScreenPosition) const
{
	return GetCachedWidget().IsValid() && GetCachedGeometry().IsUnderLocation(ScreenPosition);
}

int32 UAcUiTabStrip::FindInsertIndex(const FVector2D& ScreenPosition) const
{
	if (!MyTabRow.IsValid() || !IsPointOnStrip(ScreenPosition))
	{
		return INDEX_NONE;
	}
	return MyTabRow->FindInsertIndex(FVector2D(MyTabRow->GetCachedGeometry().AbsoluteToLocal(ScreenPosition)));
}

int32 UAcUiTabStrip::UpdateInsertMarker(const FVector2D& ScreenPosition)
{
	const int32 InsertIndex = FindInsertIndex(ScreenPosition);
	if (InsertIndex == INDEX_NONE)
	{
		ClearInsertMarker();
		return INDEX_NONE;
	}
	MyTabRow->SetInsertMarker(FVector2D(MyTabRow->GetCachedGeometry().AbsoluteToLocal(ScreenPosition)),
		AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Accent, AcUiPresentation::IsHighContrast()));
	return InsertIndex;
}

void UAcUiTabStrip::ClearInsertMarker()
{
	if (MyTabRow.IsValid())
	{
		MyTabRow->SetInsertMarker(TOptional<FVector2D>());
	}
}

int32 UAcUiTabStrip::GetInsertMarkerIndex() const
{
	return MyTabRow.IsValid() ? MyTabRow->GetInsertMarkerIndex() : INDEX_NONE;
}

int32 UAcUiTabStrip::FindTabAt(const FVector2D& ScreenPosition) const
{
	for (int32 Index = 0; Index < TabButtons.Num(); ++Index)
	{
		const UAcUiKitButton* Button = TabButtons[Index];
		if (Button != nullptr && Button->GetCachedWidget().IsValid() &&
			Button->GetCachedGeometry().IsUnderLocation(ScreenPosition))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

void UAcUiTabStrip::SetTabDropVerdict(int32 Index, EAcUiItemSlotDrop Verdict)
{
	const int32 Tab = Verdict != EAcUiItemSlotDrop::None && Labels.IsValidIndex(Index) ? Index : INDEX_NONE;
	const EAcUiItemSlotDrop Shown = Tab != INDEX_NONE ? Verdict : EAcUiItemSlotDrop::None;
	if (Tab == DropVerdictTab && Shown == DropVerdict)
	{
		return;
	}
	DropVerdictTab = Tab;
	DropVerdict = Shown;
	ApplyTheme();
}

UButton* UAcUiTabStrip::GetTabButton(int32 Index) const
{
	return TabButtons.IsValidIndex(Index) ? TabButtons[Index].Get() : nullptr;
}

void UAcUiTabStrip::ForEachTabButton(TFunctionRef<void(UButton&)> Visitor) const
{
	for (UAcUiKitButton* Button : TabButtons)
	{
		if (Button != nullptr)
		{
			Visitor(*Button);
		}
	}
}

void UAcUiTabStrip::ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const
{
	ForEachTabButton([&Visitor](UButton& Button) { Visitor(Button); });
}

void UAcUiTabStrip::SetBaselineOverhang(TAttribute<FMargin> InOverhang)
{
	BaselineOverhang = MoveTemp(InOverhang);
	if (MyTabRow.IsValid())
	{
		MyTabRow->SetBaselineOverhang(BaselineOverhang);
	}
}

TSharedRef<SWidget> UAcUiTabStrip::RebuildWidget()
{
	MyTabRow = SNew(SAcUiTabRow);
	MyTabRow->SetBaselineOverhang(BaselineOverhang);
	// The track: nothing drawn for page tabs, the segmented track otherwise (ApplyTheme).
	MyTrack = SNew(SBorder)
		.BorderImage(&TrackBrush)
		.Padding(0.0f)
		[
			MyTabRow.ToSharedRef()
		];
	bRowRestylePending = true;
	SyncTabs();
	if (!PresentationRefreshHandle.IsValid() && !IsTemplate())
	{
		// Text Scale, High Contrast and a theme reload repaint the tabs (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	return MyTrack.ToSharedRef();
}

void UAcUiTabStrip::SyncTabs()
{
	if (!MyTabRow.IsValid())
	{
		return;
	}
	if (bBroadcastingSelection)
	{
		bSyncPending = true;
		return;
	}
	int32 ShownTabs = 0;
	for (int32 Index = 0; Index < TabButtons.Num(); ++Index)
	{
		ShownTabs += IsTabShown(Index) ? 1 : 0;
	}
	bool bRowChanged = bRowRestylePending || MyTabRow->NumTabs() != ShownTabs;
	bRowRestylePending = false;
	// Tabs past the new count leave: renamed out of the way first, so a later tab of the same
	// index is a new object rather than one rebuilt in place over the old (NewObject reuses a
	// live object's name, address and serial number).
	while (TabButtons.Num() > Labels.Num())
	{
		if (UAcUiKitButton* Dropped = TabButtons.Pop())
		{
			Dropped->DetachFromStrip();
			Dropped->ReleaseSlateResources(true);
			RetireTabObject(*Dropped);
		}
		bRowChanged = true;
	}
	// The tabs that stay keep their buttons (and the interface audio bound to them).
	for (int32 Index = 0; Index < TabButtons.Num(); ++Index)
	{
		if (TabButtons[Index] != nullptr)
		{
			TabButtons[Index]->SetTabLabel(Labels[Index]);
		}
	}
	// Every tab shows its count, alert and whether it is on, a new one too.
	const auto ApplyMarks = [this](UAcUiKitButton& Button, int32 Index)
	{
		Button.SetCount(Counts.IsValidIndex(Index) ? Counts[Index] : -1);
		Button.SetAlert(Alerts.IsValidIndex(Index) && Alerts[Index]);
		Button.SetTabTooltip(TabTooltips.IsValidIndex(Index) ? TabTooltips[Index] : FText::GetEmpty());
		Button.SetTabEnabled(IsTabEnabled(Index), DisabledReasons.IsValidIndex(Index) ? DisabledReasons[Index]
			: FText::GetEmpty());
	};
	for (int32 Index = TabButtons.Num(); Index < Labels.Num(); ++Index)
	{
		// Tooling finds a tab by this name: Tab0 in a frame, <Strip>/Tab0 elsewhere (IAcUiKitChrome).
		const FName TabName(*FString::Printf(TEXT("Tab%d"), Index));
		if (UObject* Stale = StaticFindObjectFast(nullptr, this, TabName))
		{
			RetireTabObject(*Stale);
		}
		UAcUiKitButton* Button = NewObject<UAcUiKitButton>(this, TabName, RF_Transient);
		Button->InitializeTab(*this, Index, Labels[Index]);
		TabButtons.Add(Button);
		bRowChanged = true;
	}
	for (int32 Index = 0; Index < TabButtons.Num(); ++Index)
	{
		if (TabButtons[Index] != nullptr)
		{
			ApplyMarks(*TabButtons[Index], Index);
		}
	}
	if (bRowChanged)
	{
		RebuildTabRow();
	}
	if (!Labels.IsValidIndex(DraggedTabIndex))
	{
		DraggedTabIndex = INDEX_NONE;
	}
	ApplyDragDim();
	ApplyTheme();
}

void UAcUiTabStrip::SetKeepsOneLine(bool bInKeepsOneLine)
{
	bKeepsOneLine = bInKeepsOneLine;
	if (MyTabRow.IsValid())
	{
		RebuildTabRow();
	}
}

void UAcUiTabStrip::RebuildTabRow()
{
	using namespace AcUiKitMetrics;
	MyTabRow->ClearTabs();
	// Segments on a track are joined, with their own padding; page tabs keep a gap, and get back
	// their padding beyond the compressed while they all fit on one line.
	// A segmented strip is one control: it stays on one line (a page strip short of room wraps).
	MyTabRow->SetSingleLine(bKeepsOneLine || Style == EAcUiTabStripStyle::Segmented);
	if (Style == EAcUiTabStripStyle::Segmented)
	{
		MyTabRow->SetSpacing(0.0f, 0.0f, 0.0f);
	}
	else
	{
		MyTabRow->SetSpacing(TabSpacing, TabCompactSpacing, 2.0f * (TabPaddingX - TabCompactPaddingX));
	}
	for (int32 Index = 0; Index < TabButtons.Num(); ++Index)
	{
		if (IsTabShown(Index))
		{
			MyTabRow->AddTab(TabButtons[Index]->TakeWidget());
		}
	}
}

void UAcUiTabStrip::ApplyTheme()
{
	const bool bSegmented = Style == EAcUiTabStripStyle::Segmented;
	const bool bSkinSegment = bSegmented && AcUiKitSkin::HasFamily(TEXT("button_red_low")) &&
		AcUiKitSkin::HasFamily(TEXT("button_grey_low"));
	if (bSegmented && !bSkinSegment)
	{
		TrackBrush = AcUiKitStyle::MakeSegmentTrack(AcUiKitStyle::ResolveSegments(AcUiPresentation::IsHighContrast()));
	}
	else
	{
		TrackBrush = FSlateBrush();
		TrackBrush.DrawAs = ESlateBrushDrawType::NoDrawType;
	}
	// #7687 Classic: page tabs stand on the page's rule, which opens under the selected tab, and
	// under a title keep a little room above them so their tops do not run into it.
	const FSlateBrush* TabRule = bSegmented ? nullptr : AcUiClassicArt::FindTabRule();
	// #8689: an interface skin's tabs stand on its tab line, open under the selected one, as ACUI's do.
	const bool bSkinTab = !bSegmented && AcUiSkinTab::IsShown(GAcUiSkinTabFamily);
	const AcUiSkin::FPiece* SkinLine = bSkinTab ? AcUiSkin::Find(GAcUiSkinTabLine) : nullptr;
	if (MyTabRow.IsValid())
	{
		if (bSegmented)
		{
			const float SegmentGap = bSkinSegment ? 2.0f : 0.0f;
			// #8689: a skinned segment's label keeps the skin's button side padding (gvbz standards/05_controls.md
			// "Buttons": a button_*_low is the same button with a thinner frame) while the strip fits, and falls back
			// to the compact padding its buttons carry in a host too narrow for it.
			const float ThemePadX = AcUiTheme::Get().Refs.Size.ButtonPaddingX;
			const float SkinSegmentSpareWidth = bSkinSegment
				? 2.0f * FMath::Max(0.0f, ThemePadX - AcUiKitMetrics::TabCompactPaddingX) : 0.0f;
			MyTabRow->SetSpacing(SegmentGap, SegmentGap, SkinSegmentSpareWidth);
		}
		else if (bSkinTab)
		{
			// #8689: ACUI page tabs abut with zero horizontal gap so neighbouring frames meet cleanly along tab_line.
			MyTabRow->SetSpacing(0.0f, 0.0f,
				2.0f * (AcUiKitMetrics::SkinTabPaddingX - AcUiKitMetrics::SkinTabCompactPaddingX),
				AcUiKitMetrics::TabCompactSpacing,
				2.0f * (AcUiKitMetrics::TabPaddingX - AcUiKitMetrics::SkinTabCompactPaddingX));
		}
		else
		{
			MyTabRow->SetSpacing(AcUiKitMetrics::TabSpacing, AcUiKitMetrics::TabCompactSpacing,
				2.0f * (AcUiKitMetrics::TabPaddingX - AcUiKitMetrics::TabCompactPaddingX));
		}
		MyTabRow->SetBaseline(TabRule, GetSelectedIndex(), SkinLine);
	}
	if (MyTrack.IsValid())
	{
		MyTrack->SetBorderImage(&TrackBrush);
		MyTrack->SetPadding(bSegmented && !bSkinSegment ? FMargin(AcUiKitMetrics::SegmentTrackPadding)
			: FMargin(0.0f, TabRule && bClassicHeadroom ? GAcUiClassicTabHeadroom : 0.0f, 0.0f, 0.0f));
		// The border keeps pointing at the same brush, whose colours just changed.
		MyTrack->Invalidate(EInvalidateWidgetReason::Paint);
	}
	for (int32 Index = 0; Index < TabButtons.Num(); ++Index)
	{
		if (UAcUiKitButton* Button = TabButtons[Index])
		{
			Button->SetDropVerdict(Index == DropVerdictTab ? DropVerdict : EAcUiItemSlotDrop::None);
			Button->ApplyTabTheme(Index == GetSelectedIndex(), Style);
		}
	}
}

void UAcUiTabStrip::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	if (!Labels.IsValidIndex(SelectedIndex))
	{
		SelectedIndex = 0;
	}
	// A designer edit to the labels relabels, adds or drops tabs; one to the style lays the row
	// out again; the paint follows the theme.
	bRowRestylePending = true;
	SyncTabs();
}

void UAcUiTabStrip::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	for (UAcUiKitButton* Button : TabButtons)
	{
		if (Button != nullptr)
		{
			Button->ReleaseSlateResources(bReleaseChildren);
		}
	}
	MyTabRow.Reset();
	MyTrack.Reset();
	DraggedTabIndex = INDEX_NONE;
}

#if WITH_EDITOR
const FText UAcUiTabStrip::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
