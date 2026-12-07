#pragma once

#include "CoreMinimal.h"

class UUserWidget;
class UWidgetTree;

/**
 * ADR 0046 P3 kit conformance: what a window still builds outside the kit. A window test walks
 * the real panel and reports (and, once the window's own P3 pass is done, asserts) the findings.
 *
 * Rules, each reported once per widget:
 * - engine_class: an exact engine control (UButton, UCheckBox, UEditableTextBox,
 *   UMultiLineEditableTextBox, UComboBoxString, USlider). A subclass is not flagged by this rule;
 *   default_style catches one left unstyled.
 * - auto_name: an actionable control (a button, check box, text box, multi-line text box or combo
 *   box, subclasses included) under a generated name (Button_12, AcSettingsChoiceButton_3).
 *   Actionables are named <Window><Control>, and pooled rows by slot, so tooling and tests can
 *   find them; a non-interactive layout widget may keep a generated name.
 * - icon_without_accessible_text: a UAcUiButton in the Icon role with no accessible label.
 * - default_style: a button, check box or text box (single or multi-line, subclasses included)
 *   whose rest and hovered brushes are still a freshly constructed engine control's: engine grey
 *   in a Mattekar window.
 * - shell_focusable_in_window: a UAcUiButton or UAcUiStepper built shell-focusable (it takes the
 *   keyboard) inside a HUD panel (Check only). Only the pre-world shell opts in (ADR 0046 section 6).
 */
namespace AcUiKitConformance
{
	struct FFinding
	{
		FName Rule;
		/** The widget's tooling name: MagicNext, WindowClose, or MagicEffectFilter/Tab0 in a composite. */
		FString Widget;
	};

	/**
	 * The panel's widget tree plus every kit composite's own controls (IAcUiKitChrome: a window
	 * frame's title, close control, status line and tabs, a tab strip's tabs), which the tree
	 * does not hold.
	 */
	void Check(const UUserWidget& Panel, TArray<FFinding>& Out);
	/** As Check, over one widget tree. */
	void CheckTree(const UWidgetTree& Tree, TArray<FFinding>& Out);
}
