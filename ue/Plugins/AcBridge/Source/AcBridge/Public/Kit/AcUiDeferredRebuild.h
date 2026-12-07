#pragma once

#include "Containers/Ticker.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/Function.h"

class UObject;

/**
 * A window's content rebuild that never runs while Slate routes input (#1928).
 *
 * Taking a pooled widget out of its panel releases its Slate handles (UButton::MyButton,
 * UTextBlock::MyTextBlock, a kit widget's own). While Slate routes a click, drop or key, the event's
 * widget path still holds that widget's Slate tree, so adding the same widget back reuses the tree
 * without RebuildWidget and the released handles stay gone: later text and style changes never reach
 * the screen. A window whose rebuild takes pooled widgets out and adds them back asks here first:
 *
 *     if (ContentRebuild.DeferWhileRoutingInput(*this, [this]() { RebuildContent(); }))
 *     {
 *         return;
 *     }
 *
 * Outside input the rebuild runs at once, so model updates and tests stay synchronous. Inside it,
 * the request is kept and runs once on the next core tick, after the path has let the tree go.
 * Asking again replaces the kept request; a rebuild that runs at once drops it. Keep the helper a
 * member of Owner: a kept request runs only while Owner lives.
 */
class ACBRIDGE_API FAcUiDeferredRebuild
{
public:
	FAcUiDeferredRebuild() = default;
	~FAcUiDeferredRebuild();
	UE_NONCOPYABLE(FAcUiDeferredRebuild);

	/** True when Slate is routing input and Rebuild was kept for the next tick; false to rebuild now. */
	bool DeferWhileRoutingInput(UObject& Owner, TFunction<void()> Rebuild);

private:
	void Cancel();

	FTSTicker::FDelegateHandle TickerHandle;
	TFunction<void()> PendingRebuild;
};
