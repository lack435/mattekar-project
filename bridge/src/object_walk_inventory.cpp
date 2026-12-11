// object_walk_inventory.cpp -- the player inventory channels (v22 list, v41 ordered graph).
// Split from object_walk.cpp; the client layout and read helpers it uses are in
// object_walk_internal.h, and AcBridge_PublishFrame (object_walk.cpp) drives it.

#include <windows.h>
#include <float.h>
#include <string.h>
#include "inventory_player_traits_policy.h"
#include "object_walk_internal.h"

namespace ObjectWalkPrivate {
    // ---- Player inventory gather (v22) ----------------------------------------
    // Scratch + last-published copy live in .bss (single writer: the render thread).
    AcInventoryItem g_invScratch[AC_BRIDGE_MAX_INVENTORY];
    AcInventoryItem g_invLast[AC_BRIDGE_MAX_INVENTORY];
    uint32_t g_invLastCount = 0;
    uint32_t g_invLastPlayer = 0;
    uint32_t g_invLastFlags = 0;
    bool     g_invEverPublished = false;

    // Look up a weenie by iid in CObjectMaint's weenie_object_table. Caller is
    // inside the SEH gather; POD only. Returns 0 when absent/invalid.
    uintptr_t WeenieLookup(uintptr_t objMaint, uint32_t iid) {
        uintptr_t t = objMaint + OBJMAINT_WEENIE_TABLE;
        uint32_t mask = U32(t + WT_MASK);
        uint32_t shift = U32(t + WT_SHIFT);
        uintptr_t buckets = U32(t + WT_BUCKETS);
        // Same sanity shape as the physics table: (mask+1) is a bounded power of two.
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

    // Append an item unless the iid is already present (a wielded item must keep
    // its placement-list entry, which is emitted first). Returns the truncation flag.
    int InvEmit(uint32_t* count, uint32_t iid, uint32_t loc, uint32_t container) {
        if (!iid) return 0;
        for (uint32_t i = 0; i < *count; ++i)
            if (g_invScratch[i].iid == iid) return 0;
        if (*count >= AC_BRIDGE_MAX_INVENTORY) return 1;
        AcInventoryItem* it = &g_invScratch[*count];
        it->iid = iid;
        it->wield_loc = loc;
        it->item_type = 0; // resolved in the type pass below
        it->container_iid = container;
        ++(*count);
        return 0;
    }

    // Walk one IDList's nodes, emitting each iid with `container`. Returns truncation.
    int InvWalkIdList(uint32_t* count, uintptr_t head, uint32_t container) {
        int trunc = 0;
        uint32_t guard = 0;
        uintptr_t node = head;
        while (node && guard++ < INV_LIST_GUARD) {
            trunc |= InvEmit(count, U32(node + IDNODE_ID), 0, container);
            node = U32(node + IDNODE_NEXT);
        }
        return trunc;
    }

    // Gather the local player's inventory into g_invScratch. Returns the item
    // count (>= 0) and sets *outFlags, or -1 on fault / no player. POD-only (SEH).
    int GatherInventory(uintptr_t base, uint32_t playerIid, uint32_t* outFlags) {
        __try {
            uintptr_t playerPhys = *reinterpret_cast<uintptr_t*>(base + PLAYER_OBJECT_RVA);
            if (!playerPhys || !playerIid) return -1;
            uintptr_t objMaint = *reinterpret_cast<uintptr_t*>(base + COBJECTMAINT_RVA);
            if (!objMaint) return -1;
            uintptr_t weenie = U32(playerPhys + P_WEENIE);
            if (!weenie) return -1;
            // The weenie must be the player's own (id @ +8 matches), or the physobj
            // is mid-transition -- skip the frame rather than publish someone else's.
            if (U32(weenie + N_ID) != playerIid) return -1;

            uint32_t count = 0;
            int trunc = 0;
            uintptr_t inv = U32(weenie + WEENIE_OBJINV);
            if (inv) {
                // Wielded first (placement list carries the INVENTORY_LOC mask).
                uint32_t guard = 0;
                uintptr_t plc = U32(inv + INV_PLACE_HEAD);
                while (plc && guard++ < INV_LIST_GUARD) {
                    trunc |= InvEmit(&count, U32(plc + PLC_IID), U32(plc + PLC_LOC), 0);
                    plc = U32(plc + PLC_NEXT);
                }
                // Top-level pack items, then side packs and their contents.
                trunc |= InvWalkIdList(&count, U32(inv + INV_ITEMS_HEAD), playerIid);
                uint32_t cguard = 0;
                uintptr_t cnode = U32(inv + INV_CONT_HEAD);
                while (cnode && cguard++ < INV_LIST_GUARD) {
                    uint32_t cid = U32(cnode + IDNODE_ID);
                    trunc |= InvEmit(&count, cid, 0, playerIid);
                    uintptr_t cw = WeenieLookup(objMaint, cid);
                    if (cw) {
                        uintptr_t cinv = U32(cw + WEENIE_OBJINV);
                        if (cinv) trunc |= InvWalkIdList(&count, U32(cinv + INV_ITEMS_HEAD), cid);
                    }
                    cnode = U32(cnode + IDNODE_NEXT);
                }
            }
            // Type pass: resolve each item's weenie for ITEM_TYPE (0 if unresolved).
            for (uint32_t i = 0; i < count; ++i) {
                uintptr_t w = WeenieLookup(objMaint, g_invScratch[i].iid);
                if (w) g_invScratch[i].item_type = U32(w + WEENIE_ITEMTYPE);
            }
            *outFlags = AC_INV_VALID | (trunc ? AC_INV_TRUNCATED : 0u);
            return (int)count;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return -1; // transient bad read -- keep the last published list
        }
    }

    // Publish the gathered list iff it differs from the last published one (seq
    // doubles as the readers' dirty tick, so no-change frames must not bump it).
    void PublishInventory(AcBridgeShared* shared, uint32_t playerIid,
                          uint32_t count, uint32_t flags) {
        if (g_invEverPublished &&
            count == g_invLastCount && playerIid == g_invLastPlayer &&
            flags == g_invLastFlags &&
            memcmp(g_invScratch, g_invLast, (size_t)count * sizeof(AcInventoryItem)) == 0)
            return;
        AcInventory* v = &shared->inventory;
        AcBridge_InventoryBegin(v);
        v->count = count;
        v->player_iid = playerIid;
        v->flags = flags;
        memcpy(v->items, g_invScratch, (size_t)count * sizeof(AcInventoryItem));
        AcBridge_InventoryEnd(v);
        memcpy(g_invLast, g_invScratch, (size_t)count * sizeof(AcInventoryItem));
        g_invLastCount = count;
        g_invLastPlayer = playerIid;
        g_invLastFlags = flags;
        g_invEverPublished = true;
    }

    // ---- Complete player inventory graph (v41, ADR 0017 P0) -----------------

    AcInventorySnapshot g_inventoryV41Scratch{};
    AcInventorySnapshot g_inventoryV41Last{};
    InventoryContainerTodo g_inventoryV41Todo[AC_INVENTORY_MAX_NODES];
    bool g_inventoryV41EverPublished = false;
    uint64_t g_inventoryV41Generation = 0;
    uint32_t g_inventoryPlayerEpoch = 0;
    uint32_t g_inventoryEpochPlayer = 0;
    bool g_inventoryPlayerWasPresent = false;

    typedef const char* (__thiscall* InventoryGetNameFn)(void*, int, int);
    typedef int (__thiscall* InventoryInqAttributeFn)(void*, uint32_t, uint32_t*, int);
    typedef int (__thiscall* InventoryInqIntFn)(void*, uint32_t, uint32_t*, int, int);

    uint32_t UpdateInventoryPlayerEpoch(uint32_t playerIid) {
        if (!playerIid) {
            g_inventoryPlayerWasPresent = false;
            g_inventoryEpochPlayer = 0;
            return g_inventoryPlayerEpoch;
        }
        if (!g_inventoryPlayerWasPresent || g_inventoryEpochPlayer != playerIid) {
            ++g_inventoryPlayerEpoch;
            if (!g_inventoryPlayerEpoch) ++g_inventoryPlayerEpoch;
            g_inventoryEpochPlayer = playerIid;
            g_inventoryPlayerWasPresent = true;
        }
        return g_inventoryPlayerEpoch;
    }

    void InventoryAddDeclared(AcInventorySnapshotHeader* h, uint32_t count) {
        const uint32_t before = h->declared_node_count;
        h->declared_node_count += count;
        if (h->declared_node_count < before) {
            h->declared_node_count = 0xffffffffu;
            h->flags |= AC_INVENTORY_SNAPSHOT_OVERFLOW;
        }
    }

    int InventoryFindNode(const AcInventorySnapshot* snapshot, uint32_t iid) {
        for (uint32_t i = 0; i < snapshot->header.node_count; ++i) {
            if (snapshot->nodes[i].iid == iid) return (int)i;
        }
        return -1;
    }

    void InventoryCopyMetadata(uintptr_t base, uintptr_t weenie, AcInventoryNode* out) {
        if (!weenie || !out) return;
        out->wcid = U32(weenie + WEENIE_WCID);
        out->item_type = U32(weenie + WEENIE_ITEMTYPE);
        out->client_flags = U32(weenie + WEENIE_BITFIELD);
        out->valid_wield_locations = U32(weenie + WEENIE_VALID_LOCS);
        // v140: the coverage layers retail's AutoWearIsLegal tests against the worn set (#2914).
        out->clothing_priority = U32(weenie + WEENIE_PRIORITY);
        out->metadata_flags |= AC_INVENTORY_META_CLOTHING_PRIORITY;
        if (!out->current_wield_location)
            out->current_wield_location = U32(weenie + WEENIE_LOCATION);
        out->item_capacity = U32(weenie + WEENIE_ITEMS_CAP);
        out->container_capacity = U32(weenie + WEENIE_CONTAINERS_CAP);
        out->metadata_flags |= AC_INVENTORY_META_WIELD | AC_INVENTORY_META_CAPACITY;
        out->stack_size = U32(weenie + WEENIE_STACK_SIZE);
        out->max_stack_size = U32(weenie + WEENIE_MAX_STACK_SIZE);
        out->metadata_flags |= AC_INVENTORY_META_STACK;
        out->base_burden = U32(weenie + WEENIE_BURDEN);
        out->base_value = U32(weenie + WEENIE_VALUE);
        out->metadata_flags |= AC_INVENTORY_META_BURDEN_VALUE;
        out->material = U32(weenie + WEENIE_MATERIAL);
        out->workmanship = F32(weenie + WEENIE_WORKMANSHIP);
        if (_finite(out->workmanship) && out->workmanship >= 0.0f)
            out->metadata_flags |= AC_INVENTORY_META_MATERIAL_WORKMANSHIP;
        else
            out->workmanship = 0.0f;
        out->base_icon_did = U32(weenie + WEENIE_ICON);
        out->overlay_icon_did = U32(weenie + WEENIE_ICON_OVERLAY);
        out->underlay_icon_did = U32(weenie + WEENIE_ICON_UNDERLAY);
        out->metadata_flags |= AC_INVENTORY_META_ICONS;
        out->useability = U32(weenie + WEENIE_USEABILITY);
        out->action_eligibility = out->useability ? 1u : 0u;
        out->metadata_flags |= AC_INVENTORY_META_ACTIONS;
        out->ui_effects = U32(weenie + WEENIE_UI_EFFECTS);
        out->structure = U32(weenie + WEENIE_STRUCTURE);
        out->max_structure = U32(weenie + WEENIE_MAX_STRUCTURE);
        out->metadata_flags |= AC_INVENTORY_META_STRUCTURE;
        // v135 (#2679): the item's shared cooldown group; AcItemCooldowns says whether it is running.
        const uint32_t cooldownId = U32(weenie + WEENIE_COOLDOWN_ID);
        out->cooldown_id = cooldownId < 0x8000u ? cooldownId : 0u;
        out->metadata_flags |= AC_INVENTORY_META_COOLDOWN;
        const uintptr_t qualities = U32(weenie + WEENIE_QUALITIES);
        if (qualities) {
            InventoryInqIntFn inqInt = reinterpret_cast<InventoryInqIntFn>(
                base + INQ_INT_RVA);
            uint32_t rareId = 0u;
            if (inqInt(reinterpret_cast<void*>(qualities + QUALITIES_BASE),
                    STYPE_INT_RARE_ID, &rareId, 0, 0)) {
                out->rare_id = rareId;
                out->metadata_flags |= AC_INVENTORY_META_RARITY;
            }
        }

        InventoryGetNameFn getName = reinterpret_cast<InventoryGetNameFn>(
            base + GETOBJECTNAME_RVA_V41);
        const char* name = getName(reinterpret_cast<void*>(weenie), 0, 0);
        if (name) {
            uint32_t i = 0;
            for (; i < AC_INVENTORY_NAME_MAX - 1; ++i) {
                const char c = name[i];
                if (!c) break;
                out->name[i] = c;
            }
            out->name[i] = 0;
            out->metadata_flags |= AC_INVENTORY_META_NAME;
        }
    }

    int InventoryEmitNode(uintptr_t base, uintptr_t objMaint, uint32_t iid,
                          uint32_t parentIid, uint32_t parentKind, uint32_t ordinal,
                          uint32_t depth, uint32_t wieldLoc, uint32_t slotKind,
                          uintptr_t* outWeenie) {
        if (outWeenie) *outWeenie = 0;
        if (!iid) {
            g_inventoryV41Scratch.header.flags |= AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH;
            return -1;
        }
        const int existingIndex = InventoryFindNode(&g_inventoryV41Scratch, iid);
        if (existingIndex >= 0) {
            // The native placement list and top-level item list intentionally
            // overlap for wielded objects. Placement is authoritative; consume
            // the second declaration without emitting a duplicate graph node.
            const AcInventoryNode* existing = &g_inventoryV41Scratch.nodes[existingIndex];
            if (!outWeenie && existing->parent_kind == AC_INVENTORY_PARENT_WIELDER &&
                    parentKind == AC_INVENTORY_PARENT_PLAYER &&
                    existing->parent_iid == parentIid) {
                if (g_inventoryV41Scratch.header.declared_node_count)
                    --g_inventoryV41Scratch.header.declared_node_count;
                return existingIndex;
            }
            g_inventoryV41Scratch.header.flags |= AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH;
            return -1;
        }
        if (g_inventoryV41Scratch.header.node_count >= AC_INVENTORY_MAX_NODES) {
            g_inventoryV41Scratch.header.flags |= AC_INVENTORY_SNAPSHOT_OVERFLOW;
            return -1;
        }
        AcInventoryNode* node = &g_inventoryV41Scratch.nodes[
            g_inventoryV41Scratch.header.node_count++];
        node->iid = iid;
        node->parent_iid = parentIid;
        node->parent_kind = parentKind;
        node->ordinal = ordinal;
        node->depth = depth;
        node->wielded = wieldLoc ? 1u : 0u;
        node->current_wield_location = wieldLoc;
        node->slot_kind = slotKind;
        uintptr_t weenie = WeenieLookup(objMaint, iid);
        if (outWeenie) *outWeenie = weenie;
        if (weenie) InventoryCopyMetadata(base, weenie, node);
        return (int)(g_inventoryV41Scratch.header.node_count - 1u);
    }

    bool InventoryQueueContainer(uint32_t* todoCount, uint32_t iid,
                                 uintptr_t weenie, uint32_t depth) {
        if (!weenie) {
            g_inventoryV41Scratch.header.flags |= AC_INVENTORY_SNAPSHOT_UNSUPPORTED_STATE;
            return false;
        }
        // Empty containers may not allocate an inventory object. They remain
        // valid leaf nodes; only containers with a child inventory need work.
        if (!U32(weenie + WEENIE_OBJINV)) return true;
        if (depth > AC_INVENTORY_MAX_DEPTH || *todoCount >= AC_INVENTORY_MAX_NODES) {
            g_inventoryV41Scratch.header.flags |= AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH;
            return false;
        }
        g_inventoryV41Todo[*todoCount] = InventoryContainerTodo{iid, weenie, depth};
        ++(*todoCount);
        return true;
    }

    // Returns 1 on a coherent gather, 0 when out of world, -1 on a transient fault.
    int GatherInventoryV41(uintptr_t base, uint32_t playerIid, uint32_t playerEpoch,
                           uint64_t observedFrame) {
        memset(&g_inventoryV41Scratch, 0, sizeof(g_inventoryV41Scratch));
        AcInventorySnapshotHeader* h = &g_inventoryV41Scratch.header;
        h->schema = AC_INVENTORY_SNAPSHOT_SCHEMA;
        h->byte_size = sizeof(AcInventorySnapshot);
        h->player_epoch = playerEpoch;
        h->observed_frame_lo = (uint32_t)observedFrame;
        h->observed_frame_hi = (uint32_t)(observedFrame >> 32);
        if (!playerIid) return 0;

        __try {
            uintptr_t playerPhys = U32(base + PLAYER_OBJECT_RVA);
            uintptr_t objMaint = U32(base + COBJECTMAINT_RVA);
            if (!playerPhys || !objMaint) return -1;
            uintptr_t playerWeenie = U32(playerPhys + P_WEENIE);
            if (!playerWeenie || U32(playerWeenie + N_ID) != playerIid) return -1;
            uintptr_t playerInv = U32(playerWeenie + WEENIE_OBJINV);
            if (!playerInv) return -1;

            h->flags = AC_INVENTORY_SNAPSHOT_VALID;
            h->player_iid = playerIid;
            h->root_iid = playerIid;
            h->item_capacity = U32(playerWeenie + WEENIE_ITEMS_CAP);
            h->container_capacity = U32(playerWeenie + WEENIE_CONTAINERS_CAP);

            // Wielded placement records are authoritative paper-doll order.
            const uint32_t placementDeclared = U32(playerInv + 0x48);
            InventoryAddDeclared(h, placementDeclared);
            uintptr_t placement = U32(playerInv + INV_PLACE_HEAD);
            uint32_t placementWalked = 0;
            while (placement && placementWalked < INV_LIST_GUARD) {
                InventoryEmitNode(base, objMaint, U32(placement + PLC_IID), playerIid,
                    AC_INVENTORY_PARENT_WIELDER, U32(placement + PLC_PRIORITY), 0,
                    U32(placement + PLC_LOC), AC_INVENTORY_SLOT_WIELDED, nullptr);
                ++placementWalked;
                placement = U32(placement + PLC_NEXT);
            }
            h->equipped_count = placementWalked;
            if (placement || placementWalked != placementDeclared)
                h->flags |= AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH;

            uint32_t todoCount = 1;
            uint32_t todoRead = 0;
            g_inventoryV41Todo[0] = InventoryContainerTodo{playerIid, playerWeenie, 0};
            while (todoRead < todoCount) {
                const InventoryContainerTodo current = g_inventoryV41Todo[todoRead++];
                const uintptr_t inv = U32(current.weenie + WEENIE_OBJINV);
                if (!inv) {
                    h->flags |= AC_INVENTORY_SNAPSHOT_UNSUPPORTED_STATE;
                    continue;
                }
                const uint32_t parentKind = current.iid == playerIid
                    ? AC_INVENTORY_PARENT_PLAYER : AC_INVENTORY_PARENT_CONTAINER;
                const uint32_t childDepth = current.iid == playerIid ? 0u : current.depth + 1u;

                const uint32_t itemDeclared = U32(inv + INV_ITEMS_COUNT);
                InventoryAddDeclared(h, itemDeclared);
                uintptr_t itemNode = U32(inv + INV_ITEMS_HEAD);
                uint32_t itemWalked = 0;
                while (itemNode && itemWalked < INV_LIST_GUARD) {
                    InventoryEmitNode(base, objMaint, U32(itemNode + IDNODE_ID), current.iid,
                        parentKind, itemWalked, childDepth, 0,
                        AC_INVENTORY_SLOT_ITEM, nullptr);
                    ++itemWalked;
                    itemNode = U32(itemNode + IDNODE_NEXT);
                }
                if (itemNode || itemWalked != itemDeclared)
                    h->flags |= AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH;

                const uint32_t containerDeclared = U32(inv + INV_CONT_COUNT);
                InventoryAddDeclared(h, containerDeclared);
                uintptr_t containerNode = U32(inv + INV_CONT_HEAD);
                uint32_t containerWalked = 0;
                while (containerNode && containerWalked < INV_LIST_GUARD) {
                    const uint32_t iid = U32(containerNode + IDNODE_ID);
                    uintptr_t childWeenie = 0;
                    if (InventoryEmitNode(base, objMaint, iid, current.iid, parentKind,
                            containerWalked, childDepth, 0,
                            AC_INVENTORY_SLOT_CONTAINER, &childWeenie) >= 0) {
                        InventoryQueueContainer(&todoCount, iid, childWeenie, childDepth);
                    }
                    ++containerWalked;
                    containerNode = U32(containerNode + IDNODE_NEXT);
                }
                if (containerNode || containerWalked != containerDeclared)
                    h->flags |= AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH;
            }

            for (uint32_t i = 0; i < h->node_count; ++i) {
                if (g_inventoryV41Scratch.nodes[i].parent_kind == AC_INVENTORY_PARENT_PLAYER)
                    ++h->direct_count;
            }
            h->recursive_count = h->node_count - h->equipped_count;
            const uint32_t topItems = U32(playerInv + INV_ITEMS_COUNT);
            const uint32_t topContainers = U32(playerInv + INV_CONT_COUNT);
            h->main_pack_free_slots = h->item_capacity > topItems
                ? h->item_capacity - topItems : 0u;
            h->container_free_slots = h->container_capacity > topContainers
                ? h->container_capacity - topContainers : 0u;

            uintptr_t qualities = U32(playerWeenie + WEENIE_QUALITIES);
            if (qualities) {
                uint32_t burden = 0, strength = 10, burdenAug = 0;
                InventoryInqIntFn inqInt = reinterpret_cast<InventoryInqIntFn>(base + INQ_INT_RVA);
                InventoryInqAttributeFn inqAttribute =
                    reinterpret_cast<InventoryInqAttributeFn>(base + INQ_ATTRIBUTE_RVA);
                inqInt(reinterpret_cast<void*>(qualities + QUALITIES_BASE),
                    STYPE_INT_ENCUMB_VAL, &burden, 0, 0);
                inqInt(reinterpret_cast<void*>(qualities + QUALITIES_BASE),
                    STYPE_INT_AUGMENTATION_BURDEN, &burdenAug, 0, 0);
                inqAttribute(reinterpret_cast<void*>(qualities),
                    STYPE_ATTRIBUTE_STRENGTH, &strength, 0);
                h->current_burden = burden;
                uint32_t augFactor = burdenAug * 30u;
                if (augFactor > 150u || augFactor < burdenAug) augFactor = 150u;
                h->maximum_burden = strength > 0u ? strength * (150u + augFactor) : 0u;
                if (!h->maximum_burden || burden < h->maximum_burden)
                    h->encumbrance_state = 0u;
                else if (burden < h->maximum_burden * 2u)
                    h->encumbrance_state = 1u;
                else
                    h->encumbrance_state = 2u;

                // v102: the paper doll's heritage and aetheria sigil unlocks.
                uint32_t heritage = 0u, aetheria = 0u;
                const bool heritageFound = inqInt(reinterpret_cast<void*>(qualities + QUALITIES_BASE),
                    STYPE_INT_HERITAGE_GROUP, &heritage, 0, 0) != 0;
                const bool aetheriaFound = inqInt(reinterpret_cast<void*>(qualities + QUALITIES_BASE),
                    STYPE_INT_AETHERIA_BITFIELD, &aetheria, 0, 0) != 0;
                AcInventory_SetPlayerTraits(h, heritageFound, heritage, aetheriaFound, aetheria);

                // v199: the character sheet's gender and PK status, the PK status as retail's
                // own IsPK / IsPKLite read it from the weenie's bitfield.
                uint32_t gender = 0u;
                const bool genderFound = inqInt(reinterpret_cast<void*>(qualities + QUALITIES_BASE),
                    AcInventoryGenderProperty, &gender, 0, 0) != 0;
                AcInventory_SetPlayerIdentity(h, genderFound, gender,
                    AcInventory_PlayerKillerStatusFromBitfield(U32(playerWeenie + WEENIE_BITFIELD)));
            }

            if (h->declared_node_count != h->node_count)
                h->flags |= AC_INVENTORY_SNAPSHOT_OVERFLOW;
            const uint32_t failureFlags = AC_INVENTORY_SNAPSHOT_OVERFLOW |
                AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH |
                AC_INVENTORY_SNAPSHOT_UNSUPPORTED_STATE;
            if ((h->flags & failureFlags) == 0u)
                h->flags |= AC_INVENTORY_SNAPSHOT_COMPLETE;
            return 1;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return -1;
        }
    }

    void PublishInventoryV41(AcBridgeShared* shared) {
        const uint32_t observedLo = g_inventoryV41Scratch.header.observed_frame_lo;
        const uint32_t observedHi = g_inventoryV41Scratch.header.observed_frame_hi;
        g_inventoryV41Scratch.header.observed_frame_lo = 0;
        g_inventoryV41Scratch.header.observed_frame_hi = 0;
        if (g_inventoryV41EverPublished &&
            memcmp(&g_inventoryV41Scratch, &g_inventoryV41Last,
                   sizeof(AcInventorySnapshot)) == 0) {
            g_inventoryV41Scratch.header.observed_frame_lo = observedLo;
            g_inventoryV41Scratch.header.observed_frame_hi = observedHi;
            return;
        }
        g_inventoryV41Scratch.header.observed_frame_lo = observedLo;
        g_inventoryV41Scratch.header.observed_frame_hi = observedHi;
        ++g_inventoryV41Generation;
        if (!g_inventoryV41Generation) ++g_inventoryV41Generation;
        g_inventoryV41Scratch.header.generation_lo = (uint32_t)g_inventoryV41Generation;
        g_inventoryV41Scratch.header.generation_hi = (uint32_t)(g_inventoryV41Generation >> 32);
        AcInventorySnapshot* destination = &shared->inventory_extension.inventory;
        const uint32_t seq = destination->header.seq;
        AcBridge_InventorySnapshotBegin(destination);
        memcpy(reinterpret_cast<uint8_t*>(destination) + sizeof(uint32_t),
               reinterpret_cast<const uint8_t*>(&g_inventoryV41Scratch) + sizeof(uint32_t),
               sizeof(AcInventorySnapshot) - sizeof(uint32_t));
        destination->header.seq = seq + 1u; // retain the odd value established by Begin
        AcBridge_InventorySnapshotEnd(destination);
        g_inventoryV41Scratch.header.generation_lo = 0;
        g_inventoryV41Scratch.header.generation_hi = 0;
        g_inventoryV41Scratch.header.observed_frame_lo = 0;
        g_inventoryV41Scratch.header.observed_frame_hi = 0;
        memcpy(&g_inventoryV41Last, &g_inventoryV41Scratch, sizeof(AcInventorySnapshot));
        g_inventoryV41EverPublished = true;
    }
}
