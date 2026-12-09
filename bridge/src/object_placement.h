#pragma once

#include <stdint.h>

// The position's cell ID can survive after a physics object leaves its live cell.
// Wielded children are linked to their parent's cell by CPhysicsObj::set_parent.
inline uint32_t AcPlacedObjectCell(uint32_t PositionCell, uintptr_t CellLink)
{
    return CellLink ? PositionCell : 0u;
}
