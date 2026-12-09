// object_walk.cpp -- C++ port of the validated Frida prototype: walk the client's
// CObjectMaint intrusive object hash and publish each CPhysicsObj's transform.
//
// Offsets/addresses are the live-verified ones from re/offsets/globals.md and
// re/offsets/bridge-hot-path.md. The exe has no ASLR (fixed base 0x400000), so
// the CObjectMaint global RVA is stable; we resolve it off the real module base.
//
// Design: GATHER then PUBLISH. All faultable game-memory reads happen under
// __try/__except into a static scratch buffer. Only after a clean gather do we
// touch the shared double-buffer (begin/copy/end) -- so the seqlock begin/end are
// ALWAYS balanced and a mid-walk fault can never leave the seqlock inverted.
//
// The per-channel gathers (environment, inventory, map player, external container,
// vendor, vitals, selection) live in object_walk_<channel>.cpp; this file keeps the
// object-table walk, its frame publication, and the public reads (object_walk.h).

#include <windows.h>
#include "client_module.h"
#include <cmath>
#include <limits.h>
#include <string.h>
#include <math.h>
#include <unordered_map>
#include <unordered_set>
#include "object_walk.h"
#include "object_walk_internal.h"
#include "texmap_hook.h"
#include "window_hide.h"
#include "nameplate_capture.h"
#include "radar_capture.h"
#include "selection_indicator.h"
#include "action_bar_capture.h"
#include "spell_endowment.h"
#include "item_shortcut.h"
#include "player_options.h"
#include "spellbook.h"
#include "retail_ui_layout.h"
#include "social_capture.h"
#include "server_dialog.h"
#include "magic_capture.h"
#include "journal_capture.h"
#include "title_capture.h"
#include "housing_capture.h"
#include "link_status.h"
#include "playback_seq.h"
#include "material_source.h"
#include "part_identity.h"
#include "object_placement.h"
#include "object_table.h"
#include "particle_capture.h"
#include "animation_part_capture.h"
#include "draw_suppression.h"
#include "ac_solid_fixture.h"
#include "attachment_policy.h"
#include "particle_cell_capture.h"
#include "render_bypass.h"
#include "sim_view_substitute.h"
#include "message_tap.h"
#include "ac_physics_shadow_ring.h"
#include "client_performance.h"

namespace ObjectWalkPrivate {
namespace {

    uintptr_t* g_objMaintGlobal = nullptr;
    uint64_t   g_frame = 0;
    uint32_t   g_localPlayerId = 0; // resolved from CPlayerSystem; 0 until known
    AcPhysicsShadowObject g_physicsShadowScratch[AC_BRIDGE_MAX_OBJECTS];
    AcPhysicsShadowStartupObjectV4 g_physicsStartupScratch[AC_BRIDGE_MAX_OBJECTS];

    // The CPhysicsObj fields are specified in re/wire/physics-shadow-observations.md.
    void GatherPhysicsShadowObject(AcPhysicsShadowObject& row, const AcObject& object,
                                   uintptr_t physics) {
        const uint32_t transient = U32(physics + 172);
        row = {};
        row.object_id = object.object_id;
        row.cell_id = object.cell_id;
        row.x = object.origin.x;
        row.y = object.origin.y;
        row.z = object.origin.z;
        row.object_flags = object.flags;
        const uintptr_t weenie = U32(physics + P_WEENIE);
        row.description_flags = weenie ? U32(weenie + WEENIE_BITFIELD) : 0;
        row.state_flags = transient & (AC_PHYSICS_SHADOW_CONTACT | AC_PHYSICS_SHADOW_WALKABLE);
        if (U32(physics + P_PARENT)) {
            row.state_flags |= AC_PHYSICS_SHADOW_PARENTED;
        }
        if (U32(physics + 144)) {
            row.state_flags |= AC_PHYSICS_SHADOW_RESOLVED_CELL;
        }
        if (row.state_flags & AC_PHYSICS_SHADOW_CONTACT) {
            if (transient & (1u << 3)) {
                row.state_flags |= AC_PHYSICS_SHADOW_WATER_CONTACT;
            }
            row.contact_cell_id = U32(physics + 320);
            row.contact_x = F32(physics + 304);
            row.contact_y = F32(physics + 308);
            row.contact_z = F32(physics + 312);
            row.contact_distance = F32(physics + 316);
        }
        row.motion_state = object.anim_state;
        row.motion_auxiliary = object.aux_cmds;
        row.playback_animation_id = object.playback_anim_id;
        row.playback_flags = object.playback_flags;
        if (row.playback_flags & AC_PLAYBACK_VALID) {
            const uintptr_t partArray = U32(physics + P_PARTARRAY);
            row.playback_frame = *reinterpret_cast<const double*>(partArray + PA_SEQUENCE + SEQ_FRAME_NUMBER);
        }
    }

    // Resolve the local player's object id from CPlayerSystem. 0x47119c is either the
    // instance base or a pointer to it (re notes are ambiguous) -- try both and accept
    // a 0x5xxxxxxx id. Returns 0 on a bad/absent read; POD-only so __try is safe.
    uint32_t ReadLocalPlayerId() {
        HMODULE base = AcClientModule();
        if (!base) return 0;
        uintptr_t b = reinterpret_cast<uintptr_t>(base) + CPLAYERSYSTEM_RVA;
        __try {
            uint32_t idA = *reinterpret_cast<uint32_t*>(b + PLAYERSYS_PLAYERID);
            if (idA >= 0x50000000 && idA < 0x60000000) return idA;
            uintptr_t p = *reinterpret_cast<uintptr_t*>(b);
            if (p > 0x10000) {
                uint32_t idB = *reinterpret_cast<uint32_t*>(p + PLAYERSYS_PLAYERID);
                if (idB >= 0x50000000 && idB < 0x60000000) return idB;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0;
        }
        return 0;
    }

    // The kind bits a weenie's own fields give: a door (the ObjectDescriptionFlag DOOR bit, exactly what the
    // client's InqCollisionProfile feeds SetDoor) and, from v168, the dungeon map's landmarks (ADR 0058): a
    // portal (ITEM_TYPE TYPE_PORTAL), a lifestone (BF_LIFESTONE) and a switch. A switch has no flag of its own,
    // so it is a rule: a stuck object used from a distance that is none of the other kinds, nor the player,
    // a creature, a container, a book or a house hook (Flags carries the bits already set). Weenie-less
    // objects have no kind and are rejected by retail's pick completion.
    uint32_t KindFlags(uintptr_t weenie, uint32_t itemType, uint32_t flags) {
        if (!weenie) {
            return AC_OBJ_WORLD_PICK_REJECTED;
        }
        const uint32_t bitfield = U32(weenie + WEENIE_BITFIELD);
        uint32_t kind = 0u;
        if (bitfield & PWD_DOOR) kind |= AC_OBJ_IS_DOOR;
        if (itemType & ITEM_TYPE_PORTAL) kind |= AC_OBJ_IS_PORTAL;
        if (bitfield & PWD_LIFESTONE) kind |= AC_OBJ_IS_LIFESTONE;
        if (kind == 0u && (flags & (AC_OBJ_IS_PLAYER | AC_OBJ_HOUSE_HOOK)) == 0u &&
            (bitfield & PWD_STUCK) != 0u && (bitfield & PWD_BOOK) == 0u &&
            (itemType & (ITEM_TYPE_CREATURE | ITEM_TYPE_CONTAINER)) == 0u &&
            (U32(weenie + WEENIE_USEABILITY) & USEABLE_REMOTE) != 0u) {
            kind |= AC_OBJ_IS_SWITCH;
        }
        // An item (v170, ac_solid_fixture.h AcIsItem): what could be picked up, and none of the kinds above.
        if (kind == 0u && (flags & (AC_OBJ_IS_PLAYER | AC_OBJ_HOUSE_HOOK)) == 0u && AcIsItem(itemType, bitfield)) {
            kind |= AC_OBJ_IS_ITEM;
        }
        // A vendor (v171, BF_VENDOR): beside the kinds above, never in place of one (a vendor is a creature).
        if (bitfield & PWD_VENDOR) kind |= AC_OBJ_IS_VENDOR;
        const uint32_t uiHiddenDescription = 0x80u;
        if (bitfield & uiHiddenDescription) {
            kind |= AC_OBJ_WORLD_PICK_REJECTED;
        }
        return kind;
    }

    // Single-writer (render thread) scratch; ~512 KB in .bss, off the stack.
    AcObject g_scratch[AC_BRIDGE_MAX_OBJECTS];
    uint32_t g_lastGatheredCount = 0; // v129: how many of g_scratch the last gather filled (0 after a fault)
    uintptr_t g_particleOwnerScratch[AC_BRIDGE_MAX_OBJECTS];
    AcParticleFrame g_particleScratch;
    AcParticleVisualFrame g_particleVisualScratch; // 2.4 MiB, never on the x86 stack
    AcParticleCellFrame g_particleCellScratch;
    // Parallel raw CSequence node pointers. Pointers never cross the protocol; this render-thread
    // scratch feeds ComputePlaybackSeq, which turns node identity into a stable generation counter.
    uint32_t g_playbackNodeScratch[AC_BRIDGE_MAX_OBJECTS];
    // Parallel scratch for the override gather: the live object ids (to key/prune
    // the override registry) and the overrides to publish this frame.
    uint32_t          g_idScratch[AC_BRIDGE_MAX_OBJECTS];
    AcTextureOverride g_ovrScratch[AC_BRIDGE_MAX_OVERRIDES];
    // Part-swap scratch, filled inside the SEH gather alongside g_scratch.
    AcPartSwap        g_swapScratch[AC_BRIDGE_MAX_PART_SWAPS];
    // Synthesized texture-override scratch (composed-vs-default surface diff), filled
    // inside the SEH gather; merged ahead of the hook-captured overrides in the publish.
    AcTextureOverride g_texScratch[AC_BRIDGE_MAX_OVERRIDES];
    // Palette-shift scratch (~528 KB in .bss): per-frame distinct composed palettes and
    // the (object, part) references into them. g_palPtrs mirrors g_palScratch by index
    // (the client shiftPal pointer each entry was copied from, for the per-frame dedup).
    AcPalShift g_shiftScratch[AC_BRIDGE_MAX_PAL_SHIFTS];
    AcPalette  g_palScratch[AC_BRIDGE_MAX_PALETTES];
    // v92 per-object part translucency, filled by the same part scan that derives
    // AC_OBJ_NODRAW; published into shared->translucency[active] alongside the frame.
    AcTranslucencyFrame g_translucencyScratch;
    // v95 child attachments (issue #1504), gathered from each world-placed parent's CHILDLIST;
    // published into shared->attachments[active] alongside the frame.
    AcAttachmentFrame g_attachmentScratch;
      uintptr_t  g_palPtrs[AC_BRIDGE_MAX_PALETTES];

	  // A no-EDGE_SLIDE physics state identifies placement candidates, but ground loot can
	  // still make small gravity/resting adjustments without that mover bit (live-verified:
	  // Mug 0x80000B91 and Training Wand 0x80000813). Publish Static only after the complete
	  // client transform has remained bit-identical for a real-time settling window, and
	  // clear it on the first changed frame. This is setup-agnostic and frame-rate independent.
	  struct PlacementStability
	  {
		  AcStaticPlacementSample sample;
		  uint64_t seenGeneration = 0;
	  };
	  std::unordered_map<uint32_t, PlacementStability> g_placementStability;
	  uint64_t g_placementGeneration = 0;

    const uint32_t MAX_EQUIPPED_MATERIAL_SOURCES = 64;

    uintptr_t LookupWeenieForMaterial(uintptr_t objMaint, uint32_t iid) {
        uintptr_t t = objMaint + OBJMAINT_WEENIE_TABLE;
        uint32_t mask = U32(t + WT_MASK);
        uint32_t shift = U32(t + WT_SHIFT);
        uintptr_t buckets = U32(t + WT_BUCKETS);
        if (!buckets || mask == 0 || mask >= 65536 || ((mask + 1) & mask) != 0) return 0;
        uint32_t b = ((iid >> (shift & 31)) ^ iid) & mask;
        uintptr_t node = U32(buckets + b * 4);
        uint32_t guard = 0;
        while (node && guard++ < 2000) {
            if (U32(node + N_ID) == iid) return node;
            node = U32(node + N_NEXT);
        }
        return 0;
    }

    // The local player's equipped items as material sources for its part swaps. Self-guarded:
    // this is provenance for the player's own parts, so a fault here costs that provenance for
    // one frame (0 sources), never the whole walk. `playerPhys` must already be proven live.
    uint32_t GatherEquippedMaterialSources(uintptr_t objMaint, uintptr_t playerPhys,
                                           AcEquippedMaterialSource* out, uint32_t max) {
        __try {
            uintptr_t playerWeenie = playerPhys ? U32(playerPhys + P_WEENIE) : 0;
            uintptr_t playerInv = playerWeenie ? U32(playerWeenie + WEENIE_OBJINV) : 0;
            uintptr_t placement = playerInv ? U32(playerInv + INV_PLACE_HEAD) : 0;
            uint32_t count = 0, guard = 0;
            while (placement && guard++ < INV_LIST_GUARD && count < max) {
                const uint32_t iid = U32(placement + PLC_IID);
                if (iid != 0) {
                    uintptr_t sourceWeenie = LookupWeenieForMaterial(objMaint, iid);
                    AcEquippedMaterialSource* source = &out[count++];
                    source->iid = iid;
                    source->coverage = U32(placement + PLC_PRIORITY);
                    source->material = sourceWeenie ? U32(sourceWeenie + WEENIE_MATERIAL) : 0;
                }
                placement = U32(placement + PLC_NEXT);
            }
            return count;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0;
        }
    }

    // Gather the object table into g_scratch (and each object's part swaps into
    // g_swapScratch). Returns count, or -1 on fault. POD-only locals (no C++
    // unwinding) so __try is safe here.
    int GatherObjects(uint32_t* outPlayer, uint32_t* outSwapCount, int* outSwapTrunc,
                      uint32_t* outTexCount, int* outTexTrunc,
                      uint32_t* outShiftCount, uint32_t* outPalCount, int* outPalTrunc) {
        __try {
            uintptr_t objMaint = *g_objMaintGlobal;
            if (!objMaint) return -1;
            uintptr_t hb = objMaint + OBJMAINT_TABLE;
            uint32_t ts = U32(hb + HB_SIZE);
            if (ts == 0 || ts > 65536 || (ts & (ts - 1)) != 0) return -1; // power-of-two
            if (U32(hb + HB_MASK) != ts - 1) return -1;
            uintptr_t* buckets = *reinterpret_cast<uintptr_t**>(hb + HB_BUCKETS);
            if (!buckets) return -1;

            // #1679: the client never clears its player-object global on logout; at character
            // select it still points at the freed player. Trust it only while it is a node linked
            // into this table (and, once resolved, carries the local player's id); otherwise treat
            // the player as absent. Following the stale pointer faulted this whole walk once the
            // memory was reused, freezing every published frame until the next world entry.
            const uintptr_t base = reinterpret_cast<uintptr_t>(g_objMaintGlobal) - COBJECTMAINT_RVA;
            uintptr_t playerPhys = U32(base + PLAYER_OBJECT_RVA);
            if (!AcObjectTableLinks(buckets, ts, playerPhys, 2000,
                                    [](uintptr_t n) -> uintptr_t { return U32(n + N_NEXT); }) ||
                (g_localPlayerId && U32(playerPhys + N_ID) != g_localPlayerId))
                playerPhys = 0;

            AcEquippedMaterialSource materialSources[MAX_EQUIPPED_MATERIAL_SOURCES] = {};
            const uint32_t materialSourceCount = GatherEquippedMaterialSources(
                objMaint, playerPhys, materialSources, MAX_EQUIPPED_MATERIAL_SOURCES);

            uint32_t count = 0, player = 0, swapCount = 0, texCount = 0;
            uint32_t shiftCount = 0, palCount = 0;
            g_translucencyScratch.count = 0;
            g_translucencyScratch.flags = 0;
            g_attachmentScratch.count = 0;
            g_attachmentScratch.flags = 0;
            uint32_t attachmentPriority = 0; // the local player's own children, kept first
            int swapTrunc = 0, texTrunc = 0, palTrunc = 0;
            for (uint32_t i = 0; i < ts && count < AC_BRIDGE_MAX_OBJECTS; ++i) {
                uintptr_t node = buckets[i];
                uint32_t guard = 0;
                while (node && guard++ < 2000 && count < AC_BRIDGE_MAX_OBJECTS) {
                    uint32_t id = U32(node + N_ID);
                    const uint32_t cell = AcPlacedObjectCell(U32(node + P_CELL), U32(node + P_CELL_LINK));
                    AcObject* o = &g_scratch[count];
                    // g_scratch is reused frame-to-frame. Clear the optional v39 cursor before
                    // attempting the guarded pointer chain so an invalid/transient node cannot
                    // leak the previous frame's valid raw animation.
                    o->playback_anim_id = 0;
                    o->playback_frame = 0.0f;
                    o->playback_framerate = 0.0f;
                    o->playback_low_frame = 0;
                    o->playback_high_frame = 0;
                    o->playback_seq = 0;
                    o->playback_flags = 0;
                    o->item_material_type = 0;
                    o->material_flags = AC_MATERIAL_NONE;
                    o->object_id = id;
                    g_particleOwnerScratch[count] = node;
                    uint32_t flags = cell ? AC_OBJ_VISIBLE : 0;
                    // The LOCAL player only (resolved from CPlayerSystem). Fall back to
                    // the 0x5 range heuristic only if the id couldn't be resolved.
                    const bool isPlayer = g_localPlayerId ? (id == g_localPlayerId)
                                          : (id >= 0x50000000 && id < 0x60000000);
                    if (isPlayer) { flags |= AC_OBJ_IS_PLAYER; player = id; }
                      // The local player's RIG (own object + wielded children) by EXACT pointer
                      // identity against the client's player object -- NOT the 0x5 heuristic above.
                      // Gates the mirror's first-person exemptions: draw suppression and the
                      // near-camera translucency fade (issue #1523).
                      const bool isLocalPlayerRig =
                          AcIsLocalPlayerRig(node, U32(node + P_PARENT), playerPhys);
                      uint32_t pstate = U32(node + P_STATE);
                      // Door: the weenie's ObjectDescriptionFlag DOOR bit -- exactly what
                      // the client's own InqCollisionProfile feeds SetDoor (see the offset
                      // block above). Weenie-less statics read null; the enclosing __try
                      // guards a genuinely bad pointer.
                      uintptr_t weenie = U32(node + P_WEENIE);
                      o->weenie_class_id = weenie ? U32(weenie + WEENIE_WCID) : 0;
                      const uint32_t itemType = weenie ? U32(weenie + WEENIE_ITEMTYPE) : 0;
                      const uint32_t material = weenie ? U32(weenie + WEENIE_MATERIAL) : 0;
                      if (material > 0 && material <= 0x4Du) {
                          o->item_material_type = material;
                          o->material_flags = AC_MATERIAL_VALID;
                      }
                      if (itemType & ITEM_TYPE_CREATURE) flags |= AC_OBJ_IS_CREATURE;
                        if (weenie) {
                            // ACCWeenieObject::IsHook is exactly these two retained
                            // PublicWeenieDesc tests in the supported client. Read them
                            // directly rather than calling a native method per object/frame.
                            const bool isHook = U32(weenie + WEENIE_HOOK_TYPE) != 0u &&
                                U32(weenie + WEENIE_HOOK_ITEM_TYPES) != 0u;
                            if (isHook) {
                                flags |= AC_OBJ_HOUSE_HOOK;
                                if (g_localPlayerId != 0u &&
                                        U32(weenie + WEENIE_HOUSE_OWNER_IID) ==
                                            g_localPlayerId) {
                                    flags |= AC_OBJ_HOUSE_HOOK_OWNED;
                                }
                                // Retail makes empty hook physics ethereal and restores
                                // collision when an item occupies the hook. ObjInventory is
                                // normally null in both states, so it cannot distinguish them.
                                if ((pstate & PS_ETHEREAL) != 0u) {
                                    flags |= AC_OBJ_HOUSE_HOOK_EMPTY;
                                }
                            }
                        }
                      flags |= KindFlags(weenie, itemType, flags);
                      // Authoritative placement mobility is separate from camera collision.
                      // EDGE_SLIDE is the client physics mover state carried by players,
                      // creatures, NPCs, and projectiles. Doors are animated placements even
                      // without it. Everything else may remain a Static UE primitive, including
                      // ethereal portals that SOLID deliberately excludes.
                        if (AcIsStaticPlacementCandidate(pstate, flags)) flags |= AC_OBJ_STATIC_PLACEMENT;
                      // Static world fixture (walls, Lifestones, scenery) for camera collision:
                      // not a mover, not ethereal, not a missile, not an item; and a missile says so
                      // (ac_solid_fixture.h).
                      flags |= AcFixtureFlags(pstate, (flags & AC_OBJ_IS_ITEM) != 0u);
                    // Client-suppressed draw (draw_suppression.h): PhysicsState NODRAW/HIDDEN, or
                    // every live part parked at NODRAW_DS by an animation hook (the used monument
                    // door, issue #1416). The reader hides the mirrored actor so it vanishes when
                    // acclient's does, not when the object finally leaves the table. The part scan
                    // runs below once the part array is in hand; a part-less object relies on the
                    // object state alone. The local player's rig (own avatar + wielded items) is
                    // exempt from the PART channel ONLY: acclient's first-person self-hide parks the
                    // parts at NODRAW_DS but leaves the object state clean, so the rig stays drawn in
                    // the third-person mirror; a genuine object-state hide (@cloak = NODRAW, portal/
                    // recall out = HIDDEN) is still honored for the rig (live-verified, issue #1523).
                    // v95 child attachments (issue #1504): the parent's own CHILDLIST, only for a
                    // world-placed parent (a contained parent has no mirrored actor to re-seat on).
                    // Each child must point back at this node, so a half-updated list slot or a
                    // reparented child never publishes a stale pairing. Every read is inside the
                    // gather's __try; a record that fails validation is dropped for the frame.
                    if (cell != 0u) {
                        uintptr_t children = U32(node + P_CHILDREN);
                        if (children) {
                            const uint32_t numChildren = U16(children + CL_NUM_OBJECTS);
                            uintptr_t childObjs = U32(children + CL_OBJECTS);
                            uintptr_t childFrames = U32(children + CL_FRAMES);
                            uintptr_t childParts = U32(children + CL_PART_NUMBERS);
                            uintptr_t childLocs = U32(children + CL_LOCATION_IDS);
                            // Every SArray must have grown to cover num_objects (add_child grows all four
                            // before it bumps the count); a half-grown list mid-update, or a stale count,
                            // would otherwise read plausible garbage past an array without faulting.
                            const bool capacityOk = AcChildListCapacityCovers(numChildren,
                                U16(children + CL_OBJECTS + 4u), U16(children + CL_FRAMES + 4u),
                                U16(children + CL_PART_NUMBERS + 4u), U16(children + CL_LOCATION_IDS + 4u));
                            if (capacityOk && numChildren <= MAX_CHILDREN_PER_OBJ && childObjs && childFrames && childParts && childLocs) {
                                for (uint32_t c = 0; c < numChildren; ++c) {
                                    uintptr_t child = U32(childObjs + c * 4u);
                                    if (!child || U32(child + P_PARENT) != node) continue;
                                    const uintptr_t frame = childFrames + c * FRAME_SIZE;
                                    AcObjectAttachment rec;
                                    rec.object_id = U32(child + N_ID);
                                    rec.parent_id = id;
                                    rec.parent_part = U32(childParts + c * 4u);
                                    rec.location_id = U32(childLocs + c * 4u);
                                    rec.rotation.w = F32(frame + FRAME_QW);
                                    rec.rotation.x = F32(frame + FRAME_QX);
                                    rec.rotation.y = F32(frame + FRAME_QY);
                                    rec.rotation.z = F32(frame + FRAME_QZ);
                                    rec.origin.x = F32(frame + FRAME_ORIGIN);
                                    rec.origin.y = F32(frame + FRAME_ORIGIN + 4u);
                                    rec.origin.z = F32(frame + FRAME_ORIGIN + 8u);
                                    if (!AcAttachmentRecordValid(&rec)) continue;
                                    AcAttachmentFramePush(&g_attachmentScratch, &rec, isPlayer, &attachmentPriority);
                                }
                            }
                        }
                    }
                    uint32_t liveParts = 0, noDrawParts = 0;
                    // setup_id (model): part_array -> setup -> m_DID. Null-checked;
                    // the enclosing __try still guards a genuinely bad pointer.
                    uint32_t setup_id = 0, placement_id = 0;
                    uint32_t playbackNode = 0;
                    uintptr_t pa = U32(node + P_PARTARRAY);
                    if (pa) {
                        uintptr_t setup = U32(pa + PA_SETUP);
                        if (setup) setup_id = U32(setup + SETUP_DID);
                        {
                            uint32_t np = U32(pa + PA_NUM_PARTS);
                            uintptr_t parts = U32(pa + PA_PARTS);
                            // Part translucency (v92): the TransparentPart hook ramp. NaN or
                            // out-of-range reads count as opaque so a transient part never
                            // publishes a bogus fade.
                            uint32_t translucentParts = 0;
                            float minT = 1.0f, maxT = 0.0f;
                            if (parts && np <= MAX_PARTS_PER_OBJ) {
                                for (uint32_t p = 0; p < np; ++p) {
                                    uintptr_t part = U32(parts + p * 4);
                                    if (!part) continue;
                                    ++liveParts;
                                    if (U32(part + PART_DRAW_STATE) == PART_NODRAW_DS) ++noDrawParts;
                                    const float t = AcSanitizeTranslucency(
                                        F32(part + PART_CUR_TRANSLUCENCY));
                                    if (t > 0.0f) ++translucentParts;
                                    if (t < minT) minT = t;
                                    if (t > maxT) maxT = t;
                                }
                            }
                            // Only objects in a cell get a record: a contained object (cell_id == 0)
                            // has no mirrored actor, so a record would only spend the bounded budget.
                            // A wielded item reads its wielder's cell (a remote player's Hollow weapon).
                            // The local player's rig is capped at its steady translucency, which drops
                            // acclient's near-camera self-fade and keeps a translucent weapon it wields
                            // (AcPublishedTranslucency in draw_suppression.h, issues #1523 and #3462).
                            const float steadyT = isLocalPlayerRig ? F32(node + P_TRANSLUCENCY_ORIGINAL) : 0.0f;
                            const float publishedMin = AcPublishedTranslucency(minT, isLocalPlayerRig, steadyT);
                            const float publishedMax = AcPublishedTranslucency(maxT, isLocalPlayerRig, steadyT);
                            if (translucentParts > 0 && cell != 0 && publishedMax > 0.0f) {
                                AcTranslucencyFrame* tf = &g_translucencyScratch;
                                if (tf->count < AC_TRANSLUCENCY_MAX_OBJECTS) {
                                    AcObjectTranslucency* rec = &tf->objects[tf->count++];
                                    rec->object_id = id;
                                    rec->live_parts = liveParts;
                                    rec->translucent_parts = translucentParts;
                                    rec->min_translucency = publishedMin;
                                    rec->max_translucency = publishedMax;
                                } else {
                                    tf->flags |= AC_TRANSLUCENCY_TRUNCATED;
                                }
                            }
                        }
                        // Ground-truth light lifecycle: CPartArray_InitLights creates this
                        // LIGHTLIST and registers it in the owner cell; DestroyLights removes
                        // and nulls it. SetLightHook drives those two paths. PhysicsState bit
                        // 0x800 normally agrees but the pointer is the actual render state.
                        if (U32(pa + PA_LIGHTS)) flags |= AC_OBJ_LIGHTS_ACTIVE;
                        placement_id = U32(pa + PA_SEQ_PLACEMENT_ID);
                        // Exact client playback, independent of CMotionInterp intent. Validate every
                        // dereference and all scalar ranges before setting AC_PLAYBACK_VALID; a bad or
                        // transient node publishes flags=0 and readers retain the safe legacy path.
                        uintptr_t seq = pa + PA_SEQUENCE;
                        uintptr_t curNode = U32(seq + SEQ_CURR_ANIM);
                        if (curNode) {
                            uintptr_t rawAnim = U32(curNode + NODE_ANIMATION);
                            if (rawAnim) {
                                uint32_t did = U32(rawAnim + ANIMATION_DID);
                                uint32_t numFrames = U32(rawAnim + ANIMATION_NUM_FRAMES);
                                double frame = *reinterpret_cast<double*>(seq + SEQ_FRAME_NUMBER);
                                float rate = F32(curNode + NODE_FRAMERATE);
                                int32_t low = *reinterpret_cast<int32_t*>(curNode + NODE_LOW_FRAME);
                                int32_t high = *reinterpret_cast<int32_t*>(curNode + NODE_HIGH_FRAME);
                                if ((did >> 24) == 0x03 && numFrames > 0 && numFrames < 100000
                                    && _finite(frame) && frame > -100000.0 && frame < 100000.0
                                    && _finite(rate) && fabsf(rate) < 10000.0f
                                    && low >= 0 && high >= low && static_cast<uint32_t>(high) < numFrames
                                    && floor(frame) >= low && floor(frame) <= high) {
                                    o->playback_anim_id = did;
                                    o->playback_frame = static_cast<float>(frame);
                                    o->playback_framerate = rate;
                                    o->playback_low_frame = low;
                                    o->playback_high_frame = high;
                                    o->playback_flags = AC_PLAYBACK_VALID;
                                    if (U32(seq + SEQ_FIRST_CYCLIC) == static_cast<uint32_t>(curNode))
                                        o->playback_flags |= AC_PLAYBACK_CYCLIC;
                                    playbackNode = static_cast<uint32_t>(curNode);
                                }
                            }
                        }
                        // Part records: live composed GfxObj DID vs the CSetup default
                        // per slot. Emit differing slots plus player provenance-only
                        // defaults (the applied AnimPartChange set is ~17 per humanoid).
                        if (setup) {
                            uint32_t np = U32(pa + PA_NUM_PARTS);
                            uintptr_t parts = U32(pa + PA_PARTS);
                            uint32_t sn = U32(setup + SETUP_NUM_PARTS);
                            uintptr_t defs = U32(setup + SETUP_PARTS);
                            if (parts && defs && np == sn && np <= MAX_PARTS_PER_OBJ) {
                                for (uint32_t p = 0; p < np; ++p) {
                                    uintptr_t part = U32(parts + p * 4);
                                    if (!part) continue;
                                    uintptr_t gfx = AcPartIdentity::AppliedGfxObj(static_cast<uint32_t>(part), U32);
                                    uintptr_t surfGfx = AcPartIdentity::SurfaceGfxObj(static_cast<uint32_t>(part), U32);
                                    if (!gfx || !surfGfx) continue;
                                    uint32_t liveDid = U32(gfx + GFXOBJ_DID);
                                    uint32_t defDid = U32(defs + p * 4);
                                    // Part identity is the applied GfxObj, never the distance LOD (part_identity.h,
                                    // #4601). Applied TextureChanges: diff the COMPOSED surfaces against those of the
                                    // slot they were copied from; one AcTextureOverride per difference (pre-injection too).
                                    uint32_t nSurf = U32(surfGfx + GFXOBJ_NUM_SURFACES);
                                    uintptr_t defSurfs = U32(surfGfx + GFXOBJ_SURFACES);
                                    uintptr_t curSurfs = U32(part + PART_SURFACES);
                                    if (defSurfs && curSurfs && nSurf > 0 && nSurf <= MAX_SURFACES_PER_PART) {
                                        for (uint32_t s = 0; s < nSurf; ++s) {
                                            uintptr_t defS = U32(defSurfs + s * 4);
                                            uintptr_t curS = U32(curSurfs + s * 4);
                                            if (!defS || !curS || defS == curS) continue;
                                            uint32_t defTex = U32(defS + SURFACE_TEX_DID);
                                            uint32_t curTex = U32(curS + SURFACE_TEX_DID);
                                            if (defTex == curTex) continue;
                                            if ((defTex >> 24) != 0x05 || (curTex >> 24) != 0x05) continue;
                                            if (texCount >= AC_BRIDGE_MAX_OVERRIDES) { texTrunc = 1; break; }
                                            g_texScratch[texCount].object_id = id;
                                            g_texScratch[texCount].old_tex = defTex;
                                            g_texScratch[texCount].new_tex = curTex;
                                            ++texCount;
                                        }
                                    }
                                    // Palette shift: a non-null shiftPal is this part's composed
                                    // (SubPalette-recolored) palette. Dedup by clone pointer --
                                    // a character shares ONE clone across its skin parts, so the
                                    // 2048-color copy runs once per distinct clone per frame.
                                    uintptr_t shiftPal = U32(part + PART_SHIFTPAL);
                                    if (shiftPal) {
                                        uint32_t palIdx = 0xFFFFFFFFu;
                                        for (uint32_t k = 0; k < palCount; ++k) {
                                            if (g_palPtrs[k] == shiftPal) { palIdx = k; break; }
                                        }
                                        if (palIdx == 0xFFFFFFFFu) {
                                            uint32_t nCol = U32(shiftPal + PALETTE_NUM_COLORS);
                                            uintptr_t colors = U32(shiftPal + PALETTE_COLORS);
                                            if (colors && nCol > 0 && nCol <= AC_PALETTE_MAX_COLORS) {
                                                if (palCount >= AC_BRIDGE_MAX_PALETTES) { palTrunc = 1; }
                                                else {
                                                    AcPalette* pal = &g_palScratch[palCount];
                                                    pal->base_did = U32(shiftPal + PALETTE_DID);
                                                    pal->num_colors = nCol;
                                                    for (uint32_t c = 0; c < nCol; ++c)
                                                        pal->colors[c] = U32(colors + c * 4);
                                                    g_palPtrs[palCount] = shiftPal;
                                                    palIdx = palCount++;
                                                }
                                            }
                                        }
                                        if (palIdx != 0xFFFFFFFFu) {
                                            if (shiftCount >= AC_BRIDGE_MAX_PAL_SHIFTS) { palTrunc = 1; }
                                            else {
                                                g_shiftScratch[shiftCount].object_id = id;
                                                g_shiftScratch[shiftCount].part_index = p;
                                                g_shiftScratch[shiftCount].palette_index = palIdx;
                                                ++shiftCount;
                                            }
                                        }
                                    }
                                    if ((liveDid >> 24) != 0x01) continue;
                                    uint32_t sourceItemId = 0;
                                    uint32_t sourceMaterial = 0;
                                    uint32_t sourceFlags = AC_PART_SOURCE_NONE;
                                    if (isPlayer) {
                                        AcResolvePartMaterialSource(
                                            materialSources, materialSourceCount, p,
                                            &sourceItemId, &sourceMaterial, &sourceFlags);
                                    }
                                    // A provenance-only record with the default GfxObj is intentional:
                                    // texture/palette-only clothing still needs its source MaterialType.
                                    if (!AcShouldPublishPartSource(liveDid, defDid, sourceFlags)) continue;
                                    if (swapCount >= AC_BRIDGE_MAX_PART_SWAPS) { swapTrunc = 1; break; }
                                    g_swapScratch[swapCount].object_id = id;
                                    g_swapScratch[swapCount].part_index = p;
                                    g_swapScratch[swapCount].gfx_did = AcPartIdentity::PublishedDid(static_cast<uint32_t>(part), liveDid, defDid, U32);
                                    g_swapScratch[swapCount].source_item_id = sourceItemId;
                                    g_swapScratch[swapCount].source_material_type = sourceMaterial;
                                    g_swapScratch[swapCount].source_flags = sourceFlags;
                                    ++swapCount;
                                }
                            }
                        }
                    }
                    // The suppression exemption uses the exact local-player rig (own object +
                    // wielded children), never the broad 0x5xxxxxxx heuristic in isPlayer: that
                    // fallback would exempt remote players from NODRAW/HIDDEN while unresolved.
                    if (AcIsDrawSuppressed(pstate, liveParts, noDrawParts,
                                           isLocalPlayerRig)) flags |= AC_OBJ_NODRAW;
                    o->flags = flags;
                    o->setup_id = setup_id;
                    o->placement_id = placement_id;
                    o->cell_id = cell;
                    o->origin.x = F32(node + P_ORIGIN);
                    o->origin.y = F32(node + P_ORIGIN + 4);
                    o->origin.z = F32(node + P_ORIGIN + 8);
                    o->rotation.w = F32(node + P_QUAT);
                    o->rotation.x = F32(node + P_QUAT + 4);
                    o->rotation.y = F32(node + P_QUAT + 8);
                    o->rotation.z = F32(node + P_QUAT + 12);
                    o->velocity.x = o->velocity.y = o->velocity.z = 0.0f;
                    // Current motion as a MotionTable cycle key (stance<<16 | command&0xFFFFF),
                    // for gameplay intent diagnostics; raw playback drives the rendered pose.
                    // Most objects are static (null movement_manager) -> 0. Validate
                    // the CMotionInterp self-references THIS object before trusting its fields.
                    uint32_t anim = 0;
                    float animSpeed = 0.0f;
                    uint32_t auxCmds = 0;
                    float sideSpeed = 0.0f, turnSpeed = 0.0f;
                    uintptr_t mm = U32(node + P_MOVEMENT_MGR);
                    if (mm) {
                        uintptr_t mi = U32(mm + MM_MINTERP);
                        if (mi && U32(mi + MI_PHYSOBJ) == (uint32_t)node) {
                            uint32_t style = U32(mi + MI_STYLE);
                            uint32_t fwd   = U32(mi + MI_FORWARD);
                            anim = (style << 16) | (fwd & 0xFFFFF);
                            // forward_speed = animation play-rate factor + direction sign
                            // (~1.0 walk, ~2.0 run, negative = backward). Intent diagnostics only.
                            animSpeed = F32(mi + MI_FWD_SPEED);
                            // In-place turn/strafe channel (v14): interpreted sidestep/turn.
                            // The client normalizes left to the RIGHT command at negative
                            // speed, so the UE side keys the 0xF/0xD cycles off the speeds.
                            // LIVE-VERIFIED 2026-07-03 (ac_motion_probe vs driven input): the
                            // COMMAND words pulse 0x6500000F/0x6500000D while active and clear
                            // to 0 at rest, but the SPEED floats are persistent magnitudes --
                            // they idle at 1.0 and keep their last value after release. The
                            // published contract is "0 = inactive", so gate each speed on its
                            // command word; without the gate every idle creature strafes in UE.
                            uint32_t sideCmd = U32(mi + MI_SIDE_CMD);
                            uint32_t turnCmd = U32(mi + MI_TURN_CMD);
                            auxCmds = ((sideCmd & 0xFFFFu) << 16) | (turnCmd & 0xFFFFu);
                            sideSpeed = sideCmd ? F32(mi + MI_SIDE_SPEED) : 0.0f;
                            turnSpeed = turnCmd ? F32(mi + MI_TURN_SPEED) : 0.0f;
                        }
                    }
                    o->anim_state = anim;
                    o->anim_speed = animSpeed;
                    o->aux_cmds   = auxCmds;
                    o->side_speed = sideSpeed;
                    o->turn_speed = turnSpeed;
                    o->action_seq = 0; // deprecated ABI slot; semantic replay retired
                    o->playback_seq = 0; // set by ComputePlaybackSeq after the gather
                    g_playbackNodeScratch[count] = playbackNode;
                    o->scale = F32(node + P_SCALE);
                    ++count;
                    node = *reinterpret_cast<uintptr_t*>(node + N_NEXT);
                }
            }
            *outPlayer = player;
            *outSwapCount = swapCount;
            *outSwapTrunc = swapTrunc;
            *outTexCount = texCount;
            *outTexTrunc = texTrunc;
            *outShiftCount = shiftCount;
            *outPalCount = palCount;
            *outPalTrunc = palTrunc;
            return (int)count;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return -1; // transient bad read -- caller skips this frame
        }
      }

    void CapturePhysicsShadowFrame(const AcBridgeFrame& frame, const AcPhysicsShadowFrameStamp& stamp) {
        const bool startup = stamp.startup_request && frame.header.player_object_id &&
            frame.header.object_count && !(frame.header.flags & AC_FRAME_TRUNCATED);
        // Keep diagnostic read faults outside the ordinary world publisher.
        __try {
            for (uint32_t index = 0; index < frame.header.object_count; ++index) {
                GatherPhysicsShadowObject(g_physicsShadowScratch[index], frame.objects[index],
                                          g_particleOwnerScratch[index]);
                if (startup) {
                    const AcObject& object = frame.objects[index];
                    const uintptr_t physics = g_particleOwnerScratch[index];
                    const uintptr_t targetManager = U32(physics + P_TARGET_MANAGER);
                    auto& row = g_physicsStartupScratch[index];
                    row = {};
                    row.v3 = {
                        g_physicsShadowScratch[index],
                        *reinterpret_cast<const double*>(physics + P_UPDATE_TIME),
                        object.playback_framerate, object.playback_low_frame, object.playback_high_frame, 0};
                    if (targetManager) {
                        row.target_last_check_time = *reinterpret_cast<const double*>(targetManager + TARGET_LAST_CHECK_TIME);
                        row.target_clock_flags = AC_PHYSICS_SHADOW_TARGET_CLOCK_PRESENT;
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return;
        }
        AcBridge_PhysicsShadowFrame(stamp, frame.header.frame_index, frame.header.player_object_id,
                                    frame.header.flags, g_physicsShadowScratch, frame.header.object_count,
                                    startup ? g_physicsStartupScratch : nullptr);
    }
  }

  namespace {
      void ComputeStaticPlacement(int count)
      {
          const ULONGLONG NowMs = GetTickCount64();
          const uint64_t Generation = ++g_placementGeneration;
          for (int i = 0; i < count; ++i)
          {
              AcObject& Obj = g_scratch[i];
              if (!(Obj.flags & AC_OBJ_STATIC_PLACEMENT))
              {
                  g_placementStability.erase(Obj.object_id);
                  continue;
              }

              PlacementStability& Last = g_placementStability[Obj.object_id];
              Last.seenGeneration = Generation;
            if (!Last.sample.Observe(Obj, NowMs))
              {
                  Obj.flags &= ~AC_OBJ_STATIC_PLACEMENT;
              }
          }

          for (auto It = g_placementStability.begin(); It != g_placementStability.end(); )
          {
              if (It->second.seenGeneration != Generation)
              {
                  It = g_placementStability.erase(It);
              }
              else
              {
                  ++It;
              }
          }
      }
  }

  namespace {
    // Observed raw-node generation. Pointers stay process-local; missing snapshots can
    // hide same-allocation restarts, so this is not a count of retail animation events.
    void ComputePlaybackSeq(int count) {
        static AcPlaybackRegistry Registry;
        for (int i = 0; i < count; ++i) {
            AcObject& Object = g_scratch[i];
            Object.playback_seq = Registry.Observe(Object.object_id, g_playbackNodeScratch[i],
                Object.playback_frame, Object.playback_framerate,
                Object.playback_low_frame, Object.playback_high_frame,
                (Object.playback_flags & AC_PLAYBACK_CYCLIC) != 0);
        }
        Registry.FinishFrame();
    }
  }
}  // namespace ObjectWalkPrivate

int AcBridge_ReadWeenieName(uint32_t iid, uint32_t nameType, uint32_t* itemType,
                            char* name, uint32_t nameCap) {
    using namespace ObjectWalkPrivate;
    if (itemType) *itemType = 0;
    if (name && nameCap) name[0] = 0;
    if (!iid) return AC_WEENIE_READ_NO_WEENIE;
    HMODULE module = AcClientModule();
    if (!module) return AC_WEENIE_READ_NO_WEENIE;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    __try {
        uintptr_t objMaint = U32(base + COBJECTMAINT_RVA);
        uintptr_t weenie = objMaint ? WeenieLookup(objMaint, iid) : 0;
        if (!weenie) return AC_WEENIE_READ_NO_WEENIE;
        if (itemType) *itemType = U32(weenie + WEENIE_ITEMTYPE);
        if (name && nameCap) {
            // The getter returns one shared static buffer that the next call overwrites; copy now.
            GetObjNameFn getName = reinterpret_cast<GetObjNameFn>(base + GETOBJECTNAME_RVA);
            const char* src = getName(reinterpret_cast<void*>(weenie), nameType, 0);
            if (src) {
                uint32_t i = 0;
                for (; i < nameCap - 1; ++i) {
                    char c = src[i];
                    if (!c) break;
                    name[i] = c;
                }
                name[i] = 0;
            }
        }
        return AC_WEENIE_READ_OK;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (itemType) *itemType = 0;
        if (name && nameCap) name[0] = 0;
        return AC_WEENIE_READ_FAULTED;
    }
}

bool AcBridge_ReadWeenieStack(uint32_t iid, uint32_t* stackSize, uint32_t* maxStackSize) {
    using namespace ObjectWalkPrivate;
    if (stackSize) *stackSize = 0;
    if (maxStackSize) *maxStackSize = 0;
    if (!iid) return false;
    HMODULE module = AcClientModule();
    if (!module) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    __try {
        uintptr_t objMaint = U32(base + COBJECTMAINT_RVA);
        uintptr_t weenie = objMaint ? WeenieLookup(objMaint, iid) : 0;
        if (!weenie) return false;
        if (stackSize) *stackSize = U32(weenie + WEENIE_STACK_SIZE);
        if (maxStackSize) *maxStackSize = U32(weenie + WEENIE_MAX_STACK_SIZE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (stackSize) *stackSize = 0;
        if (maxStackSize) *maxStackSize = 0;
        return false;
    }
}

bool AcBridge_ReadWeenieIcons(uint32_t iid, uint32_t* icon, uint32_t* underlay, uint32_t* overlay) {
    using namespace ObjectWalkPrivate;
    *icon = *underlay = *overlay = 0;
    if (!iid) return false;
    HMODULE module = AcClientModule();
    if (!module) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    __try {
        uintptr_t objMaint = U32(base + COBJECTMAINT_RVA);
        uintptr_t weenie = objMaint ? WeenieLookup(objMaint, iid) : 0;
        if (!weenie) return false;
        *icon = U32(weenie + WEENIE_ICON);
        *underlay = U32(weenie + WEENIE_ICON_UNDERLAY);
        *overlay = U32(weenie + WEENIE_ICON_OVERLAY);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *icon = *underlay = *overlay = 0;
        return false;
    }
}

bool AcBridge_ReadWeenieBitfield(uint32_t iid, uint32_t* bitfield) {
    using namespace ObjectWalkPrivate;
    *bitfield = 0;
    if (!iid) return false;
    HMODULE module = AcClientModule();
    if (!module) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    __try {
        uintptr_t objMaint = U32(base + COBJECTMAINT_RVA);
        uintptr_t weenie = objMaint ? WeenieLookup(objMaint, iid) : 0;
        if (!weenie) return false;
        *bitfield = U32(weenie + WEENIE_BITFIELD);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *bitfield = 0;
        return false;
    }
}

bool AcBridge_ReadWeenieCapacity(uint32_t iid, int32_t* items, int32_t* containers) {
    using namespace ObjectWalkPrivate;
    *items = 0;
    *containers = 0;
    if (!iid) return false;
    HMODULE module = AcClientModule();
    if (!module) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    __try {
        uintptr_t objMaint = U32(base + COBJECTMAINT_RVA);
        uintptr_t weenie = objMaint ? WeenieLookup(objMaint, iid) : 0;
        if (!weenie) return false;
        *items = static_cast<int32_t>(U32(weenie + WEENIE_ITEMS_CAP));
        *containers = static_cast<int32_t>(U32(weenie + WEENIE_CONTAINERS_CAP));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *items = 0;
        *containers = 0;
        return false;
    }
}

bool AcBridge_ReadWeenieEquip(uint32_t iid, uint32_t* validLocations, int32_t* ammoType) {
    using namespace ObjectWalkPrivate;
    *validLocations = 0;
    *ammoType = 0;
    if (!iid) return false;
    HMODULE module = AcClientModule();
    if (!module) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    __try {
        uintptr_t objMaint = U32(base + COBJECTMAINT_RVA);
        uintptr_t weenie = objMaint ? WeenieLookup(objMaint, iid) : 0;
        if (!weenie) return false;
        *validLocations = U32(weenie + WEENIE_VALID_LOCS);
        *ammoType = static_cast<int32_t>(U32(weenie + WEENIE_AMMO_TYPE));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *validLocations = 0;
        *ammoType = 0;
        return false;
    }
}

bool AcBridge_ReadWeenieIsHook(uint32_t iid, bool* faulted) {
    using namespace ObjectWalkPrivate;
    *faulted = false;
    if (!iid) return false;
    HMODULE module = AcClientModule();
    if (!module) return false;
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    __try {
        uintptr_t objMaint = U32(base + COBJECTMAINT_RVA);
        uintptr_t weenie = objMaint ? WeenieLookup(objMaint, iid) : 0;
        return weenie && U32(weenie + WEENIE_HOOK_TYPE) != 0 && U32(weenie + WEENIE_HOOK_ITEM_TYPES) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *faulted = true;
        return false;
    }
}

bool AcBridge_ReadWeenieIdentity(uint32_t iid, uint32_t* itemType,
                                 char* name, uint32_t nameCap) {
    return AcBridge_ReadWeenieName(iid, 0u, itemType, name, nameCap) == AC_WEENIE_READ_OK;
}

uint64_t AcBridge_CurrentFrameIndex() { return ObjectWalkPrivate::g_frame; }

bool AcBridge_ReadObjectPosition(uint32_t iid, uint32_t* outCell, AcVec3* outOrigin) {
    using namespace ObjectWalkPrivate;
    *outCell = 0;
    *outOrigin = AcVec3{};
    if (!iid || !g_objMaintGlobal) return false;
    __try {
        uintptr_t objMaint = *g_objMaintGlobal;
        if (!objMaint) return false;
        uintptr_t hb = objMaint + OBJMAINT_TABLE;
        uint32_t ts = U32(hb + HB_SIZE);
        if (ts == 0 || ts > 65536 || (ts & (ts - 1)) != 0 || U32(hb + HB_MASK) != ts - 1) return false;
        uintptr_t* buckets = *reinterpret_cast<uintptr_t**>(hb + HB_BUCKETS);
        if (!buckets) return false;
        // The whole table, as the walk does (the bucket hash is not pinned): this runs a few times a cast.
        for (uint32_t i = 0; i < ts; ++i) {
            uintptr_t node = buckets[i];
            uint32_t guard = 0;
            while (node && guard++ < 2000) {
                if (U32(node + N_ID) == iid) {
                    *outCell = U32(node + P_CELL);
                    outOrigin->x = *reinterpret_cast<float*>(node + P_ORIGIN);
                    outOrigin->y = *reinterpret_cast<float*>(node + P_ORIGIN + 4);
                    outOrigin->z = *reinterpret_cast<float*>(node + P_ORIGIN + 8);
                    return *outCell != 0;
                }
                node = U32(node + N_NEXT);
            }
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *outCell = 0;
        return false;
    }
}

const AcObject* AcBridge_LastGatheredObjects(uint32_t* outCount) {
    using namespace ObjectWalkPrivate;
    *outCount = g_lastGatheredCount;
    return g_lastGatheredCount ? g_scratch : nullptr;
}

void AcBridge_PublishFrame(AcBridgeShared* shared) {
    using namespace ObjectWalkPrivate;
    if (!shared) return;
    if (!g_objMaintGlobal) {
        HMODULE base = AcClientModule();
        if (!base) return;
        g_objMaintGlobal = reinterpret_cast<uintptr_t*>(
            reinterpret_cast<uintptr_t>(base) + COBJECTMAINT_RVA);
    }

    // Resolve the local player id (stable across a session; re-resolve handles
    // re-login). Keep the last good value if a transient read fails.
    uint32_t lid = ReadLocalPlayerId();
    if (lid) g_localPlayerId = lid;

    uint32_t player = 0, swapCount = 0, texCount = 0, shiftCount = 0, palCount = 0;
    int swapTrunc = 0, texTrunc = 0, palTrunc = 0;
    AcPhysicsShadowFrameStamp physicsStamp{};
    const bool bCapturePhysics = AcBridge_StampPhysicsShadowFrame(physicsStamp);
    int count = GatherObjects(&player, &swapCount, &swapTrunc, &texCount, &texTrunc,
                              &shiftCount, &palCount, &palTrunc);
    // v129: a faulted gather may have overwritten part of g_scratch, so it offers nothing until the next.
    g_lastGatheredCount = count < 0 ? 0u : static_cast<uint32_t>(count);
    if (count < 0) return; // gather faulted; leave the last good frame published

      ComputePlaybackSeq(count);
	  // Refine the client physics candidate with observed transform stability. This runs
	  // outside the SEH gather because it owns an unordered_map and may unwind.
	  ComputeStaticPlacement(count);

    // Gather the camera from SmartBox.viewer (self-guarded). Done BEFORE the publish
    // window so no faultable read sits between begin/end. AcCamera{} has mode 0, which
    // the UE side treats as "no camera yet" and skips. Gather into a temporary and adopt it
    // only on a clean success: GatherCamera writes field-by-field and sets mode before its last
    // read, so a mid-write fault would otherwise leave cam.mode==1 with partial fields. Zero-init
    // (mode 0) stands on any fault.
    const uintptr_t base = reinterpret_cast<uintptr_t>(g_objMaintGlobal) - COBJECTMAINT_RVA;
    AcCamera cam{};
    { AcCamera gathered{}; if (GatherCamera(base, &gathered)) cam = gathered; }

    // Gather the live lighting state (sun/ambient/game clock) the same way --
    // self-guarded, before the publish window. Zero flags = invalid (UE falls
    // back to its fixed daylight rig).
    AcLighting lighting{};
    GatherLighting(base, &lighting);

    // Native radar semantic frame (v32, ADR 0013 R1/R3). Capture on this render
    // thread before the publish window; invalid/faulted state stays zero/INVALID.
    AcRadarFrame radar{};
    AcBridge_CaptureRadar(&radar);

    // Client-authored weather (v40, ADR 0015), gathered from the live-verified
    // RegionDesc/SkyDesc state. Invalid layouts remain an explicit zero snapshot.
    AcWeather weather{};
    GatherWeather(base, &weather);

    // Client-authored celestial bodies (v94, issue #1437): sun/moons read from the
    // same live GameSky array. Invalid layouts remain an explicit zero snapshot.
    AcSky sky{};
    AcOriginalViewSky skyBackground{};
    AcOriginalViewSkyParticleFrame skyParticles{};
    GatherSky(base, &sky, skyBackground, skyParticles);

    // Gather this frame's texture-map overrides for the live object set (and prune
    // the registry of despawned objects). Done BEFORE the publish window -- it takes
    // the override lock and touches only our scratch, never faultable game memory.
    for (int i = 0; i < count; ++i) g_idScratch[i] = g_scratch[i].object_id;
    int ovrTrunc = 0;
    uint32_t ovrCount = AcBridge_GatherOverrides(g_idScratch, (uint32_t)count,
                                                 g_ovrScratch, AC_BRIDGE_MAX_OVERRIDES, &ovrTrunc);

    // Merge the walk-synthesized overrides (composed-vs-default surface diff; covers
    // PRE-INJECTION customizations the SetTextureMap hook never saw) ahead of the
    // hook-captured set. The synthesized diff is ground truth for the CURRENT state and
    // its old_tex is always the dat OrigTextureId (the key UE maps slots by), so on a
    // (object, old_tex) collision the synthesized entry wins and the hook one is dropped
    // (a hook entry whose old_tex is a previous override's new_tex can't be applied by
    // the reader anyway). std:: is fine here -- outside the SEH gather.
    {
        std::unordered_set<uint64_t> seenKeys;
        seenKeys.reserve(texCount * 2 + 16);
        uint32_t merged = 0;
        // Synthesized first...
        static AcTextureOverride s_mergeScratch[AC_BRIDGE_MAX_OVERRIDES];
        for (uint32_t i = 0; i < texCount && merged < AC_BRIDGE_MAX_OVERRIDES; ++i) {
            const AcTextureOverride& t = g_texScratch[i];
            seenKeys.insert(((uint64_t)t.object_id << 32) | t.old_tex);
            s_mergeScratch[merged++] = t;
        }
        // ...then hook-captured entries not superseded by a synthesized one.
        for (uint32_t i = 0; i < ovrCount; ++i) {
            const AcTextureOverride& t = g_ovrScratch[i];
            if (seenKeys.count(((uint64_t)t.object_id << 32) | t.old_tex)) continue;
            if (merged >= AC_BRIDGE_MAX_OVERRIDES) { ovrTrunc = 1; break; }
            s_mergeScratch[merged++] = t;
        }
        memcpy(g_ovrScratch, s_mergeScratch, (size_t)merged * sizeof(AcTextureOverride));
        ovrCount = merged;
        if (texTrunc) ovrTrunc = 1;
    }

    const uint32_t playerEpoch = UpdateInventoryPlayerEpoch(player);
    AcMapPlayerSnapshot mapPlayer{};
    GatherMapPlayer(shared, base, player, playerEpoch, g_frame + 1u, &mapPlayer);

    // #1439 / ADR 0044: with the world draw skipped, nothing refreshes the viewer distance the
    // client's emitters gate on or the landcell visibility ShouldDrawParticles reads, so new
    // emitters never emit. Supply both from the pointers this walk just validated, before the
    // census below reads the same fields. A no-op in RENDER (the draw owns them again), and
    // gated on the camera gather above having validated the SmartBox anchors this iteration
    // (cam.mode == 1): the substitute copies from that same SmartBox viewer and must not act
    // on a readable-but-wrong pointer SEH would never catch.
    const bool simViewSubstitute =
        cam.mode == 1 && (AcBridge_RenderBypassSimOnly() || AcBridge_RenderBypassWorldSkip());
    if (simViewSubstitute &&
        AcBridge_SimViewSubstituteTick(base, g_particleOwnerScratch, static_cast<uint32_t>(count))) {
        // #1440: the tick's update_viewer advanced SmartBox.viewer, but the `cam` published below
        // was snapshotted before it. Re-read the camera into a temporary and adopt it only on a
        // clean gather, so the frame carries the fresh pose without ever publishing a torn one:
        // GatherCamera writes field-by-field and a mid-write fault would leave a mix. Only reached
        // when the tick reports the camera coherent (advance + copy both landed).
        AcCamera fresh{};
        if (GatherCamera(base, &fresh)) cam = fresh;
    }

    // Publish: no faultable reads between begin and end, so the seqlock is
    // always balanced (the copies below can't fault -- scratch + shared are ours).
    AcBridge_GatherParticleFrame(base, g_particleOwnerScratch, g_scratch,
        static_cast<uint32_t>(count), player != 0, &g_particleScratch,
        &g_particleVisualScratch, &shared->particle_events);
    AcBridge_GatherParticleCells(base, g_particleScratch.epoch,
        (g_particleScratch.flags & AC_PARTICLE_FRAME_READY) != 0, player != 0, &g_particleCellScratch);
    // v128 nameplate roster (#2340): creatures from this walk with the client's relation. Render
    // thread, before the publish window; self-guarded per entry.
    static AcNameplateFrame nameplates;
    AcBridge_CaptureNameplates(base, g_particleOwnerScratch, g_scratch,
        static_cast<uint32_t>(count), player != 0, &nameplates);
    static AcAnimationPartFrame animationParts;
    AcBridge_GatherAnimationParts(g_particleOwnerScratch, g_scratch,
        static_cast<uint32_t>(count), g_frame + 1u, &animationParts);
    const uint32_t textureDetail = player != 0 ? GatherObjectTextureDetail(base) : 0u;
    static AcOriginalViewEntityFrame originalViewEntities;
    static AcOriginalViewActorRoomFrame originalViewActorRooms;
    originalViewEntities.fog = player != 0 ? GatherOriginalViewEntityFog(base) : AcOriginalViewEntityFog{};
    AcBridge_GatherOriginalViewEntities(g_particleOwnerScratch, g_scratch,
        static_cast<uint32_t>(count), g_frame + 1u, player, g_attachmentScratch,
        originalViewEntities, originalViewActorRooms);
    AcBridgeFrame* f = AcBridge_WriterBack(shared);
    AcBridge_PublishBegin(f);
    f->header.object_count = (uint32_t)count;
    f->header.player_object_id = player;
    uint32_t flags = textureDetail;
    if (count >= (int)AC_BRIDGE_MAX_OBJECTS) flags |= AC_FRAME_TRUNCATED;
    if (player != 0) flags |= AC_FRAME_IN_WORLD; // local player present => in-world
    if (ovrTrunc) flags |= AC_FRAME_OVERRIDES_TRUNCATED;
    if (swapTrunc) flags |= AC_FRAME_PART_SWAPS_TRUNCATED;
    if (palTrunc) flags |= AC_FRAME_PALETTES_TRUNCATED;
    f->header.flags = flags;
    f->header.frame_index = ++g_frame;
    f->header.camera = cam; // SmartBox.viewer (mode 1), or zero-init (mode 0) if unread
    f->header.lighting = lighting; // live sun/ambient/clock, or zero-init (flags 0)
    f->header.override_count = ovrCount;
    f->header.part_swap_count = swapCount;
    f->header.pal_shift_count = shiftCount;
    f->header.palette_count = palCount;
    memcpy(f->objects, g_scratch, (size_t)count * sizeof(AcObject));
    memcpy(f->overrides, g_ovrScratch, (size_t)ovrCount * sizeof(AcTextureOverride));
    memcpy(f->part_swaps, g_swapScratch, (size_t)swapCount * sizeof(AcPartSwap));
    memcpy(f->pal_shifts, g_shiftScratch, (size_t)shiftCount * sizeof(AcPalShift));
    memcpy(f->palettes, g_palScratch, (size_t)palCount * sizeof(AcPalette));
    f->radar = radar;
    f->weather = weather;
    f->sky = sky;
    f->particles = g_particleScratch;
    f->particle_visuals = g_particleVisualScratch;
    f->particle_cells = g_particleCellScratch;
    AcAnimationPartFrame& publishedParts = shared->animation_parts[f - shared->buffers];
    memcpy(&publishedParts, &animationParts, offsetof(AcAnimationPartFrame, ranges));
    memcpy(publishedParts.ranges, animationParts.ranges, count * sizeof(AcAnimationPartRange));
    memcpy(publishedParts.poses, animationParts.poses, animationParts.pose_count * sizeof(AcAnimationPartPose));
    // v92 part translucency rides the same buffer/seqlock; frame_index pairs it with the frame.
    AcTranslucencyFrame& publishedTranslucency = shared->translucency[f - shared->buffers];
    g_translucencyScratch.frame_index = f->header.frame_index;
    memcpy(&publishedTranslucency, &g_translucencyScratch, offsetof(AcTranslucencyFrame, objects));
    memcpy(publishedTranslucency.objects, g_translucencyScratch.objects,
        g_translucencyScratch.count * sizeof(AcObjectTranslucency));
    // v95 child attachments ride the same buffer/seqlock; frame_index pairs them with the frame.
    AcAttachmentFrame& publishedAttachments = shared->attachments[f - shared->buffers];
    g_attachmentScratch.frame_index = f->header.frame_index;
    memcpy(&publishedAttachments, &g_attachmentScratch, offsetof(AcAttachmentFrame, records));
    memcpy(publishedAttachments.records, g_attachmentScratch.records,
        g_attachmentScratch.count * sizeof(AcObjectAttachment));
    // v128 nameplate roster rides the same buffer/seqlock; frame_index pairs it with the frame.
    AcNameplateFrame& publishedNameplates = shared->nameplates[f - shared->buffers];
    nameplates.frame_index = f->header.frame_index;
    memcpy(&publishedNameplates, &nameplates,
        offsetof(AcNameplateFrame, entries) + nameplates.count * sizeof(AcNameplateEntry));
    skyBackground.frame_index = f->header.frame_index;
    shared->original_view_landscape_radius = AcBridge_ClientPerformanceReadLandscapeRadius();
    shared->original_view_sky[f - shared->buffers] = skyBackground;
    skyParticles.frame_index = f->header.frame_index;
    memcpy(&shared->original_view_sky_particles[f - shared->buffers], &skyParticles,
        offsetof(AcOriginalViewSkyParticleFrame, parts) + skyParticles.count * sizeof(AcOriginalViewSkyParticle));
    AcOriginalViewEntityFrame& publishedEntities = shared->original_view_entities[f - shared->buffers];
    memcpy(&publishedEntities, &originalViewEntities, offsetof(AcOriginalViewEntityFrame, parts));
    memcpy(publishedEntities.parts, originalViewEntities.parts,
        originalViewEntities.part_count * sizeof(AcOriginalViewEntityPart));
    memcpy(publishedEntities.textures, originalViewEntities.textures,
        originalViewEntities.texture_count * sizeof(AcOriginalViewEntityTexture));
    publishedEntities.fog = originalViewEntities.fog;
    publishedEntities.door_room_count = originalViewEntities.door_room_count;
    publishedEntities._reserved = 0;
    memcpy(publishedEntities.door_rooms, originalViewEntities.door_rooms,
        originalViewEntities.door_room_count * sizeof(AcOriginalViewDoorRoom));
    memcpy(&shared->original_view_actor_rooms[f - shared->buffers], &originalViewActorRooms,
        offsetof(AcOriginalViewActorRoomFrame, rooms) + originalViewActorRooms.count * sizeof(AcOriginalViewActorRoom));
    AcBridge_PublishEnd(shared, f);
    if (bCapturePhysics) {
        CapturePhysicsShadowFrame(*f, physicsStamp);
    }
    PublishMapPlayer(shared, &mapPlayer);

    // Player inventory channel (v22): gather + publish-on-change. Self-guarded;
    // a faulted/absent gather keeps the last published list (readers see stale
    // data at worst, never a torn or half-cleared list). On logout (player == 0)
    // publish an empty INVALID list so readers stop acting on the old character's
    // items.
    {
        uint32_t invFlags = 0;
        int invCount = (player != 0) ? GatherInventory(base, player, &invFlags) : -1;
        if (invCount >= 0) PublishInventory(shared, player, (uint32_t)invCount, invFlags);
        else if (player == 0) PublishInventory(shared, 0, 0, 0);
    }

    // ADR 0017 P0 complete ordered inventory graph. A transient fault preserves
    // the last coherent snapshot; logout publishes an explicit invalid snapshot.
    {
        const int result = GatherInventoryV41(base, player, playerEpoch, g_frame);
        if (result >= 0) PublishInventoryV41(shared);

          const int externalResult = GatherExternalV43(
              base, player, playerEpoch, g_frame);
          if (externalResult >= 0) PublishExternalV43(shared);

          const uint32_t requiredInventoryFlags =
              AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
          const bool inventoryCoherent = result == 1 &&
              (g_inventoryV41Scratch.header.flags & requiredInventoryFlags) ==
                  requiredInventoryFlags &&
              g_inventoryV41Scratch.header.player_iid == player;
          const int vendorResult = GatherVendorV44(
              base, player, playerEpoch, g_frame, inventoryCoherent);
          if (vendorResult >= 0) PublishVendorV44(shared);
      }

    // Player vitals channel (v23): gather + publish-on-change. Self-guarded like the
    // inventory channel. On logout (player == 0) publish an INVALID snapshot (flags 0)
    // so readers stop presenting the old character's bars; a mid-load 0 or a faulted
    // gather (-1) keeps the last published vitals rather than churning.
    {
        AcVitals vit{};
        int vr = (player != 0) ? GatherVitals(base, player, &vit) : 0;
        if (vr == 1) PublishVitals(shared, &vit);
        else if (player == 0) { AcVitals invalid{}; PublishVitals(shared, &invalid); }
    }

    // Target selection channel (v28, ADR 0013): gather + publish-on-change. On logout
    // (player == 0) publish an INVALID (flags 0) snapshot so readers stop presenting
    // the old target; a faulted gather (-1) keeps the last published selection.
    {
        AcSelection sel{};
        AcSelectionUse use{};
        AcSelectionMana mana{};
        int sr = GatherSelection(base, player, &sel, use, mana);
        if (sr == 1) PublishSelection(shared, &sel, use, mana);
        else if (player == 0) { AcSelection invalid{}; PublishSelection(shared, &invalid, {}, {}); }
    }
    // Retail VividTargetIndicator inputs for the same selection (v97): color, bounds,
    // eligibility, and the player's display option; INVALID on logout.
    AcBridge_UpdateSelectionIndicator(shared, player);

    // Mutually exclusive client action bar (v33, ADR 0013 A1): independently
    // seqlocked and publish-on-change. The capture owns its UI signature checks
    // and publishes INVALID on logout or any fault instead of inferring a bar
    // from inventory equipment masks.
    // v112 (#2191): apply a UE favorite edit first, so this frame's capture shows it.
    AcBridge_TickSpellFavoriteOperations(shared, player);
    // v146 (#3209): the endowment's request too (a SELECT clears the open tab's favorite selection).
    AcBridge_TickSpellEndowment(shared, player);
    AcBridge_UpdateActionBar(shared, player != 0);
    AcBridge_UpdateItemShortcuts(shared, player);
    AcBridge_TickItemShortcutOperations(shared, player);
    AcBridge_UpdatePlayerOptions(shared, player);
    AcBridge_TickPlayerOptionOperations(shared, player);
    AcBridge_TickSpellbook(shared, player);
    // v182 (#5387): retail's UI layout for Original View's host, and UE's window moves through the windows' own calls.
    AcBridge_TickRetailUiLayout(shared, player, static_cast<uint32_t>(g_frame));
    AcBridge_UpdateSocial(shared, player, g_frame);
    AcBridge_TickSocialOperations(shared, player);
    AcBridge_TickServerDialogs(shared, player); // v138: UE's yes/no answer
    AcBridge_UpdateMagic(shared, player, g_frame);
    AcBridge_UpdateJournal(shared, player, g_frame);
    AcBridge_TickJournalOperations(shared, player);
    AcBridge_UpdateTitles(shared, player, g_frame);
    AcBridge_TickTitleOperations(shared, player);
    AcBridge_UpdateHousing(shared, player, g_frame);
    AcBridge_UpdateLinkStatus(shared, player, g_frame);

    // Keep the client hidden for the host (ADR 0006 P2): re-assert the hide on the
    // char-select -> in-world edge (the client re-shows its own window once on world
    // entry), and re-show it if the host orchestrator died. Cheap: a bool compare
    // plus a throttled liveness poll, on the client's own window thread.
    AcBridge_WindowHideTick(player != 0);
}
