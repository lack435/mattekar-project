#pragma once

#include <stdint.h>

// Contract-table PStrings expose ordinary client bytes. They are not the
// nibble-swapped encoding used by some older table readers.
static inline uint32_t AcJournal_CopyCatalogAscii(
        const uint8_t* source, uint32_t length, char* out,
        uint32_t capacity, int* truncated) {
    if (!out || !capacity || !truncated || (length && !source)) return 0u;
    uint32_t copied = 0u;
    *truncated = 0;
    for (uint32_t index = 0u; index < length; ++index) {
        const uint8_t value = source[index];
        if (!value) break;
        if (copied + 1u < capacity) {
            char normalized = '?';
            if (value >= 0x20u && value <= 0x7Eu) normalized = (char)value;
            else if (value == 0x91u || value == 0x92u) normalized = '\'';
            else if (value == 0x93u || value == 0x94u) normalized = '"';
            else if (value == 0x96u || value == 0x97u) normalized = '-';
            out[copied++] = normalized;
        } else {
            *truncated = 1;
        }
    }
    out[copied] = 0;
    return copied;
}

// Retail gmContractsUI contact selection: active work uses the end contact;
// available/completed rows use the start contact when present, and an absent
// end contact always falls back to start.
static inline int AcJournal_UseStartContact(
        uint32_t stage, int start_has_text, int end_has_text) {
    return !end_has_text ||
        ((stage != 2u && stage < 4u) && start_has_text);
}

// Retail LandDefs::gid_to_lcoord followed by the Contracts coordinate display.
// Returns false for zero/interior/invalid cells; callers label those separately.
static inline int AcJournal_CellCoordinates(
        uint32_t cell_id, double* east_west, double* north_south) {
    if (!east_west || !north_south) return 0;
    const uint32_t local_cell = cell_id & 0xFFFFu;
    if (!cell_id || !local_cell || local_cell > 0x40u) return 0;
    const int32_t x = (int32_t)((cell_id >> 21) & 0x7F8u) +
        (int32_t)((local_cell - 1u) >> 3);
    const int32_t y = (int32_t)(((cell_id >> 16) & 0xFFu) << 3) +
        (int32_t)((cell_id - 1u) & 7u);
    *east_west = (double)(x - 0x400) * 0.1 + 0.5;
    *north_south = (double)(y - 0x400) * 0.1 + 0.5;
    return 1;
}
