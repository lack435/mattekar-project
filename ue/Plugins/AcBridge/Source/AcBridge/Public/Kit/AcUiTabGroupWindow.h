#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Vector2D.h"
#include "UObject/Interface.h"

#include "AcUiTabGroupWindow.generated.h"

UINTERFACE(MinimalAPI, meta = (CannotImplementInterfaceInBlueprint))
class UAcUiTabGroupWindow : public UInterface
{
	GENERATED_BODY()
};

/**
 * ADR 0046 P3-27c kit (#2590): a window that is a group of tabs (Chat's windows; the split spell bar's),
 * as the tab drag (FAcUiTabGroupDrag) sees it. Implemented by a UAcHudPanel, whose window follow
 * (BeginDragPreview ... CancelWindowDrag) moves it with the drag. Its strip is a kit tab strip (UAcUiTabStrip)
 * whose drag events the window hands to its owner, which runs the drag. C++ only.
 */
class ACBRIDGE_API IAcUiTabGroupWindow
{
	GENERATED_BODY()

public:
	/** The owner's primary window: it only moves, never merges into another (Chat's Chat window). */
	virtual bool IsPrimaryWindow() const = 0;
	/**
	 * A drag of this window's main tab moves the whole window (Chat's windows). False: its main tab drags alone, as
	 * any other tab does (the split spell bar's own bar, a HUD element placed in Edit HUD).
	 */
	virtual bool IsMovedByMainTab() const { return true; }
	/** The owner's key for this window: empty for the primary window, else its main tab's id. */
	virtual FString GetWindowKey() const = 0;
	/** The tabs on this window's strip, in strip order (the first is its main tab). */
	virtual const TArray<FString>& GetStripTabIds() const = 0;
	/** TabId's tab's top-left on this window's strip (absolute); false before its first layout. */
	virtual bool GetTabScreenOrigin(const FString& TabId, FVector2D& OutOrigin) const = 0;
	/** The gap on this window's strip a tab dropped at ScreenPosition lands in, or INDEX_NONE off it. */
	virtual int32 FindTabInsertIndex(const FVector2D& ScreenPosition) const = 0;
	/** Show the strip's insert bar at ScreenPosition's gap and return it (INDEX_NONE off the strip: no bar). */
	virtual int32 UpdateTabInsertMarker(const FVector2D& ScreenPosition) = 0;
	virtual void ClearTabInsertMarker() = 0;
	/** Dim TabId's tab on this window's strip while it is dragged. */
	virtual void BeginTabDragFeedback(const FString& TabId) = 0;
	/** Drop the strip's dragged-tab dim and insert bar. */
	virtual void EndTabDragFeedback() = 0;
};
