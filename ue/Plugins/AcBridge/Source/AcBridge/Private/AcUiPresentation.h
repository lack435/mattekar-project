#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

enum class EAcUiStyle : uint8;

/**
 * The presentation settings every painter reads (ADR 0046 P3): High Contrast, Text Scale and (#7636) the theme.
 * Each read takes the session override first, then the player's saved setting.
 *
 * The session override exists for the UI tooling (`ac_ui theme op=contrast|text_scale|ui_scale`), so a
 * capture can show both variants without touching the player's settings. It is never saved: the
 * Settings model keeps reading UMattekarPlayerSettings, a Settings apply clears the override, and
 * so does the window manager's shutdown at the end of a play session.
 */
namespace AcUiPresentation
{
	/** The effective values at one moment: what the painted widgets were painted from. */
	struct FSnapshot
	{
		float TextScale = 1.0f;
		bool bHighContrast = false;
		/** EAcUiStyle's value. */
		uint8 Style = 0;
		/** #8689: EAcUiGround's value (the ACUI theme's Background Color). */
		uint8 Ground = 0;
	};

	bool IsHighContrast();
	float GetTextScale();
	/**
	 * #7636: the interface theme in effect: the session override (the theme picker's preview), else the player's
	 * saved setting. The ac.Ui.Style console variable, when set, wins over both (a developer's capture switch).
	 */
	EAcUiStyle GetUiStyle();
	FSnapshot Capture();

	/** Repaint every registered widget if the effective values now differ from Previous. */
	void RefreshIfChanged(const FSnapshot& Previous);

	/** Set (or with no value, stop) one part of the override, then repaint if that changed anything. */
	void SetHighContrastOverride(TOptional<bool> Value);
	void SetTextScaleOverride(TOptional<float> Value);
	TOptional<bool> GetHighContrastOverride();
	TOptional<float> GetTextScaleOverride();
	/** #7636: the theme picker previews a theme here (never saved); no value ends the preview. Reloads the theme. */
	void SetUiStyleOverride(TOptional<EAcUiStyle> Value);
	TOptional<EAcUiStyle> GetUiStyleOverride();

	/**
	 * ADR 0046 P3 tooling (`ac_ui theme op=ui_scale`): the UI Scale in effect (the game layer's
	 * ApplicationScale), and a session override of it for captures, set in memory only and never
	 * saved. Its end (no value, a Settings apply, ClearSessionOverride) puts back the scale that was
	 * in effect before it.
	 */
	float GetUiScale();
	void SetUiScaleOverride(TOptional<float> Value);
	TOptional<float> GetUiScaleOverride();

	/** Drop every part (the UI Scale too) and repaint from the values in effect before. */
	void ClearSessionOverride();

	/**
	 * A Settings apply or preview: the session override ends, Apply writes the player's values,
	 * and every registered widget repaints from what was on screen (the effective values, which
	 * the override may have set) to the player's new values.
	 */
	void ApplyPlayerSettings(TFunctionRef<void()> Apply);

	/**
	 * #7636: every automation test starts on the default (Mattekar) theme, whatever theme the developer saved: the
	 * player's setting reads Mattekar in memory from the first test of a run until shortly after the last one, then the
	 * developer's theme is back. A save outside a test puts it back first (ReleaseTestThemeHold), so the hold never
	 * reaches the file. A test's end also puts back the UI Scale in effect when it started (#9577). Installed with the
	 * module; does nothing without dev automation tests.
	 */
	void InstallTestThemeHold();
	void UninstallTestThemeHold();
	/** A test starts: the default theme, also after a test that left another; repaints only when that is a change. */
	void HoldThemeForTest();
	/** The developer's theme is back, repainted. Does nothing while no hold is on. */
	void ReleaseTestThemeHold();
}
