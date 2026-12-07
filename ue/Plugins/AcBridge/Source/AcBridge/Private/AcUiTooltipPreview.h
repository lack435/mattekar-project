#pragma once

#include "AcUiCommand.h"
#include "AcUiTextCheck.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"

class FJsonObject;
class UWidget;
class UWorld;

/**
 * ADR 0046 P3 tooling: ac_ui tooltip. A widget's tooltip, built and rendered offscreen
 * (FWidgetRenderer) as the player sees it, and the text it shows. It proves content, not placement:
 * Slate spawns its tooltips for the widget under the OS cursor (FSlateUser's cursor position), and
 * the shared Mattekar tooltip hit-tests and follows that cursor too, which ac_ui never moves. Hover
 * timing and placement are judged by eye. Read-only; not in Shipping builds.
 */
namespace AcUiTooltipPreview
{
#if !UE_BUILD_SHIPPING
	struct FPreview
	{
		/**
		 * shared: the Mattekar tooltip surface the widget registered with (UAcTooltipWidget::Apply);
		 * slate: the widget's own Slate tooltip (SWidget::GetToolTip, which a UMG tooltip sets).
		 */
		const TCHAR* Source = TEXT("");
		/** The words the tooltip carries (a Slate tooltip's: its runs, one per line). */
		FString Text;
		FIntPoint SizePx = FIntPoint::ZeroValue;
		/** The visible text of the rendered tooltip, rects relative to its top-left (AcUiTextCheck). */
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		/** The render, one colour per pixel, row major (SizePx). */
		TArray<FColor> Pixels;
	};

	/**
	 * Build Widget's tooltip, render it offscreen at its desired size (layout units as pixels) and
	 * read its text, or the JSON reason it cannot: no_tooltip, or no_renderer (no RHI). bFullDetail
	 * builds a rich tooltip as it shows while Ctrl is held (UAcTooltipWidget::IsFullDetailHeld).
	 */
	const TCHAR* Render(const UWidget& Widget, FPreview& OutPreview, bool bFullDetail = false);

	/**
	 * `tooltip` for PanelId (a known id, a panel or a shell) from validated params (widget, and the
	 * optional bool full_detail): the preview as {id, op, widget, full_detail, result:
	 * rendered|refused, reason?, source, text, size_px, runs, truncated, file}, file being a PNG under
	 * Saved/Screenshots/<platform>/panels/tooltip/. False with OutError only for malformed params.
	 */
	bool Execute(UWorld& World, FName PanelId, const FJsonObject& Params, AcUiCommand::FUiActionResult& OutResult,
		FString& OutError);
#endif
}
