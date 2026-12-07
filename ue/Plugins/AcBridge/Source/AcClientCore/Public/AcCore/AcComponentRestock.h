#pragma once

#include "AcCore/AcPlayerDescription.h"
#include "AcCore/AcSpellDat.h"

#include <map>
#include <optional>
#include <string_view>
#include <vector>

namespace AcCore
{
	struct FComponentRestockCommand
	{
		uint32_t Category = 8;
		int32_t MaximumPrice = 0;
		bool bClear = false;
	};

	struct FComponentRestockTarget
	{
		uint32_t WeenieClass = 0;
		int32_t Desired = 0;
		uint32_t Category = 8;
		std::string Name;
	};

	struct FComponentRestockRequest
	{
		FComponentRestockCommand Command;
		uint32_t PlayerId = 0;
		uint32_t VendorId = 0;
		uint32_t VendorGeneration = 0;
		std::vector<FComponentRestockTarget> Targets;
	};

	struct FComponentRestockStock
	{
		uint32_t ItemId = 0;
		uint32_t WeenieClass = 0;
		uint32_t Available = 0;
		uint32_t UnitValue = 0;
		uint32_t ItemType = 0;
	};

	struct FComponentRestockLine
	{
		uint32_t ItemId = 0;
		uint32_t Quantity = 0;
	};

	struct FComponentRestockPlan
	{
		std::vector<FComponentRestockLine> Lines;
		std::vector<uint32_t> MissingClasses;
		bool bPriceReached = false;
	};

	AC_CORE_API std::optional<FComponentRestockCommand> ParseComponentRestockArguments(std::string_view Arguments);
	AC_CORE_API std::vector<FComponentRestockTarget> GetComponentRestockTargets(
		const FPlayerDescriptionOptions& Options, const FSpellDat& Spells);
	AC_CORE_API FComponentRestockPlan PlanComponentRestock(const FComponentRestockRequest& Request,
		const std::map<uint32_t, uint64_t>& Owned, const std::vector<FComponentRestockStock>& Stock,
		std::vector<FComponentRestockLine> Existing, float SellMultiplier);
}
