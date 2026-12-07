#pragma once

#include "HAL/Platform.h"
#include "Math/IntRect.h"
#include "Misc/Optional.h"

// Retail window placement, apart from AcOriginalViewUiAppearance.h so a header that only keeps placements (#7172)
// does not recompile with every change to the retail window interface.

/** A retail window's size limits (its Int properties 0x3F, 0x3D, 0x3E and 0x3C), each only when it has it. */
struct FAcRetailWindowLimits
{
	TOptional<int32> MinWidth;
	TOptional<int32> MaxWidth;
	TOptional<int32> MinHeight;
	TOptional<int32> MaxHeight;
};

/**
 * One of retail's in-game windows as its gameplay layout places it for a screen (re/wire/ui-layout-state.md): the
 * gameplay layout's element id (its layout-file tag), the window id its saved options use, its box in screen pixels
 * and whether it starts shown.
 */
struct FAcOriginalViewWindowPlacement
{
	uint32 ElementId = 0;
	uint32 WindowId = 0;
	FIntRect Box;
	bool bShown = false;
	FAcRetailWindowLimits Limits{};
};
