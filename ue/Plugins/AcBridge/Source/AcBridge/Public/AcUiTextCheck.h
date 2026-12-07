#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/IntRect.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

class FJsonObject;
class SWidget;
class UUserWidget;
struct FAcUiPanelState;

/**
 * ADR 0046 P1 tooling: the rendered-text leak check. It reads the text a panel's live Slate
 * tree shows and flags developer text a player should never see (hex ids, unfilled
 * placeholders, internal keys and counters, phase notes, painted panel-id labels).
 */

struct FAcUiTextFinding
{
	/** The rule id from the rule table (hex_id, printf_placeholder, ...). */
	FName Rule = NAME_None;
	/** The matched substring. */
	FString Match;
	/**
	 * A style finding (developer jargon, all-caps text) that is reported but not yet a leak:
	 * each window's P3 UX pass asserts its own text clean of these (ADR 0046 section 9).
	 */
	bool bAdvisory = false;
};

struct FAcUiTextRun
{
	/** The run's text, clipped to the per-run cap (findings are taken from the full text). */
	FString Text;
	/** The Slate widget type that shows it, or NativePaint.IdLabel for the painted id label. */
	FName WidgetType = NAME_None;
	/** Viewport pixels (the registry's rect_px convention). */
	FIntRect RectPx = FIntRect();
	/** The text was longer than the per-run cap. */
	bool bTruncated = false;
	/**
	 * Viewport pixels of a text block's text that its box cuts off: its desired width beyond the
	 * width Slate arranged it at. Zero when it fits, for text that wraps to its box, and for text
	 * that ends in an ellipsis by design (bElided).
	 */
	int32 OverflowPx = 0;
	/**
	 * The text is wider than its box and ends in an ellipsis there, as it was built to (a kit list
	 * cell, tagged AcUiTextCheck::ElidingTextTag): shortened on purpose, not cut off. The full text
	 * is in Text; the player reads it in the row's tooltip or the window's detail.
	 */
	bool bElided = false;
	TArray<FAcUiTextFinding> Findings;
};

namespace AcUiTextCheck
{
	/** Runs collected per panel; a panel with more reports truncated. */
	constexpr int32 MaxRunsPerPanel = 500;
	/** Characters kept per run in the report. */
	constexpr int32 MaxRunChars = 512;
	/**
	 * The Slate tag (FTagMetaData) of a text block that ends in an ellipsis by design (a kit list
	 * cell): the walk reports it elided rather than overflowing when its box is too narrow.
	 */
	inline constexpr const TCHAR* ElidingTextTag = TEXT("AcUi.ElidingText");

	/** Every rule that matches the run, one finding per match. Fills OutFindings. Pure. */
	ACBRIDGE_API void FindLeaks(const FString& Run, TArray<FAcUiTextFinding>& OutFindings);

	/**
	 * The text runs the surface's Slate tree shows now: STextBlock text and the hint text
	 * of editable text (typed content is not read), skipping hidden subtrees, zero-size
	 * widgets, and runs clipped away by a clipping parent. Children are arranged from the
	 * root's current geometry, so a scrolled-out row's old cached rect is never used.
	 * Also includes the panel id label that
	 * layout mode paints over fallback chrome. Other text drawn in NativePaint (radar
	 * letters and coordinates, map labels) is not seen. Each run carries its findings.
	 * Collects at most MaxRunsPerPanel runs; bOutTruncated reports a hit cap or a
	 * clipped run.
	 */
	ACBRIDGE_API void CollectVisibleRuns(const UUserWidget& Surface, const FAcUiPanelState& State,
		TArray<FAcUiTextRun>& OutRuns, bool& bOutTruncated);
	/**
	 * The same walk over any painted Slate tree, appending to OutRuns; rects are relative to
	 * ViewportOrigin (absolute). CollectVisibleRuns walks a panel's tree with it.
	 */
	ACBRIDGE_API void CollectSlateRuns(SWidget& Root, const FVector2D& ViewportOrigin,
		TArray<FAcUiTextRun>& OutRuns, bool& bOutTruncated);

	/**
	 * {text, widget, rect_px, findings:[{rule, match, advisory}]}, plus truncated when clipped,
	 * overflow_px when the text's box cuts it off, and elided when it ends in its ellipsis.
	 */
	ACBRIDGE_API TSharedRef<FJsonObject> RunToJson(const FAcUiTextRun& Run);
}
