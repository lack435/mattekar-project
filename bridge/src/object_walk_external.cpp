// object_walk_external.cpp -- the external-container read model (v43, ADR 0017 P4a).
// Split from object_walk.cpp; the client layout and read helpers it uses are in
// object_walk_internal.h, and AcBridge_PublishFrame (object_walk.cpp) drives it.

#include <windows.h>
#include <string.h>
#include "external_container_capture.h"
#include "external_container_close_policy.h"
#include "object_walk_internal.h"

namespace ObjectWalkPrivate {
    // ---- External-container read model (v43, ADR 0017 P4a) -----------------
    AcExternalContainerSnapshot g_externalV43Scratch{};
    AcExternalContainerSnapshot g_externalV43Last{};
    InventoryContainerTodo g_externalV43Todo[AC_EXTERNAL_MAX_NODES];
    bool g_externalV43EverPublished = false;
    uint64_t g_externalV43Generation = 0;
    uint32_t g_externalV43SessionGeneration = 0;
    uint32_t g_externalV43ActiveRoot = 0;
    uint32_t g_externalV43Requested = 0;
    uint32_t g_externalV43TerminalRoot = 0;
    uint32_t g_externalV43CloseReason = AC_EXTERNAL_CLOSE_NONE;
    uint32_t g_externalV43PlayerEpoch = 0;

    void ExternalAddDeclared(AcExternalContainerSnapshotHeader* h, uint32_t count) {
        const uint32_t before = h->declared_node_count;
        h->declared_node_count += count;
        if (h->declared_node_count < before) {
            h->declared_node_count = 0xffffffffu;
            h->flags |= AC_INVENTORY_SNAPSHOT_OVERFLOW;
        }
    }

    int ExternalFindNode(uint32_t iid) {
        for (uint32_t i = 0; i < g_externalV43Scratch.header.node_count; ++i) {
            if (g_externalV43Scratch.nodes[i].iid == iid) return (int)i;
        }
        return -1;
    }

    int ExternalEmitNode(uintptr_t base, uintptr_t objMaint, uint32_t iid,
                         uint32_t parentIid, uint32_t parentKind, uint32_t ordinal,
                         uint32_t depth, uint32_t slotKind, uintptr_t* outWeenie) {
        AcExternalContainerSnapshotHeader* h = &g_externalV43Scratch.header;
        if (outWeenie) *outWeenie = 0;
        if (!iid || ExternalFindNode(iid) >= 0) {
            h->flags |= AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH;
            return -1;
        }
        if (parentKind == AC_INVENTORY_PARENT_EXTERNAL &&
                h->direct_count >= AC_EXTERNAL_MAX_DIRECT) {
            h->flags |= AC_INVENTORY_SNAPSHOT_OVERFLOW;
            return -1;
        }
        if (h->node_count >= AC_EXTERNAL_MAX_NODES) {
            h->flags |= AC_INVENTORY_SNAPSHOT_OVERFLOW;
            return -1;
        }
        AcInventoryNode* node = &g_externalV43Scratch.nodes[h->node_count++];
        node->iid = iid;
        node->parent_iid = parentIid;
        node->parent_kind = parentKind;
        node->ordinal = ordinal;
        node->depth = depth;
        node->slot_kind = slotKind;
        uintptr_t weenie = WeenieLookup(objMaint, iid);
        if (outWeenie) *outWeenie = weenie;
        if (weenie) InventoryCopyMetadata(base, weenie, node);
        else h->flags |= AC_INVENTORY_SNAPSHOT_UNSUPPORTED_STATE;
        if (parentKind == AC_INVENTORY_PARENT_EXTERNAL) ++h->direct_count;
        return (int)(h->node_count - 1u);
    }

    bool ExternalQueueContainer(uint32_t* todoCount, uint32_t iid,
                                uintptr_t weenie, uint32_t depth) {
        AcExternalContainerSnapshotHeader* h = &g_externalV43Scratch.header;
        if (!weenie) return false;
        if (!U32(weenie + WEENIE_OBJINV)) return true;
        if (depth > AC_INVENTORY_MAX_DEPTH || *todoCount >= AC_EXTERNAL_MAX_NODES) {
            h->flags |= AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH;
            return false;
        }
        g_externalV43Todo[*todoCount] = InventoryContainerTodo{iid, weenie, depth};
        ++(*todoCount);
        return true;
    }

    void CopyExternalRootMetadata(uintptr_t base, uintptr_t weenie,
                                  AcExternalContainerSnapshotHeader* h) {
        AcInventoryNode root{};
        InventoryCopyMetadata(base, weenie, &root);
        h->wcid = root.wcid;
        h->item_type = root.item_type;
        h->base_icon_did = root.base_icon_did;
        h->underlay_icon_did = root.underlay_icon_did;
        h->overlay_icon_did = root.overlay_icon_did;
        h->client_flags = root.client_flags;
        h->useability = root.useability;
        h->ui_effects = root.ui_effects;
        memcpy(h->name, root.name, sizeof(h->name));
        typedef int (__thiscall* IsStorageFn)(void* self);
        const IsStorageFn isStorage = reinterpret_cast<IsStorageFn>(
            base + ACCWEENIE_IS_STORAGE_RVA);
        if (isStorage(reinterpret_cast<void*>(weenie)) != 0)
            h->external_flags |= AC_EXTERNAL_CONTAINER_HOUSE_STORAGE;
        typedef int (__thiscall* IsHookFn)(void* self);
        const IsHookFn isHook = reinterpret_cast<IsHookFn>(
            base + ACCWEENIE_IS_HOOK_RVA);
        if (isHook(reinterpret_cast<void*>(weenie)) != 0)
            h->external_flags |= AC_EXTERNAL_CONTAINER_HOUSE_HOOK;
    }

    // Returns 1 on a coherent gather, 0 for an explicit inactive state, and -1
    // on a transient fault that must preserve the last published snapshot.
    int GatherExternalV43(uintptr_t base, uint32_t playerIid, uint32_t playerEpoch,
                          uint64_t observedFrame) {
        memset(&g_externalV43Scratch, 0, sizeof(g_externalV43Scratch));
        AcExternalContainerSnapshotHeader* h = &g_externalV43Scratch.header;
        h->schema = AC_EXTERNAL_SNAPSHOT_SCHEMA;
        h->byte_size = sizeof(AcExternalContainerSnapshot);
        h->player_epoch = playerEpoch;
        h->observed_frame_lo = (uint32_t)observedFrame;
        h->observed_frame_hi = (uint32_t)(observedFrame >> 32);
        h->player_iid = playerIid;

        if (g_externalV43PlayerEpoch != playerEpoch) {
            if (g_externalV43ActiveRoot) {
                g_externalV43TerminalRoot = g_externalV43ActiveRoot;
                g_externalV43CloseReason = AC_EXTERNAL_CLOSE_PLAYER_EPOCH;
            }
            g_externalV43ActiveRoot = 0;
            g_externalV43Requested = 0;
            AcBridge_ClearExternalContainerSessionState();
            g_externalV43PlayerEpoch = playerEpoch;
        }
        if (!playerIid) {
            h->session_generation = g_externalV43SessionGeneration;
            h->root_iid = g_externalV43TerminalRoot;
            h->close_reason = g_externalV43CloseReason;
            return 0;
        }

        __try {
            const uintptr_t ui = U32(base + CLIENTUISYSTEM_RVA);
            if (!ui) return -1;
            const uint32_t ground = AcBridge_ReadExternalContainerOpenIid();
            const uint32_t approach = U32(ui + CLIENTUI_APPROACH_GROUND_OBJECT);
            const uint32_t requestedField = U32(ui + CLIENTUI_REQUESTED_GROUND_OBJECT);
            const uint32_t requested = requestedField ? requestedField : approach;

            if (ground != g_externalV43ActiveRoot) {
                if (g_externalV43ActiveRoot) {
                    g_externalV43TerminalRoot = g_externalV43ActiveRoot;
                    g_externalV43CloseReason = AcExternalContainerTerminalReason(
                        AcBridge_ConsumeExternalContainerCloseReason(
                            g_externalV43ActiveRoot, g_externalV43SessionGeneration));
                }
                if (ground) {
                    ++g_externalV43SessionGeneration;
                    if (!g_externalV43SessionGeneration) ++g_externalV43SessionGeneration;
                    AcBridge_BeginExternalContainerSession(
                        ground, g_externalV43SessionGeneration);
                    g_externalV43TerminalRoot = 0;
                    g_externalV43CloseReason = AC_EXTERNAL_CLOSE_NONE;
                }
                g_externalV43ActiveRoot = ground;
            } else if (!ground && requested && requested != g_externalV43Requested) {
                ++g_externalV43SessionGeneration;
                if (!g_externalV43SessionGeneration) ++g_externalV43SessionGeneration;
                AcBridge_BeginExternalContainerSession(
                    requested, g_externalV43SessionGeneration);
                g_externalV43TerminalRoot = 0;
                g_externalV43CloseReason = AC_EXTERNAL_CLOSE_NONE;
            }
            g_externalV43Requested = requested;

            h->session_generation = g_externalV43SessionGeneration;
            h->requested_iid = requested;
            if (!ground) {
                if (requested) {
                    h->root_iid = requested;
                    h->external_flags = AC_EXTERNAL_CONTAINER_OPENING;
                } else {
                    h->root_iid = g_externalV43TerminalRoot;
                    h->close_reason = g_externalV43CloseReason;
                }
                return 0;
            }

            h->root_iid = ground;
            h->external_flags = AC_EXTERNAL_CONTAINER_ACTIVE;
            h->flags = AC_INVENTORY_SNAPSHOT_VALID;
            const uintptr_t objMaint = U32(base + COBJECTMAINT_RVA);
            if (!objMaint) return -1;
            const uintptr_t rootWeenie = WeenieLookup(objMaint, ground);
            if (!rootWeenie) return -1;
            CopyExternalRootMetadata(base, rootWeenie, h);
            h->item_capacity = U32(rootWeenie + WEENIE_ITEMS_CAP);
            h->container_capacity = U32(rootWeenie + WEENIE_CONTAINERS_CAP);
            const uintptr_t rootInv = U32(rootWeenie + WEENIE_OBJINV);
            if (!rootInv) {
                h->flags |= AC_INVENTORY_SNAPSHOT_UNSUPPORTED_STATE;
                return 1;
            }

            uint32_t todoCount = 1;
            uint32_t todoRead = 0;
            g_externalV43Todo[0] = InventoryContainerTodo{ground, rootWeenie, 0};
            while (todoRead < todoCount) {
                const InventoryContainerTodo current = g_externalV43Todo[todoRead++];
                const uintptr_t inv = U32(current.weenie + WEENIE_OBJINV);
                if (!inv) {
                    h->flags |= AC_INVENTORY_SNAPSHOT_UNSUPPORTED_STATE;
                    continue;
                }
                const bool direct = current.iid == ground;
                const uint32_t parentKind = direct
                    ? AC_INVENTORY_PARENT_EXTERNAL : AC_INVENTORY_PARENT_CONTAINER;
                const uint32_t childDepth = direct ? 0u : current.depth + 1u;

                const uint32_t itemDeclared = U32(inv + INV_ITEMS_COUNT);
                ExternalAddDeclared(h, itemDeclared);
                uintptr_t itemNode = U32(inv + INV_ITEMS_HEAD);
                uint32_t itemWalked = 0;
                while (itemNode && itemWalked < INV_LIST_GUARD) {
                    ExternalEmitNode(base, objMaint, U32(itemNode + IDNODE_ID),
                        current.iid, parentKind, itemWalked, childDepth,
                        AC_INVENTORY_SLOT_ITEM, nullptr);
                    ++itemWalked;
                    itemNode = U32(itemNode + IDNODE_NEXT);
                }
                if (itemNode || itemWalked != itemDeclared)
                    h->flags |= AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH;

                const uint32_t containerDeclared = U32(inv + INV_CONT_COUNT);
                ExternalAddDeclared(h, containerDeclared);
                uintptr_t containerNode = U32(inv + INV_CONT_HEAD);
                uint32_t containerWalked = 0;
                while (containerNode && containerWalked < INV_LIST_GUARD) {
                    const uint32_t iid = U32(containerNode + IDNODE_ID);
                    uintptr_t childWeenie = 0;
                    if (ExternalEmitNode(base, objMaint, iid, current.iid, parentKind,
                            containerWalked, childDepth,
                            AC_INVENTORY_SLOT_CONTAINER, &childWeenie) >= 0) {
                        ExternalQueueContainer(&todoCount, iid, childWeenie, childDepth);
                    }
                    ++containerWalked;
                    containerNode = U32(containerNode + IDNODE_NEXT);
                }
                if (containerNode || containerWalked != containerDeclared)
                    h->flags |= AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH;
            }

            h->recursive_count = h->node_count - h->direct_count;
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

      void PublishExternalV43(AcBridgeShared* shared) {
        AcExternalContainerSnapshotHeader* h = &g_externalV43Scratch.header;
        const uint32_t observedLo = h->observed_frame_lo;
        const uint32_t observedHi = h->observed_frame_hi;
        h->observed_frame_lo = 0;
        h->observed_frame_hi = 0;
        if (g_externalV43EverPublished &&
                memcmp(&g_externalV43Scratch, &g_externalV43Last,
                       sizeof(AcExternalContainerSnapshot)) == 0) {
            h->observed_frame_lo = observedLo;
            h->observed_frame_hi = observedHi;
            return;
        }
        h->observed_frame_lo = observedLo;
        h->observed_frame_hi = observedHi;
        ++g_externalV43Generation;
        if (!g_externalV43Generation) ++g_externalV43Generation;
        h->generation_lo = (uint32_t)g_externalV43Generation;
        h->generation_hi = (uint32_t)(g_externalV43Generation >> 32);
        AcExternalContainerSnapshot* destination = &shared->inventory_extension.external;
        const uint32_t seq = destination->header.seq;
        AcBridge_ExternalContainerBegin(destination);
        memcpy(reinterpret_cast<uint8_t*>(destination) + sizeof(uint32_t),
               reinterpret_cast<const uint8_t*>(&g_externalV43Scratch) + sizeof(uint32_t),
               sizeof(AcExternalContainerSnapshot) - sizeof(uint32_t));
        destination->header.seq = seq + 1u;
        AcBridge_ExternalContainerEnd(destination);
        h->generation_lo = 0;
        h->generation_hi = 0;
        h->observed_frame_lo = 0;
        h->observed_frame_hi = 0;
        memcpy(&g_externalV43Last, &g_externalV43Scratch,
               sizeof(AcExternalContainerSnapshot));
          g_externalV43EverPublished = true;
      }
}
