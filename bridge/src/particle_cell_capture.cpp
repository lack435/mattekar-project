#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "particle_cell_capture.h"

static uint32_t ReadCellWord(uintptr_t address) {
    return *reinterpret_cast<const uint32_t*>(address);
}

static bool AppendCell(uintptr_t base, uintptr_t cell, uint32_t expectedId,
    AcParticleCellFrame* out) {
    if (out->count == AC_BRIDGE_MAX_PARTICLE_CELLS) {
        out->flags |= AC_PARTICLE_CELLS_TRUNCATED;
        return false;
    }
    if (!cell || !expectedId || ReadCellWord(cell + 0x28) != expectedId) return false;
    const uintptr_t vtable = ReadCellWord(cell);
    if (!vtable) return false;
    const uintptr_t leaf = ReadCellWord(vtable + 0x68);
    uint32_t visible = 0;
    if (leaf == base + 0x1275f0) visible = 1;
    else if (leaf == base + 0x1339f0) visible = ReadCellWord(cell + 0x104);
    else return false; // Never invoke an unknown virtual method to discover its meaning.
    if (visible > 2) return false; // BoundingType: OUTSIDE, PARTIALLY_INSIDE, INSIDE.
    out->cells[out->count++] = {expectedId, visible ? AC_PARTICLE_CELL_ELIGIBLE : 0u};
    return true;
}

static bool GatherCells(uintptr_t base, AcParticleCellFrame* out) {
    __try {
        const uintptr_t smartbox = ReadCellWord(base + 0x43da58);
        if (!smartbox) return false;
        const uintptr_t landscape = ReadCellWord(smartbox + 0xb0);
        if (!landscape) return false;
        const uint32_t width = ReadCellWord(landscape + 4);
        const uintptr_t blocks = ReadCellWord(landscape + 8);
        if (!width || width > 51) return false;
        // A dungeon legitimately has no landscape array. Static outdoor objects
        // are only initialized in full-resolution (8x8) blocks (0x531780).
        if (blocks) {
            for (uint32_t index = 0; index < width * width; ++index) {
                const uintptr_t block = ReadCellWord(blocks + index * 4u);
                if (!block) continue;
                const uint32_t side = ReadCellWord(block + 0x48);
                if (side != 1 && side != 2 && side != 4 && side != 8) return false;
                if (side != 8) continue;
                const uint32_t blockId = ReadCellWord(block + 0x28);
                const uintptr_t cells = ReadCellWord(block + 0x90);
                if ((blockId & 0xffffu) != 0xffffu || !cells) return false;
                for (uint32_t cell = 0; cell < 64; ++cell) {
                    const uint32_t id = (blockId & 0xffff0000u) | (cell + 1u);
                    if (!AppendCell(base, cells + cell * 0x108u, id, out)) return false;
                }
            }
        }
        if (ReadCellWord(landscape + 4) != width || ReadCellWord(landscape + 8) != blocks) return false;

        // CEnvCell::GetVisible (0x52E870): id/next/cell nodes. Membership supplies
        // the actual cell presence; IsInView is the always-true leaf, NOT the
        // unrelated DrawnThisFrame portal flag. Checked against the live dungeon.
        const uintptr_t buckets = ReadCellWord(base + 0x41ed9c);
        const uint32_t bucketCount = ReadCellWord(base + 0x41eda4);
        const uint32_t expected = ReadCellWord(base + 0x41eda8);
        if (!buckets || !bucketCount || bucketCount > 65536) return false;
        uint32_t visited = 0;
        for (uint32_t bucket = 0; bucket < bucketCount; ++bucket) {
            uintptr_t node = ReadCellWord(buckets + bucket * 4u);
            while (node) {
                if (++visited > AC_BRIDGE_MAX_PARTICLE_CELLS) {
                    out->flags |= AC_PARTICLE_CELLS_TRUNCATED;
                    return false;
                }
                const uint32_t id = ReadCellWord(node);
                if ((id & 0xffffu) < 0x100u || (id & 0xffffu) == 0xffffu ||
                    !AppendCell(base, ReadCellWord(node + 8), id, out)) return false;
                node = ReadCellWord(node + 4);
            }
        }
        return visited == expected && ReadCellWord(base + 0x41ed9c) == buckets &&
            ReadCellWord(base + 0x41eda4) == bucketCount && ReadCellWord(base + 0x41eda8) == expected;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

static int CompareCells(const void* left, const void* right) {
    const uint32_t a = static_cast<const AcParticleCellState*>(left)->cell_id;
    const uint32_t b = static_cast<const AcParticleCellState*>(right)->cell_id;
    return (a > b) - (a < b);
}

void AcBridge_GatherParticleCells(uintptr_t base, uint32_t epoch, bool ready,
    bool inWorld, AcParticleCellFrame* out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->epoch = epoch;
    if (!base || !epoch || !ready) return;
    out->flags = AC_PARTICLE_CELLS_READY;
    bool complete = !inWorld || GatherCells(base, out);
    if (complete) {
        qsort(out->cells, out->count, sizeof(AcParticleCellState), CompareCells);
        for (uint32_t index = 1; index < out->count; ++index) {
            if (out->cells[index - 1].cell_id == out->cells[index].cell_id) { complete = false; break; }
        }
    }
    if (complete) out->flags |= AC_PARTICLE_CELLS_COMPLETE;
    else {
        out->count = 0; // A partial walk never masquerades as complete absence.
        if (!(out->flags & AC_PARTICLE_CELLS_TRUNCATED)) out->flags |= AC_PARTICLE_CELLS_FAULT;
    }
}
