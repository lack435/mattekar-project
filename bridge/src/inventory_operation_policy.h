#pragma once

#include "ac_bridge_protocol.h"
#include "ac_vendor_pricing.h"

#include <stdint.h>

#define AC_INVENTORY_NATIVE_FAILURE_MAX 16u

typedef struct AcInventoryNativeFailureScan {
    bool matching;
    bool overflow;
    uint32_t foreign_count;
    uint32_t consumed_seq;
    // v105: the WeenieError the server's InventoryServerSaveFailed gave with the (last) matching
    // notice; 0 when it gave none or no code ring was passed.
    uint32_t matching_code;
} AcInventoryNativeFailureScan;

// Reads the attempt-failed notices recorded after consumedSeq. The cursor only moves forward: with
// nothing new (or the next record not yet published) it stays where it was. Rewinding it would replay
// every earlier notice on the next tick, so an old refusal of the same source (the client names a
// failure after the request it has pending) would fail a later request that the server carried out.
static inline AcInventoryNativeFailureScan AcInventoryOperationScanNativeFailures(
    const volatile uint32_t* ring, const volatile uint32_t* readySeqs,
    uint32_t reservedSeq,
    uint32_t consumedSeq, uint32_t sourceIid,
    const volatile uint32_t* codes = nullptr)
{
    AcInventoryNativeFailureScan result{};
    result.consumed_seq = consumedSeq;
    const uint32_t available = reservedSeq - consumedSeq;
    result.overflow = available > AC_INVENTORY_NATIVE_FAILURE_MAX;
    if (result.overflow) {
        result.consumed_seq = reservedSeq;
        return result;
    }
    uint32_t seq = consumedSeq;
    for (uint32_t index = 0; index < available; ++index) {
        ++seq;
        const uint32_t slot = (seq - 1u) % AC_INVENTORY_NATIVE_FAILURE_MAX;
        if (readySeqs[slot] != seq) break;
        const uint32_t iid = ring[slot];
        if (iid == sourceIid) {
            result.matching = true;
            result.matching_code = codes ? codes[slot] : 0u;
        } else if (iid != 0u) {
            ++result.foreign_count;
        }
        result.consumed_seq = seq;
    }
    return result;
}

// v105: AC_INVENTORY_RESULT_GAME_SCREEN_TEXT when the client showed a centre-screen line after the
// operation's baseline (taken when it went to the game, again when an answered question resumed it).
// While a question is still open the lines are the game's, not this operation's answer.
static inline uint32_t AcInventoryOperationGameScreenTextFlag(
    bool awaitingConfirmation, uint32_t baselineSeq, uint32_t currentSeq)
{
    if (awaitingConfirmation || baselineSeq == currentSeq) return AC_INVENTORY_RESULT_NONE;
    return AC_INVENTORY_RESULT_GAME_SCREEN_TEXT;
}

typedef struct AcInventoryTerminalDelivery {
    uint32_t published_seq;
    uint32_t state;
    uint32_t error;
    uint32_t flags;
    uint32_t native_error;  // v104: the server's WeenieError code with SERVER_REFUSED (v105: or NATIVE_REJECTED)
} AcInventoryTerminalDelivery;

static inline bool AcInventoryOperationLatchTerminalDecision(
    AcInventoryTerminalDelivery& delivery, uint32_t state,
    uint32_t error, uint32_t flags, uint32_t nativeError = 0u)
{
    if (delivery.state != AC_INVENTORY_OPERATION_NONE ||
        state == AC_INVENTORY_OPERATION_NONE) return false;
    delivery.state = state;
    delivery.error = error;
    delivery.flags = flags;
    delivery.native_error = nativeError;
    return true;
}

static inline bool AcInventoryOperationRecordTerminalPublication(
    AcInventoryTerminalDelivery& delivery, uint32_t publishedSeq)
{
    if (delivery.state == AC_INVENTORY_OPERATION_NONE ||
        delivery.published_seq != 0u || publishedSeq == 0u) return false;
    delivery.published_seq = publishedSeq;
    return true;
}

static inline void AcInventoryOperationFinalizeTerminalMailbox(
    AcInventoryOperationMailbox& mailbox, uint32_t requestSeq,
    const AcInventoryTerminalDelivery& delivery)
{
    mailbox.terminal_request_seq = requestSeq;
    mailbox.terminal_result_seq = delivery.published_seq;
    mailbox.terminal_state = delivery.state;
    mailbox.dispatch_state = AC_INVENTORY_DISPATCH_TERMINAL;
}

static inline uint32_t AcInventoryOperationResultSlot(uint32_t seq)
{
    return (seq - 1u) % AC_INVENTORY_RESULT_MAX;
}

static inline bool AcInventoryOperationSequenceReached(uint32_t cursor, uint32_t target)
{
    return cursor != 0u && (cursor == target ||
        AcBridge_InventorySeqDistance(target, cursor) <= AC_INVENTORY_RESULT_MAX);
}

static inline bool AcInventoryOperationResultCapacityAvailable(
    const AcInventoryExtension& ext, uint32_t needed)
{
    const uint32_t published = ext.results.result_publish_seq;
    const uint32_t acknowledged = ext.mailbox.terminal_ack_seq;
    const uint32_t outstanding =
        AcBridge_InventorySeqDistance(acknowledged, published);
    if (outstanding > AC_INVENTORY_RESULT_MAX ||
        needed > AC_INVENTORY_RESULT_MAX - outstanding) {
        return false;
    }

    uint32_t candidates[AC_INVENTORY_RESULT_MAX]{};
    uint32_t count = 0;
    uint32_t seq = acknowledged;
    for (uint32_t index = 0; index < outstanding; ++index) {
        seq = AcBridge_InventorySeqNext(seq);
        const AcInventoryOperationResult& record =
            ext.results.results[AcInventoryOperationResultSlot(seq)];
        if (record.published_seq != seq) return false;
        candidates[count++] = seq;
    }
    seq = published;
    for (uint32_t index = 0; index < needed; ++index) {
        seq = AcBridge_InventorySeqNext(seq);
        const uint32_t slot = AcInventoryOperationResultSlot(seq);
        for (uint32_t existing = 0; existing < count; ++existing) {
            if (AcInventoryOperationResultSlot(candidates[existing]) == slot) {
                return false;
            }
        }
        candidates[count++] = seq;
    }
    return true;
}

static inline uint64_t AcInventoryOperationJoin(uint32_t lo, uint32_t hi)
{
    return (static_cast<uint64_t>(hi) << 32) | lo;
}

static inline bool AcInventoryOperationFindTerminal(
    const AcInventoryExtension& ext, uint64_t requestId,
    AcInventoryOperationResult* out)
{
    if (!requestId) return false;
    const uint32_t published = ext.results.result_publish_seq;
    const uint32_t oldest = ext.results.oldest_retained_seq;
    if (published == 0u || oldest == 0u) return false;
    uint32_t seq = published;
    for (uint32_t offset = 0; offset < AC_INVENTORY_RESULT_MAX; ++offset) {
        const AcInventoryOperationResult& candidate =
            ext.results.results[AcInventoryOperationResultSlot(seq)];
        if (candidate.published_seq == seq &&
            AcInventoryOperationJoin(candidate.request_id_lo, candidate.request_id_hi) == requestId &&
            (candidate.flags & AC_INVENTORY_RESULT_TERMINAL) != 0u) {
            if (out) *out = candidate;
            return true;
        }
        if (seq == oldest) break;
        seq = AcBridge_InventorySeqPrevious(seq);
    }
    return false;
}

static inline bool AcInventoryOperationRecoverPublishedTerminal(
    AcInventoryExtension& ext)
{
    AcInventoryOperationMailbox& mailbox = ext.mailbox;
    if (mailbox.accepted_seq == 0u ||
        mailbox.dispatch_state == AC_INVENTORY_DISPATCH_NONE ||
        mailbox.dispatch_state == AC_INVENTORY_DISPATCH_TERMINAL) {
        return false;
    }
    const uint64_t requestId =
        AcInventoryOperationJoin(mailbox.request_id_lo, mailbox.request_id_hi);
    AcInventoryOperationResult retained{};
    if (!AcInventoryOperationFindTerminal(ext, requestId, &retained) ||
        retained.request_seq != mailbox.accepted_seq) {
        return false;
    }
    mailbox.terminal_request_seq = retained.request_seq;
    mailbox.terminal_result_seq = retained.published_seq;
    mailbox.terminal_state = retained.state;
    mailbox.dispatch_state = AC_INVENTORY_DISPATCH_TERMINAL;
    return true;
}

static inline const AcInventoryNode* AcInventoryOperationFindNode(
    const AcInventorySnapshot& snapshot, uint32_t iid)
{
    for (uint32_t index = 0; index < snapshot.header.node_count; ++index) {
        if (snapshot.nodes[index].iid == iid) return &snapshot.nodes[index];
    }
    return nullptr;
}

// v106 (#1946): whether Mattekar's target-mode hover question may go to the client's own
// predicate. UE's target mode arms only an owned item, so the source must be in the complete
// inventory snapshot; the target is any other object.
static inline bool AcInventoryTargetQueryAskable(
    const AcInventorySnapshot& snapshot, uint32_t sourceIid, uint32_t targetIid)
{
    const uint32_t complete = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
    return sourceIid && targetIid && sourceIid != targetIid &&
        (snapshot.header.flags & complete) == complete &&
        AcInventoryOperationFindNode(snapshot, sourceIid) != nullptr;
}

static inline const AcInventoryNode* AcInventoryOperationFindExternalNode(
    const AcExternalContainerSnapshot& snapshot, uint32_t iid)
{
    if (!iid || snapshot.header.node_count > AC_EXTERNAL_MAX_NODES) return nullptr;
    for (uint32_t index = 0; index < snapshot.header.node_count; ++index) {
        if (snapshot.nodes[index].iid == iid) return &snapshot.nodes[index];
    }
    return nullptr;
}

static inline const AcVendorItem* AcInventoryOperationFindVendorItem(
    const AcVendorSnapshot& snapshot, uint32_t iid)
{
    if (!iid || snapshot.header.item_count > AC_VENDOR_MAX_ITEMS) return nullptr;
    for (uint32_t index = 0; index < snapshot.header.item_count; ++index) {
        if (snapshot.items[index].iid == iid) return &snapshot.items[index];
    }
    return nullptr;
}

static inline uint64_t AcInventoryOperationOwnedStackTotal(
    const AcInventorySnapshot& snapshot, uint32_t wcid)
{
    uint64_t total = 0;
    if (!wcid || snapshot.header.node_count > AC_INVENTORY_MAX_NODES) return 0;
    for (uint32_t index = 0; index < snapshot.header.node_count; ++index) {
        const AcInventoryNode& node = snapshot.nodes[index];
        if (node.wcid == wcid && node.max_stack_size > 1u) {
            total += node.stack_size ? node.stack_size : 1u;
        }
    }
    return total;
}

// #2322: retail's preferred placement (CPlayerSystem::PlaceInBackpack ->
// ItemHolder::AttemptToPlaceInContainer, RVA 0x188F70) reads how much to move from the toolbar's
// split globals (RVA 0x41D7EC, the quantity; 0x41D7F0, the stack it belongs to), which retail sets
// to a stack's count when the player selects it (gmToolbarUI::HandleSelectionChanged, RVA 0x0C0010; VA 0x4C0010).
// ItemHolder::AttemptAutoMerge (0x188A70) merges only into a same-kind stack with room for that
// whole quantity, and the placement splits when the quantity is below the stack. A Take or a Stow
// moves the whole stack, so the bridge writes this count into both globals around the call: a full
// stack then goes to a free slot instead of merging into a partial stack that cannot hold it.
static inline uint32_t AcInventoryOperationWholeStackQuantity(uint32_t stackSize)
{
    return stackSize ? stackSize : 1u;
}

static inline bool AcInventoryOperationDestinationIsOwnedContainer(
    const AcInventorySnapshot& snapshot, uint32_t sourceIid,
    uint32_t destinationIid, uint32_t ordinal)
{
    if (destinationIid == sourceIid) return false;
    if (destinationIid == snapshot.header.player_iid) {
        return ordinal < snapshot.header.item_capacity;
    }
    const AcInventoryNode* destination =
        AcInventoryOperationFindNode(snapshot, destinationIid);
    if (!destination || destination->item_capacity == 0u ||
        ordinal >= destination->item_capacity) return false;
    uint32_t cursor = destination->parent_iid;
    for (uint32_t depth = 0; cursor != 0u && depth <= 16u; ++depth) {
        if (cursor == sourceIid) return false;
        if (cursor == snapshot.header.player_iid) break;
        const AcInventoryNode* parent = AcInventoryOperationFindNode(snapshot, cursor);
        if (!parent) break;
        cursor = parent->parent_iid;
    }
    return true;
}

static inline bool AcInventoryOperationTakeDestinationIsOwnedContainer(
    const AcInventorySnapshot& snapshot, const AcInventoryNode& source,
    uint32_t destinationIid, uint32_t ordinal)
{
    const bool sourceIsContainer =
        source.slot_kind == AC_INVENTORY_SLOT_CONTAINER;
    uint32_t capacity = 0u;
    if (destinationIid == snapshot.header.player_iid) {
        capacity = sourceIsContainer
            ? snapshot.header.container_capacity : snapshot.header.item_capacity;
    } else {
        const AcInventoryNode* destination =
            AcInventoryOperationFindNode(snapshot, destinationIid);
        if (!destination) return false;
        capacity = sourceIsContainer
            ? destination->container_capacity : destination->item_capacity;
    }
    if (ordinal >= capacity || snapshot.header.node_count > AC_INVENTORY_MAX_NODES) {
        return false;
    }
    for (uint32_t index = 0; index < snapshot.header.node_count; ++index) {
        const AcInventoryNode& child = snapshot.nodes[index];
        const bool childIsContainer =
            child.slot_kind == AC_INVENTORY_SLOT_CONTAINER;
        if (child.wielded == 0u && child.parent_iid == destinationIid &&
            child.ordinal == ordinal && childIsContainer == sourceIsContainer) {
            return false;
        }
    }
    return true;
}

// A pack directly inside the open container's root (retail's container list): a store may
// target it as well as the root (#1800).
static inline const AcInventoryNode* AcInventoryOperationFindExternalRootPack(
    const AcExternalContainerSnapshot& external, uint32_t iid)
{
    const AcInventoryNode* node = AcInventoryOperationFindExternalNode(external, iid);
    if (!node || node->parent_iid != external.header.root_iid ||
        node->parent_kind != AC_INVENTORY_PARENT_EXTERNAL ||
        node->slot_kind != AC_INVENTORY_SLOT_CONTAINER) {
        return nullptr;
    }
    return node;
}

// A free slot of the open container's root, in the source's namespace (items or packs), or a
// free item slot of one of the root's packs (a pack never goes into a pack).
static inline bool AcInventoryOperationStoreDestinationIsExternalSlot(
    const AcExternalContainerSnapshot& external, const AcInventoryNode& source,
    uint32_t destinationIid, uint32_t ordinal)
{
    const AcExternalContainerSnapshotHeader& header = external.header;
    if (!header.root_iid || source.wielded != 0u ||
        header.node_count > AC_EXTERNAL_MAX_NODES) return false;
    const bool sourceIsContainer =
        source.slot_kind == AC_INVENTORY_SLOT_CONTAINER;
    if (!sourceIsContainer && source.slot_kind != AC_INVENTORY_SLOT_ITEM) return false;
    uint32_t capacity = 0u;
    if (destinationIid == header.root_iid) {
        capacity = sourceIsContainer ? header.container_capacity : header.item_capacity;
    } else {
        const AcInventoryNode* pack =
            AcInventoryOperationFindExternalRootPack(external, destinationIid);
        if (!pack || sourceIsContainer) return false;
        capacity = pack->item_capacity;
    }
    if (ordinal >= capacity) return false;
    for (uint32_t index = 0; index < header.node_count; ++index) {
        const AcInventoryNode& child = external.nodes[index];
        const bool childIsContainer =
            child.slot_kind == AC_INVENTORY_SLOT_CONTAINER;
        if (child.parent_iid == destinationIid && child.ordinal == ordinal &&
            childIsContainer == sourceIsContainer) {
            return false;
        }
    }
    return true;
}

static inline bool AcInventoryOperationDestinationIsHouseHook(
    const AcExternalContainerSnapshot& external, const AcInventoryNode& source,
    uint32_t destinationIid, uint32_t ordinal)
{
    const AcExternalContainerSnapshotHeader& header = external.header;
    if (destinationIid != header.root_iid || source.wielded != 0u ||
        source.slot_kind != AC_INVENTORY_SLOT_ITEM || ordinal >= header.item_capacity ||
        header.node_count > AC_EXTERNAL_MAX_NODES) return false;
    for (uint32_t index = 0; index < header.node_count; ++index) {
        const AcInventoryNode& child = external.nodes[index];
        if (child.parent_iid == destinationIid &&
            child.slot_kind == AC_INVENTORY_SLOT_ITEM && child.ordinal == ordinal) {
            return false;
        }
    }
    return true;
}

// The retail paper doll's drop onto a slot (gmPaperDollUI::AcceptDragObject 0x4A3E80, ADR 0017
// s12). Wield locations: the weapon slot is the composite 0x3500000 (melee, missile, held,
// two-handed); a head, hands, feet, clothing or cloak slot (0x80001FF) is worn through AutoWear.
#define AC_INVENTORY_LOC_MELEE_WEAPON  0x00100000u
#define AC_INVENTORY_LOC_SHIELD        0x00200000u
#define AC_INVENTORY_LOC_WEAPON_SLOT   0x03500000u
#define AC_INVENTORY_LOC_WEAR_SLOTS    0x080001FFu
#define AC_INVENTORY_LOC_WRIST_LEFT    0x00010000u
#define AC_INVENTORY_LOC_WRIST_RIGHT   0x00020000u
#define AC_INVENTORY_LOC_FINGER_LEFT   0x00040000u
#define AC_INVENTORY_LOC_FINGER_RIGHT  0x00080000u

// UI_SLOT_SIDE, CPlayerSystem::AutoWield's second argument.
enum AcInventorySlotSide {
    AC_INVENTORY_SLOT_SIDE_NULL = 0,
    AC_INVENTORY_SLOT_SIDE_LEFT = 1,
    AC_INVENTORY_SLOT_SIDE_RIGHT = 2,
};

// A doll slot the item may go in: one location bit (or the weapon slot) among its valid locations;
// a melee weapon also goes on the shield slot (dual wield), as the doll allows.
static inline bool AcInventoryOperationEquipSlotAccepts(uint32_t validLocations, uint32_t slot)
{
    if (!slot || (slot != AC_INVENTORY_LOC_WEAPON_SLOT && (slot & (slot - 1u)) != 0u)) return false;
    if (slot == AC_INVENTORY_LOC_SHIELD &&
        (validLocations & AC_INVENTORY_LOC_MELEE_WEAPON) != 0u) return true;
    return (validLocations & slot) != 0u;
}

// The side AutoWield takes for a slot: the left wrist, finger or shield slot (the doll's dual-wield
// case sets it), the right wrist or finger, else none.
static inline uint32_t AcInventoryOperationEquipSlotSide(uint32_t slot)
{
    if (slot == AC_INVENTORY_LOC_WRIST_LEFT || slot == AC_INVENTORY_LOC_FINGER_LEFT ||
        slot == AC_INVENTORY_LOC_SHIELD) return AC_INVENTORY_SLOT_SIDE_LEFT;
    if (slot == AC_INVENTORY_LOC_WRIST_RIGHT || slot == AC_INVENTORY_LOC_FINGER_RIGHT)
        return AC_INVENTORY_SLOT_SIDE_RIGHT;
    return AC_INVENTORY_SLOT_SIDE_NULL;
}

// The doll wears (AutoWear) rather than wields (AutoWield with unblock) on these slots.
static inline bool AcInventoryOperationEquipSlotWears(uint32_t slot)
{
    return (slot & AC_INVENTORY_LOC_WEAR_SLOTS) != 0u;
}

// VENDOR_CLOSE names the session the player saw. Every VendorInfo starts a new session (the refresh
// after a buy or sell included), so a refresh landing between the request and its dispatch leaves the
// current session one past the requested one; that is still the window the player closed.
static inline bool AcInventoryOperationVendorCloseSessionMatches(uint32_t requested, uint32_t current)
{
    if (!requested || !current) return false;
    uint32_t successor = requested + 1u;
    if (!successor) successor = 1u;
    return current == requested || current == successor;
}

// v122 (#2290): the source of a SPLIT_FROM_WORLD, read off its weenie on the main thread just
// before validation; the bridge's snapshots hold only owned and open-container items. iid is 0
// when the client has no weenie for the source.
typedef struct AcInventoryWorldStack {
    uint32_t iid;
    uint32_t wcid;
    uint32_t stack_size;
    uint32_t max_stack_size;
    uint32_t container_iid;
    uint32_t wielder_iid;
    // #3491: what a whole object taken off the ground is (a pack goes in a container slot).
    uint32_t item_type;
    uint32_t items_capacity;
    // #3490: PublicWeenieDesc._bitfield; a stuck object (a chest, a portal) is never picked up.
    uint32_t bitfield;
} AcInventoryWorldStack;

static const uint32_t AC_INVENTORY_WEENIE_STUCK = AC_WEENIE_BITFIELD_STUCK;

// ItemType's container bit (a pack): its weenie also has items capacity (re/offsets/inventory-wield.md).
static const uint32_t AC_INVENTORY_ITEM_TYPE_CONTAINER = 0x200u;

// #3491: a non-stackable object on the ground (a pack, a weapon) is taken whole: a pack reads stack 0
// and max stack 0 on its weenie, not 1.
static inline bool AcInventoryOperationWorldSourceIsSingle(const AcInventoryWorldStack& source)
{
    return source.max_stack_size <= 1u;
}

static inline bool AcInventoryOperationWorldSourceIsPack(const AcInventoryWorldStack& source)
{
    return (source.item_type & AC_INVENTORY_ITEM_TYPE_CONTAINER) != 0u || source.items_capacity != 0u;
}

// The open external container a request names by its expected generation: the same container session
// the player saw, complete, valid and active (a TAKE_*, STORE_EXACT, PLACE_HOOK_EXACT, CLOSE_EXTERNAL, or
// a SPLIT_FROM_WORLD out of it).
static inline uint32_t AcInventoryOperationValidateExternalSession(
    const AcInventoryExtension& ext, const AcInventoryOperationMailbox& mailbox)
{
    const AcExternalContainerSnapshotHeader& external = ext.external.header;
    if (AcInventoryOperationJoin(mailbox.expected_external_generation_lo,
                                 mailbox.expected_external_generation_hi) !=
        AcInventoryOperationJoin(external.generation_lo,
                                 external.generation_hi)) {
        return AC_INVENTORY_ERROR_STALE_GENERATION;
    }
    if (external.schema != AC_EXTERNAL_SNAPSHOT_SCHEMA ||
        external.byte_size != sizeof(AcExternalContainerSnapshot) ||
        external.player_epoch != mailbox.player_epoch ||
        (external.flags & (AC_INVENTORY_SNAPSHOT_VALID |
                           AC_INVENTORY_SNAPSHOT_COMPLETE)) !=
            (AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE) ||
        (external.external_flags & AC_EXTERNAL_CONTAINER_ACTIVE) == 0u) {
        return AC_INVENTORY_ERROR_INVALID_REQUEST;
    }
    return AC_INVENTORY_ERROR_NONE;
}

// Part of a stack into an owned pack (re/offsets/inventory-wield.md, "Taking part of a ground
// stack"): a stack lying on the landblock (no container, no wielder), or (v123, #2300) a stack in the
// open external container, held by its root or one of the root's packs, in the session the request
// names. An owned stack takes SPLIT, so it is refused here. The quantity is at most the stack, counted
// on its live weenie: the whole of it (v141, #2942) is retail's same drag without a split, a put. The
// destination is checked as an owned SPLIT's is. The server decides the rest (range, burden, room, a
// corpse's looting permission), as it does for retail's drag.
static inline bool AcInventoryOperationIsGroundMerge(const AcInventoryOperationMailbox& mailbox)
{
    return mailbox.action == AC_INVENTORY_ACTION_MERGE &&
        (mailbox.flags & AC_INVENTORY_REQUEST_MERGE_FROM_GROUND) != 0u;
}

static inline uint32_t AcInventoryOperationValidateGroundMerge(
    const AcInventoryExtension& ext, const AcInventoryOperationMailbox& mailbox,
    const AcInventoryWorldStack& source)
{
    if (mailbox.flags != AC_INVENTORY_REQUEST_MERGE_FROM_GROUND ||
        mailbox.destination_iid || mailbox.ordinal_or_wield_location || !mailbox.source_iid ||
        mailbox.source_iid == ext.inventory.header.player_iid ||
        AcInventoryOperationFindNode(ext.inventory, mailbox.source_iid) ||
        AcInventoryOperationFindExternalNode(ext.external, mailbox.source_iid)) {
        return AC_INVENTORY_ERROR_INVALID_REQUEST;
    }
    if (source.iid != mailbox.source_iid) {
        return AC_INVENTORY_ERROR_SOURCE_NOT_FOUND;
    }
    if (source.container_iid || source.wielder_iid ||
        (source.bitfield & AC_INVENTORY_WEENIE_STUCK) != 0u) {
        return AC_INVENTORY_ERROR_INVALID_REQUEST;
    }
    const AcInventoryNode* target = AcInventoryOperationFindNode(ext.inventory, mailbox.target_iid);
    if (!target || target->slot_kind != AC_INVENTORY_SLOT_ITEM) {
        return AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND;
    }
    if (!mailbox.quantity || !source.wcid || source.wcid != target->wcid ||
        source.max_stack_size <= 1u || source.max_stack_size != target->max_stack_size ||
        source.stack_size > source.max_stack_size || !target->stack_size ||
        target->stack_size >= target->max_stack_size || mailbox.quantity > source.stack_size ||
        mailbox.quantity > target->max_stack_size - target->stack_size) {
        return AC_INVENTORY_ERROR_INVALID_QUANTITY;
    }
    return AC_INVENTORY_ERROR_NONE;
}

static inline uint32_t AcInventoryOperationValidateWorldSplit(
    const AcInventoryExtension& ext, const AcInventoryOperationMailbox& mailbox,
    const AcInventoryWorldStack& source)
{
    if (mailbox.flags || mailbox.target_iid || !mailbox.source_iid ||
        mailbox.source_iid == ext.inventory.header.player_iid ||
        AcInventoryOperationFindNode(ext.inventory, mailbox.source_iid)) {
        return AC_INVENTORY_ERROR_INVALID_REQUEST;
    }
    const AcInventoryNode* externalSource =
        AcInventoryOperationFindExternalNode(ext.external, mailbox.source_iid);
    if (externalSource) {
        const uint32_t externalError = AcInventoryOperationValidateExternalSession(ext, mailbox);
        if (externalError != AC_INVENTORY_ERROR_NONE) return externalError;
        const uint32_t root = ext.external.header.root_iid;
        if (!root || externalSource->slot_kind != AC_INVENTORY_SLOT_ITEM) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
        if (!source.iid || source.iid != mailbox.source_iid) return AC_INVENTORY_ERROR_SOURCE_NOT_FOUND;
        if (source.wielder_iid || !source.container_iid || source.wcid != externalSource->wcid ||
            (source.container_iid != root &&
             !AcInventoryOperationFindExternalRootPack(ext.external, source.container_iid))) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
    } else {
        if (!source.iid || source.iid != mailbox.source_iid) return AC_INVENTORY_ERROR_SOURCE_NOT_FOUND;
        if (source.container_iid || source.wielder_iid) return AC_INVENTORY_ERROR_INVALID_REQUEST;
        // #3491: a single object lying on the ground is taken whole (retail's drag of it into a pack slot
        // or a pack): a pack into one of the player's container slots, anything else into an item slot.
        // An open container's single item takes TAKE_EXACT instead.
        if (AcInventoryOperationWorldSourceIsSingle(source)) {
            if (mailbox.quantity != 1u) return AC_INVENTORY_ERROR_INVALID_QUANTITY;
            // #3490: a drag from the world can start on anything loose; the stuck ones stay where they are.
            if (source.bitfield & AC_INVENTORY_WEENIE_STUCK) return AC_INVENTORY_ERROR_INVALID_REQUEST;
            if (AcInventoryOperationWorldSourceIsPack(source)) {
                return mailbox.destination_iid == ext.inventory.header.player_iid &&
                    mailbox.ordinal_or_wield_location < ext.inventory.header.container_capacity
                    ? AC_INVENTORY_ERROR_NONE : AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND;
            }
            return AcInventoryOperationDestinationIsOwnedContainer(ext.inventory, mailbox.source_iid,
                mailbox.destination_iid, mailbox.ordinal_or_wield_location)
                ? AC_INVENTORY_ERROR_NONE : AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND;
        }
    }
    if (source.max_stack_size <= 1u || !mailbox.quantity ||
        mailbox.quantity > source.stack_size) {
        return AC_INVENTORY_ERROR_INVALID_QUANTITY;
    }
    if (!AcInventoryOperationDestinationIsOwnedContainer(ext.inventory,
            mailbox.source_iid, mailbox.destination_iid,
            mailbox.ordinal_or_wield_location)) {
        return AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND;
    }
    return AC_INVENTORY_ERROR_NONE;
}

// SPLIT binds the external generation only for an incoming external placement.
// An ordinary owned-to-owned split leaves that binding zero.
static inline bool AcInventoryOperationIsExternalSplit(const AcInventoryOperationMailbox& mailbox)
{
    return mailbox.action == AC_INVENTORY_ACTION_SPLIT &&
        AcInventoryOperationJoin(mailbox.expected_external_generation_lo,
            mailbox.expected_external_generation_hi) != 0u;
}

static inline uint32_t AcInventoryOperationValidateRequest(
    const AcInventoryExtension& ext, const AcInventoryOperationMailbox& mailbox,
    const AcInventoryWorldStack& worldSource)
{
    const bool closeExternal = mailbox.action == AC_INVENTORY_ACTION_CLOSE_EXTERNAL;
    const bool takePreferred = mailbox.action == AC_INVENTORY_ACTION_TAKE_PREFERRED;
    const bool takeExact = mailbox.action == AC_INVENTORY_ACTION_TAKE_EXACT;
    const bool take = takePreferred || takeExact;
    const bool storeExact = mailbox.action == AC_INVENTORY_ACTION_STORE_EXACT;
    const bool externalSplit = AcInventoryOperationIsExternalSplit(mailbox);
    const bool placeHookExact = mailbox.action == AC_INVENTORY_ACTION_PLACE_HOOK_EXACT;
    const bool give = mailbox.action == AC_INVENTORY_ACTION_GIVE;
    const bool drop = mailbox.action == AC_INVENTORY_ACTION_DROP;
    const bool transfer = give || drop;
    const bool vendorCommit = mailbox.action == AC_INVENTORY_ACTION_VENDOR_COMMIT;
    const bool useSourceOnTarget =
        mailbox.action == AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET;
    const bool equipSlot = mailbox.action == AC_INVENTORY_ACTION_EQUIP_SLOT;
    const bool vendorClose = mailbox.action == AC_INVENTORY_ACTION_VENDOR_CLOSE;
    const bool worldSplit = mailbox.action == AC_INVENTORY_ACTION_SPLIT_FROM_WORLD;
    if (mailbox.schema != AC_INVENTORY_MAILBOX_SCHEMA ||
          !AcInventoryOperationJoin(mailbox.request_id_lo, mailbox.request_id_hi) ||
          ((mailbox.action < AC_INVENTORY_ACTION_USE ||
            mailbox.action > AC_INVENTORY_ACTION_SPLIT) &&
             !take && !storeExact && !placeHookExact && !transfer && !closeExternal &&
             !vendorCommit && !useSourceOnTarget && !equipSlot && !vendorClose && !worldSplit)) {
        return AC_INVENTORY_ERROR_INVALID_REQUEST;
    }
    if (mailbox.bridge_epoch != ext.header.bridge_epoch ||
        mailbox.player_epoch != ext.inventory.header.player_epoch) {
        return AC_INVENTORY_ERROR_STALE_EPOCH;
    }
    if (AcInventoryOperationJoin(mailbox.expected_inventory_generation_lo,
                                 mailbox.expected_inventory_generation_hi) !=
        AcInventoryOperationJoin(ext.inventory.header.generation_lo,
                                 ext.inventory.header.generation_hi)) {
        return AC_INVENTORY_ERROR_STALE_GENERATION;
    }
    if ((ext.inventory.header.flags & (AC_INVENTORY_SNAPSHOT_VALID |
                                       AC_INVENTORY_SNAPSHOT_COMPLETE)) !=
        (AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE)) {
        return AC_INVENTORY_ERROR_SNAPSHOT_INCOMPLETE;
    }
    if (worldSplit) return AcInventoryOperationValidateWorldSplit(ext, mailbox, worldSource);
    if (AcInventoryOperationIsGroundMerge(mailbox)) {
        return AcInventoryOperationValidateGroundMerge(ext, mailbox, worldSource);
    }
    if (vendorClose) {
        // The open vendor's session and nothing else; no expected vendor generation, since a stock
        // or currency refresh does not change which window the player closed, and no complete
        // stock list, which the close does not use (an overflowing or malformed one still closes).
        const AcVendorSnapshotHeader& vendor = ext.vendor.header;
        if (!mailbox.source_iid || mailbox.flags || mailbox.target_iid ||
                mailbox.destination_iid || mailbox.ordinal_or_wield_location ||
                mailbox.quantity || mailbox.vendor_line_count ||
                mailbox.vendor_currency_wcid || mailbox.vendor_total) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
        if (vendor.schema != AC_VENDOR_SNAPSHOT_SCHEMA ||
                vendor.byte_size != sizeof(AcVendorSnapshot) ||
                vendor.player_epoch != mailbox.player_epoch ||
                vendor.close_reason != AC_VENDOR_CLOSE_NONE ||
                (vendor.flags & (AC_VENDOR_SNAPSHOT_VALID | AC_VENDOR_SNAPSHOT_ACTIVE)) !=
                    (AC_VENDOR_SNAPSHOT_VALID | AC_VENDOR_SNAPSHOT_ACTIVE) ||
                vendor.vendor_iid != mailbox.source_iid) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
        return AcInventoryOperationVendorCloseSessionMatches(
                mailbox.vendor_session_generation, vendor.session_generation)
            ? AC_INVENTORY_ERROR_NONE
            : AC_INVENTORY_ERROR_STALE_GENERATION;
    }
    if (vendorCommit) {
        const AcVendorSnapshotHeader& vendor = ext.vendor.header;
        const uint32_t vendorFlags = mailbox.flags &
            (AC_INVENTORY_REQUEST_VENDOR_BUY | AC_INVENTORY_REQUEST_VENDOR_SELL);
        if (vendorFlags != AC_INVENTORY_REQUEST_VENDOR_BUY &&
                vendorFlags != AC_INVENTORY_REQUEST_VENDOR_SELL) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
        if ((mailbox.flags & ~(AC_INVENTORY_REQUEST_VENDOR_BUY |
                              AC_INVENTORY_REQUEST_VENDOR_SELL)) != 0u ||
                mailbox.target_iid || mailbox.destination_iid ||
                mailbox.ordinal_or_wield_location || mailbox.quantity ||
                mailbox.source_iid != vendor.vendor_iid ||
                mailbox.vendor_session_generation != vendor.session_generation ||
                mailbox.vendor_currency_wcid != vendor.currency_wcid ||
                !mailbox.vendor_line_count ||
                mailbox.vendor_line_count > AC_VENDOR_MAX_ITEMS ||
                !mailbox.vendor_total) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
        if (AcInventoryOperationJoin(mailbox.expected_vendor_generation_lo,
                                     mailbox.expected_vendor_generation_hi) !=
                AcInventoryOperationJoin(vendor.generation_lo,
                                         vendor.generation_hi)) {
            return AC_INVENTORY_ERROR_STALE_GENERATION;
        }
        if (vendor.schema != AC_VENDOR_SNAPSHOT_SCHEMA ||
                vendor.byte_size != sizeof(AcVendorSnapshot) ||
                vendor.player_epoch != mailbox.player_epoch ||
                !vendor.session_generation || !vendor.response_generation ||
                vendor.close_reason != AC_VENDOR_CLOSE_NONE ||
                (vendor.flags & (AC_VENDOR_SNAPSHOT_VALID |
                                 AC_VENDOR_SNAPSHOT_COMPLETE |
                                 AC_VENDOR_SNAPSHOT_ACTIVE)) !=
                    (AC_VENDOR_SNAPSHOT_VALID |
                     AC_VENDOR_SNAPSHOT_COMPLETE |
                     AC_VENDOR_SNAPSHOT_ACTIVE)) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
        uint64_t total = 0u;
        for (uint32_t index = 0; index < mailbox.vendor_line_count; ++index) {
            const AcVendorTransactionLine& line = mailbox.vendor_lines[index];
            if (!line.iid || !line.wcid || !line.quantity ||
                    line.quantity > 5000u || !line.unit_price) {
                return AC_INVENTORY_ERROR_INVALID_QUANTITY;
            }
            for (uint32_t prior = 0; prior < index; ++prior) {
                if (mailbox.vendor_lines[prior].iid == line.iid) {
                    return AC_INVENTORY_ERROR_INVALID_REQUEST;
                }
            }
            const AcVendorItem* item =
                AcInventoryOperationFindVendorItem(ext.vendor, line.iid);
            if (!item || item->wcid != line.wcid ||
                    item->unit_price != line.unit_price ||
                    item->currency_wcid != mailbox.vendor_currency_wcid) {
                return AC_INVENTORY_ERROR_STALE_GENERATION;
            }
            if (vendorFlags == AC_INVENTORY_REQUEST_VENDOR_BUY) {
                if ((item->flags & (AC_VENDOR_ITEM_STOCK |
                                    AC_VENDOR_ITEM_RECENTLY_SOLD)) == 0u ||
                        ((item->flags & AC_VENDOR_ITEM_UNLIMITED) == 0u &&
                         line.quantity > item->maximum_quantity)) {
                    return AC_INVENTORY_ERROR_INVALID_QUANTITY;
                }
            } else {
                // A sale is of whole items: retail's sell list carries each item's whole stack
                // (gmVendorUI::RecordContents), and the server takes and pays for the whole item
                // whatever amount a line names, so part of a stack is refused here.
                const AcInventoryNode* owned =
                    AcInventoryOperationFindNode(ext.inventory, line.iid);
                const uint32_t ownedQuantity = owned
                    ? (owned->stack_size ? owned->stack_size : 1u) : 0u;
                if ((item->flags & (AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE |
                                    AC_VENDOR_ITEM_ACCEPTED)) !=
                        (AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE |
                         AC_VENDOR_ITEM_ACCEPTED) ||
                        !owned || line.quantity != ownedQuantity) {
                    return AC_INVENTORY_ERROR_INVALID_QUANTITY;
                }
            }
            const uint64_t lineTotal = vendorFlags == AC_INVENTORY_REQUEST_VENDOR_BUY
                ? AcVendorPurchasePrice(item->unit_value, item->item_type,
                    vendor.sell_price_multiplier, line.quantity)
                : static_cast<uint64_t>(line.unit_price) * line.quantity;
            if (!lineTotal) return AC_INVENTORY_ERROR_INVALID_QUANTITY;
            total += lineTotal;
            if (total > UINT32_MAX) return AC_INVENTORY_ERROR_INVALID_QUANTITY;
        }
        if (total != mailbox.vendor_total ||
                (vendorFlags == AC_INVENTORY_REQUEST_VENDOR_BUY &&
                 total > vendor.available_currency)) {
            return AC_INVENTORY_ERROR_INVALID_QUANTITY;
        }
        return AC_INVENTORY_ERROR_NONE;
    }
    if (take || storeExact || externalSplit || placeHookExact || closeExternal) {
        const AcExternalContainerSnapshotHeader& external = ext.external.header;
        const uint32_t externalError = AcInventoryOperationValidateExternalSession(ext, mailbox);
        if (externalError != AC_INVENTORY_ERROR_NONE) return externalError;
        if (closeExternal) {
            if (mailbox.target_iid || mailbox.destination_iid ||
                mailbox.ordinal_or_wield_location || mailbox.quantity ||
                external.root_iid != mailbox.source_iid) {
                return AC_INVENTORY_ERROR_INVALID_REQUEST;
            }
            return AC_INVENTORY_ERROR_NONE;
        }
        if (externalSplit) {
            const AcInventoryNode* ownedSource =
                AcInventoryOperationFindNode(ext.inventory, mailbox.source_iid);
            if (!ownedSource) return AC_INVENTORY_ERROR_SOURCE_NOT_FOUND;
            if (mailbox.flags || mailbox.target_iid || !mailbox.destination_iid ||
                (external.external_flags & AC_EXTERNAL_CONTAINER_HOUSE_HOOK) != 0u) {
                return AC_INVENTORY_ERROR_INVALID_REQUEST;
            }
            if (ownedSource->slot_kind != AC_INVENTORY_SLOT_ITEM ||
                ownedSource->max_stack_size <= 1u || !mailbox.quantity ||
                mailbox.quantity >= ownedSource->stack_size) {
                return AC_INVENTORY_ERROR_INVALID_QUANTITY;
            }
            return AcInventoryOperationStoreDestinationIsExternalSlot(ext.external,
                *ownedSource, mailbox.destination_iid, mailbox.ordinal_or_wield_location)
                ? AC_INVENTORY_ERROR_NONE : AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND;
        }
        if (storeExact) {
            // Retail puts an owned item into any open container that is not a housing hook
            // (gmExternalContainerUI_DragItemAcceptable -> ItemHolder_CheckHookStatus); a hook
            // takes PLACE_HOOK_EXACT. The destination is the root or one of its packs (retail's
            // container list; items only). The server decides the rest (ADR 0017 s17).
            if ((external.external_flags & AC_EXTERNAL_CONTAINER_HOUSE_HOOK) != 0u ||
                !external.root_iid || mailbox.target_iid != external.root_iid ||
                !mailbox.destination_iid || mailbox.quantity) {
                return AC_INVENTORY_ERROR_INVALID_REQUEST;
            }
            const AcInventoryNode* ownedSource =
                AcInventoryOperationFindNode(ext.inventory, mailbox.source_iid);
            if (!ownedSource) return AC_INVENTORY_ERROR_SOURCE_NOT_FOUND;
            return AcInventoryOperationStoreDestinationIsExternalSlot(
                ext.external, *ownedSource, mailbox.destination_iid,
                mailbox.ordinal_or_wield_location)
                ? AC_INVENTORY_ERROR_NONE
                : AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND;
        }
        if (placeHookExact) {
            if ((external.external_flags & AC_EXTERNAL_CONTAINER_HOUSE_HOOK) == 0u ||
                !external.root_iid || mailbox.target_iid != external.root_iid ||
                mailbox.destination_iid != external.root_iid || mailbox.quantity) {
                return AC_INVENTORY_ERROR_INVALID_REQUEST;
            }
            const AcInventoryNode* ownedSource =
                AcInventoryOperationFindNode(ext.inventory, mailbox.source_iid);
            if (!ownedSource) return AC_INVENTORY_ERROR_SOURCE_NOT_FOUND;
            return AcInventoryOperationDestinationIsHouseHook(
                ext.external, *ownedSource, mailbox.destination_iid,
                mailbox.ordinal_or_wield_location)
                ? AC_INVENTORY_ERROR_NONE
                : AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND;
        }
        if (!external.root_iid || mailbox.target_iid != external.root_iid ||
            mailbox.quantity) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
        const AcInventoryNode* externalSource =
            AcInventoryOperationFindExternalNode(ext.external, mailbox.source_iid);
        if (!externalSource) return AC_INVENTORY_ERROR_SOURCE_NOT_FOUND;
        if (takePreferred) {
            if (mailbox.destination_iid || mailbox.ordinal_or_wield_location) {
                return AC_INVENTORY_ERROR_INVALID_REQUEST;
            }
        } else if (!AcInventoryOperationTakeDestinationIsOwnedContainer(
                ext.inventory, *externalSource, mailbox.destination_iid,
                mailbox.ordinal_or_wield_location)) {
            return AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND;
        }
        return AC_INVENTORY_ERROR_NONE;
    }
    const AcInventoryNode* source =
        AcInventoryOperationFindNode(ext.inventory, mailbox.source_iid);
    if (!source) return AC_INVENTORY_ERROR_SOURCE_NOT_FOUND;
    if (useSourceOnTarget) {
        // The target may be the player (a healing kit on yourself): the client's
        // own compatibility predicate owns self-target legality, and the dispatch
        // asks it before entering target mode.
        if (mailbox.flags || !mailbox.target_iid ||
            mailbox.target_iid == mailbox.source_iid ||
            mailbox.destination_iid || mailbox.ordinal_or_wield_location ||
            mailbox.quantity) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
        return AC_INVENTORY_ERROR_NONE;
    }
    if (transfer) {
        const uint32_t sourceCount = source->stack_size ? source->stack_size : 1u;
        if (mailbox.flags || mailbox.destination_iid ||
            mailbox.ordinal_or_wield_location) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
        if (!mailbox.quantity || mailbox.quantity > sourceCount ||
            (source->max_stack_size <= 1u && mailbox.quantity != 1u)) {
            return AC_INVENTORY_ERROR_INVALID_QUANTITY;
        }
        if ((give && (!mailbox.target_iid ||
                      mailbox.target_iid == mailbox.source_iid ||
                      mailbox.target_iid == ext.inventory.header.player_iid)) ||
            (drop && mailbox.target_iid)) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
        return AC_INVENTORY_ERROR_NONE;
    }
    if (mailbox.action == AC_INVENTORY_ACTION_EQUIP_EXACT) {
        const uint32_t location = mailbox.ordinal_or_wield_location;
        if (!location || (location & (location - 1u)) != 0u ||
            (source->valid_wield_locations & location) == 0u) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
    }
    if (equipSlot) {
        if (mailbox.flags || mailbox.target_iid || mailbox.destination_iid ||
            mailbox.quantity || source->slot_kind == AC_INVENTORY_SLOT_CONTAINER ||
            !AcInventoryOperationEquipSlotAccepts(source->valid_wield_locations,
                mailbox.ordinal_or_wield_location)) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
    }
    if (mailbox.action == AC_INVENTORY_ACTION_MOVE_EXACT ||
        mailbox.action == AC_INVENTORY_ACTION_SPLIT) {
        // A worn source can move whole or split into an owned pack. A positive, partial quantity
        // leaves the worn remainder equipped, as a drop onto an empty retail Inventory cell does.
        const bool wornSource = source->slot_kind == AC_INVENTORY_SLOT_WIELDED;
        // #3487: a side pack moves to another of the player's container slots (retail's drop in the
        // pack column); an occupied place is an insert (live-verified on ACE 2026-10-24).
        // A container-slot object never enters an item slot (a pack's), whatever its capacities, and only
        // a side pack (one directly in the player) moves between the player's container slots.
        const bool packMove = mailbox.action == AC_INVENTORY_ACTION_MOVE_EXACT &&
            source->slot_kind == AC_INVENTORY_SLOT_CONTAINER &&
            source->parent_kind == AC_INVENTORY_PARENT_PLAYER &&
            source->parent_iid == ext.inventory.header.player_iid &&
            mailbox.destination_iid == ext.inventory.header.player_iid;
        if (source->slot_kind != AC_INVENTORY_SLOT_ITEM && !wornSource && !packMove) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
        if (packMove) {
            if (mailbox.ordinal_or_wield_location >= ext.inventory.header.container_capacity) {
                return AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND;
            }
        } else if (!AcInventoryOperationDestinationIsOwnedContainer(ext.inventory,
                mailbox.source_iid, mailbox.destination_iid,
                mailbox.ordinal_or_wield_location)) {
            return AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND;
        }
    }
    if (mailbox.action == AC_INVENTORY_ACTION_MERGE) {
        const AcInventoryNode* target =
            AcInventoryOperationFindNode(ext.inventory, mailbox.target_iid);
        if (!target || target->iid == source->iid) {
            return AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND;
        }
        const uint32_t sourceCount = source->stack_size ? source->stack_size : 1u;
        const uint32_t targetCount = target->stack_size ? target->stack_size : 1u;
        if (!mailbox.quantity || source->wcid != target->wcid ||
            source->max_stack_size <= 1u ||
            source->max_stack_size != target->max_stack_size ||
            targetCount >= target->max_stack_size ||
            mailbox.quantity > sourceCount ||
            mailbox.quantity > target->max_stack_size - targetCount) {
            return AC_INVENTORY_ERROR_INVALID_QUANTITY;
        }
    }
    if (mailbox.action == AC_INVENTORY_ACTION_SPLIT &&
        (source->max_stack_size <= 1u || !mailbox.quantity ||
         mailbox.quantity >= source->stack_size)) {
        return AC_INVENTORY_ERROR_INVALID_QUANTITY;
    }
    return AC_INVENTORY_ERROR_NONE;
}

// Every action but SPLIT_FROM_WORLD validates from the snapshots alone.
static inline uint32_t AcInventoryOperationValidateRequest(
    const AcInventoryExtension& ext, const AcInventoryOperationMailbox& mailbox)
{
    return AcInventoryOperationValidateRequest(ext, mailbox, AcInventoryWorldStack{});
}

static inline bool AcInventoryOperationVendorResponseAdvanced(
    const AcVendorSnapshot& vendor, bool buy, uint32_t initialVendorIid,
    uint32_t initialSession, uint32_t initialResponse, uint64_t initialGeneration,
    uint32_t initialAvailable, uint32_t total)
{
    (void)buy;
    (void)initialAvailable;
    (void)total;
    const uint64_t generation = AcInventoryOperationJoin(
        vendor.header.generation_lo, vendor.header.generation_hi);
    uint32_t successorSession = initialSession + 1u;
    if (!successorSession) successorSession = 1u;
    if (vendor.header.vendor_iid != initialVendorIid ||
            (vendor.header.session_generation != initialSession &&
             vendor.header.session_generation != successorSession) ||
            vendor.header.close_reason != AC_VENDOR_CLOSE_NONE ||
            vendor.header.response_generation <= initialResponse ||
            (vendor.header.flags & (AC_VENDOR_SNAPSHOT_VALID |
                                    AC_VENDOR_SNAPSHOT_COMPLETE |
                                    AC_VENDOR_SNAPSHOT_ACTIVE)) !=
                (AC_VENDOR_SNAPSHOT_VALID |
                 AC_VENDOR_SNAPSHOT_COMPLETE |
                 AC_VENDOR_SNAPSHOT_ACTIVE) ||
            generation <= initialGeneration) {
        return false;
    }
    return true;
}

// How far a validated commit moves the currency once it lands (AcInventoryOperationExpectedVendorState).
// The server prices each stack as a whole, which unit price x quantity only approximates (five darts at
// 3 each cost 13; five sold at 1 each pay 9). A sale pays retail's own price for each whole item, the
// sell candidate's total_price, which the server's payout matches, and can be partial (the server skips
// an item it will not buy), so it is checked exactly. A purchase is all or nothing, and its validated
// total (the quantity-aware stack quote) bounds what it can cost.
static inline uint32_t AcInventoryOperationVendorCurrencyDelta(
    const AcInventoryExtension& ext, const AcInventoryOperationMailbox& mailbox)
{
    if ((mailbox.flags & AC_INVENTORY_REQUEST_VENDOR_SELL) == 0u ||
            mailbox.vendor_line_count > AC_VENDOR_MAX_ITEMS) {
        return mailbox.vendor_total;
    }
    uint64_t payout = 0u;
    for (uint32_t index = 0; index < mailbox.vendor_line_count; ++index) {
        const AcVendorItem* item =
            AcInventoryOperationFindVendorItem(ext.vendor, mailbox.vendor_lines[index].iid);
        if (!item) return mailbox.vendor_total;
        payout += item->total_price;
    }
    return payout > UINT32_MAX ? mailbox.vendor_total : static_cast<uint32_t>(payout);
}

static inline bool AcInventoryOperationExpectedVendorState(
    const AcVendorSnapshot& vendor, bool buy, uint32_t initialVendorIid,
    uint32_t initialSession, uint32_t initialResponse, uint64_t initialGeneration,
    uint32_t initialAvailable, uint32_t total)
{
    if (!AcInventoryOperationVendorResponseAdvanced(
            vendor, buy, initialVendorIid, initialSession, initialResponse,
            initialGeneration, initialAvailable, total)) {
        return false;
    }
    if (buy) {
        // total is the bound (AcInventoryOperationVendorCurrencyDelta): any charge up to it.
        return vendor.header.available_currency < initialAvailable &&
            initialAvailable - vendor.header.available_currency <= total;
    }
    return vendor.header.available_currency >= initialAvailable &&
        vendor.header.available_currency - initialAvailable == total;
}

// A sale whose vendor answer has landed while its payout is still arriving. ACE re-sends the vendor's
// goods (ApproachVendor) before it creates the payout coins, and the bridge reads the purse live, so
// the answer can show a purse that has risen by less than the sale pays, or not yet at all. Keep
// polling while that holds: the payout usually completes the sale within frames, and a sale the
// server only partly took (it skips an item it will not buy) ends at the operation timeout as an
// unknown outcome, as before. A purse that fell or rose past the payout is not a sale settling.
// Purchases never settle: the server charges before it answers. Nor does a sale at a vendor that
// takes another currency: its available_currency counts that currency, while a sale pays pyreals.
static inline bool AcInventoryOperationVendorSaleSettling(
    const AcVendorSnapshot& vendor, bool buy, uint32_t initialAvailable, uint32_t total)
{
    return !buy && (vendor.header.flags & AC_VENDOR_SNAPSHOT_ALTERNATE_CURRENCY) == 0u &&
        vendor.header.available_currency >= initialAvailable &&
        vendor.header.available_currency - initialAvailable < total;
}

static inline bool AcInventoryOperationExpectedTakeState(
    const AcInventorySnapshot& inventory,
    const AcExternalContainerSnapshot& external, uint32_t action,
    uint32_t sourceIid, uint32_t destinationIid, uint32_t ordinal,
    uint32_t sourceWcid, uint32_t sourceMaxStack, uint32_t initialSourceStack,
    uint64_t initialOwnedStackTotal, uint64_t initialInventoryGeneration,
    uint64_t initialExternalGeneration, uint32_t initialExternalSession,
    uint32_t initialExternalRoot)
{
    const uint64_t inventoryGeneration = AcInventoryOperationJoin(
        inventory.header.generation_lo, inventory.header.generation_hi);
    const uint64_t externalGeneration = AcInventoryOperationJoin(
        external.header.generation_lo, external.header.generation_hi);
    if (inventoryGeneration == initialInventoryGeneration ||
        externalGeneration == initialExternalGeneration ||
        external.header.session_generation != initialExternalSession ||
        external.header.root_iid != initialExternalRoot ||
        AcInventoryOperationFindExternalNode(external, sourceIid)) {
        return false;
    }
    const AcInventoryNode* owned = AcInventoryOperationFindNode(inventory, sourceIid);
    if (action == AC_INVENTORY_ACTION_TAKE_EXACT) {
        return owned && owned->wielded == 0u &&
            owned->parent_iid == destinationIid && owned->ordinal == ordinal;
    }
    if (action != AC_INVENTORY_ACTION_TAKE_PREFERRED) return false;
    if (owned && owned->wielded == 0u) return true;
    if (sourceMaxStack <= 1u) return false;
    const uint64_t sourceCount = initialSourceStack ? initialSourceStack : 1u;
    return AcInventoryOperationOwnedStackTotal(inventory, sourceWcid) >=
        initialOwnedStackTotal + sourceCount;
}

static inline bool AcInventoryOperationExpectedStoreState(
    const AcInventorySnapshot& inventory,
    const AcExternalContainerSnapshot& external, uint32_t sourceIid,
    uint32_t destinationIid, uint32_t ordinal,
    uint64_t initialInventoryGeneration, uint64_t initialExternalGeneration,
    uint32_t initialExternalSession, uint32_t initialExternalRoot)
{
    const uint64_t inventoryGeneration = AcInventoryOperationJoin(
        inventory.header.generation_lo, inventory.header.generation_hi);
    const uint64_t externalGeneration = AcInventoryOperationJoin(
        external.header.generation_lo, external.header.generation_hi);
    if (inventoryGeneration == initialInventoryGeneration ||
        externalGeneration == initialExternalGeneration ||
        external.header.session_generation != initialExternalSession ||
        external.header.root_iid != initialExternalRoot ||
        AcInventoryOperationFindNode(inventory, sourceIid)) {
        return false;
    }
    // The destination (the root or one of its packs) was bound at validation.
    const AcInventoryNode* stored =
        AcInventoryOperationFindExternalNode(external, sourceIid);
    return stored && stored->parent_iid == destinationIid &&
        stored->ordinal == ordinal;
}

// A partial incoming split needs both authoritative halves in the bound session.
// Source reduction alone can precede the new external fragment's Create message.
static inline bool AcInventoryOperationExpectedExternalSplitState(
    const AcInventorySnapshot& inventory, const AcExternalContainerSnapshot& external,
    uint32_t sourceIid, uint32_t sourceWcid, uint32_t sourceMaxStack,
    uint32_t initialSourceStack, uint32_t quantity, uint32_t destinationIid, uint32_t ordinal,
    uint64_t initialInventoryGeneration, uint64_t initialExternalGeneration,
    uint32_t initialExternalSession, uint32_t initialExternalRoot)
{
    const uint32_t complete = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
    const AcInventoryNode* source = AcInventoryOperationFindNode(inventory, sourceIid);
    if (!quantity || quantity >= initialSourceStack || !source || source->wielded ||
        source->stack_size != initialSourceStack - quantity || source->wcid != sourceWcid ||
        (inventory.header.flags & complete) != complete || (external.header.flags & complete) != complete ||
        external.header.node_count > AC_EXTERNAL_MAX_NODES ||
        (external.header.external_flags & AC_EXTERNAL_CONTAINER_ACTIVE) == 0u ||
        external.header.root_iid != initialExternalRoot ||
        external.header.session_generation != initialExternalSession ||
        AcInventoryOperationJoin(inventory.header.generation_lo, inventory.header.generation_hi) == initialInventoryGeneration ||
        AcInventoryOperationJoin(external.header.generation_lo, external.header.generation_hi) == initialExternalGeneration) {
        return false;
    }
    for (uint32_t index = 0; index < external.header.node_count; ++index) {
        const AcInventoryNode& fragment = external.nodes[index];
        if (fragment.iid && fragment.iid != sourceIid && fragment.wcid == sourceWcid &&
            fragment.max_stack_size == sourceMaxStack && fragment.stack_size == quantity &&
            fragment.slot_kind == AC_INVENTORY_SLOT_ITEM && !fragment.wielded &&
            fragment.parent_iid == destinationIid && fragment.ordinal == ordinal) {
            return true;
        }
    }
    return false;
}

static inline bool AcInventoryOperationExpectedHookPlacementState(
    const AcInventorySnapshot& inventory,
    const AcExternalContainerSnapshot& external, uint32_t sourceIid,
    uint32_t destinationIid, uint32_t ordinal,
    uint64_t initialInventoryGeneration, uint64_t initialExternalGeneration,
    uint32_t initialExternalSession, uint32_t initialExternalRoot,
    uint32_t sourceContainerIid)
{
    const uint64_t inventoryGeneration = AcInventoryOperationJoin(
        inventory.header.generation_lo, inventory.header.generation_hi);
    const uint64_t externalGeneration = AcInventoryOperationJoin(
        external.header.generation_lo, external.header.generation_hi);
    if (inventoryGeneration == initialInventoryGeneration ||
        externalGeneration == initialExternalGeneration ||
        external.header.session_generation != initialExternalSession ||
        external.header.root_iid != initialExternalRoot ||
        destinationIid != initialExternalRoot ||
        AcInventoryOperationFindNode(inventory, sourceIid)) {
        return false;
    }
    if ((external.header.external_flags & AC_EXTERNAL_CONTAINER_ACTIVE) != 0u) {
        const AcInventoryNode* placed =
            AcInventoryOperationFindExternalNode(external, sourceIid);
        return placed && placed->parent_iid == destinationIid &&
            placed->ordinal == ordinal;
    }
    // After a placement the server closes the hook (CloseGroundContainer, game
    // event 0x0052, #5792): ClientUISystem clears the ground object first, so
    // the capture keeps the same session/root and publishes the terminal SERVER
    // reason (external_container_close_policy.h). A player close of the panel
    // publishes USER. The closed snapshot no longer lists the hook's contents,
    // and SERVER also covers ACE's container timer, so the placement's own
    // evidence is the source's live container (the client sets it from the
    // server's PutInContainer to the hook): an unrelated removal of the source
    // followed by a timer close stays unconfirmed. A range or player-epoch
    // close is not the placement's, and a close with the source still in the
    // pack is refused above.
    return external.header.external_flags == AC_EXTERNAL_CONTAINER_NONE &&
        (external.header.close_reason == AC_EXTERNAL_CLOSE_SERVER ||
         external.header.close_reason == AC_EXTERNAL_CLOSE_USER) &&
        sourceContainerIid == destinationIid;
}

static inline bool AcInventoryOperationExpectedState(
    const AcInventorySnapshot& snapshot, uint32_t action, uint32_t sourceIid,
    uint32_t destinationIid, uint32_t ordinalOrWieldLocation,
    uint32_t initialSourceStack, uint32_t initialDestinationStack,
    uint64_t initialGeneration)
{
    const AcInventoryNode* source =
        AcInventoryOperationFindNode(snapshot, sourceIid);
    const AcInventoryNode* destination = destinationIid
        ? AcInventoryOperationFindNode(snapshot, destinationIid) : nullptr;
    const uint64_t generation =
        AcInventoryOperationJoin(snapshot.header.generation_lo,
                                 snapshot.header.generation_hi);
    switch (action) {
    case AC_INVENTORY_ACTION_USE:
    case AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET:
        return generation != initialGeneration;
    case AC_INVENTORY_ACTION_EQUIP_EXACT:
        return source && source->wielded != 0u &&
            source->current_wield_location == ordinalOrWieldLocation;
    case AC_INVENTORY_ACTION_EQUIP_AUTOMATIC:
        return source && source->wielded != 0u;
    case AC_INVENTORY_ACTION_EQUIP_SLOT:
        // Worn at the slot (armour and clothing cover all their locations), or, for ammunition or
        // a thrown weapon, combined into the stack worn there (AutoWield merges before it wields).
        if (source && source->wielded != 0u &&
            (source->current_wield_location & ordinalOrWieldLocation) != 0u) return true;
        return generation != initialGeneration &&
            (!source || source->stack_size < initialSourceStack);
    case AC_INVENTORY_ACTION_STOW:
        return source && source->wielded == 0u &&
            (source->parent_kind == AC_INVENTORY_PARENT_PLAYER ||
             source->parent_kind == AC_INVENTORY_PARENT_CONTAINER);
    case AC_INVENTORY_ACTION_MOVE_EXACT:
        return source && source->wielded == 0u &&
            source->parent_iid == destinationIid &&
            source->ordinal == ordinalOrWieldLocation;
    case AC_INVENTORY_ACTION_MERGE:
        return generation != initialGeneration &&
            ((!source || source->stack_size < initialSourceStack) &&
             destination && destination->stack_size > initialDestinationStack);
    case AC_INVENTORY_ACTION_SPLIT:
        return generation != initialGeneration && source &&
            source->stack_size < initialSourceStack;
    default:
        return false;
    }
}

// A ground split is done when both halves show: the ground stack (its weenie read live, liveSource)
// is still there with exactly the quantity fewer, and the owned total of its class has grown by at
// least the quantity in a new inventory generation (a new stack, or one the server merged into). The
// source's own count ties the result to this split: another stack of the class arriving meanwhile
// does not complete it. The whole stack (v141) is done when the source has left: it is owned now, or
// its weenie is gone (the server merged it into an owned stack), with the owned total grown as above.
static inline bool AcInventoryOperationExpectedWorldSplitState(
    const AcInventorySnapshot& snapshot, uint32_t sourceIid, uint32_t sourceWcid,
    uint32_t quantity, uint32_t initialSourceStack, uint64_t initialOwnedStackTotal,
    uint64_t initialGeneration, const AcInventoryWorldStack& liveSource)
{
    const uint64_t generation =
        AcInventoryOperationJoin(snapshot.header.generation_lo,
                                 snapshot.header.generation_hi);
    if (generation == initialGeneration || !quantity || !sourceWcid ||
        quantity > initialSourceStack) {
        return false;
    }
    const bool sourceLeft = quantity == initialSourceStack
        ? AcInventoryOperationFindNode(snapshot, sourceIid) != nullptr || liveSource.iid != sourceIid
        : liveSource.iid == sourceIid && liveSource.stack_size == initialSourceStack - quantity;
    return sourceLeft && AcInventoryOperationOwnedStackTotal(snapshot, sourceWcid) >=
        initialOwnedStackTotal + quantity;
}

// The exact destination must receive the amount, and the same loose source must shrink or disappear.
static inline bool AcInventoryOperationExpectedGroundMergeState(
    const AcInventorySnapshot& snapshot, uint32_t sourceIid, uint32_t targetIid,
    uint32_t sourceWcid, uint32_t quantity, uint32_t initialSourceStack,
    uint32_t initialTargetStack, uint64_t initialGeneration, const AcInventoryWorldStack& liveSource)
{
    const uint32_t required = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
    const uint64_t generation = AcInventoryOperationJoin(snapshot.header.generation_lo,
        snapshot.header.generation_hi);
    if ((snapshot.header.flags & required) != required || generation == initialGeneration ||
        AcInventoryOperationFindNode(snapshot, sourceIid)) {
        return false;
    }
    const AcInventoryNode* target = AcInventoryOperationFindNode(snapshot, targetIid);
    if (!target || target->slot_kind != AC_INVENTORY_SLOT_ITEM || target->wcid != sourceWcid ||
        target->stack_size != initialTargetStack + quantity) {
        return false;
    }
    return quantity == initialSourceStack ? !liveSource.iid :
        liveSource.iid == sourceIid && liveSource.wcid == sourceWcid &&
        !liveSource.container_iid && !liveSource.wielder_iid &&
        liveSource.stack_size == initialSourceStack - quantity;
}

// #3491: a single object taken off the ground is done when it is owned, in a new generation (the server
// walks the character to it first, so this lands seconds after the request).
static inline bool AcInventoryOperationExpectedWorldTakeState(
    const AcInventorySnapshot& snapshot, uint32_t sourceIid, uint64_t initialGeneration)
{
    const uint64_t generation =
        AcInventoryOperationJoin(snapshot.header.generation_lo,
                                 snapshot.header.generation_hi);
    return generation != initialGeneration &&
        AcInventoryOperationFindNode(snapshot, sourceIid) != nullptr;
}

static inline bool AcInventoryOperationExpectedTransferState(
    const AcInventorySnapshot& snapshot, uint32_t sourceIid,
    uint32_t quantity, uint32_t initialSourceStack, uint64_t initialGeneration)
{
    const uint64_t generation =
        AcInventoryOperationJoin(snapshot.header.generation_lo,
                                 snapshot.header.generation_hi);
    if (generation == initialGeneration || !quantity) return false;
    const uint32_t initialCount = initialSourceStack ? initialSourceStack : 1u;
    const AcInventoryNode* source =
        AcInventoryOperationFindNode(snapshot, sourceIid);
    if (quantity == initialCount) return source == nullptr;
    return quantity < initialCount && source != nullptr &&
        (source->stack_size ? source->stack_size : 1u) ==
            initialCount - quantity;
}

typedef struct AcInventoryOperationResolution {
    uint32_t state;
    uint32_t error;
    uint32_t flags;
    uint32_t native_error;
} AcInventoryOperationResolution;

// How long a use-with-target waits after a clean UseDone for the inventory to show its effect
// before calling it "no effect" (ACE applies a craft or a heal before it sends UseDone).
#define AC_INVENTORY_USE_DONE_SETTLE_MS 250u

// A use-with-target ends when the server sends UseDone (re/offsets/crafting-salvaging-
// tinkering.md): a nonzero etype is its refusal; a WeenieError / WeenieErrorWithString since the
// dispatch (a kit on a player at full health) followed by UseDone(0) is one too; a clean UseDone
// is a success only if the inventory changed within the settle window. With no UseDone yet
// (useDone false) this returns NONE and the ordinary rules apply.
static inline AcInventoryOperationResolution AcInventoryOperationResolveUseDone(
    bool useDone, uint32_t useDoneError, uint32_t failureError, bool expectedState,
    uint64_t sinceUseDoneMs)
{
    AcInventoryOperationResolution result{};
    if (!useDone) return result;
    const uint32_t refusal = useDoneError != 0u ? useDoneError : failureError;
    if (refusal != 0u) {
        result.state = AC_INVENTORY_OPERATION_FAILED;
        result.error = AC_INVENTORY_ERROR_SERVER_REFUSED;
        result.native_error = refusal;
    } else if (expectedState) {
        result.state = AC_INVENTORY_OPERATION_SUCCEEDED;
        result.flags = AC_INVENTORY_RESULT_RECONCILED;
    } else if (sinceUseDoneMs >= AC_INVENTORY_USE_DONE_SETTLE_MS) {
        result.state = AC_INVENTORY_OPERATION_FAILED;
        result.error = AC_INVENTORY_ERROR_SERVER_REFUSED;
    }
    return result;
}

static inline AcInventoryOperationResolution AcInventoryOperationResolve(
    bool expectedState, bool useAction, bool nativeBusyObserved,
    bool nativeReady, bool matchingNativeFailure, bool epochChanged,
    uint64_t elapsedMs, uint64_t timeoutMs)
{
    AcInventoryOperationResolution result{};
    if (matchingNativeFailure) {
        result.state = AC_INVENTORY_OPERATION_FAILED;
        result.error = AC_INVENTORY_ERROR_NATIVE_REJECTED;
    } else if (epochChanged) {
        result.state = AC_INVENTORY_OPERATION_INDETERMINATE;
        result.error = AC_INVENTORY_ERROR_STALE_EPOCH;
        result.flags = AC_INVENTORY_RESULT_RECONCILED;
    } else if (expectedState) {
        result.state = AC_INVENTORY_OPERATION_SUCCEEDED;
        result.flags = AC_INVENTORY_RESULT_RECONCILED;
    } else if (useAction && nativeBusyObserved && nativeReady) {
        result.state = AC_INVENTORY_OPERATION_SUCCEEDED;
        result.flags = AC_INVENTORY_RESULT_RECONCILED;
    } else if (elapsedMs >= timeoutMs) {
        result.state = AC_INVENTORY_OPERATION_INDETERMINATE;
        result.error = AC_INVENTORY_ERROR_TIMEOUT;
        result.flags = AC_INVENTORY_RESULT_RECONCILED;
    }
    return result;
}

// USE invokes the retail client's fire-and-forget UseObject path. Unlike
// moves, equips, and transfers, many valid uses have no stable inventory
// mutation to reconcile. Once native dispatch succeeds, holding the global
// inventory mailbox open only turns an ignored rapid repeat into a 10-second
// UI wedge. VENDOR_CLOSE is local and synchronous: the dispatch itself checks
// that the client tore the session down, and nothing answers from the server.
static inline bool AcInventoryOperationTerminalizesOnDispatch(
    uint32_t action)
{
    return action == AC_INVENTORY_ACTION_USE ||
        action == AC_INVENTORY_ACTION_VENDOR_CLOSE;
}

static inline AcInventoryOperationResolution
AcInventoryOperationResolveDispatch(
    uint32_t action, const AcInventoryNativeFailureScan& failureScan)
{
    AcInventoryOperationResolution result{};
    if (!AcInventoryOperationTerminalizesOnDispatch(action)) {
        return result;
    }
    if (failureScan.matching) {
        result.state = AC_INVENTORY_OPERATION_FAILED;
        result.error = AC_INVENTORY_ERROR_NATIVE_REJECTED;
    } else if (failureScan.overflow) {
        result.state = AC_INVENTORY_OPERATION_INDETERMINATE;
        result.error = AC_INVENTORY_ERROR_RESULT_OVERRUN;
    } else {
        result.state = AC_INVENTORY_OPERATION_SUCCEEDED;
    }
    return result;
}
