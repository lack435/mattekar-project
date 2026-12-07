#pragma once

#include <cstdint>

enum AcInventoryLootInterruptFlags : uint32_t
{
	AC_INVENTORY_LOOT_INTERRUPT_NONE = 0u,
	AC_INVENTORY_LOOT_INTERRUPT_ATTACK_IN_PROGRESS = 1u << 0,
	AC_INVENTORY_LOOT_INTERRUPT_BUILDING = 1u << 1,
	AC_INVENTORY_LOOT_INTERRUPT_REQUEST_HELD = 1u << 2,
	AC_INVENTORY_LOOT_INTERRUPT_SERVER_PENDING = 1u << 3,
};

enum AcInventoryLootReconcileDisposition : uint32_t
{
	AC_INVENTORY_LOOT_RECONCILE_CONTINUE = 0u,
	AC_INVENTORY_LOOT_RECONCILE_COMPLETE = 1u,
	AC_INVENTORY_LOOT_RECONCILE_STOP_CLOSED = 2u,
};

inline bool AcInventoryLootShouldInterrupt(bool action_bar_valid, bool combat_valid,
	uint32_t combat_mode, uint32_t attack_flags, bool incoming_damage)
{
	(void)combat_mode;
	if (incoming_damage) return true;
	if (!action_bar_valid || !combat_valid) return false;
	return attack_flags != AC_INVENTORY_LOOT_INTERRUPT_NONE;
}

inline bool AcInventoryLootSessionMatches(uint32_t expected_bridge_epoch,
	uint32_t expected_player_epoch, uint32_t expected_session_generation,
	uint32_t expected_root_iid, uint32_t bridge_epoch, uint32_t player_epoch,
	uint32_t session_generation, uint32_t root_iid)
{
	return expected_bridge_epoch != 0u && expected_player_epoch != 0u &&
		expected_session_generation != 0u && expected_root_iid != 0u &&
		bridge_epoch == expected_bridge_epoch && player_epoch == expected_player_epoch &&
		session_generation == expected_session_generation && root_iid == expected_root_iid;
}

inline bool AcInventoryLootSnapshotsReconciled(uint64_t inventory_generation,
	uint64_t external_generation, uint64_t expected_inventory_generation,
	uint64_t expected_external_generation)
{
	return expected_inventory_generation != 0u && expected_external_generation != 0u &&
		inventory_generation >= expected_inventory_generation &&
		external_generation >= expected_external_generation;
}

inline AcInventoryLootReconcileDisposition AcInventoryLootAfterReconcile(
	bool external_active, uint32_t remaining_direct_items)
{
	if (!external_active) return AC_INVENTORY_LOOT_RECONCILE_STOP_CLOSED;
	return remaining_direct_items == 0u
		? AC_INVENTORY_LOOT_RECONCILE_COMPLETE
		: AC_INVENTORY_LOOT_RECONCILE_CONTINUE;
}
