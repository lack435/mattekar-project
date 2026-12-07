#pragma once

#include <stdint.h>

enum AcInventoryTransferPolicyAction : uint32_t
{
	AC_INVENTORY_TRANSFER_POLICY_GIVE = 1u,
	AC_INVENTORY_TRANSFER_POLICY_DROP = 2u,
};

enum AcInventoryTransferPolicyReason : uint32_t
{
	AC_INVENTORY_TRANSFER_REASON_NONE = 0u,
	AC_INVENTORY_TRANSFER_REASON_PROTECTED = 1u << 0,
	AC_INVENTORY_TRANSFER_REASON_EQUIPPED = 1u << 1,
	AC_INVENTORY_TRANSFER_REASON_RARE = 1u << 2,
	AC_INVENTORY_TRANSFER_REASON_HIGH_VALUE = 1u << 3,
	AC_INVENTORY_TRANSFER_REASON_EVERY_DROP = 1u << 4,
};

enum AcInventoryTransferPolicyError : uint32_t
{
	AC_INVENTORY_TRANSFER_POLICY_OK = 0u,
	AC_INVENTORY_TRANSFER_POLICY_INVALID_ACTION = 1u,
	AC_INVENTORY_TRANSFER_POLICY_INVALID_SOURCE = 2u,
	AC_INVENTORY_TRANSFER_POLICY_INVALID_TARGET = 3u,
	AC_INVENTORY_TRANSFER_POLICY_INVALID_QUANTITY = 4u,
	AC_INVENTORY_TRANSFER_POLICY_PROTECTED = 5u,
	AC_INVENTORY_TRANSFER_POLICY_CONFIRMATION_REQUIRED = 6u,
};

struct AcInventoryTransferPolicyInput
{
	uint32_t action = 0u;
	uint32_t source_iid = 0u;
	uint32_t target_iid = 0u;
	uint32_t player_iid = 0u;
	uint32_t quantity = 0u;
	uint32_t stack_size = 0u;
	uint32_t rare_id = 0u;
	uint32_t rare_id_threshold = 1u;
	uint32_t base_value = 0u;
	uint32_t high_value_threshold = 250000u;
	uint32_t drop_confirmation_level = 2u;
	bool rarity_known = false;
	bool value_known = false;
	bool equipped = false;
	bool protected_item = false;
	bool force_protected = false;
	bool confirmed = false;
};

struct AcInventoryTransferPolicyDecision
{
	bool allowed = false;
	bool requires_force = false;
	bool requires_confirmation = false;
	uint32_t reasons = AC_INVENTORY_TRANSFER_REASON_NONE;
	uint32_t error = AC_INVENTORY_TRANSFER_POLICY_OK;
};

static inline AcInventoryTransferPolicyDecision AcInventoryEvaluateTransfer(
	const AcInventoryTransferPolicyInput& input)
{
	AcInventoryTransferPolicyDecision result{};
	if (input.action != AC_INVENTORY_TRANSFER_POLICY_GIVE &&
		input.action != AC_INVENTORY_TRANSFER_POLICY_DROP)
	{
		result.error = AC_INVENTORY_TRANSFER_POLICY_INVALID_ACTION;
		return result;
	}
	if (!input.source_iid || input.source_iid == input.player_iid)
	{
		result.error = AC_INVENTORY_TRANSFER_POLICY_INVALID_SOURCE;
		return result;
	}
	const uint32_t stack = input.stack_size ? input.stack_size : 1u;
	if (!input.quantity || input.quantity > stack)
	{
		result.error = AC_INVENTORY_TRANSFER_POLICY_INVALID_QUANTITY;
		return result;
	}
	if (input.action == AC_INVENTORY_TRANSFER_POLICY_GIVE)
	{
		if (!input.target_iid ||
			input.target_iid == input.player_iid ||
			input.target_iid == input.source_iid)
		{
			result.error = AC_INVENTORY_TRANSFER_POLICY_INVALID_TARGET;
			return result;
		}
	}
	else if (input.target_iid)
	{
		result.error = AC_INVENTORY_TRANSFER_POLICY_INVALID_TARGET;
		return result;
	}

	if (input.protected_item)
		result.reasons |= AC_INVENTORY_TRANSFER_REASON_PROTECTED;
	if (input.equipped)
		result.reasons |= AC_INVENTORY_TRANSFER_REASON_EQUIPPED;
	if (input.rarity_known && input.rare_id_threshold > 0u &&
		input.rare_id >= input.rare_id_threshold)
	{
		result.reasons |= AC_INVENTORY_TRANSFER_REASON_RARE;
	}
	if (input.value_known && input.high_value_threshold > 0u &&
		input.base_value >= input.high_value_threshold)
	{
		result.reasons |= AC_INVENTORY_TRANSFER_REASON_HIGH_VALUE;
	}

	if (input.protected_item && !input.force_protected)
	{
		result.requires_force = true;
		result.requires_confirmation = true;
		result.error = AC_INVENTORY_TRANSFER_POLICY_PROTECTED;
		return result;
	}

	const uint32_t riskyReasons = result.reasons &
		(AC_INVENTORY_TRANSFER_REASON_PROTECTED |
		 AC_INVENTORY_TRANSFER_REASON_EQUIPPED |
		 AC_INVENTORY_TRANSFER_REASON_RARE |
		 AC_INVENTORY_TRANSFER_REASON_HIGH_VALUE);
	if (input.action == AC_INVENTORY_TRANSFER_POLICY_GIVE)
	{
		result.requires_confirmation = riskyReasons != 0u;
	}
	else
	{
		const uint32_t level = input.drop_confirmation_level > 2u
			? 2u : input.drop_confirmation_level;
		result.requires_confirmation =
			(level == 2u) || (level == 1u && riskyReasons != 0u) ||
			input.protected_item;
		if (level == 2u && riskyReasons == 0u)
			result.reasons |= AC_INVENTORY_TRANSFER_REASON_EVERY_DROP;
	}
	if (result.requires_confirmation && !input.confirmed)
	{
		result.error = AC_INVENTORY_TRANSFER_POLICY_CONFIRMATION_REQUIRED;
		return result;
	}
	result.allowed = true;
	return result;
}
