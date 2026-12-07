#pragma once

#include "CoreMinimal.h"
#include "AcCursorLeasedDragOperation.h"
#include "AcItemShortcutDragOperation.generated.h"

/** One item shortcut dragged within, or away from, the dedicated item bar. */
UCLASS()
class ACBRIDGE_API UAcItemShortcutDragOperation : public UAcCursorLeasedDragOperation
{
	GENERATED_BODY()

public:
	int32 SourceSlotIndex = INDEX_NONE;
	uint32 ObjectIid = 0u;
	bool bDropHandled = false;
};
