#pragma once

#include "Components/UniformGridPanel.h"

#include "AcInventoryItemGrid.generated.h"

/**
 * The Inventory's item grid: a uniform grid whose Slate panel paints every slot it arranges, the ones its scroll box
 * scrolls out of view included (they are clipped, so nothing more shows).
 *
 * Why (the user's report of 2026-11-16: after an icon size change the old size's tiles showed bunched at the bottom of
 * the grid, then for a frame): the Inventory body paints from Slate's cache (#2427). A panel's paint leaves out a child
 * outside its culling rect (SPanel::PaintArrangedChildren, "SlateGI - RemoveContent"), so a slot moved out of view kept
 * the place it last painted at, and the cache's repaint of that slot alone drew it there. Painted every time, a slot's
 * painted place always follows it.
 */
UCLASS(MinimalAPI)
class UAcInventoryItemGrid final : public UUniformGridPanel
{
	GENERATED_BODY()

protected:
	TSharedRef<SWidget> RebuildWidget() override;
};
