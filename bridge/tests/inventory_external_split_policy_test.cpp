#include "inventory_operation_policy.h"
#include <string.h>

static AcInventoryExtension Extension{};

static AcInventoryOperationMailbox PrepareSplit()
{
    memset(&Extension, 0, sizeof(Extension));
    Extension.header.bridge_epoch = 3u;
    AcInventorySnapshotHeader& inventory = Extension.inventory.header;
    inventory.schema = AC_INVENTORY_SNAPSHOT_SCHEMA;
    inventory.byte_size = sizeof(AcInventorySnapshot);
    inventory.player_epoch = 4u;
    inventory.player_iid = 500u;
    inventory.generation_lo = 5u;
    inventory.flags = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
    inventory.node_count = 1u;
    AcInventoryNode& source = Extension.inventory.nodes[0];
    source.iid = 100u;
    source.wcid = 77u;
    source.parent_iid = 500u;
    source.parent_kind = AC_INVENTORY_PARENT_PLAYER;
    source.slot_kind = AC_INVENTORY_SLOT_ITEM;
    source.stack_size = 10u;
    source.max_stack_size = 100u;
    AcExternalContainerSnapshotHeader& external = Extension.external.header;
    external.schema = AC_EXTERNAL_SNAPSHOT_SCHEMA;
    external.byte_size = sizeof(AcExternalContainerSnapshot);
    external.player_epoch = 4u;
    external.generation_lo = 11u;
    external.flags = inventory.flags;
    external.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE;
    external.root_iid = 900u;
    external.session_generation = 7u;
    external.item_capacity = 2u;
    AcInventoryOperationMailbox request{};
    request.schema = AC_INVENTORY_MAILBOX_SCHEMA;
    request.request_id_lo = 1u;
    request.bridge_epoch = 3u;
    request.player_epoch = 4u;
    request.expected_inventory_generation_lo = 5u;
    request.expected_external_generation_lo = 11u;
    request.action = AC_INVENTORY_ACTION_SPLIT;
    request.source_iid = 100u;
    request.destination_iid = 900u;
    request.quantity = 3u;
    return request;
}

static bool HasSettled(uint32_t destination = 900u)
{
    return AcInventoryOperationExpectedExternalSplitState(Extension.inventory, Extension.external,
        100u, 77u, 100u, 10u, 3u, destination, 0u, 5u, 11u, 7u, 900u);
}

int main()
{
    AcInventoryOperationMailbox request = PrepareSplit();
    if (!AcInventoryOperationIsExternalSplit(request) ||
        AcInventoryOperationValidateRequest(Extension, request) != AC_INVENTORY_ERROR_NONE) return 1;
    request.expected_external_generation_lo = 10u;
    if (AcInventoryOperationValidateRequest(Extension, request) != AC_INVENTORY_ERROR_STALE_GENERATION) return 2;
    request.expected_external_generation_lo = 11u;
    Extension.external.header.external_flags |= AC_EXTERNAL_CONTAINER_HOUSE_HOOK;
    if (AcInventoryOperationValidateRequest(Extension, request) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 3;
    Extension.external.header.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE;
    request.quantity = 10u;
    if (AcInventoryOperationValidateRequest(Extension, request) != AC_INVENTORY_ERROR_INVALID_QUANTITY) return 4;
    request.quantity = 3u;
    Extension.inventory.nodes[0].wielded = 1u;
    if (AcInventoryOperationValidateRequest(Extension, request) != AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 5;
    Extension.inventory.nodes[0].wielded = 0u;

    // A real root pack is a destination; an arbitrary external item is not.
    Extension.external.header.node_count = 1u;
    AcInventoryNode& pack = Extension.external.nodes[0];
    pack.iid = 950u;
    pack.parent_iid = 900u;
    pack.parent_kind = AC_INVENTORY_PARENT_EXTERNAL;
    pack.slot_kind = AC_INVENTORY_SLOT_CONTAINER;
    pack.item_capacity = 2u;
    request.destination_iid = 950u;
    if (AcInventoryOperationValidateRequest(Extension, request) != AC_INVENTORY_ERROR_NONE) return 6;
    request.destination_iid = 951u;
    if (AcInventoryOperationValidateRequest(Extension, request) != AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 7;
    request.destination_iid = 950u;
    Extension.external.header.node_count = 2u;
    AcInventoryNode& occupied = Extension.external.nodes[1];
    occupied.iid = 951u;
    occupied.parent_iid = 950u;
    occupied.slot_kind = AC_INVENTORY_SLOT_ITEM;
    if (AcInventoryOperationValidateRequest(Extension, request) != AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 8;
    Extension.external.header.external_flags = 0u;
    if (AcInventoryOperationValidateRequest(Extension, request) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 9;
    request = PrepareSplit();
    request.expected_external_generation_lo = 0u;
    if (AcInventoryOperationIsExternalSplit(request)) return 10;
    request.destination_iid = 500u;
    Extension.inventory.header.item_capacity = 10u;
    request.ordinal_or_wield_location = 1u;
    if (AcInventoryOperationValidateRequest(Extension, request) != AC_INVENTORY_ERROR_NONE) return 11;

    request = PrepareSplit();
    if (HasSettled()) return 12;
    Extension.inventory.header.generation_lo = 6u;
    Extension.inventory.nodes[0].stack_size = 7u;
    if (HasSettled()) return 13; // source count arrived before the fragment
    Extension.external.header.generation_lo = 12u;
    Extension.external.header.node_count = 1u;
    AcInventoryNode& fragment = Extension.external.nodes[0];
    fragment.iid = 101u;
    fragment.wcid = 77u;
    fragment.max_stack_size = 100u;
    fragment.stack_size = 3u;
    fragment.slot_kind = AC_INVENTORY_SLOT_ITEM;
    fragment.parent_iid = 900u;
    if (!HasSettled()) return 14;
    Extension.inventory.nodes[0].stack_size = 8u;
    if (HasSettled()) return 15;
    Extension.inventory.nodes[0].stack_size = 7u;
    fragment.parent_iid = 950u;
    if (HasSettled() || !HasSettled(950u)) return 16;
    fragment.parent_iid = 900u;
    fragment.ordinal = 1u;
    if (HasSettled()) return 17;
    fragment.ordinal = 0u;
    fragment.stack_size = 4u;
    if (HasSettled()) return 18;
    fragment.stack_size = 3u;
    fragment.wcid = 78u;
    if (HasSettled()) return 19;
    fragment.wcid = 77u;
    Extension.external.header.session_generation = 8u;
    if (HasSettled()) return 20;
    Extension.external.header.session_generation = 7u;
    Extension.external.header.external_flags = 0u;
    if (HasSettled()) return 21;
    return 0;
}
