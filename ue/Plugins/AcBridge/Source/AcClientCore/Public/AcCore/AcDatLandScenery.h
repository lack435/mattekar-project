#pragma once

#include "AcCore/AcPhysicsDat.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace AcCore
{
	struct FDatGrownObject
	{
		FDatStaticObject Object{};
		float Scale = 1.0f;
	};

	// The trees, rocks and plants that grow on the land by themselves, at the places player collision has them.
	class FDatLandScenery final
	{
	public:
		using FReadRecord = std::function<bool(uint32_t Id, std::vector<uint8_t>& OutBytes)>;

		AC_CORE_API explicit FDatLandScenery(FReadRecord InReadPortal);
		AC_CORE_API ~FDatLandScenery();
		FDatLandScenery(const FDatLandScenery&) = delete;
		FDatLandScenery& operator=(const FDatLandScenery&) = delete;

		AC_CORE_API std::vector<FDatGrownObject> Grow(const FDatLandBlock& Land, const std::vector<FDatBuilding>& Buildings);

	private:
		struct FTables;
		FReadRecord ReadPortal;
		std::unique_ptr<FTables> Tables;
	};
}
