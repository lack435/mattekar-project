#include "AcInventoryCompactionPolicy.h"

int main()
{
	std::vector<AcInventoryCompactionItem> items = {
		{10u, 100u, 1u, 0u, 7u, 10u, false, false},
		{11u, 100u, 1u, 1u, 2u, 10u, false, false},
		{12u, 100u, 2u, 0u, 1u, 10u, false, false},
		{20u, 200u, 2u, 1u, 2u, 5u, true, false},
		{21u, 200u, 2u, 2u, 2u, 5u, false, true},
	};
	const std::vector<uint32_t> scope = {1u, 2u};
	AcInventoryCompactionPlan plan = AcInventoryBuildCompactionPlan(items, scope, true);
	if (plan.steps.size() != 2u) return 1;
	if (plan.steps[0].source_iid != 12u || plan.steps[0].target_iid != 10u ||
		plan.steps[0].quantity != 1u) return 2;
	if (plan.steps[1].source_iid != 11u || plan.steps[1].target_iid != 10u ||
		plan.steps[1].quantity != 2u) return 3;
	if (plan.expected_freed_slots != 2u) return 4;
	if (plan.skipped_protected != 1u || plan.skipped_favorites != 1u) return 5;

	AcInventoryCompactionPlan bag_only = AcInventoryBuildCompactionPlan(items, {2u}, false);
	if (!bag_only.steps.empty()) return 6;
	if (bag_only.skipped_protected != 1u || bag_only.skipped_favorites != 0u) return 7;

	items.push_back({30u, 300u, 1u, 2u, 11u, 10u, false, false});
	AcInventoryCompactionPlan malformed = AcInventoryBuildCompactionPlan(items, scope, false);
	for (const AcInventoryCompactionStep& step : malformed.steps)
	{
		if (step.source_iid == 30u || step.target_iid == 30u) return 8;
	}
	const std::vector<AcInventoryCompactionItem> incompatible_caps = {
		{40u, 400u, 1u, 0u, 1u, 10u, false, false},
		{41u, 400u, 1u, 1u, 1u, 25u, false, false},
	};
	if (!AcInventoryBuildCompactionPlan(incompatible_caps, {1u}, false).steps.empty()) return 9;

	const uint64_t expected = AcInventoryExpectedGeneration(10u, 12u);
	if (expected != 12u) return 10;
	if (AcInventoryGenerationReached(10u, expected)) return 11; // terminal before snapshot
	if (!AcInventoryGenerationReached(12u, expected)) return 12; // snapshot before terminal
	return 0;
}
