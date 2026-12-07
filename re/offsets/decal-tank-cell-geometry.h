#pragma once

#include <cstdint>

// Fixed entries requested by the observed x86 VTank geometry delegates.
// See re/wire/decal-vtank-cell-geometry.md for the independently implemented boundary.
static constexpr uintptr_t DecalTankLandCellGet = 0x400000 + 0x133AF0;
static constexpr uintptr_t DecalTankLandCellContains = 0x400000 + 0x133A80;
static constexpr uintptr_t DecalTankLandCellFindTerrain = 0x400000 + 0x133A30;
static constexpr uintptr_t DecalTankCellWaterDepth = 0x400000 + 0x12C4B0;
static constexpr uintptr_t DecalTankAdjustOutside = 0x400000 + 0x1AAC70;
static constexpr uintptr_t DecalTankPolygonRay = 0x400000 + 0x13A320;
static constexpr uintptr_t DecalTankPolygonSphere = 0x400000 + 0x139750;
static constexpr uintptr_t DecalTankEnvCellVisible = 0x400000 + 0x12E870;
static constexpr uintptr_t DecalTankEnvCellContains = 0x400000 + 0x12CF10;
static constexpr uintptr_t DecalTankCellStructureSphere = 0x400000 + 0x134640;

// The resident environment-cell table that visible-cell lookup searches and VTank walks directly
// (re/offsets/particles.md): bucket array pointer, bucket count, element count. Each bucket heads a
// chain of nodes holding the cell id at +0, the next node at +4 and the cell at +8.
static constexpr uintptr_t DecalTankResidentCellBuckets = 0x400000 + 0x41ED9C;
static constexpr uintptr_t DecalTankResidentCellBucketCount = 0x400000 + 0x41EDA4;
static constexpr uintptr_t DecalTankResidentCellCount = 0x400000 + 0x41EDA8;
