#pragma once

#include "AcCore/AcPhysicsDat.h"

#include <functional>

namespace AcCore
{
	class FDatReader;

	struct FDatAmbientSound
	{
		uint32_t SoundType = 0;
		float Volume = 0.0f;
		float BaseChance = 0.0f;
		float MinInterval = 0.0f;
		float MaxInterval = 0.0f;
	};

	struct FDatAmbientProfile
	{
		uint32_t SoundTableId = 0;
		std::vector<FDatAmbientSound> Sounds;
	};

	struct FDatSceneryLookup
	{
		std::vector<std::vector<uint32_t>> ScenesByType;
		std::vector<std::vector<uint32_t>> SceneTypesByTerrain;
		std::vector<uint32_t> AmbientProfileBySceneType;

		std::optional<uint32_t> FindSceneType(uint16_t Terrain) const;
	};

	struct FDatSceneryObject
	{
		FDatStaticObject Base{};
		float Frequency = 0.0f;
		float DisplaceX = 0.0f;
		float DisplaceY = 0.0f;
		float MinScale = 1.0f;
		float MaxScale = 1.0f;
		float MaxRotation = 0.0f;
		float MinSlope = 0.0f;
		float MaxSlope = 1.0f;
		bool bAlign = false;
		uint32_t WeenieId = 0;
	};

	struct FDatSceneryPlacement
	{
		uint32_t CellId = 0;
		FDatStaticObject Object{};
		float Scale = 1.0f;
	};

	// The land cell (8 * x + y) a building's origin stands in, where nothing grows; none beyond the landblock.
	std::optional<uint32_t> FindBuildingCell(const FDatVector& Origin);
	std::array<bool, 64> FindBuildingCells(const std::vector<FDatBuilding>& Buildings);

	using FDatSceneryScene = std::vector<FDatSceneryObject>;
	using FFindDatSceneryScene = std::function<const FDatSceneryScene&(uint32_t)>;

	// The reader starts immediately after the region height table.
	bool ReadDatSceneryLookup(FDatReader& Reader, FDatSceneryLookup& OutLookup,
		std::vector<FDatAmbientProfile>& OutAmbient);
	bool DecodeDatSceneryScene(const uint8_t* Bytes, size_t Size, FDatSceneryScene& OutScene);

	std::vector<FDatSceneryPlacement> GenerateDatScenery(const FDatLandBlock& Land,
		const std::array<float, 256>& Heights, const std::array<bool, 64>& BuildingCells,
		const FDatSceneryLookup& Lookup, const FFindDatSceneryScene& FindScene);
}
