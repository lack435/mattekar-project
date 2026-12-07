// object_walk_selection.cpp -- the target selection channel (v28, ADR 0013).
// Split from object_walk.cpp; the client layout and read helpers it uses are in
// object_walk_internal.h, and AcBridge_PublishFrame (object_walk.cpp) drives it.

#include <windows.h>
#include <string.h>
#include "selection_mana_policy.h"
#include "ui_events_hook.h" // AcBridge_GetTargetHealth, AcBridge_GetItemMana
#include "object_walk_internal.h"

namespace ObjectWalkPrivate {
    // ---- Target selection channel (v28, ADR 0013) -----------------------------
    // The selected-object iid (global 0x471E54, live-verified in
    // re/offsets/object-selection-use.md), its display name (ACCWeenieObject::
    // GetObjectName, RVA 0x18F510 thiscall char*(NameType,int); NameType=0,int=0 =
    // display name -- live-verified 2026-07-11, re/offsets/ui-semantic-events.md),
    // and the last-known target health fraction the client pushed
    // (Handle_Combat__QueryHealthResponse, captured by the UI-event hooks), and (v186)
    // the selected item's mana from the last Handle_Item_QueryItemManaResponse. This is
    // what the native target/selection HUD binds to.
    const uint32_t G_SELECTED_RVA   = 0x471E54;

    AcSelection g_selLast{};
    AcSelectionUse g_selUseLast{};
    AcSelectionMana g_selManaLast{};
    bool        g_selEverPublished = false;

    // Gather the current selection into *out. Returns 1 (in-world snapshot -- which
    // may be a valid EMPTY selection), 0 (no player / not in world), or -1 (fault ->
    // keep the last published). POD-only locals so the __try is safe; the GetObjectName
    // getter is called inside the guard so a bad weenie chain can't crash.
    int GatherSelection(uintptr_t base, uint32_t playerIid, AcSelection* out, AcSelectionUse& use,
                        AcSelectionMana& mana) {
        __try {
            if (playerIid == 0) return 0; // not in world -> caller publishes INVALID
            uint32_t iid = U32(base + G_SELECTED_RVA);
            out->selected_iid = iid;
            out->health_fraction = 0.0f;
            out->name[0] = 0;
            if (iid == 0) {
                out->flags = AC_SEL_VALID; // known, deliberate empty selection (deselect)
                return 1;
            }
            uint32_t flags = AC_SEL_VALID | AC_SEL_HAS_TARGET;
            uintptr_t objMaint = *reinterpret_cast<uintptr_t*>(base + COBJECTMAINT_RVA);
            uintptr_t weenie = objMaint ? WeenieLookup(objMaint, iid) : 0;
            if (weenie) {
                use = {1, U32(weenie + WEENIE_ITEMTYPE), U32(weenie + WEENIE_USEABILITY),
                       U32(weenie + WEENIE_COMBAT_USE)};
                const uint32_t playerOrAttackable = 0x08u | 0x10u;
                if (U32(weenie + WEENIE_BITFIELD) & playerOrAttackable) {
                    flags |= AC_SEL_CAST_PLAYER_OR_ATTACKABLE;
                }
                if (U32(weenie + WEENIE_STACK_SIZE) > 1) {
                    flags |= AC_SEL_CAST_STACKED;
                }
                if (U32(weenie + WEENIE_PET_OWNER)) {
                    flags |= AC_SEL_CAST_PET;
                }
                GetObjNameFn getName = reinterpret_cast<GetObjNameFn>(base + GETOBJECTNAME_RVA);
                char* nm = getName(reinterpret_cast<void*>(weenie), 0, 0);
                if (nm) {
                    uint32_t i = 0;
                    for (; i < AC_SELECTION_NAME_MAX - 1; ++i) {
                        char c = nm[i];
                        if (!c) break;
                        out->name[i] = c;
                    }
                    out->name[i] = 0;
                }
            }
            // Target health: use the last pushed fraction only if it was for THIS target.
            uint32_t ht = 0; float hv = 0.0f;
            if (AcBridge_GetTargetHealth(&ht, &hv) && ht == iid) {
                if (hv < 0.0f) hv = 0.0f; else if (hv > 1.0f) hv = 1.0f;
                out->health_fraction = hv;
                flags |= AC_SEL_HEALTH_VALID;
            }
            // Item mana (v186): likewise only a successful answer about THIS target.
            uint32_t manaIid = 0; float manaFraction = 0.0f; bool manaSucceeded = false;
            const bool haveMana = AcBridge_GetItemMana(&manaIid, &manaFraction, &manaSucceeded);
            mana = AcSelectionMana_ForSelection(iid, haveMana, manaIid, manaFraction, manaSucceeded);
            out->flags = flags;
            return 1;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return -1; // transient bad read -- keep the last published selection
        }
    }

    // Publish the gathered selection iff it changed (seq doubles as the reader's dirty
    // tick, so a no-change frame must not bump it).
    void PublishSelection(AcBridgeShared* shared, const AcSelection* s, const AcSelectionUse& use,
                          const AcSelectionMana& mana) {
        if (g_selEverPublished &&
            s->flags == g_selLast.flags &&
            s->selected_iid == g_selLast.selected_iid &&
            s->health_fraction == g_selLast.health_fraction &&
            strcmp(s->name, g_selLast.name) == 0 &&
            memcmp(&use, &g_selUseLast, sizeof(use)) == 0 &&
            memcmp(&mana, &g_selManaLast, sizeof(mana)) == 0)
            return;
        AcSelection* dst = &shared->selection;
        AcBridge_SelectionBegin(dst);
        dst->flags = s->flags;
        dst->selected_iid = s->selected_iid;
        dst->health_fraction = s->health_fraction;
        memcpy(dst->name, s->name, AC_SELECTION_NAME_MAX);
        shared->selection_use = use;
        shared->selection_mana = mana;
        AcBridge_SelectionEnd(dst);
        g_selLast = *s;
        g_selUseLast = use;
        g_selManaLast = mana;
        g_selEverPublished = true;
    }
}
