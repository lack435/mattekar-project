#include "Kit/AcUiButton.h"

#include "AcAudioDomain.h"
#include "AcBridgeLog.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiLabelFit.h"

#include "Components/ButtonSlot.h"
#include "Components/Image.h"
#include "Components/PanelSlot.h"
#include "Components/TextBlock.h"
#include "Engine/Texture2D.h"
#include "Widgets/Input/SButton.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

UAcUiButton::UAcUiButton(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Kit controls never take the keyboard: in-world it stays with the game (ADR 0046 section 6).
	InitIsFocusable(false);
}

void UAcUiButton::SetRole(EAcUiButtonRole InRole)
{
	Role = InRole;
	ApplyTheme();
}

void UAcUiButton::SetLabel(const FText& InLabel)
{
	Label = InLabel;
	EnsureLabel();
	LabelText->SetText(Label);
	ApplyTheme();
}

void UAcUiButton::SetAccessibleLabel(const FText& InAccessibleLabel)
{
	AccessibleLabel = InAccessibleLabel;
	bAccessibleLabelIsTooltip = true;
	if (!IsTemplate())
	{
		// The shared tooltip carries the same words (an empty label clears it).
		ApplyTooltip();
	}
	ApplyAccessibleLabel();
}

void UAcUiButton::SetAccessibleLabelWithoutTooltip(const FText& InAccessibleLabel)
{
	AccessibleLabel = InAccessibleLabel;
	bAccessibleLabelIsTooltip = false;
	if (!IsTemplate())
	{
		// Only a tooltip SetTooltip gave stays; one the label showed before goes.
		ApplyTooltip();
	}
	ApplyAccessibleLabel();
}

void UAcUiButton::SetTooltip(const FText& InTooltipText, bool bInTooltipFitsText)
{
	if (bTooltipFitsText == bInTooltipFitsText && TooltipText.EqualTo(InTooltipText))
	{
		return;
	}
	TooltipText = InTooltipText;
	bTooltipFitsText = bInTooltipFitsText;
	if (!IsTemplate())
	{
		ApplyTooltip();
	}
}

void UAcUiButton::ApplyTooltip()
{
	const FText Words = GetTooltipText();
	if (bTooltipFitsText)
	{
		UAcTooltipWidget::ApplyFitToText(this, Words);
	}
	else
	{
		UAcTooltipWidget::Apply(this, Words);
	}
}

void UAcUiButton::SetToggled(bool bInToggled)
{
	if (bToggled == bInToggled)
	{
		return;
	}
	bToggled = bInToggled;
	ApplyTheme();
}

void UAcUiButton::SetImageLabel(UTexture2D* Image, float Size)
{
	if (!Image)
	{
		if (LabelImage)
		{
			LabelImage = nullptr;
			// Back to the text label's fit box (no content when it never had a label).
			SetContent(nullptr);
			if (LabelFit)
			{
				AttachLabelContent(*LabelFit, HAlign_Fill, VAlign_Fill);
			}
		}
		ApplyTheme();
		return;
	}
	if (!LabelImage)
	{
		// Named after the button (MenuBarInventoryGlyph), as a text label is.
		LabelImage = NewObject<UImage>(this, *FString::Printf(TEXT("%sGlyph"), *GetName()), RF_Transient);
		LabelImage->SetVisibility(ESlateVisibility::HitTestInvisible);
	}
	FSlateBrush Brush;
	Brush.SetResourceObject(Image);
	Brush.ImageSize = FVector2D(Size, Size);
	Brush.DrawAs = ESlateBrushDrawType::Image;
	// The glyph takes the button's foreground, as a text label does, which its style sets for each state.
	Brush.TintColor = FSlateColor::UseForeground();
	LabelImage->SetBrush(Brush);
	if (GetContent() != LabelImage.Get())
	{
		AttachLabelContent(*LabelImage, HAlign_Center, VAlign_Center);
		// The role's padding alone frames the glyph: the slot's own (UButtonSlot's 4 x 2) would squeeze a
		// glyph sized to the room the plate leaves.
		if (UButtonSlot* ImageSlot = Cast<UButtonSlot>(GetContentSlot()))
		{
			ImageSlot->SetPadding(FMargin(0.0f));
		}
	}
	ApplyTheme();
}

void UAcUiButton::AttachLabelContent(UWidget& Content, EHorizontalAlignment HorizontalAlignment,
	EVerticalAlignment VerticalAlignment)
{
	if (UPanelSlot* ContentSlot = SetContent(&Content))
	{
		// Built at run time; never saved with a designer's tree.
		ContentSlot->SetFlags(RF_Transient);
		if (UButtonSlot* ButtonSlot = Cast<UButtonSlot>(ContentSlot))
		{
			ButtonSlot->SetHorizontalAlignment(HorizontalAlignment);
			ButtonSlot->SetVerticalAlignment(VerticalAlignment);
		}
	}
}

void UAcUiButton::SetShellFocusable(bool bInShellFocusable)
{
	SetShellFocusable(bInShellFocusable, AcTextStyle::EAcTextSurface::Shell);
}

void UAcUiButton::SetShellFocusable(bool bInShellFocusable, AcTextStyle::EAcTextSurface Surface)
{
	if (MyButton.IsValid())
	{
		// Focusability is the built Slate button's (SButton reads it once, at construction).
		UE_LOG(LogAcUi, Warning, TEXT("Kit: %s is already built; SetShellFocusable is build time only and was "
			"refused"), *GetPathName());
		return;
	}
	bShellFocusable = bInShellFocusable;
	ShellSurface = Surface;
	ApplyTheme();
}

void UAcUiButton::SetPayload(const FAcUiPayload& InPayload)
{
	Payload = InPayload;
}

void UAcUiButton::EnsureLabel()
{
	if (LabelText != nullptr)
	{
		return;
	}
	// Named after the button (MagicNextLabel), so text and layout checks say whose label it is.
	LabelText = NewObject<UTextBlock>(this, *FString::Printf(TEXT("%sLabel"), *GetName()), RF_Transient);
	LabelText->SetJustification(ETextJustify::Center);
	LabelText->SetVisibility(ESlateVisibility::HitTestInvisible);
	// The label takes the button's foreground, which its style sets for each state.
	LabelText->SetColorAndOpacity(FSlateColor::UseForeground());
	// The kit's label-fit rule: a label is one line, and when its button is given less room than it
	// wants (a long label, Text Scale 1.5, a narrow window) it scales down uniformly to fit; it never
	// wraps, clips, elides or grows (retail's labels never wrap). The fit box still asks for the
	// label's full size, so a window whose labels fit does not move, and it fits in the frame it is
	// laid out (no scale remembered from an earlier paint, which a UScaleBox would show stale).
	LabelFit = NewObject<UAcUiLabelFit>(this, *FString::Printf(TEXT("%sLabelFit"), *GetName()), RF_Transient);
	LabelFit->SetVisibility(ESlateVisibility::HitTestInvisible);
	if (UPanelSlot* LabelSlot = LabelFit->SetContent(LabelText))
	{
		LabelSlot->SetFlags(RF_Transient);
	}
	// The fit fills the padded room and centres its label there itself. Centred by the button's slot
	// instead, a label that wants more room than it has is offset by the padding's whole difference
	// (Slate's AlignChild adds MarginPre - MarginPost unhalved), so with uneven padding (a key hint's
	// room, a count beside a dot, the Compact plate's 0/1 top and bottom) it sat off-centre, over the edge.
	// An image label (SetImageLabel) keeps the content until it is cleared.
	if (!LabelImage)
	{
		AttachLabelContent(*LabelFit, HAlign_Fill, VAlign_Fill);
	}
}

void UAcUiButton::ApplyTheme()
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	FButtonStyle ButtonStyle = AcUiKitStyle::MakeButtonStyle(
		AcUiKitStyle::ResolveButton(Role, bHighContrast, bToggled), Role);
	if (bShowsShellFocus)
	{
		AcUiKitStyle::ApplyShellFocusEdge(ButtonStyle, bHighContrast);
	}
	if (bShellFocusable && !IsGlyphRole())
	{
		// A shell's word button keeps the shell's roomier plate around its larger label.
		const FMargin ShellPadding(AcUiKitMetrics::ShellButtonPaddingX, AcUiKitMetrics::ShellButtonPaddingY);
		ButtonStyle.SetNormalPadding(ShellPadding);
		ButtonStyle.SetPressedPadding(ShellPadding);
	}
	if (LabelImage && bToggled)
	{
		// An image glyph lights in the accent on the toggled plate (#2247; color.accent beside
		// color.accentPlate is a legibility pair); disabled it keeps the role's own paint.
		const FSlateColor Lit(AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Accent, bHighContrast));
		ButtonStyle.SetNormalForeground(Lit);
		ButtonStyle.SetHoveredForeground(Lit);
		ButtonStyle.SetPressedForeground(Lit);
	}
	SetStyle(ButtonStyle);
	SetBackgroundColor(FLinearColor::White);
	SetColorAndOpacity(FLinearColor::White);
	if (LabelText != nullptr)
	{
		// A glyph (the close's cross, a stepper's - and +) is set larger than a word; a shell
		// button's words and glyphs are its shell surface's size (the pre-world's, or Settings').
		const AcTextStyle::EAcTextSurface Surface = bShellFocusable ? ShellSurface : AcTextStyle::EAcTextSurface::Hud;
		const int32 GlyphSize = !bShellFocusable ? AcUiKitMetrics::IconGlyphSize
			: ShellSurface == AcTextStyle::EAcTextSurface::Settings ? AcUiKitMetrics::SettingsGlyphSize
			: AcUiKitMetrics::ShellGlyphSize;
		LabelText->SetFont(IsGlyphRole()
			? AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, Surface, GlyphSize)
			: AcTextStyle::Font(AcTextStyle::EAcTextRole::Button, Surface));
	}
}

void UAcUiButton::ApplyAccessibleLabel()
{
#if WITH_ACCESSIBILITY
	if (MyButton.IsValid())
	{
		// With no accessible label the button reads as its label (SButton's default summary).
		MyButton->SetAccessibleBehavior(AccessibleLabel.IsEmpty() ? EAccessibleBehavior::Summary
			: EAccessibleBehavior::Custom, AccessibleLabel);
	}
#endif
}

TSharedRef<SWidget> UAcUiButton::RebuildWidget()
{
	if (!Label.IsEmpty())
	{
		EnsureLabel();
		LabelText->SetText(Label);
	}
	// Only a shell button takes the keyboard (ADR 0046 section 6); SButton reads this as it is built.
	InitIsFocusable(bShellFocusable);
	if (bShellFocusable)
	{
		// The shell button owns these two single-cast delegates: they draw and clear its focus edge.
		OnReceivedFocus.BindUObject(this, &UAcUiButton::HandleShellFocusChanged, true);
		OnLostFocus.BindUObject(this, &UAcUiButton::HandleShellFocusChanged, false);
	}
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	// Every real click comes through the built Slate button; AddUnique keeps one binding
	// however often the widget is rebuilt.
	OnClicked.AddUniqueDynamic(this, &UAcUiButton::HandleClicked);
	// The kit control carries its own interface cue, however late its panel adds it (#2424).
	UAcAudioDomain::BindInterfaceControlInWorld(*this);
	ApplyAccessibleLabel();
	if (!IsTemplate() && !IsDesignTime())
	{
		if (!PresentationRefreshHandle.IsValid())
		{
			// Text Scale, High Contrast and a theme reload repaint the button (AcTextStyle).
			PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
				[this]() { ApplyTheme(); });
		}
		if (!GetTooltipText().IsEmpty())
		{
			// A label set in the designer (not through SetAccessibleLabel) is the tooltip too.
			ApplyTooltip();
		}
		if (IsGlyphRole() && AccessibleLabel.IsEmpty() && !bReportedMissingAccessibleLabel)
		{
			bReportedMissingAccessibleLabel = true;
			UE_LOG(LogAcUi, Warning, TEXT("Kit: the glyph button %s has no accessible label (SetAccessibleLabel); "
				"a screen reader and its tooltip have nothing to say"), *GetPathName());
		}
	}
	return Built;
}

void UAcUiButton::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	// A designer edit to the label reaches a built button here.
	if (LabelText != nullptr)
	{
		LabelText->SetText(Label);
	}
	ApplyTheme();
	ApplyAccessibleLabel();
}

void UAcUiButton::HandleClicked()
{
	// A copy: a handler may give the button a new payload (a pooled row rebound mid-click).
	const FAcUiPayload Clicked = Payload;
	OnClickedPayload.Broadcast(this, Clicked);
	PayloadClicked.Broadcast(*this, Clicked);
}

void UAcUiButton::HandleShellFocusChanged(bool bFocused)
{
	if (bShowsShellFocus == bFocused)
	{
		return;
	}
	bShowsShellFocus = bFocused;
	ApplyTheme();
}

#if WITH_EDITOR
const FText UAcUiButton::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
