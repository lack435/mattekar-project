#pragma once

#include "Containers/StringView.h"
#include "CoreTypes.h"

/**
 * Which of a building model's original surfaces are bare stone (#9504). Winter's snow slab holds on shingles, tiles
 * and thatch far steeper than on stone, and a leaning wall has a steep roof's pitch, so the pitch alone cannot tell
 * the two apart. The surface can: every building that uses one of these draws masonry, plaster over stone or rock
 * with it, never a roof covering. A surface that is not listed keeps the roof's snow.
 */
namespace AcWinterStone
{
	bool IsStoneSurface(uint32 SurfaceId);
	/** The same by a mesh's material slot, "surface_0x0800XXXX". An authored mesh's own slot names are not stone. */
	bool IsStoneSlot(FStringView SlotName);
}
