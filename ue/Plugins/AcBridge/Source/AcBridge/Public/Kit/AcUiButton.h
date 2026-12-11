#pragma once

#include "AcTextStyle.h"
#include "Components/Button.h"
#include "Kit/AcUiKitTypes.h"

#include "AcUiButton.generated.h"

class UAcUiButton;
class UContentWidget;
class UImage;
class UTextBlock;
class UTexture2D;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FAcUiOnButtonClickedPayload, UAcUiButton*, Button,
	const FAcUiPayload&, Payload);
DECLARE_MULTICAST_DELEGATE_TwoParams(FAcUiButtonPayloadEvent, UAcUiButton&, const FAcUiPayload&);

/**
 * ADR 0046 P3 kit: the button. A role decides its paint, all from the theme (Secondary, Primary,
 * Destructive, Ghost, Icon, Compact); it owns its label; it carries a payload back to its window with
 * each click; and it never takes keyboard focus (in-world the keyboard stays with the game, so
 * neither Space nor Enter can press it) unless it is built shell-focusable (SetShellFocusable), which
 * only the shells do (the pre-world, the System Menu and Settings). Its label is one line: given less room than it wants (a long label,
 * Text Scale 1.5, a narrow window) it scales down uniformly to fit, and never wraps, clips, elides or
 * grows; the button's content slot (GetContentSlot) holds that fit box, not the label itself, and a
 * window adds no wrap or fit of its own. An Icon- or Compact-role button shows one glyph, so it needs
 * an accessible label, which is also its tooltip, and can be shown as on (SetToggled). The plated
 * roles read on a vellum page as on a panel; the Ghost and Icon roles have no plate at rest, so keep
 * them off a page.
 *
 * Repaints itself on a High Contrast, Text Scale or theme change. Name it `<Window><Control>`
 * (MagicNext): tooling finds it by that name, and a generated name fails conformance.
 *
 * Stable (ADR 0046 Contracts: its reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "Button (Mattekar)"))
class ACBRIDGE_API UAcUiButton : public UButton
{
	GENERATED_BODY()

public:
	UAcUiButton(const FObjectInitializer& ObjectInitializer);

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Button")
	void SetRole(EAcUiButtonRole InRole);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Button")
	EAcUiButtonRole GetRole() const { return Role; }

	/** Its label is one glyph (the Icon and Compact roles), so it needs an accessible label. */
	bool IsGlyphRole() const
	{
		return Role == EAcUiButtonRole::Icon || Role == EAcUiButtonRole::Compact || Role == EAcUiButtonRole::Swatch;
	}

	/** The button's label: a short sentence-case verb, or one glyph for the Icon and Compact roles. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Button")
	void SetLabel(const FText& InLabel);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Button")
	FText GetLabel() const { return Label; }

	/**
	 * What a screen reader says for the button, also shown as its tooltip ("Close Magic").
	 * Required for the Icon role, whose label is a glyph.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Button")
	void SetAccessibleLabel(const FText& InAccessibleLabel);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Button")
	FText GetAccessibleLabel() const { return AccessibleLabel; }

	/**
	 * #2317: what a screen reader says for a word button, never shown as its tooltip (Settings' "Reset HUD Layout.
	 * Restores ...": a tooltip there would only repeat the row's own words). It survives a rebuild of the button. A
	 * tooltip set through SetTooltip still shows; SetAccessibleLabel makes the label the tooltip again. C++ only.
	 */
	void SetAccessibleLabelWithoutTooltip(const FText& InAccessibleLabel);

	/**
	 * #2318: the tooltip's words when they differ from the accessible label (the menu bar's "Map (M)" while a screen
	 * reader says "Map (M), open"); empty, the tooltip is the accessible label. bFitsText drops the tooltip's minimum
	 * width (UAcTooltipWidget::ApplyFitToText), for a short label. C++ only.
	 */
	void SetTooltip(const FText& InTooltipText, bool bInTooltipFitsText);
	/**
	 * The tooltip's words: the text SetTooltip gave, else the accessible label (none when it was set without one,
	 * SetAccessibleLabelWithoutTooltip).
	 */
	FText GetTooltipText() const
	{
		return !TooltipText.IsEmpty() ? TooltipText : bAccessibleLabelIsTooltip ? AccessibleLabel : FText::GetEmpty();
	}

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Button")
	void SetPayload(const FAcUiPayload& InPayload);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Button")
	FAcUiPayload GetPayload() const { return Payload; }

	/**
	 * Show the button as on (a mode it switches, such as the Map's Follow): a glyph role (Icon,
	 * Compact) is lit on the active-toggle plate, color.accentPlate with a horn edge, in both contrasts.
	 * A word role keeps its paint: a lit word button reads as a selected tab, so a word toggle is a
	 * check box or a tab strip. A click does not toggle it; the window sets it from its own state. A
	 * disabled button shows no state. Say the state in the accessible label too ("Following your
	 * position"): the plate is not announced.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Button")
	void SetToggled(bool bInToggled);

	/**
	 * Label the button with an image glyph in place of its text label (the menu bar's authored icons,
	 * #2247): Image, a white-on-transparent texture, drawn Size x Size layout units centred on the plate
	 * and tinted as a label is (color.text at rest, the role's disabled colour while disabled), and in
	 * color.accent while toggled, on the role's toggled plate. It never scales with Text Scale. Null
	 * returns the button to its text label. For a glyph role (Icon, Compact), so it needs its accessible
	 * label. C++ only.
	 */
	void SetImageLabel(UTexture2D* Image, float Size);

	/** The image glyph (SetImageLabel), while the button shows one. */
	UImage* GetLabelImage() const { return LabelImage; }

	/** The button is shown as on (SetToggled), whatever its role paints. */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Button")
	bool IsToggled() const { return bToggled; }

	/** The button was clicked, with the payload it carries (OnClicked fires too). */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Kit|Button")
	FAcUiOnButtonClickedPayload OnClickedPayload;

	/** OnClickedPayload for C++ windows, whose handlers need not be UFUNCTIONs. */
	FAcUiButtonPayloadEvent& OnPayloadClicked() { return PayloadClicked; }

	/**
	 * Build the button for a shell surface (the pre-world screens, the System Menu and Settings; ADR 0046
	 * section 6): it takes keyboard focus (Enter and Space press it), draws the shell focus edge (2 px
	 * color.text) while it holds it, and sets its label at the Shell surface's text size (the two-argument form
	 * picks another surface). Build time only: once the button is built
	 * the call is refused with a warning. A window never sets it (Kit.Conformance flags it there). A
	 * shell-focusable button owns UButton's OnReceivedFocus and OnLostFocus delegates.
	 */
	void SetShellFocusable(bool bInShellFocusable);

	/**
	 * As SetShellFocusable, at a shell surface's density (#2397): Surface sets the label's text size (the System
	 * Menu and Settings keep their 13 pt Settings surface; the pre-world is Shell) and its glyph size. A word
	 * button keeps the shell's roomier plate on either. Build time only, as SetShellFocusable. C++ only.
	 */
	void SetShellFocusable(bool bInShellFocusable, AcTextStyle::EAcTextSurface Surface);

	bool IsShellFocusable() const { return bShellFocusable; }

	/** The text surface a shell-focusable button's label is set on (Shell unless SetShellFocusable chose one). */
	AcTextStyle::EAcTextSurface GetShellSurface() const { return ShellSurface; }

	/** A shell-focusable button that holds the keyboard now, so it draws the focus edge. */
	bool IsShowingShellFocus() const { return bShowsShellFocus; }

	/**
	 * #7687: the button is a window's title-bar control (the frame's close, a header action), which Classic draws, in
	 * a glyph role, as a square bar button of AcUiKitMetrics::TitleBarControlSize; a word button and the other styles
	 * keep its role's look. The window
	 * frame sets it; set it before the button is built for the size to hold. C++ only.
	 */
	void SetTitleBarControl(bool bInTitleBarControl);

	bool IsTitleBarControl() const { return bTitleBarControl; }

	/** Classic lights this button's middle under the pointer (#7687: it is drawn on bar art). */
	bool HasHoverGlow() const { return bHoverGlow; }

	/** The built Slate button, which takes the press (a title-bar control's cached widget is the box around it). */
	TSharedPtr<SWidget> GetSlateButton() const { return MyButton; }

	/** The label's text block, once the button has a label. */
	UTextBlock* GetLabelText() const { return LabelText; }

	//~ UWidget
	virtual void SynchronizeProperties() override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Create the label on first use and make it the button's content (unless an image labels it). */
	void EnsureLabel();
	/** Make Content the button's transient content, aligned in its slot as given. */
	void AttachLabelContent(UWidget& Content, EHorizontalAlignment HorizontalAlignment,
		EVerticalAlignment VerticalAlignment);
	/** Paint the plates and the label from the current theme and contrast setting. */
	void ApplyTheme();
	/** The light Classic adds over the button's middle under the pointer, while it has one (bHoverGlow). */
	TOptional<FLinearColor> HoverGlowLight() const;
	/** Give the built Slate button the accessible label (or its default, the label). */
	void ApplyAccessibleLabel();

	UFUNCTION()
	void HandleClicked();

	/** A shell-focusable button took or lost the keyboard: draw or clear the focus edge. */
	void HandleShellFocusChanged(bool bFocused);

	UPROPERTY(EditAnywhere, Category = "Button", meta = (AllowPrivateAccess = "true"))
	EAcUiButtonRole Role = EAcUiButtonRole::Secondary;

	UPROPERTY(EditAnywhere, Category = "Button", meta = (AllowPrivateAccess = "true"))
	FText Label;

	UPROPERTY(EditAnywhere, Category = "Button", meta = (AllowPrivateAccess = "true"))
	FText AccessibleLabel;

	UPROPERTY(EditAnywhere, Category = "Button", meta = (AllowPrivateAccess = "true"))
	FAcUiPayload Payload;

	/** Shown as on (SetToggled). Set by the window from its state, not in the designer. */
	UPROPERTY()
	bool bToggled = false;

	/**
	 * Sits on a shell surface: takes keyboard focus and draws the shell focus edge (SetShellFocusable).
	 * Not designer-editable: only the shells set it, in code; a window never does (ADR 0046 Kit exit).
	 */
	UPROPERTY()
	bool bShellFocusable = false;

	UPROPERTY(Transient)
	TObjectPtr<UTextBlock> LabelText = nullptr;

	/** The button's content: scales the label down to fit (the kit's label-fit rule). */
	UPROPERTY(Transient)
	TObjectPtr<UContentWidget> LabelFit = nullptr;

	/** The button's content while it is labelled with an image (SetImageLabel), in place of LabelFit. */
	UPROPERTY(Transient)
	TObjectPtr<UImage> LabelImage = nullptr;

	FAcUiButtonPayloadEvent PayloadClicked;
	FDelegateHandle PresentationRefreshHandle;
	/** An Icon-role button shown with no accessible label is reported once. */
	bool bReportedMissingAccessibleLabel = false;
	/** A shell-focusable button holds the keyboard now. */
	bool bShowsShellFocus = false;
	/** A window's title-bar control (SetTitleBarControl). */
	bool bTitleBarControl = false;
	/** Classic draws this title-bar control on its bar art now (ApplyTheme), so the button keeps its square. */
	bool bClassicTitleBarArt = false;
	/** Classic's rollover light over the middle of a button on bar art (ApplyTheme; SAcUiPlateButton draws it). */
	bool bHoverGlow = false;
	/** The tooltip's own words (SetTooltip); empty, the accessible label. */
	FText TooltipText;
	/** The tooltip fits its words (SetTooltip). */
	bool bTooltipFitsText = false;
	/** The accessible label is the tooltip too (false after SetAccessibleLabelWithoutTooltip). */
	bool bAccessibleLabelIsTooltip = true;
	/** A shell-focusable button's text surface (SetShellFocusable). */
	AcTextStyle::EAcTextSurface ShellSurface = AcTextStyle::EAcTextSurface::Shell;
	/** Register GetTooltipText as the shared tooltip, fitted to its words or not (an empty one clears it). */
	void ApplyTooltip();
};
