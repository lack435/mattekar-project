#pragma once

#include "AcCore/AcPhysicsDat.h"

namespace AcCore
{
	struct FDatPartPick
	{
		uint32_t ObjectId = 0;
		uint32_t PartIndex = 0;
		double Distance = 0;
	};

	// Accumulates a cursor pick once per part admitted by the scene. Ray inputs are
	// expressed in each part's DAT frame with a comparable parameter across parts.
	class FDatPartPicker final
	{
	public:
		AC_CORE_API void ConsiderPart(uint32_t ObjectId, uint32_t PartIndex, const FDatGfxObjDrawing& Drawing,
			FDatVector RayOrigin, FDatVector RayDirection);
		AC_CORE_API std::optional<FDatPartPick> GetHit() const;

	private:
		std::optional<FDatPartPick> ExactPick;
		std::optional<FDatPartPick> SpherePick;
	};
}
