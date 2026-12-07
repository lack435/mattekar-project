// object_walk_vitals.cpp -- the player vitals channel (v23).
// Split from object_walk.cpp; the client layout and read helpers it uses are in
// object_walk_internal.h, and AcBridge_PublishFrame (object_walk.cpp) drives it.

#include <windows.h>
#include <string.h>
#include "object_walk_internal.h"

namespace ObjectWalkPrivate {
      // ---- Player vitals gather (v23) -------------------------------------------
    // Chain (static-decoded from acclient.exe; re/offsets/player-vitals.md):
    //   player CPhysicsObj +300 -> ACCWeenieObject (P_WEENIE, as inventory)
    //   weenie +0x14C -> CACQualities (m_pQualities; read at CanJump 0x18D23C)
    //   qualities +0x60 -> AttributeCache (_attribCache; read at InqAttribute 0x192703)
    //   cache +0x1C/0x20/0x24 -> health/stamina/mana SecondaryAttribute
    //   cache +0x08/0x18 -> endurance/self primary Attribute (the vital's primary)
    //   SecondaryAttribute +0x10 -> _current_level (the LIVE current vital)
    //   Attribute +4/+8 -> _level_from_cp/_init_level (base value = their sum)
    // CURRENT is the raw _current_level field (drops on damage, rises on heal). The
    // buffed MAX is the client's own computation, so we ask it directly via
    // CACQualities::InqAttribute2nd(stype, uint* out, int raw) (RVA 0x192D20, thiscall,
    // a pure Inq getter) for the Max* stypes, and fall back to the unbuffed field
    // formula (health = endurance/2 + base; stamina = endurance + base; mana = self +
    // base) only if that getter faults/fails.
    const uint32_t W_QUALITIES   = 0x14C;
    const uint32_t Q_ATTRIBCACHE = 0x60;
    const uint32_t AC_HEALTH_OFF = 0x1C, AC_STAM_OFF = 0x20, AC_MANA_OFF = 0x24;
    const uint32_t AC_ENDUR_OFF  = 0x08, AC_SELF_OFF = 0x18;
    const uint32_t ATTR_LFC = 4, ATTR_INIT = 8, SEC_CURRENT = 0x10;
    const uint32_t INQ_ATTR2ND_RVA = 0x192D20;
    // STypeAttribute2nd Max* values (odd = Max*, even = current).
    const uint32_t STYPE_MAX_HEALTH = 1, STYPE_MAX_STAMINA = 3, STYPE_MAX_MANA = 5;

    typedef int(__thiscall* InqAttr2ndFn)(void* self, uint32_t stype, uint32_t* out, int raw);

    AcVitals g_vitalsLast{};       // last-published payload (for publish-on-change)
    bool     g_vitalsEverPublished = false;

    // Primary attribute base value (init + ranks). Caller is inside the SEH gather.
    uint32_t AttrBaseValue(uintptr_t a) {
        if (!a) return 0;
        return U32(a + ATTR_INIT) + U32(a + ATTR_LFC);
    }

    // Gather the local player's vitals into *out. Returns 1 (valid), 0 (no player /
    // qualities not ready), or -1 (fault). POD-only locals so __try is safe; the
    // InqAttribute2nd getter is called inside the guard so a bad chain can't crash.
    int GatherVitals(uintptr_t base, uint32_t playerIid, AcVitals* out) {
        __try {
            uintptr_t playerPhys = *reinterpret_cast<uintptr_t*>(base + PLAYER_OBJECT_RVA);
            if (!playerPhys || !playerIid) return 0;
            uintptr_t weenie = U32(playerPhys + P_WEENIE);
            if (!weenie) return 0;
            if (U32(weenie + N_ID) != playerIid) return 0; // physobj mid-transition
            uintptr_t q = U32(weenie + W_QUALITIES);
            if (!q) return 0;
            uintptr_t cache = U32(q + Q_ATTRIBCACHE);
            if (!cache) return 0;
            uintptr_t endur = U32(cache + AC_ENDUR_OFF);
            uintptr_t self  = U32(cache + AC_SELF_OFF);
            InqAttr2ndFn inq = reinterpret_cast<InqAttr2ndFn>(base + INQ_ATTR2ND_RVA);

            const uint32_t offs[3]   = { AC_HEALTH_OFF, AC_STAM_OFF, AC_MANA_OFF };
            const uint32_t stypes[3] = { STYPE_MAX_HEALTH, STYPE_MAX_STAMINA, STYPE_MAX_MANA };
            const uintptr_t prim[3]  = { endur, endur, self };
            // Governing-primary divisor for the UNBUFFED fallback max: health is half
            // endurance, stamina is full endurance, mana is full self (live-verified
            // 2026-07-10 -- this reproduces the getter exactly on an unbuffed character;
            // re/offsets/player-vitals.md).
            const uint32_t primDiv[3] = { 2, 1, 1 };
            AcVitalPair* pairs[3]    = { &out->health, &out->stamina, &out->mana };
            for (int i = 0; i < 3; ++i) {
                uintptr_t sec = U32(cache + offs[i]);
                uint32_t cur = sec ? U32(sec + SEC_CURRENT) : 0;
                uint32_t secBase = sec ? (U32(sec + ATTR_INIT) + U32(sec + ATTR_LFC)) : 0;
                uint32_t got = 0, mx;
                if (inq(reinterpret_cast<void*>(q), stypes[i], &got, 0) && got > 0) mx = got;
                else mx = AttrBaseValue(prim[i]) / primDiv[i] + secBase; // unbuffed fallback
                pairs[i]->current = cur;
                pairs[i]->max = mx;
            }
            out->player_iid = playerIid;
            out->flags = AC_VITALS_VALID;
            return 1;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return -1; // transient bad read -- keep the last published vitals
        }
    }

    // Publish the gathered vitals iff the payload changed (seq doubles as the reader's
    // dirty tick, so no-change frames must not bump it). Compares flags/player/pairs
    // only (not seq/_reserved).
    void PublishVitals(AcBridgeShared* shared, const AcVitals* v) {
        if (g_vitalsEverPublished &&
            v->flags == g_vitalsLast.flags &&
            v->player_iid == g_vitalsLast.player_iid &&
            memcmp(&v->health, &g_vitalsLast.health, 3 * sizeof(AcVitalPair)) == 0)
            return;
        AcVitals* dst = &shared->vitals;
        AcBridge_VitalsBegin(dst);
        dst->flags = v->flags;
        dst->player_iid = v->player_iid;
        dst->health = v->health;
        dst->stamina = v->stamina;
        dst->mana = v->mana;
        AcBridge_VitalsEnd(dst);
        g_vitalsLast = *v;
        g_vitalsEverPublished = true;
    }
}
