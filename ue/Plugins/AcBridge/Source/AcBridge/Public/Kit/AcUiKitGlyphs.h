#pragma once

class UAcUiButton;

/**
 * ADR 0046 kit: glyph labels for a Compact- or Icon-role button beyond the stepper's own "<", ">", "-" and "+".
 * Each is drawn from the stepper's arrows, so it matches them at every Text Scale and greys out with its button
 * as any label does. The button still needs its accessible label saying what it does ("Train Axe"). C++ only;
 * glyphs are added, never changed.
 */
namespace AcUiKitGlyphs
{
	/**
	 * Label Button with a down arrow: the stepper's ">" turned a quarter clockwise, for lowering a value a step
	 * (the creator's Skills page: untrain, unspecialize).
	 */
	ACBRIDGE_API void SetStepDown(UAcUiButton& Button);

	/** Label Button with an up arrow: the stepper's "<" turned a quarter clockwise, for raising a value a step. */
	ACBRIDGE_API void SetStepUp(UAcUiButton& Button);

	/**
	 * Label Button as a disclosure arrow, a drawer pull's: down (as SetStepDown) while what it shows is folded, up (as
	 * SetStepUp) while it is open (#7751: the target frame's Details). Call it again whenever the state changes.
	 */
	ACBRIDGE_API void SetDisclosure(UAcUiButton& Button, bool bOpen);

	/** The turn the step glyphs' labels are drawn at, in degrees clockwise. */
	inline constexpr float StepTurnDegrees = 90.0f;
}
