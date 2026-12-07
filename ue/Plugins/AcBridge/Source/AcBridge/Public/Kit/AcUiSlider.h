#pragma once

#include "Components/Slider.h"

#include "AcUiSlider.generated.h"

/**
 * ADR 0046 kit: the slider. A USlider that paints itself from the theme: a dark control.trackFill
 * track in a horn edge (control.trackDisabledFill when off), and a horn thumb (color.accent) in a
 * control.markEdge rim, both lifted under the pointer. Everything else is USlider's: SetMinValue,
 * SetMaxValue, SetStepSize, SetValue, OnValueChanged, OnMouseCaptureBegin and OnMouseCaptureEnd
 * (a drag's start and end) and the controller capture events.
 *
 * It never takes keyboard focus, so no key reaches it in-world: only the pointer moves it. A
 * shell (the System Menu and Settings) builds it SetShellFocusable: then it takes the keyboard
 * (Left and Right step it while it holds it, as USlider's) and, while it holds it, draws the shell
 * focus edge (2 px color.text) just outside its bounds. A window never sets it.
 *
 * Repaints itself on a High Contrast, Text Scale or theme change. Name it `<Window><Control>`
 * (UiScaleSlider): tooling finds it by that name. Experimental until its own PR lifts it (ADR 0046
 * Kit exit); its first consumer is Settings (#2397).
 */
UCLASS(Experimental, meta = (DisplayName = "Slider (Mattekar)"))
class ACBRIDGE_API UAcUiSlider : public USlider
{
	GENERATED_BODY()

public:
	UAcUiSlider(const FObjectInitializer& ObjectInitializer);

	/**
	 * Build the slider for a shell surface (the System Menu and Settings): it takes keyboard focus and
	 * draws the shell focus edge while it holds it. Build time only: once the slider is built the call
	 * is refused with a warning. A window never sets it. C++ only.
	 */
	void SetShellFocusable(bool bInShellFocusable);

	bool IsShellFocusable() const { return bShellFocusable; }

	/** A shell-focusable slider that holds the keyboard now, so it draws the focus edge. */
	bool IsShowingShellFocus() const;

	//~ UWidget
	virtual void SynchronizeProperties() override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	/** Paint the track and thumb from the current theme and contrast setting. */
	void ApplyTheme();

	/**
	 * Sits on a shell surface: takes keyboard focus and draws the shell focus edge (SetShellFocusable).
	 * Not designer-editable: only the shells set it, in code; a window never does (ADR 0046 Kit exit).
	 */
	UPROPERTY()
	bool bShellFocusable = false;

	FDelegateHandle PresentationRefreshHandle;
};
