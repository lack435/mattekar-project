#pragma once

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

/**
 * Whether quantity of a stack joins another stack by itself when it is put in that stack's pack: the same kind,
 * both stackable, and room for all of it (retail's ItemHolder::AttemptAutoMerge). A size of 0 is one item.
 */
inline bool AcInventoryStackFits(uint32_t source_wcid, uint32_t source_max, uint32_t quantity,
	uint32_t target_wcid, uint32_t target_size, uint32_t target_max)
{
	const uint32_t held = std::max(1u, target_size);
	return source_wcid != 0u && source_wcid == target_wcid && source_max > 1u && target_max > 1u &&
		quantity != 0u && held < target_max && quantity <= target_max - held;
}

struct AcInventoryBulkMoveItem
{
	uint32_t iid = 0u;
	uint32_t parent_iid = 0u;
	uint32_t ordinal = 0u;
	bool movable = false;
	bool protected_item = false;
	uint32_t wcid = 0u;
	uint32_t stack_size = 0u;
	uint32_t max_stack_size = 0u;
	/** The item may join a stack, or take one in (an item in a trade may not). */
	bool may_join = false;
};

struct AcInventoryBulkMoveStep
{
	uint32_t source_iid = 0u;
	uint32_t destination_iid = 0u;
	uint32_t ordinal = 0u;
	/** The stack in the destination the source joins whole (#10294), or 0: it goes to ordinal. */
	uint32_t join_iid = 0u;
	uint32_t join_quantity = 0u;
};

struct AcInventoryBulkMovePlan
{
	std::vector<AcInventoryBulkMoveStep> steps;
	uint32_t selected_count = 0u;
	uint32_t skipped_missing = 0u;
	uint32_t skipped_same_destination = 0u;
	uint32_t skipped_invalid = 0u;
	uint32_t skipped_protected = 0u;
	uint32_t skipped_capacity = 0u;
};

enum class AcInventoryBulkMoveTimeoutResolution
{
	awaiting_snapshot,
	moved,
	indeterminate,
};

inline AcInventoryBulkMoveTimeoutResolution AcInventoryResolveBulkMoveTimeout(
	bool generation_reached,
	bool source_present,
	uint32_t source_parent_iid,
	uint32_t destination_iid,
	bool joining = false)
{
	if (!generation_reached)
	{
		return AcInventoryBulkMoveTimeoutResolution::awaiting_snapshot;
	}
	if (joining)
	{
		// A stack that joined another whole is gone; one still held did not join.
		return source_present ? AcInventoryBulkMoveTimeoutResolution::indeterminate
			: AcInventoryBulkMoveTimeoutResolution::moved;
	}
	if (source_present && source_parent_iid == destination_iid)
	{
		return AcInventoryBulkMoveTimeoutResolution::moved;
	}
	return AcInventoryBulkMoveTimeoutResolution::indeterminate;
}

inline AcInventoryBulkMovePlan AcInventoryBuildBulkMovePlan(
	const std::vector<AcInventoryBulkMoveItem>& items,
	const std::vector<uint32_t>& selected_iids,
	uint32_t destination_iid,
	uint32_t destination_capacity)
{
	AcInventoryBulkMovePlan result;
	std::unordered_map<uint32_t, AcInventoryBulkMoveItem> by_iid;
	std::unordered_set<uint32_t> occupied_ordinals;
	// The destination's stacks a later item may join, as the plan leaves them.
	std::vector<AcInventoryBulkMoveItem> stacks;
	by_iid.reserve(items.size());
	for (const AcInventoryBulkMoveItem& item : items)
	{
		if (item.iid == 0u)
		{
			continue;
		}
		by_iid.emplace(item.iid, item);
		if (item.movable && item.parent_iid == destination_iid &&
			item.ordinal < destination_capacity)
		{
			occupied_ordinals.insert(item.ordinal);
		}
		if (item.movable && item.may_join && item.parent_iid == destination_iid)
		{
			stacks.push_back(item);
		}
	}

	std::unordered_set<uint32_t> unique_selected;
	std::vector<AcInventoryBulkMoveItem> candidates;
	for (uint32_t iid : selected_iids)
	{
		if (iid == 0u || !unique_selected.insert(iid).second)
		{
			continue;
		}
		++result.selected_count;
		const auto found = by_iid.find(iid);
		if (found == by_iid.end())
		{
			++result.skipped_missing;
			continue;
		}
		const AcInventoryBulkMoveItem& item = found->second;
		if (item.protected_item)
		{
			++result.skipped_protected;
			continue;
		}
		if (!item.movable)
		{
			++result.skipped_invalid;
			continue;
		}
		if (item.parent_iid == destination_iid)
		{
			++result.skipped_same_destination;
			continue;
		}
		candidates.push_back(item);
	}
	std::sort(candidates.begin(), candidates.end(),
		[](const AcInventoryBulkMoveItem& a, const AcInventoryBulkMoveItem& b)
		{
			if (a.parent_iid != b.parent_iid) return a.parent_iid < b.parent_iid;
			if (a.ordinal != b.ordinal) return a.ordinal < b.ordinal;
			return a.iid < b.iid;
		});

	uint32_t next_ordinal = 0u;
	for (const AcInventoryBulkMoveItem& item : candidates)
	{
		const uint32_t quantity = std::max(1u, item.stack_size);
		AcInventoryBulkMoveItem* joined = nullptr;
		for (AcInventoryBulkMoveItem& stack : stacks)
		{
			if (item.may_join && (joined == nullptr || stack.ordinal < joined->ordinal) &&
				AcInventoryStackFits(item.wcid, item.max_stack_size, quantity,
					stack.wcid, stack.stack_size, stack.max_stack_size))
			{
				joined = &stack;
			}
		}
		if (joined != nullptr)
		{
			result.steps.push_back({item.iid, destination_iid, joined->ordinal, joined->iid, quantity});
			joined->stack_size = std::max(1u, joined->stack_size) + quantity;
			continue;
		}
		while (next_ordinal < destination_capacity &&
			occupied_ordinals.find(next_ordinal) != occupied_ordinals.end())
		{
			++next_ordinal;
		}
		if (next_ordinal >= destination_capacity)
		{
			++result.skipped_capacity;
			continue;
		}
		result.steps.push_back({item.iid, destination_iid, next_ordinal});
		if (item.may_join)
		{
			stacks.push_back(item);
			stacks.back().ordinal = next_ordinal;
		}
		occupied_ordinals.insert(next_ordinal);
		++next_ordinal;
	}
	return result;
}
