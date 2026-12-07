#include "../../ue/Plugins/AcBridge/Source/AcBridge/Public/AcInventoryLootPolicy.h"

int main()
{
	if (AcInventoryLootShouldInterrupt(true, true, 1u,
		AC_INVENTORY_LOOT_INTERRUPT_NONE, false)) return 1;
	if (AcInventoryLootShouldInterrupt(true, true, 2u,
		AC_INVENTORY_LOOT_INTERRUPT_NONE, false)) return 2;
	if (AcInventoryLootShouldInterrupt(true, true, 4u,
		AC_INVENTORY_LOOT_INTERRUPT_NONE, false)) return 19;
	if (AcInventoryLootShouldInterrupt(true, true, 8u,
		AC_INVENTORY_LOOT_INTERRUPT_NONE, false)) return 20;
	if (!AcInventoryLootShouldInterrupt(true, true, 1u,
		AC_INVENTORY_LOOT_INTERRUPT_ATTACK_IN_PROGRESS, false)) return 3;
	if (!AcInventoryLootShouldInterrupt(true, true, 1u,
		AC_INVENTORY_LOOT_INTERRUPT_BUILDING, false)) return 12;
	if (!AcInventoryLootShouldInterrupt(true, true, 1u,
		AC_INVENTORY_LOOT_INTERRUPT_REQUEST_HELD, false)) return 13;
	if (!AcInventoryLootShouldInterrupt(true, true, 1u,
		AC_INVENTORY_LOOT_INTERRUPT_SERVER_PENDING, false)) return 14;
	if (!AcInventoryLootShouldInterrupt(false, false, 0u,
		AC_INVENTORY_LOOT_INTERRUPT_NONE, true)) return 4;
	if (!AcInventoryLootSessionMatches(3u, 4u, 7u, 900u,
		3u, 4u, 7u, 900u)) return 5;
	if (AcInventoryLootSessionMatches(3u, 4u, 7u, 900u,
		3u, 4u, 8u, 900u)) return 6;
	if (AcInventoryLootSessionMatches(3u, 4u, 7u, 900u,
		3u, 4u, 7u, 901u)) return 7;
	if (AcInventoryLootSnapshotsReconciled(6u, 11u, 6u, 12u)) return 8;
	if (AcInventoryLootSnapshotsReconciled(5u, 12u, 6u, 12u)) return 9;
	if (!AcInventoryLootSnapshotsReconciled(6u, 12u, 6u, 12u)) return 10;
	if (!AcInventoryLootSnapshotsReconciled(9u, 20u, 6u, 12u)) return 11;
	if (AcInventoryLootAfterReconcile(true, 3u) !=
		AC_INVENTORY_LOOT_RECONCILE_CONTINUE) return 15;
	if (AcInventoryLootAfterReconcile(true, 0u) !=
		AC_INVENTORY_LOOT_RECONCILE_COMPLETE) return 16;
	if (AcInventoryLootAfterReconcile(false, 0u) !=
		AC_INVENTORY_LOOT_RECONCILE_STOP_CLOSED) return 17;
	if (AcInventoryLootAfterReconcile(false, 3u) !=
		AC_INVENTORY_LOOT_RECONCILE_STOP_CLOSED) return 18;
	return 0;
}
