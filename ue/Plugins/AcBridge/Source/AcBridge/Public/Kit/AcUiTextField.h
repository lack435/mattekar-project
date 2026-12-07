#pragma once

#include "Components/EditableTextBox.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitTypes.h"

#include "AcUiTextField.generated.h"

class STextBlock;
class UAcUiButton;
struct FAcUiPayload;

/**
 * ADR 0046 P3 kit: the single-line text field. It paints itself from the theme (the well
 * control.fieldFill with a control.fieldEdge hairline, a 2 px color.accent edge while it holds the
 * keyboard, body text in color.text), and shows its placeholder (SetPlaceholder, in
 * control.placeholder) while it is empty. The engine's hint text stays empty. On a vellum page
 * (SetSurface(Vellum)) it paints from the document group instead: a well a shade darker than the
 * page with a document.rule hairline, document.link while it holds the keyboard, ink text and a
 * muted-ink placeholder.
 *
 * Unlike the other kit controls it takes keyboard focus: typing into it is text entry, which
 * Enter and Escape hand back to the game (Escape keeps the text, except in a Search field, whose
 * first Escape empties it). Its role (EAcUiTextFieldRole) says what it is for: a Search field is
 * what the window's search key focuses, unless the window decides that itself, and shows a clear
 * control (an x, `<Field>/Clear` to tooling) at its end while it has text; a Numeric field refuses
 * anything but digits and digit grouping ("12,345").
 *
 * Repaints itself on a High Contrast, Text Scale or theme change. Name it `<Window><Control>`
 * (MagicSearch): tooling finds it by that name.
 *
 * Stable (ADR 0046 Contracts: its reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "Text Field (Mattekar)"))
class ACBRIDGE_API UAcUiTextField : public UEditableTextBox, public IAcUiKitChrome
{
	GENERATED_BODY()

public:
	UAcUiTextField(const FObjectInitializer& ObjectInitializer);

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Text Field")
	void SetRole(EAcUiTextFieldRole InRole);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Text Field")
	EAcUiTextFieldRole GetRole() const { return Role; }

	/** What the empty field shows: a short sentence-case prompt ("Search learned spells"). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Text Field")
	void SetPlaceholder(const FText& InPlaceholder);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Text Field")
	FText GetPlaceholder() const { return Placeholder; }

	/** What the field is drawn on: a panel (the default) or a vellum page. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Text Field")
	void SetSurface(EAcUiSurface InSurface);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Text Field")
	EAcUiSurface GetSurface() const { return Surface; }

	/** The placeholder is on screen: the field is built and empty. */
	bool IsPlaceholderShown() const;
	/** Put the caret after the last character, nothing selected (a recalled chat line, review C9-5). */
	void MoveCaretToEnd();
	/**
	 * A Search field with text: empty it as its clear control does, and fire OnTextChanged so the window's
	 * filter follows (setting the text alone is not typing). False, with nothing changed, for any other field.
	 */
	bool ClearSearch();
	/** The clear control is on screen: a built Search field with text. */
	bool IsClearShown() const;

	//~ IAcUiKitChrome: the Search role's clear control (Clear).
	void ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const override;

	//~ UWidget
	virtual void SynchronizeProperties() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Paint the well, its edges, the text and the placeholder from the current theme and contrast. */
	void ApplyTheme();
	/** The role's own behaviour on the built box (a Numeric field's key filter and alignment). */
	void ApplyRole();
	/** Make the Search role's clear control (once; never on a template). */
	void EnsureClearButton();
	void HandleClearClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	/**
	 * The clear control's own visibility (its bound VisibilityDelegate, so tooling's visibility checks see it):
	 * shown with text; Hidden while a Search field is empty, keeping its room so the field's width never jumps
	 * as typing starts; Collapsed in any other role.
	 */
	UFUNCTION()
	ESlateVisibility GetClearVisibility() const;

	UPROPERTY(EditAnywhere, Category = "Text Field", meta = (AllowPrivateAccess = "true"))
	EAcUiTextFieldRole Role = EAcUiTextFieldRole::Entry;

	UPROPERTY(EditAnywhere, Category = "Text Field", meta = (AllowPrivateAccess = "true"))
	FText Placeholder;

	UPROPERTY(EditAnywhere, Category = "Text Field", meta = (AllowPrivateAccess = "true"))
	EAcUiSurface Surface = EAcUiSurface::Panel;

	/** Drawn inside the Slate text box, over its text, while the text is empty. */
	TSharedPtr<STextBlock> PlaceholderBlock;
	/** The Search role's clear control at the field's end, shown while it has text (IsClearShown). */
	UPROPERTY(Transient)
	TObjectPtr<UAcUiButton> ClearButton = nullptr;
	/** ApplyRole right-aligned the field for the Numeric role (and so undoes it for another role). */
	bool bJustifiedForNumeric = false;
	FDelegateHandle PresentationRefreshHandle;
};
