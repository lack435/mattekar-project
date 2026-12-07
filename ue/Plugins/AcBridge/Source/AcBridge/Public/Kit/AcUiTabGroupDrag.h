#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Vector2D.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "AcUiTabGroupDrag.generated.h"

class UAcHudPanel;

/**
 * ADR 0046 P3-27c kit (#2590): the owner of a set of tab group windows (IAcUiTabGroupWindow), as the tab drag
 * (FAcUiTabGroupDrag) asks it. It owns the tab list and every edit; the drag only decides which edit a release
 * makes. C++ only.
 */
class ACBRIDGE_API IAcUiTabGroupOwner
{
public:
	virtual ~IAcUiTabGroupOwner() = default;
	/** Every window whose strip a drop may land on, in the order they are tried: the others, then the primary. */
	virtual void GetTabGroupWindows(TArray<UAcHudPanel*>& OutWindows) const = 0;
	/** The tab's id as the owner stores it, or empty for no such tab. */
	virtual FString FindTabGroupTab(const FString& TabId) const = 0;
	/** The tab may become a window of its own. */
	virtual bool CanDetachTabGroupTab(const FString& TabId) const = 0;
	/** A new window showing TabId alone, presented but not yet one of the owner's (a drag's window), or null. */
	virtual UAcHudPanel* CreateTabGroupDragWindow(const FString& TabId) = 0;
	/** The tab goes to the window WindowKey's strip gap StripGap; false if nothing changes. */
	virtual bool MoveTabGroupTab(const FString& TabId, const FString& WindowKey, int32 StripGap) = 0;
	/** Every tab of the window MainTabId goes, in its order, into the window WindowKey's strip gap StripGap. */
	virtual bool MergeTabGroupWindow(const FString& MainTabId, const FString& WindowKey, int32 StripGap) = 0;
	/**
	 * The tab becomes a window of its own, Adopt (the drag's window, null for none) becoming it, placed from the
	 * release ScreenPosition. False, changing nothing, when refused.
	 */
	virtual bool DetachTabGroupTab(const FString& TabId, const FVector2D& ScreenPosition, UAcHudPanel* Adopt) = 0;
};

/**
 * ADR 0046 P3-27c kit (#2590): a tab's drag between tab group windows, driven by the kit tab strip's drag events
 * (UAcUiTabStrip OnTabDragStarted / Moved / Released / Cancelled, which the window hands to its owner). A tab
 * dragged alone: over any window's strip the insert bar shows its gap (none at the tab's own two gaps) and its
 * window hides; off every strip its window follows the pointer (a new window, placed but recorded nowhere) and a
 * release leaves it there. A main tab (its window's first) moves its whole window, which merges into another
 * window's strip when released over it (never the primary window, which only moves). Hold it as a UPROPERTY of
 * the owner (the following window is kept alive through it).
 */
USTRUCT()
struct ACBRIDGE_API FAcUiTabGroupDrag
{
	GENERATED_BODY()

public:
	/** Source's tab TabId was grabbed at PressPosition (absolute) and moved the drag distance. */
	void Begin(IAcUiTabGroupOwner& Owner, UAcHudPanel& Source, const FString& TabId, const FVector2D& PressPosition);
	/** The pointer moved to ScreenPosition. */
	void Update(IAcUiTabGroupOwner& Owner, const FVector2D& ScreenPosition);
	/** Released at ScreenPosition: the edit it makes (the owner records it). True if anything changed. */
	bool End(IAcUiTabGroupOwner& Owner, const FVector2D& ScreenPosition);
	/** The drag ends with nothing changed: the tab's window goes, a moved window goes back, nothing is recorded. */
	void Cancel(IAcUiTabGroupOwner& Owner);
	bool IsActive() const { return bActive; }
	/** The window the drag started from is gone (its tab can no longer end the drag). */
	bool IsSourceLost() const { return bActive && !Source.IsValid(); }
	/** The window following the drag, or null. */
	UAcHudPanel* GetPreview() const { return Preview; }

private:
	/**
	 * The window whose strip a drop at ScreenPosition lands on, and the gap there, or null. Every window's strip is
	 * one, but Skip's (a window being moved) and the drag's own window's.
	 */
	UAcHudPanel* ResolveDropTarget(const IAcUiTabGroupOwner& Owner, const FVector2D& ScreenPosition, int32& OutGap,
		const UAcHudPanel* Skip) const;
	/** The gap is one of the dragged tab's own two on its own strip: a drop there changes nothing. */
	bool IsOwnGap(const UAcHudPanel& Window, int32 Gap) const;
	/** Every window's insert bar goes, but Except's. */
	static void ClearInsertMarkers(const IAcUiTabGroupOwner& Owner, const UAcHudPanel* Except = nullptr);
	void DestroyPreview();

	bool bActive = false;
	/** The drag is a main tab's: its window (Source) moves, and may merge. */
	bool bMovesWindow = false;
	/** The tab, the window whose strip it left, and where it was grabbed from its top-left. */
	FString TabId;
	TWeakObjectPtr<UAcHudPanel> Source;
	FVector2D GrabOffset = FVector2D::ZeroVector;
	/** The tab's window following the drag (made the first time it leaves every strip), not yet detached. */
	UPROPERTY(Transient)
	TObjectPtr<UAcHudPanel> Preview = nullptr;
};
