// sim_view_substitute.cpp -- #1439 / ADR 0044: see the header for the contract and the evidence.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <string.h>
#include "sim_view_substitute.h"
#include "diag_log.h"
#include "weather_capture.h"

namespace {
    // 2015 retail acclient.exe, fixed image base 0x400000 (no ASLR). Every site below is
    // prologue/instruction-checked at install; a client-build drift patches nothing.
    //
    // CPhysicsObj::UpdateViewerDistanceRecursive: `void __thiscall (CPhysicsObj*)` -- no stack
    // args (Chorizite build-matched, caller side seen with no pushes in the LScape draw path,
    // live 2026-09-17). Body: push edi; mov edi,ecx; call UpdateViewerDistance (0x511600);
    // mov eax,[edi+0x44] (children) ...
    const uint32_t RECURSIVE_RVA = 0x111720;
    const uint8_t  RECURSIVE_SIG[] = { 0x57, 0x8B, 0xF9, 0xE8, 0xD8, 0xFE, 0xFF, 0xFF, 0x8B, 0x47, 0x44 };
    // landcell_check (0x505B00) admitting a cell: `mov dword ptr [eax+edx+0x104], 1`.
    const uint32_t LANDCELL_SET_RVA = 0x105B2B;
    const uint8_t  LANDCELL_SET_SIG[] = { 0xC7, 0x84, 0x10, 0x04, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00 };
    // LScape::draw_check_blocks (0x5069E0) clearing every cell: `mov dword ptr [ecx+esi+0x104], 0`.
    const uint32_t DRAW_CLEAR_RVA = 0x106A2B;
    const uint8_t  DRAW_CLEAR_SIG[] = { 0xC7, 0x84, 0x31, 0x04, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };

    // SmartBox::update_viewer (RVA 0x53D80): the per-frame camera update that resolves
    // SmartBox.viewer from the CameraManager smoothing state (viewer -> viewer_sought_position).
    // #1440: it is called only from inside SmartBox::Draw, so with the draw skipped it never runs
    // -- the camera freezes for the whole SIM_ONLY/WORLD_SKIP span (measured 385/s in RENDER, 0/s
    // in SIM_ONLY, live 2026-09-17) and re-converges over several frames (a visible lerp) the
    // moment RENDER resumes, e.g. on entering Original View from sim_only. `void __thiscall
    // (SmartBox*)`, no stack args (single bare `ret`); reads the player at SmartBox+0xF8 and
    // early-returns if null, so it is safe pre-login. Prologue: sub esp,0x174; push esi;
    // mov esi,ecx; mov ecx,[esi+0xF8]; push edi.
    const uint32_t UPDATE_VIEWER_RVA = 0x53D80;
    const uint8_t  UPDATE_VIEWER_SIG[] = { 0x81, 0xEC, 0x74, 0x01, 0x00, 0x00, 0x56, 0x8B, 0xF1,
                                           0x8B, 0x8E, 0xF8, 0x00, 0x00, 0x00, 0x57 };
    typedef void (__thiscall* UpdateViewerFn)(void* self);
    UpdateViewerFn g_updateViewer = nullptr;

    // Render::viewer_pos (static Position, RVA 0x41FF10; re/chorizite/render.md) is what
    // CPhysicsObj::UpdateViewerDistance measures from (`Position::get_offset(&viewer_pos, ...)`
    // at 0x51162F). The draw writes it once per frame: SmartBox::RenderNormalMode pushes the
    // SmartBox viewer Position (SmartBox+8) and calls the unnamed Render viewer setter at
    // 0x54D9E0, whose first two statements are the copy the physics needs -- cell id (+4) and
    // Frame (+8, 0x40 bytes, via Frame::operator=) -- before it derives the D3D view state the
    // skipped draw would consume. With no draw the global froze at the last rendered camera
    // (18 km stale after a teleport, live 2026-09-17), so every distance was "far". Copy the
    // same two fields from the same source; the derived render state stays untouched.
    const uint32_t VIEWER_POS_RVA = 0x41FF10;
    const uint32_t POSITION_CELL = 4, POSITION_FRAME = 8, FRAME_SIZE = 0x40;
    const uint32_t SB_VIEWER_POSITION = 8;
    // SmartBox::RenderNormalMode: `lea edx,[esi+8]; push edx; call 0x54D9E0` -- the source.
    const uint32_t RNM_SETVIEWER_CALL_RVA = 0x53BCF;
    const uint8_t  RNM_SETVIEWER_CALL_SIG[] = { 0x8D, 0x56, 0x08, 0x52, 0xE8, 0x08, 0x9E, 0x0F, 0x00 };
    // The setter's copy: `sub esp,58; mov eax,[esp+5C]; mov ecx,[eax+4]; add eax,8;
    // mov [0x81FF14],ecx; push eax; mov ecx,0x81FF18; call Frame::operator=` -- pins both
    // layouts and the destination.
    const uint32_t SETVIEWER_RVA = 0x14D9E0;
    const uint8_t  SETVIEWER_SIG[] = { 0x83, 0xEC, 0x58, 0x8B, 0x44, 0x24, 0x5C, 0x8B, 0x48, 0x04, 0x83, 0xC0, 0x08,
                                       0x89, 0x0D, 0x14, 0xFF, 0x81, 0x00, 0x50, 0xB9, 0x18, 0xFF, 0x81, 0x00 };

    // Landscape walk, the same shape particle_cell_capture.cpp reads (re/offsets/particles.md,
    // "Static-parent cell snapshot"): SmartBox global, landscape +0xB0, width +4, block array
    // +8; block side-cell count +0x48, DID +0x28, cell array +0x90; landcell stride 0x108,
    // visibility +0x104. Only 8x8 blocks carry the cells particle children live in.
    const uint32_t SMARTBOX_RVA = 0x43DA58;
    const uint32_t LANDSCAPE = 0xB0, LS_WIDTH = 4, LS_BLOCKS = 8;
    const uint32_t BLOCK_SIDE = 0x48, BLOCK_DID = 0x28, BLOCK_CELLS = 0x90;
    const uint32_t CELL_STRIDE = 0x108, CELL_DID = 0x28, CELL_VISIBLE = 0x104;
    const uint32_t MAX_WIDTH = 51;
    const uint32_t CELL_VISIBLE_VALUE = 1; // landcell_check's own value for an admitted cell

    typedef void (__thiscall* RecursiveFn)(void* self);
    RecursiveFn g_recursive = nullptr;
    volatile LONG g_available = 0;
    volatile LONG g_announced = 0;
    AcSimViewSubstituteStats g_stats = {};

    bool BytesMatch(const uint8_t* at, const uint8_t* sig, size_t n) {
        __try { return memcmp(at, sig, n) == 0; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    uint32_t U32(uintptr_t a) { return *reinterpret_cast<const uint32_t*>(a); }

    // #1440: reproduce the draw-owned camera update. Call the client's own update_viewer on the
    // live SmartBox so the CameraManager smoothing advances every tick and viewer never freezes;
    // without it the camera goes stale across the whole SIM_ONLY span and lerps on the RENDER
    // resume (Original View entry). Runs before CopyViewerPosition so Render::viewer_pos is copied
    // from the freshly-updated viewer. update_viewer null-checks the player itself, but we guard
    // the SmartBox deref and the call in SEH like every other site here. Returns false on a fault
    // so the caller aborts the tick before copying or measuring against a half-updated viewer --
    // the same "did not land ends the tick" discipline CopyViewerPosition uses. A null SmartBox is
    // not a fault: nothing to advance, and CopyViewerPosition ends the tick on the same null.
    bool AdvanceViewer(uintptr_t base) {
        __try {
            const uintptr_t smartbox = U32(base + SMARTBOX_RVA);
            if (!smartbox) return true;
            g_updateViewer(reinterpret_cast<void*>(smartbox));
            ++g_stats.viewer_updates;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ++g_stats.viewer_update_faults;
            return false;
        }
        return true;
    }

    bool CopyViewerPosition(uintptr_t base) {
        __try {
            const uintptr_t smartbox = U32(base + SMARTBOX_RVA);
            if (!smartbox) return false; // no viewer to measure from: nothing below may run
            const uintptr_t src = smartbox + SB_VIEWER_POSITION;
            const uintptr_t dst = base + VIEWER_POS_RVA;
            if (memcmp(reinterpret_cast<const void*>(src + POSITION_CELL),
                       reinterpret_cast<const void*>(dst + POSITION_CELL), 4) == 0 &&
                memcmp(reinterpret_cast<const void*>(src + POSITION_FRAME),
                       reinterpret_cast<const void*>(dst + POSITION_FRAME), FRAME_SIZE) == 0) return true;
            *reinterpret_cast<uint32_t*>(dst + POSITION_CELL) = U32(src + POSITION_CELL);
            memcpy(reinterpret_cast<void*>(dst + POSITION_FRAME),
                   reinterpret_cast<const void*>(src + POSITION_FRAME), FRAME_SIZE);
            ++g_stats.viewer_copies;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ++g_stats.viewer_faults;
            return false;
        }
        return true;
    }

    // An emitter's particle physobj (ParticleEmitter +0x4C) is its own CPhysicsObj with id 0: not
    // in CObjectMaint and not in its owner's child list, so the owner's recursive update never
    // reaches it -- the draw reached it because the visible-object list holds it as a drawn object
    // in its own right. Walk the owner's particle manager (the census layout, particles.md) and
    // update each child too. Bounded like the census walk.
    const uint32_t OWNER_MANAGER = 0x128, MGR_BUCKETS = 4, MGR_COUNT = 8;
    const uint32_t NODE_NEXT = 0, NODE_EMITTER = 4, EMITTER_CHILD = 0x4C;
    const uint32_t MAX_BUCKETS = 65536, MAX_NODES = 2048;

    void UpdateEmitterChildren(uintptr_t owner) {
        const uintptr_t manager = U32(owner + OWNER_MANAGER);
        if (!manager) return;
        const uint32_t buckets = U32(manager + MGR_COUNT);
        const uintptr_t table = U32(manager + MGR_BUCKETS);
        if (!buckets || buckets > MAX_BUCKETS || !table) return;
        uint32_t visited = 0;
        for (uint32_t b = 0; b < buckets; ++b) {
            for (uintptr_t node = U32(table + b * 4u); node; node = U32(node + NODE_NEXT)) {
                if (++visited > MAX_NODES) return;
                const uintptr_t emitter = U32(node + NODE_EMITTER);
                const uintptr_t child = emitter ? U32(emitter + EMITTER_CHILD) : 0;
                if (!child || child == owner) continue;
                g_recursive(reinterpret_cast<void*>(child));
                ++g_stats.children_updated;
            }
        }
    }

    // Returns false on a fault; the counters say how far it got.
    bool UpdateObjects(const uintptr_t* objects, uint32_t count) {
        __try {
            for (uint32_t n = 0; n < count; ++n) {
                if (!objects[n]) continue;
                g_recursive(reinterpret_cast<void*>(objects[n]));
                ++g_stats.objects_updated;
                UpdateEmitterChildren(objects[n]);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ++g_stats.object_faults;
            return false;
        }
        return true;
    }

    void UpdateSkyObjects(uintptr_t base) {
        __try {
            // The skipped before-landscape sky pass normally supplies these
            // distances. Its anonymous roots are absent from the object walk.
            const uintptr_t landscape = U32(base + 0x4456f0);
            const uintptr_t sky = landscape ? U32(landscape + 0x20) : 0;
            if (!sky) return;
            const auto* positions = reinterpret_cast<const AcClientCelestialArray32*>(sky);
            const auto* objects = reinterpret_cast<const AcClientCelestialArray32*>(sky + 0x0c);
            if (!positions->data_address || !objects->data_address ||
                positions->count > positions->capacity || objects->count > objects->capacity ||
                positions->count > AC_BRIDGE_MAX_REALIZED_SKY_OBJECTS ||
                objects->count > AC_BRIDGE_MAX_REALIZED_SKY_OBJECTS) return;
            const auto* pose = reinterpret_cast<const AcClientCelestialPosition*>(positions->data_address);
            const uint32_t count = positions->count < objects->count ? positions->count : objects->count;
            for (uint32_t index = 0; index < count; ++index) {
                if (pose[index].properties & 5u) continue;
                const uintptr_t root = U32(objects->data_address + index * 4u);
                if (!root || !U32(root + OWNER_MANAGER)) continue;
                g_recursive(reinterpret_cast<void*>(root));
                ++g_stats.objects_updated;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ++g_stats.object_faults;
        }
    }

    bool MarkLandcellsVisible(uintptr_t base) {
        __try {
            const uintptr_t smartbox = U32(base + SMARTBOX_RVA);
            if (!smartbox) return true;
            const uintptr_t landscape = U32(smartbox + LANDSCAPE);
            if (!landscape) return true; // a dungeon: env cells' IsInView leaf is always true
            const uint32_t width = U32(landscape + LS_WIDTH);
            const uintptr_t blocks = U32(landscape + LS_BLOCKS);
            if (!width || width > MAX_WIDTH || !blocks) return true;
            for (uint32_t index = 0; index < width * width; ++index) {
                const uintptr_t block = U32(blocks + index * 4u);
                if (!block) continue;
                if (U32(block + BLOCK_SIDE) != 8) continue;
                const uint32_t blockId = U32(block + BLOCK_DID);
                const uintptr_t cells = U32(block + BLOCK_CELLS);
                if ((blockId & 0xffffu) != 0xffffu || !cells) continue;
                for (uint32_t cell = 0; cell < 64; ++cell) {
                    const uintptr_t at = cells + cell * CELL_STRIDE;
                    // The same identity check the read side applies before trusting a cell.
                    if (U32(at + CELL_DID) != ((blockId & 0xffff0000u) | (cell + 1u))) continue;
                    volatile uint32_t* visible = reinterpret_cast<volatile uint32_t*>(at + CELL_VISIBLE);
                    if (*visible != CELL_VISIBLE_VALUE) { *visible = CELL_VISIBLE_VALUE; ++g_stats.cells_marked; }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ++g_stats.cell_faults;
            return false;
        }
        return true;
    }
}

bool AcBridge_InstallSimViewSubstitute() {
    if (g_available) return true;
    HMODULE mod = AcClientModule();
    if (!mod) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(mod);
    if (!BytesMatch(reinterpret_cast<const uint8_t*>(base + RNM_SETVIEWER_CALL_RVA), RNM_SETVIEWER_CALL_SIG, sizeof(RNM_SETVIEWER_CALL_SIG)) ||
        !BytesMatch(reinterpret_cast<const uint8_t*>(base + SETVIEWER_RVA), SETVIEWER_SIG, sizeof(SETVIEWER_SIG)) ||
        !BytesMatch(reinterpret_cast<const uint8_t*>(base + RECURSIVE_RVA), RECURSIVE_SIG, sizeof(RECURSIVE_SIG)) ||
        !BytesMatch(reinterpret_cast<const uint8_t*>(base + LANDCELL_SET_RVA), LANDCELL_SET_SIG, sizeof(LANDCELL_SET_SIG)) ||
        !BytesMatch(reinterpret_cast<const uint8_t*>(base + DRAW_CLEAR_RVA), DRAW_CLEAR_SIG, sizeof(DRAW_CLEAR_SIG)) ||
        !BytesMatch(reinterpret_cast<const uint8_t*>(base + UPDATE_VIEWER_RVA), UPDATE_VIEWER_SIG, sizeof(UPDATE_VIEWER_SIG)))
        return false;
    g_recursive = reinterpret_cast<RecursiveFn>(base + RECURSIVE_RVA);
    g_updateViewer = reinterpret_cast<UpdateViewerFn>(base + UPDATE_VIEWER_RVA);
    InterlockedExchange(&g_available, 1);
    return true;
}

bool AcBridge_SimViewSubstituteAvailable() { return InterlockedCompareExchange(&g_available, 0, 0) != 0; }

bool AcBridge_SimViewSubstituteTick(uintptr_t base, const uintptr_t* objects, uint32_t count) {
    if (!g_available || !base) return false;
    if (InterlockedCompareExchange(&g_announced, 1, 0) == 0)
        AcBridge_DiagLog("#1439/#1440: world draw skipped; advancing the camera and supplying viewer distance + landcell visibility from the publish walk");
    ++g_stats.ticks;
    // #1440: advance the camera first. The draw's update_viewer resolves SmartBox.viewer from the
    // CameraManager each frame; with the draw skipped it would freeze and lerp on the RENDER
    // resume. Run it before the copy so Render::viewer_pos below reflects the fresh camera; a
    // fault returns false so the caller neither copies below nor re-reads a half-updated viewer
    // for the published camera.
    if (!AdvanceViewer(base)) return false;
    // Viewer copy next: the distance updates below measure from it, so a copy that did not land
    // (no SmartBox, or a fault) ends the tick -- distances against a stale viewer are exactly
    // the state this module exists to remove, and the next publish retries.
    if (!CopyViewerPosition(base)) return false;
    // The camera is coherent past this point (advance + copy both landed); the object-distance
    // and landcell passes are independent of it and their own faults are counted, not fatal.
    if (objects && count) UpdateObjects(objects, count);
    UpdateSkyObjects(base);
    MarkLandcellsVisible(base);
    return true;
}

void AcBridge_SimViewSubstituteStats(AcSimViewSubstituteStats* out) {
    if (out) *out = g_stats;
}
