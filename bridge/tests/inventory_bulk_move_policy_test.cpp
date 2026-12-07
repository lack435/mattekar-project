#include "AcInventoryBulkMovePolicy.h"

int main()
{
	const std::vector<AcInventoryBulkMoveItem> items = {
		{10u, 1u, 2u, true},
		{11u, 2u, 0u, true},
		{12u, 2u, 1u, true},
		{13u, 3u, 4u, false},
		{20u, 9u, 0u, true},
		{21u, 9u, 2u, true},
		{30u, 4u, 0u, true, true},
	};
	const std::vector<uint32_t> selected = {
		12u, 10u, 11u, 13u, 30u, 99u, 12u,
	};
	const AcInventoryBulkMovePlan plan =
		AcInventoryBuildBulkMovePlan(items, selected, 9u, 4u);
	if (plan.selected_count != 6u) return 1;
	if (plan.steps.size() != 2u) return 2;
	if (plan.steps[0].source_iid != 10u || plan.steps[0].ordinal != 1u) return 3;
	if (plan.steps[1].source_iid != 11u || plan.steps[1].ordinal != 3u) return 4;
	if (plan.skipped_missing != 1u || plan.skipped_invalid != 1u) return 5;
	if (plan.skipped_protected != 1u ||
		plan.skipped_same_destination != 0u || plan.skipped_capacity != 1u) return 6;

	const std::vector<AcInventoryBulkMoveItem> replan_items = {
		{10u, 9u, 1u, true},
		{30u, 4u, 0u, true, true},
	};
	const AcInventoryBulkMovePlan protected_replan =
		AcInventoryBuildBulkMovePlan(replan_items, {30u}, 9u, 4u);
	if (!protected_replan.steps.empty() ||
		protected_replan.skipped_protected != 1u) return 7;

	const AcInventoryBulkMovePlan same_destination =
		AcInventoryBuildBulkMovePlan(items, {20u, 21u}, 9u, 4u);
	if (!same_destination.steps.empty()) return 8;
	if (same_destination.skipped_same_destination != 2u) return 9;

	const AcInventoryBulkMovePlan full =
		AcInventoryBuildBulkMovePlan(items, {10u}, 9u, 1u);
	if (!full.steps.empty() || full.skipped_capacity != 1u) return 10;

	const AcInventoryBulkMovePlan missing_destination =
		AcInventoryBuildBulkMovePlan(items, {10u}, 0u, 0u);
	if (!missing_destination.steps.empty() || missing_destination.skipped_capacity != 1u)
		return 11;
	if (AcInventoryResolveBulkMoveTimeout(false, true, 1u, 9u) !=
		AcInventoryBulkMoveTimeoutResolution::awaiting_snapshot) return 12;
	if (AcInventoryResolveBulkMoveTimeout(true, true, 9u, 9u) !=
		AcInventoryBulkMoveTimeoutResolution::moved) return 13;
	if (AcInventoryResolveBulkMoveTimeout(true, true, 1u, 9u) !=
		AcInventoryBulkMoveTimeoutResolution::indeterminate) return 14;
	if (AcInventoryResolveBulkMoveTimeout(true, false, 0u, 9u) !=
		AcInventoryBulkMoveTimeoutResolution::indeterminate) return 15;
	return 0;
}
