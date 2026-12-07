// inventory_equip_policy_test.cpp -- the paper doll's slot drop (EQUIP_SLOT, v99) and a worn item's
// exact move into a pack (ADR 0017 s12, ADR 0046 P3-20a).
#include "inventory_operation_policy.h"

#include <string.h>

namespace {
    // The extension and the mailbox (its vendor lines) are larger than the test process's stack
    // wants; keep them in static storage.
    AcInventoryExtension g_ext{};
    AcInventoryOperationMailbox g_request{};

    AcInventoryOperationMailbox& Request(uint32_t action, uint32_t source, uint32_t location)
    {
        AcInventoryOperationMailbox& request = g_request;
        memset(&request, 0, sizeof(request));
        request.schema = AC_INVENTORY_MAILBOX_SCHEMA;
        request.request_id_lo = 1u;
        request.bridge_epoch = 3u;
        request.player_epoch = 4u;
        request.expected_inventory_generation_lo = 5u;
        request.action = action;
        request.source_iid = source;
        request.ordinal_or_wield_location = location;
        return request;
    }

    AcInventoryNode& Node(uint32_t index, uint32_t iid, uint32_t slotKind, uint32_t valid)
    {
        AcInventoryNode& node = g_ext.inventory.nodes[index];
        node.iid = iid;
        node.parent_iid = 500u;
        node.parent_kind = AC_INVENTORY_PARENT_PLAYER;
        node.slot_kind = slotKind;
        node.valid_wield_locations = valid;
        return node;
    }
}

int main()
{
    memset(&g_ext, 0, sizeof(g_ext));
    g_ext.header.bridge_epoch = 3u;
    g_ext.inventory.header.player_epoch = 4u;
    g_ext.inventory.header.player_iid = 500u;
    g_ext.inventory.header.generation_lo = 5u;
    g_ext.inventory.header.flags = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
    g_ext.inventory.header.item_capacity = 10u;
    g_ext.inventory.header.container_capacity = 7u;
    g_ext.inventory.header.node_count = 5u;
    AcInventoryNode& mace = Node(0, 100u, AC_INVENTORY_SLOT_ITEM, AC_INVENTORY_LOC_MELEE_WEAPON);
    AcInventoryNode& coat = Node(1, 101u, AC_INVENTORY_SLOT_ITEM, 0x00001E00u);
    Node(2, 102u, AC_INVENTORY_SLOT_ITEM, 0x000000C4u);  // pants
    AcInventoryNode& bag = Node(3, 200u, AC_INVENTORY_SLOT_CONTAINER, 0u);
    bag.item_capacity = 8u;
    // A worn club, as the snapshot publishes one: parented to the player as its wielder.
    AcInventoryNode& club = Node(4, 103u, AC_INVENTORY_SLOT_WIELDED, AC_INVENTORY_LOC_MELEE_WEAPON);
    club.parent_kind = AC_INVENTORY_PARENT_WIELDER;
    club.wielded = 1u;
    club.current_wield_location = AC_INVENTORY_LOC_MELEE_WEAPON;

    // A slot the item goes in: its own location, the weapon slot, or a melee weapon on the shield
    // slot (dual wield). Not a location it lacks, not several bits at once.
    if (!AcInventoryOperationEquipSlotAccepts(AC_INVENTORY_LOC_MELEE_WEAPON, AC_INVENTORY_LOC_WEAPON_SLOT)) return 1;
    if (!AcInventoryOperationEquipSlotAccepts(AC_INVENTORY_LOC_MELEE_WEAPON, AC_INVENTORY_LOC_SHIELD)) return 2;
    if (!AcInventoryOperationEquipSlotAccepts(0x00001E00u, 0x00000800u)) return 3;
    if (AcInventoryOperationEquipSlotAccepts(0x00400000u, AC_INVENTORY_LOC_SHIELD)) return 4;
    if (AcInventoryOperationEquipSlotAccepts(0x00001E00u, 0x00000600u)) return 5;
    if (AcInventoryOperationEquipSlotAccepts(0x00001E00u, 0u)) return 6;
    if (AcInventoryOperationEquipSlotAccepts(0x00001E00u, 0x00000001u)) return 7;

    // The side AutoWield takes, and which slots the doll wears rather than wields.
    if (AcInventoryOperationEquipSlotSide(AC_INVENTORY_LOC_SHIELD) != AC_INVENTORY_SLOT_SIDE_LEFT) return 10;
    if (AcInventoryOperationEquipSlotSide(AC_INVENTORY_LOC_FINGER_LEFT) != AC_INVENTORY_SLOT_SIDE_LEFT) return 11;
    if (AcInventoryOperationEquipSlotSide(AC_INVENTORY_LOC_WRIST_RIGHT) != AC_INVENTORY_SLOT_SIDE_RIGHT) return 12;
    if (AcInventoryOperationEquipSlotSide(AC_INVENTORY_LOC_WEAPON_SLOT) != AC_INVENTORY_SLOT_SIDE_NULL) return 13;
    if (!AcInventoryOperationEquipSlotWears(0x00000040u) || !AcInventoryOperationEquipSlotWears(0x00000001u) ||
        !AcInventoryOperationEquipSlotWears(0x08000000u)) return 14;
    if (AcInventoryOperationEquipSlotWears(0x00000200u) || AcInventoryOperationEquipSlotWears(AC_INVENTORY_LOC_WEAPON_SLOT) ||
        AcInventoryOperationEquipSlotWears(AC_INVENTORY_LOC_FINGER_LEFT)) return 15;

    // Validation: the slot must take the item, and nothing else rides along.
    AcInventoryOperationMailbox& request = Request(AC_INVENTORY_ACTION_EQUIP_SLOT, 100u, AC_INVENTORY_LOC_WEAPON_SLOT);
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_NONE) return 20;
    request.ordinal_or_wield_location = AC_INVENTORY_LOC_SHIELD;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_NONE) return 21;
    request.ordinal_or_wield_location = 0x00000200u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 22;
    Request(AC_INVENTORY_ACTION_EQUIP_SLOT, 101u, 0x00000800u);
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_NONE) return 23;
    request.destination_iid = 200u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 24;
    request.destination_iid = 0u;
    request.quantity = 1u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 25;
    Request(AC_INVENTORY_ACTION_EQUIP_SLOT, 200u, 0x00000800u);
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 26;
    Request(AC_INVENTORY_ACTION_EQUIP_SLOT, 999u, AC_INVENTORY_LOC_WEAPON_SLOT);
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_SOURCE_NOT_FOUND) return 27;
    // A worn item may change slots (the club to the shield slot: dual wield).
    Request(AC_INVENTORY_ACTION_EQUIP_SLOT, 103u, AC_INVENTORY_LOC_SHIELD);
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_NONE) return 28;

    // Completion: worn at the slot (armour covers its every location, so any bit of it answers), or
    // combined into the stack worn there. Not merely a newer generation.
    if (AcInventoryOperationExpectedState(g_ext.inventory, AC_INVENTORY_ACTION_EQUIP_SLOT,
            101u, 0u, 0x00000800u, 0u, 0u, 5u)) return 30;
    g_ext.inventory.header.generation_lo = 6u;
    if (AcInventoryOperationExpectedState(g_ext.inventory, AC_INVENTORY_ACTION_EQUIP_SLOT,
            101u, 0u, 0x00000800u, 0u, 0u, 5u)) return 31;
    coat.wielded = 1u;
    coat.current_wield_location = 0x00001E00u;
    if (!AcInventoryOperationExpectedState(g_ext.inventory, AC_INVENTORY_ACTION_EQUIP_SLOT,
            101u, 0u, 0x00000800u, 0u, 0u, 5u)) return 32;
    // The club still in the weapon slot has not reached the shield slot yet.
    if (AcInventoryOperationExpectedState(g_ext.inventory, AC_INVENTORY_ACTION_EQUIP_SLOT,
            103u, 0u, AC_INVENTORY_LOC_SHIELD, 0u, 0u, 5u)) return 33;
    // Arrows dropped on the ammunition slot join the worn stack of their kind and are gone.
    if (!AcInventoryOperationExpectedState(g_ext.inventory, AC_INVENTORY_ACTION_EQUIP_SLOT,
            777u, 0u, 0x00800000u, 40u, 0u, 5u)) return 34;
    mace.stack_size = 0u;
    if (AcInventoryOperationExpectedState(g_ext.inventory, AC_INVENTORY_ACTION_EQUIP_SLOT,
            100u, 0u, AC_INVENTORY_LOC_WEAPON_SLOT, 0u, 0u, 5u)) return 35;
    g_ext.inventory.header.generation_lo = 5u;

    // A worn item moves into a pack at an exact place; a stack can also split into an item slot.
    Request(AC_INVENTORY_ACTION_MOVE_EXACT, 103u, 3u);
    request.destination_iid = 200u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_NONE) return 40;
    request.destination_iid = 500u;
    request.ordinal_or_wield_location = 0u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_NONE) return 41;
    request.ordinal_or_wield_location = 10u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 42;
    Request(AC_INVENTORY_ACTION_SPLIT, 103u, 3u);
    request.destination_iid = 200u;
    request.quantity = 1u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_INVALID_QUANTITY) return 43;
    AcInventoryNode& ammo = Node(5, 104u, AC_INVENTORY_SLOT_WIELDED, 0x00800000u);
    ammo.parent_kind = AC_INVENTORY_PARENT_WIELDER;
    ammo.wielded = 1u;
    ammo.current_wield_location = 0x00800000u;
    ammo.stack_size = 7u;
    ammo.max_stack_size = 250u;
    g_ext.inventory.header.node_count = 6u;
    Request(AC_INVENTORY_ACTION_SPLIT, 104u, 3u);
    request.destination_iid = 500u;
    request.quantity = 3u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_NONE) return 54;
    request.quantity = 7u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_INVALID_QUANTITY) return 55;
    request.quantity = 3u;
    request.ordinal_or_wield_location = 10u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 56;
    ammo = {};
    g_ext.inventory.header.node_count = 5u;
    // A pack moves between the player's container slots (#3487), an occupied one included; never into
    // another pack, past the player's container slots, or by a split.
    Request(AC_INVENTORY_ACTION_MOVE_EXACT, 200u, 0u);
    request.destination_iid = 500u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_NONE) return 44;
    request.ordinal_or_wield_location = 6u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_NONE) return 47;
    request.ordinal_or_wield_location = 7u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_DESTINATION_NOT_FOUND) return 48;
    request.ordinal_or_wield_location = 0u;
    request.destination_iid = 200u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 49;
    Request(AC_INVENTORY_ACTION_SPLIT, 200u, 0u);
    request.destination_iid = 500u;
    request.quantity = 1u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 50;
    // A container inside a pack is no side pack: it never moves to the player's container slots.
    AcInventoryNode& nested = Node(5, 201u, AC_INVENTORY_SLOT_CONTAINER, 0u);
    nested.parent_iid = 200u;
    nested.parent_kind = AC_INVENTORY_PARENT_CONTAINER;
    g_ext.inventory.header.node_count = 6u;
    Request(AC_INVENTORY_ACTION_MOVE_EXACT, 201u, 0u);
    request.destination_iid = 500u;
    if (AcInventoryOperationValidateRequest(g_ext, request) != AC_INVENTORY_ERROR_INVALID_REQUEST) return 53;
    g_ext.inventory.header.node_count = 5u;
    // Done once the pack sits at that container slot.
    if (AcInventoryOperationExpectedState(g_ext.inventory, AC_INVENTORY_ACTION_MOVE_EXACT,
            200u, 500u, 2u, 0u, 0u, 5u)) return 51;
    bag.ordinal = 2u;
    if (!AcInventoryOperationExpectedState(g_ext.inventory, AC_INVENTORY_ACTION_MOVE_EXACT,
            200u, 500u, 2u, 0u, 0u, 5u)) return 52;
    bag.ordinal = 0u;
    // Done once it is out of the doll, in that pack, at that place.
    if (AcInventoryOperationExpectedState(g_ext.inventory, AC_INVENTORY_ACTION_MOVE_EXACT,
            103u, 200u, 3u, 0u, 0u, 5u)) return 45;
    club.wielded = 0u;
    club.current_wield_location = 0u;
    club.parent_iid = 200u;
    club.parent_kind = AC_INVENTORY_PARENT_CONTAINER;
    club.slot_kind = AC_INVENTORY_SLOT_ITEM;
    club.ordinal = 3u;
    if (!AcInventoryOperationExpectedState(g_ext.inventory, AC_INVENTORY_ACTION_MOVE_EXACT,
            103u, 200u, 3u, 0u, 0u, 5u)) return 46;
    return 0;
}
