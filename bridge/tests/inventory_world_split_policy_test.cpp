// #2290: taking part of a ground stack into an owned pack (AC_INVENTORY_ACTION_SPLIT_FROM_WORLD),
// (#2300, v123) part of a stack in the open external container (a chest or a corpse), and (#2942, v141)
// the whole of either.
#include "inventory_operation_policy.h"

#include <string.h>

static AcInventoryOperationMailbox MakeRequest()
{
    AcInventoryOperationMailbox mailbox{};
    mailbox.schema = AC_INVENTORY_MAILBOX_SCHEMA;
    mailbox.request_id_lo = 7u;
    mailbox.bridge_epoch = 3u;
    mailbox.player_epoch = 4u;
    mailbox.expected_inventory_generation_lo = 10u;
    mailbox.action = AC_INVENTORY_ACTION_SPLIT_FROM_WORLD;
    mailbox.source_iid = 900u;
    mailbox.destination_iid = 500u;
    mailbox.ordinal_or_wield_location = 0u;
    mailbox.quantity = 5u;
    return mailbox;
}

static AcInventoryWorldStack MakeGroundStack()
{
    AcInventoryWorldStack stack{};
    stack.iid = 900u;
    stack.wcid = 273u;
    stack.stack_size = 25u;
    stack.max_stack_size = 25000u;
    return stack;
}

static int TestGroundMerge(AcInventoryExtension& ext)
{
    memset(&ext, 0, sizeof(ext));
    ext.header.bridge_epoch = 3u;
    AcInventorySnapshotHeader& header = ext.inventory.header;
    header.player_epoch = 4u;
    header.generation_lo = 10u;
    header.flags = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
    header.player_iid = 500u;
    header.node_count = 2u;
    AcInventoryNode& target = ext.inventory.nodes[0];
    target.iid = 700u;
    target.parent_iid = 500u;
    target.parent_kind = AC_INVENTORY_PARENT_PLAYER;
    target.slot_kind = AC_INVENTORY_SLOT_ITEM;
    target.wcid = 273u;
    target.stack_size = 243u;
    target.max_stack_size = 250u;
    AcInventoryNode& other = ext.inventory.nodes[1];
    other = target;
    other.iid = 800u;
    other.stack_size = 50u;

    AcInventoryWorldStack ground = MakeGroundStack();
    ground.stack_size = 7u;
    ground.max_stack_size = 250u;
    AcInventoryOperationMailbox request = MakeRequest();
    request.action = AC_INVENTORY_ACTION_MERGE;
    request.flags = AC_INVENTORY_REQUEST_MERGE_FROM_GROUND;
    request.destination_iid = 0u;
    request.target_iid = target.iid;
    request.quantity = 7u;
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_NONE) return 52;
    AcInventoryWorldStack held = ground;
    held.container_iid = 950u;
    if (AcInventoryOperationValidateRequest(ext, request, held) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 53;
    request.flags = 0u;
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_SOURCE_NOT_FOUND) return 54;
    request.flags = AC_INVENTORY_REQUEST_MERGE_FROM_GROUND;
    target.stack_size = 247u;
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_INVALID_QUANTITY) return 55;
    request.quantity = 3u;
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_NONE) return 56;

    const auto settled = [&](uint32_t quantity, uint32_t initialTarget, const AcInventoryWorldStack& source) {
        return AcInventoryOperationExpectedGroundMergeState(ext.inventory, ground.iid, target.iid,
            ground.wcid, quantity, ground.stack_size, initialTarget, 10u, source);
    };
    header.generation_lo = 11u;
    other.stack_size += 7u;
    if (settled(7u, 243u, {})) return 57;
    target.stack_size = 250u;
    if (!settled(7u, 243u, {}) || settled(7u, 243u, ground)) return 58;
    AcInventoryWorldStack remainder = ground;
    remainder.stack_size = 4u;
    if (!settled(3u, 247u, remainder) || settled(3u, 247u, {})) return 59;
    remainder.container_iid = 950u;
    if (settled(3u, 247u, remainder)) return 60;
    return 0;
}

static int TestWorldSplit(AcInventoryExtension& ext)
{
    memset(&ext, 0, sizeof(ext));
    ext.header.bridge_epoch = 3u;
    AcInventorySnapshotHeader& header = ext.inventory.header;
    header.player_epoch = 4u;
    header.generation_lo = 10u;
    header.flags = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
    header.player_iid = 500u;
    header.item_capacity = 102u;
    header.node_count = 2u;
    AcInventoryNode& pack = ext.inventory.nodes[0];
    pack.iid = 600u;
    pack.parent_iid = 500u;
    pack.parent_kind = AC_INVENTORY_PARENT_PLAYER;
    pack.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
    pack.item_capacity = 24u;
    AcInventoryNode& owned = ext.inventory.nodes[1];
    owned.iid = 700u;
    owned.parent_iid = 500u;
    owned.parent_kind = AC_INVENTORY_PARENT_PLAYER;
    owned.slot_kind = AC_INVENTORY_SLOT_ITEM;
    owned.wcid = 273u;
    owned.stack_size = 100u;
    owned.max_stack_size = 25000u;

    // The normal path: 5 of 25 into the main pack, or into an owned side pack.
    AcInventoryOperationMailbox request = MakeRequest();
    const AcInventoryWorldStack ground = MakeGroundStack();
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_NONE) return 1;
    request.destination_iid = 600u;
    request.ordinal_or_wield_location = 3u;
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_NONE) return 2;

    // Quantity bounds: at least one, at most the stack (v141: the whole of it is a put). A single item
    // is not a stack.
    request = MakeRequest();
    request.quantity = 0u;
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_INVALID_QUANTITY) return 3;
    request.quantity = 26u;
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_INVALID_QUANTITY) return 4;
    request.quantity = 25u;
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_NONE) return 5;

    // #3491: a single object on the ground (a weapon reads stack 1, a pack stack 0 and max 0) is taken whole,
    // one of it: an item into an item slot, a pack into one of the player's container slots only.
    AcInventoryWorldStack single = ground;
    single.stack_size = 1u;
    single.max_stack_size = 1u;
    request.quantity = 1u;
    if (AcInventoryOperationValidateRequest(ext, request, single) != AC_INVENTORY_ERROR_NONE) return 6;
    request.quantity = 2u;
    if (AcInventoryOperationValidateRequest(ext, request, single) != AC_INVENTORY_ERROR_INVALID_QUANTITY) return 42;
    request.quantity = 1u;
    request.destination_iid = 600u;
    request.ordinal_or_wield_location = 3u;
    if (AcInventoryOperationValidateRequest(ext, request, single) != AC_INVENTORY_ERROR_NONE) return 43;
    // #3490: a stuck object (a chest, a portal: bitfield 0x4) is never picked up.
    AcInventoryWorldStack stuck = single;
    stuck.bitfield = AC_INVENTORY_WEENIE_STUCK;
    if (AcInventoryOperationValidateRequest(ext, request, stuck) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 51;
    AcInventoryWorldStack groundPack = single;
    groundPack.stack_size = 0u;
    groundPack.max_stack_size = 0u;
    groundPack.item_type = AC_INVENTORY_ITEM_TYPE_CONTAINER;
    groundPack.items_capacity = 24u;
    header.container_capacity = 7u;
    if (AcInventoryOperationValidateRequest(ext, request, groundPack) != AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 44;
    request.destination_iid = 500u;
    request.ordinal_or_wield_location = 6u;
    if (AcInventoryOperationValidateRequest(ext, request, groundPack) != AC_INVENTORY_ERROR_NONE) return 45;
    request.ordinal_or_wield_location = 7u;
    if (AcInventoryOperationValidateRequest(ext, request, groundPack) != AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 46;
    // Done once it is owned, in a new generation.
    if (AcInventoryOperationExpectedWorldTakeState(ext.inventory, 900u, 10u)) return 47;
    header.generation_lo = 11u;
    if (AcInventoryOperationExpectedWorldTakeState(ext.inventory, 900u, 10u)) return 48;
    header.node_count = 3u;
    ext.inventory.nodes[2].iid = 900u;
    ext.inventory.nodes[2].parent_iid = 500u;
    if (!AcInventoryOperationExpectedWorldTakeState(ext.inventory, 900u, 10u)) return 49;
    memset(&ext.inventory.nodes[2], 0, sizeof(ext.inventory.nodes[2]));
    header.node_count = 2u;
    header.generation_lo = 10u;

    // The source must be a stack the client knows: no weenie, a held or worn stack and an owned stack
    // (that is SPLIT) are refused, and so is an open container's item when there is no open session.
    request = MakeRequest();
    if (AcInventoryOperationValidateRequest(ext, request) != AC_INVENTORY_ERROR_SOURCE_NOT_FOUND) return 7;
    AcInventoryWorldStack held = ground;
    held.container_iid = 1234u;
    if (AcInventoryOperationValidateRequest(ext, request, held) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 8;
    held = ground;
    held.wielder_iid = 1234u;
    if (AcInventoryOperationValidateRequest(ext, request, held) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 9;
    request.source_iid = 700u;
    AcInventoryWorldStack ownedRead = ground;
    ownedRead.iid = 700u;
    if (AcInventoryOperationValidateRequest(ext, request, ownedRead) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 10;
    request = MakeRequest();
    ext.external.header.node_count = 1u;
    ext.external.nodes[0].iid = 900u;
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 11;
    memset(&ext.external, 0, sizeof(ext.external));
    AcInventoryWorldStack other = ground;
    other.iid = 901u;
    if (AcInventoryOperationValidateRequest(ext, request, other) != AC_INVENTORY_ERROR_SOURCE_NOT_FOUND) return 12;

    // Request shape and destination: no target or flags; the destination is an owned container
    // with room at that place.
    request.target_iid = 1u;
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 13;
    request = MakeRequest();
    request.destination_iid = 700u;
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 14;
    request.destination_iid = 600u;
    request.ordinal_or_wield_location = 24u;
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 15;

    // The ordinary gates still apply first: a stale inventory generation is refused as stale.
    request = MakeRequest();
    request.expected_inventory_generation_lo = 9u;
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_STALE_GENERATION) return 16;

    // v123 (#2300): a stack in the open container, held by its root or one of the root's packs, in the
    // session the request names. Its weenie is counted, as a ground stack's is.
    AcExternalContainerSnapshotHeader& external = ext.external.header;
    external.schema = AC_EXTERNAL_SNAPSHOT_SCHEMA;
    external.byte_size = sizeof(AcExternalContainerSnapshot);
    external.player_epoch = 4u;
    external.flags = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
    external.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE;
    external.root_iid = 950u;
    external.generation_lo = 30u;
    external.node_count = 2u;
    AcInventoryNode& chestPack = ext.external.nodes[0];
    chestPack.iid = 960u;
    chestPack.parent_iid = 950u;
    chestPack.parent_kind = AC_INVENTORY_PARENT_EXTERNAL;
    chestPack.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
    AcInventoryNode& chestStack = ext.external.nodes[1];
    chestStack.iid = 900u;
    chestStack.parent_iid = 950u;
    chestStack.parent_kind = AC_INVENTORY_PARENT_EXTERNAL;
    chestStack.slot_kind = AC_INVENTORY_SLOT_ITEM;
    chestStack.wcid = 273u;
    chestStack.stack_size = 25u;
    chestStack.max_stack_size = 25000u;
    AcInventoryWorldStack inChest = ground;
    inChest.container_iid = 950u;
    request = MakeRequest();
    request.expected_external_generation_lo = 30u;
    if (AcInventoryOperationValidateRequest(ext, request, inChest) != AC_INVENTORY_ERROR_NONE) return 25;
    AcInventoryWorldStack inChestPack = inChest;
    inChestPack.container_iid = 960u;
    if (AcInventoryOperationValidateRequest(ext, request, inChestPack) != AC_INVENTORY_ERROR_NONE) return 26;
    // Another session than the one the player saw, or none open now.
    request.expected_external_generation_lo = 29u;
    if (AcInventoryOperationValidateRequest(ext, request, inChest) != AC_INVENTORY_ERROR_STALE_GENERATION) return 27;
    request.expected_external_generation_lo = 30u;
    external.external_flags = 0u;
    if (AcInventoryOperationValidateRequest(ext, request, inChest) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 28;
    external.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE;
    // The weenie must still be in this container (not moved elsewhere, nor onto the ground), unworn,
    // of the snapshot's class, and known to the client.
    AcInventoryWorldStack moved = inChest;
    moved.container_iid = 1234u;
    if (AcInventoryOperationValidateRequest(ext, request, moved) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 29;
    if (AcInventoryOperationValidateRequest(ext, request, ground) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 30;
    moved = inChest;
    moved.wielder_iid = 1234u;
    if (AcInventoryOperationValidateRequest(ext, request, moved) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 31;
    moved = inChest;
    moved.wcid = 274u;
    if (AcInventoryOperationValidateRequest(ext, request, moved) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 32;
    if (AcInventoryOperationValidateRequest(ext, request) != AC_INVENTORY_ERROR_SOURCE_NOT_FOUND) return 33;
    // The same quantity bounds, on the live count: the whole stack, and no more than the weenie holds now.
    request.quantity = 25u;
    if (AcInventoryOperationValidateRequest(ext, request, inChest) != AC_INVENTORY_ERROR_NONE) return 34;
    AcInventoryWorldStack shrunk = inChest;
    shrunk.stack_size = 5u;
    request.quantity = 6u;
    if (AcInventoryOperationValidateRequest(ext, request, shrunk) != AC_INVENTORY_ERROR_INVALID_QUANTITY) return 35;
    // A pack in the container is not a stack, and a single item in it takes TAKE_EXACT, not this.
    AcInventoryWorldStack singleInChest = inChest;
    singleInChest.max_stack_size = 1u;
    request.quantity = 1u;
    if (AcInventoryOperationValidateRequest(ext, request, singleInChest) != AC_INVENTORY_ERROR_INVALID_QUANTITY) return 50;
    request.quantity = 6u;
    chestStack.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
    if (AcInventoryOperationValidateRequest(ext, request, inChest) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 36;
    memset(&ext.external, 0, sizeof(ext.external));

    // Completion: the ground stack is down by exactly the quantity, and the owned total of the class
    // grew by it in a new generation (a new stack or a merge into an owned one).
    const uint64_t initialTotal = AcInventoryOperationOwnedStackTotal(ext.inventory, 273u);
    if (initialTotal != 100u) return 17;
    AcInventoryWorldStack after = ground;
    after.stack_size = 20u;
    if (AcInventoryOperationExpectedWorldSplitState(ext.inventory, 900u, 273u, 5u, 25u, initialTotal, 10u, after)) return 18;
    header.generation_lo = 11u;
    if (AcInventoryOperationExpectedWorldSplitState(ext.inventory, 900u, 273u, 5u, 25u, initialTotal, 10u, after)) return 19;
    owned.stack_size = 104u;
    if (AcInventoryOperationExpectedWorldSplitState(ext.inventory, 900u, 273u, 5u, 25u, initialTotal, 10u, after)) return 20;
    owned.stack_size = 100u;
    header.node_count = 3u;
    AcInventoryNode& taken = ext.inventory.nodes[2];
    taken.iid = 800u;
    taken.parent_iid = 500u;
    taken.wcid = 273u;
    taken.stack_size = 5u;
    taken.max_stack_size = 25000u;
    if (!AcInventoryOperationExpectedWorldSplitState(ext.inventory, 900u, 273u, 5u, 25u, initialTotal, 10u, after)) return 21;
    // Another 5 of the class arriving while the ground stack is untouched (a pickup elsewhere, a give)
    // is not this split; nor is the ground stack gone (someone else took it) or down by another amount.
    if (AcInventoryOperationExpectedWorldSplitState(ext.inventory, 900u, 273u, 5u, 25u, initialTotal, 10u, ground)) return 22;
    if (AcInventoryOperationExpectedWorldSplitState(ext.inventory, 900u, 273u, 5u, 25u, initialTotal, 10u,
            AcInventoryWorldStack{})) return 23;
    after.stack_size = 15u;
    if (AcInventoryOperationExpectedWorldSplitState(ext.inventory, 900u, 273u, 5u, 25u, initialTotal, 10u, after)) return 24;

    // v141 (#2942): the whole stack is done when it left the ground and the owned total grew by all of it:
    // the source now owned under its own id, or its weenie gone (merged into an owned stack).
    header.node_count = 2u;
    if (AcInventoryOperationExpectedWorldSplitState(ext.inventory, 900u, 273u, 25u, 25u, initialTotal, 10u,
            AcInventoryWorldStack{})) return 37;
    owned.stack_size = 125u;
    if (!AcInventoryOperationExpectedWorldSplitState(ext.inventory, 900u, 273u, 25u, 25u, initialTotal, 10u,
            AcInventoryWorldStack{})) return 38;
    // Still lying there, the owned growth is another stack's arrival, not this take.
    if (AcInventoryOperationExpectedWorldSplitState(ext.inventory, 900u, 273u, 25u, 25u, initialTotal, 10u, ground)) return 39;
    owned.stack_size = 100u;
    header.node_count = 3u;
    taken.iid = 900u;
    taken.stack_size = 25u;
    AcInventoryWorldStack picked = ground;
    picked.container_iid = 500u;
    if (!AcInventoryOperationExpectedWorldSplitState(ext.inventory, 900u, 273u, 25u, 25u, initialTotal, 10u, picked)) return 40;
    // More than the stack held never completes.
    if (AcInventoryOperationExpectedWorldSplitState(ext.inventory, 900u, 273u, 26u, 25u, initialTotal, 10u, picked)) return 41;
    return 0;
}

int main()
{
    // The extension is larger than the default test-process stack; keep it in static storage.
    static AcInventoryExtension ext{};
    const int splitResult = TestWorldSplit(ext);
    return splitResult != 0 ? splitResult : TestGroundMerge(ext);
}
