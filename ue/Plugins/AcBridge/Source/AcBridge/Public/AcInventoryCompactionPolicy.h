#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct AcInventoryCompactionItem
{
	uint32_t iid = 0u;
	uint32_t wcid = 0u;
	uint32_t container_iid = 0u;
	uint32_t ordinal = 0u;
	uint32_t stack_size = 0u;
	uint32_t max_stack_size = 0u;
	bool protected_item = false;
	bool favorite = false;
};

struct AcInventoryCompactionStep
{
	uint32_t source_iid = 0u;
	uint32_t target_iid = 0u;
	uint32_t quantity = 0u;
	uint32_t source_container_iid = 0u;
};

struct AcInventoryCompactionPlan
{
	std::vector<AcInventoryCompactionStep> steps;
	uint32_t skipped_protected = 0u;
	uint32_t skipped_favorites = 0u;
	uint32_t expected_freed_slots = 0u;
};

inline uint64_t AcInventoryExpectedGeneration(uint64_t submit_generation,
	uint64_t terminal_observed_generation)
{
	const uint64_t minimum_change = submit_generation == std::numeric_limits<uint64_t>::max()
		? submit_generation : submit_generation + 1u;
	return std::max(minimum_change, terminal_observed_generation);
}

inline bool AcInventoryGenerationReached(uint64_t snapshot_generation,
	uint64_t expected_generation)
{
	return snapshot_generation >= expected_generation;
}

inline AcInventoryCompactionPlan AcInventoryBuildCompactionPlan(
	std::vector<AcInventoryCompactionItem> items,
	const std::vector<uint32_t>& scoped_containers,
	bool exclude_favorites)
{
	AcInventoryCompactionPlan result;
	const std::unordered_set<uint32_t> scope(scoped_containers.begin(), scoped_containers.end());
	items.erase(std::remove_if(items.begin(), items.end(), [&](const AcInventoryCompactionItem& item)
	{
		if (item.stack_size == 0u || item.max_stack_size <= 1u ||
			item.stack_size > item.max_stack_size || scope.find(item.container_iid) == scope.end())
		{
			return true;
		}
		if (item.protected_item)
		{
			++result.skipped_protected;
			return true;
		}
		if (exclude_favorites && item.favorite)
		{
			++result.skipped_favorites;
			return true;
		}
		return false;
	}), items.end());
	std::unordered_map<uint32_t, uint32_t> container_order;
	for (uint32_t index = 0u; index < scoped_containers.size(); ++index)
	{
		container_order.emplace(scoped_containers[index], index);
	}
	std::sort(items.begin(), items.end(), [&](const AcInventoryCompactionItem& a,
		const AcInventoryCompactionItem& b)
	{
		const uint32_t a_container = container_order[a.container_iid];
		const uint32_t b_container = container_order[b.container_iid];
		if (a_container != b_container) return a_container < b_container;
		if (a.ordinal != b.ordinal) return a.ordinal < b.ordinal;
		return a.iid < b.iid;
	});
	for (size_t target_index = 0; target_index < items.size(); ++target_index)
	{
		AcInventoryCompactionItem& target = items[target_index];
		if (target.stack_size >= target.max_stack_size) continue;
		for (size_t source_index = items.size(); source_index-- > target_index + 1u;)
		{
			AcInventoryCompactionItem& source = items[source_index];
			if (source.wcid != target.wcid || source.max_stack_size != target.max_stack_size ||
				source.stack_size == 0u) continue;
			const uint32_t quantity = std::min(source.stack_size,
				target.max_stack_size - target.stack_size);
			if (quantity == 0u) break;
			result.steps.push_back({source.iid, target.iid, quantity, source.container_iid});
			source.stack_size -= quantity;
			target.stack_size += quantity;
			if (source.stack_size == 0u) ++result.expected_freed_slots;
			if (target.stack_size == target.max_stack_size) break;
		}
	}
	return result;
}
