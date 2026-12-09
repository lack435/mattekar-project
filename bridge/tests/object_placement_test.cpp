#include "object_placement.h"

#include <cassert>

int main()
{
    constexpr uint32_t HoltburgCell = 0xA9B4001Au;
    constexpr uintptr_t CellLink = 0x12340000u;
    constexpr uintptr_t Unlinked = 0;

    // A placed item or a weapon linked to its wielder's cell has a world pose.
    assert(AcPlacedObjectCell(HoltburgCell, CellLink) == HoltburgCell);

    // GDLE can keep the stowed object in the object table and leave a retained pose.
    assert(AcPlacedObjectCell(HoltburgCell, Unlinked) == 0);
    assert(AcPlacedObjectCell(0, Unlinked) == 0);

    // A link alone is insufficient before the client has a position cell.
    assert(AcPlacedObjectCell(0, CellLink) == 0);
}
