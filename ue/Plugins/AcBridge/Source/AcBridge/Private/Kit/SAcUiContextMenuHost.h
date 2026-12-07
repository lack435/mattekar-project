#pragma once

#include "CoreMinimal.h"
#include "Layout/Children.h"
#include "Layout/SlateRect.h"
#include "Widgets/SPanel.h"

/**
 * The Slate host of an open kit context menu (UAcUiContextMenu): it fills the game viewport's overlay
 * above every window and places its one child, the menu's plate, beside an anchor rect in absolute
 * space: below it (from its left edge, or ending at its right edge), above it when there is no room
 * below, and kept inside the viewport. Only the plate takes the pointer.
 */
class SAcUiContextMenuHost final : public SPanel
{
public:
	SLATE_BEGIN_ARGS(SAcUiContextMenuHost) {}
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()

	SAcUiContextMenuHost();

	void Construct(const FArguments& InArgs);

	/** Place the menu beside Anchor (absolute; a point for the pointer), its right edge on the anchor's when bAlignRight. */
	void SetAnchor(const FSlateRect& InAbsoluteAnchor, bool bInAlignRight);

	/**
	 * Pure: the menu's top-left in a host of HostSize (layout units) for a menu of MenuSize beside Anchor (in
	 * the host's units): below it, else above it, and inside the host.
	 */
	static FVector2D PlaceMenu(const FVector2D& HostSize, const FVector2D& MenuSize, const FSlateRect& Anchor,
		bool bAlignRight);

	/** The anchor comes in the pointer's space (tick space); the host maps it to its own units as it ticks. */
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	virtual void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override;
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override;
	virtual FChildren* GetChildren() override;

	/** The menu has been arranged at the current anchor (its plate's geometry is where it shows now). */
	bool IsPlacedAtAnchor() const { return bPlacedAtAnchor; }

private:
	FSingleWidgetChildrenWithSlot Children;
	FSlateRect AbsoluteAnchor = FSlateRect(0.0f, 0.0f, 0.0f, 0.0f);
	/** The anchor in the host's local units, from its tick-space geometry (paint space may be the window's). */
	FSlateRect LocalAnchor = FSlateRect(0.0f, 0.0f, 0.0f, 0.0f);
	/** LocalAnchor is known: the host has ticked since the anchor was set (until then the menu is not placed). */
	bool bHasLocalAnchor = false;
	/** Arranged since the anchor was last set (arrangement is const; this only records that it happened). */
	mutable bool bPlacedAtAnchor = false;
	bool bAlignRight = false;
};
