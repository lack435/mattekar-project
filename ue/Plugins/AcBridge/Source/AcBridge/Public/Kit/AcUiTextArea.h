#pragma once

#include "Components/MultiLineEditableTextBox.h"
#include "Kit/AcUiKitTypes.h"

#include "AcUiTextArea.generated.h"

/**
 * ADR 0046 P3 kit: the multi-line text area (notes, a letter). It paints itself from the theme as
 * the text field does (the well control.fieldFill with a control.fieldEdge hairline, a 2 px
 * color.accent edge while it holds the keyboard, body text in color.text, the kit's list scroll
 * bar), and wraps its text by default. On a vellum page (SetSurface(Vellum)) it paints from the
 * document group, as the field does.
 *
 * It takes keyboard focus: typing into it is text entry, and Escape hands the keyboard back to the
 * game with the text kept. Enter inserts a new line (it does not hand the keyboard back, unlike a
 * single-line field).
 *
 * Repaints itself on a High Contrast, Text Scale or theme change. Name it `<Window><Control>`
 * (JournalNotes). Stable (ADR 0046 Contracts: its reflected surface changes only additively).
 */
UCLASS(meta = (DisplayName = "Text Area (Mattekar)"))
class ACBRIDGE_API UAcUiTextArea : public UMultiLineEditableTextBox
{
	GENERATED_BODY()

public:
	UAcUiTextArea(const FObjectInitializer& ObjectInitializer);

	/** What the area is drawn on: a panel (the default) or a vellum page. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Kit|Text Area")
	void SetSurface(EAcUiSurface InSurface);

	UFUNCTION(BlueprintPure, Category = "Mattekar|Kit|Text Area")
	EAcUiSurface GetSurface() const { return Surface; }

	//~ UWidget
	virtual void SynchronizeProperties() override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Paint the well, its edges, the text and the scroll bar from the current theme and contrast. */
	void ApplyTheme();

	UPROPERTY(EditAnywhere, Category = "Text Area", meta = (AllowPrivateAccess = "true"))
	EAcUiSurface Surface = EAcUiSurface::Panel;

	FDelegateHandle PresentationRefreshHandle;
};
