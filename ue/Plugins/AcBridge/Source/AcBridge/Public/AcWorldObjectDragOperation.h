#pragma once

#include "AcCursorLeasedDragOperation.h"
#include "AcUiInventoryModel.h"
#include "AcWorldObjectDragOperation.generated.h"

class UAcInventoryDomain;
class UAcUiItemSlot;

/**
 * #3491: an object lying in the world, dragged to be picked up: a pack on the ground by its icon in the loot window
 * (retail's drag of the container's icon onto a pack slot). The Inventory takes it into a pack slot (a pack) or a
 * pack (anything else); nothing else takes it.
 */
UCLASS()
class ACBRIDGE_API UAcWorldObjectDragOperation final : public UAcCursorLeasedDragOperation
{
	GENERATED_BODY()
public:
	/**
	 * #3504: paint Front (the drag picture's front art) with Object's art, and again whenever item art lands while
	 * the drag runs: nothing may have asked for a ground object's icon before the press, so it can arrive mid-drag.
	 */
	void ShowArt(UAcInventoryDomain& Domain, const FAcUiInventoryItem& Object, UAcUiItemSlot& Front);

	int64 SourceIid = 0;
	/** It is a pack: it goes in one of the player's pack slots, never among the items. */
	bool bPack = false;

protected:
	void BeginDestroy() override;

private:
	void ApplyArt();
	void StopArtUpdates();

	FAcUiInventoryItem ArtObject;
	FString SourceName;
	int64 SourceWcid = 0;
	int32 SourceStackSize = 0;
	TWeakObjectPtr<UAcInventoryDomain> ArtDomain;
	/** Owned by the drag visual (DefaultDragVisual). */
	TWeakObjectPtr<UAcUiItemSlot> ArtFront;

	friend struct FAcInventoryWidgetTestAccess;
	friend class UAcInventoryWidget;
};
