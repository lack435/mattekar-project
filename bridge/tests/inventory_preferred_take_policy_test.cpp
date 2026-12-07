// #2322: a loot-window Take of a full stack while the pack holds a partial stack of the same kind.
#include "inventory_operation_policy.h"

#include <string.h>

// Retail's auto-merge fit test, ItemHolder::AttemptAutoMerge 0x588B0F-0x588B2E: a same-kind stack is
// the merge target only when the split quantity global fits in its room. A model of the client code
// the bridge's quantity feeds, not bridge code.
static bool RetailAutoMergeFits(uint32_t quantity, uint32_t targetStack, uint32_t targetMax)
{
    const uint32_t stack = targetStack ? targetStack : 1u;
    return quantity <= targetMax - stack;
}

int main()
{
    // The quantity the bridge writes for the call: the whole stack (a single item counts as one).
    if (AcInventoryOperationWholeStackQuantity(1000u) != 1000u) return 1;
    if (AcInventoryOperationWholeStackQuantity(0u) != 1u) return 2;

    // 1,000 Arrows in the chest, 10 in the pack. The whole count has no room in the partial stack,
    // so retail puts the stack in a free slot. The stale global (1, nothing selected) fitted, which
    // made the client merge 990 into the 10 and leave 10 in the chest.
    const uint32_t whole = AcInventoryOperationWholeStackQuantity(1000u);
    if (RetailAutoMergeFits(whole, 10u, 1000u)) return 3;
    if (!RetailAutoMergeFits(1u, 10u, 1000u)) return 4;
    // A stack that does fit still merges whole (5 into the 10).
    if (!RetailAutoMergeFits(AcInventoryOperationWholeStackQuantity(5u), 10u, 1000u)) return 5;

    // The Take's completion: the source left the chest and is owned (the free slot), or the owned
    // total of the kind rose by the whole count. The partial merge seen live is neither.
    static AcInventoryExtension ext{};
    memset(&ext, 0, sizeof(ext));
    AcInventorySnapshot& inventory = ext.inventory;
    AcExternalContainerSnapshot& external = ext.external;
    inventory.header.generation_lo = 20u;
    inventory.header.node_count = 1u;
    AcInventoryNode& partial = inventory.nodes[0];
    partial.iid = 700u;
    partial.parent_iid = 500u;
    partial.wcid = 300u;
    partial.stack_size = 10u;
    partial.max_stack_size = 1000u;
    external.header.generation_lo = 30u;
    external.header.session_generation = 4u;
    external.header.root_iid = 800u;
    external.header.node_count = 1u;
    AcInventoryNode& chest = external.nodes[0];
    chest.iid = 900u;
    chest.parent_iid = 800u;
    chest.wcid = 300u;
    chest.stack_size = 1000u;
    chest.max_stack_size = 1000u;
    const uint64_t initialTotal = AcInventoryOperationOwnedStackTotal(inventory, 300u);
    if (initialTotal != 10u) return 6;

    // The defect: 990 merged into the pack's stack, 10 left in the chest.
    inventory.header.generation_lo = 21u;
    external.header.generation_lo = 31u;
    partial.stack_size = 1000u;
    chest.stack_size = 10u;
    if (AcInventoryOperationExpectedTakeState(inventory, external, AC_INVENTORY_ACTION_TAKE_PREFERRED,
            900u, 0u, 0u, 300u, 1000u, 1000u, initialTotal, 20u, 30u, 4u, 800u)) return 7;

    // The fix: the stack is gone from the chest and sits whole in a free slot of the pack.
    partial.stack_size = 10u;
    external.header.node_count = 0u;
    inventory.header.node_count = 2u;
    AcInventoryNode& taken = inventory.nodes[1];
    taken.iid = 900u;
    taken.parent_iid = 500u;
    taken.ordinal = 1u;
    taken.wcid = 300u;
    taken.stack_size = 1000u;
    taken.max_stack_size = 1000u;
    if (!AcInventoryOperationExpectedTakeState(inventory, external, AC_INVENTORY_ACTION_TAKE_PREFERRED,
            900u, 0u, 0u, 300u, 1000u, 1000u, initialTotal, 20u, 30u, 4u, 800u)) return 8;
    return 0;
}
