#pragma once

#include "AcCore/AcCoreApi.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace AcCore
{
	struct FDatVector
	{
		float X = 0;
		float Y = 0;
		float Z = 0;
	};

	struct FDatFrame
	{
		FDatVector Origin{};
		float W = 0;
		float X = 0;
		float Y = 0;
		float Z = 0;
	};

	struct FDatSphere
	{
		FDatVector Center{};
		float Radius = 0;
	};

	struct FDatCylinder
	{
		FDatVector LowPoint{};
		float Radius = 0;
		float Height = 0;
	};

	struct FDatPolygon
	{
		// Signed on disk. The corresponding vertex array keys are the same bits as u16.
		std::vector<int16_t> VertexIds;
		uint32_t Sides = 0;
		int16_t PositiveSurface = 0;
		int16_t NegativeSurface = 0;
		uint8_t Stippling = 0;
	};

	struct FDatPlane
	{
		FDatVector Normal{};
		float Distance = 0;
	};

	struct FDatBspNode
	{
		// Four characters in most-significant-byte-first order (e.g. LEAF = 0x4C454146).
		uint32_t Tag = 0;
		FDatPlane SplittingPlane{};
		std::unique_ptr<FDatBspNode> Positive;
		std::unique_ptr<FDatBspNode> Negative;
		std::optional<FDatSphere> Sphere;
		std::vector<uint16_t> PolygonIds;
		int32_t LeafIndex = -1;
		bool bSolid = false;
	};

	struct FDatGfxObj
	{
		uint32_t Id = 0;
		uint32_t Flags = 0;
		std::map<uint16_t, FDatVector> Vertices;
		std::map<uint16_t, FDatPolygon> PhysicsPolygons;
		std::unique_ptr<FDatBspNode> PhysicsBsp;
	};

	struct FDatDrawingPortal
	{
		uint16_t PolygonId = 0;
		int16_t EntranceIndex = -1;
	};

	struct FDatGfxObjDrawing
	{
		uint32_t Id = 0;
		std::map<uint16_t, FDatVector> Vertices;
		std::map<uint16_t, FDatPolygon> Polygons;
		std::vector<uint16_t> PolygonOrder;
		std::optional<FDatSphere> DrawingSphere;
		std::vector<FDatDrawingPortal> Portals;
	};

	struct FDatVertexDrawing
	{
		FDatVector Normal{};
		std::vector<std::array<float, 2>> Uvs;
	};

	struct FDatPolygonUvs
	{
		std::vector<uint8_t> Positive;
		std::vector<uint8_t> Negative;
	};

	struct FDatCellDrawing
	{
		std::map<uint16_t, FDatVertexDrawing> Vertices;
		std::map<uint16_t, FDatPolygonUvs> Polygons;
	};

	struct FDatGfxObjSurfaceData
	{
		std::vector<uint32_t> Surfaces;
		FDatCellDrawing Drawing;
	};

	struct FDatCellStruct
	{
		std::map<uint16_t, FDatVector> Vertices;
		std::map<uint16_t, FDatPolygon> Polygons;
		std::vector<uint16_t> Portals;
		std::unique_ptr<FDatBspNode> CellBsp;
		std::map<uint16_t, FDatPolygon> PhysicsPolygons;
		std::unique_ptr<FDatBspNode> PhysicsBsp;
		std::unique_ptr<FDatCellDrawing> Drawing;
	};

	struct FDatEnvironment
	{
		uint32_t Id = 0;
		std::map<uint32_t, FDatCellStruct> Cells;
	};

	struct FDatCellPortal
	{
		uint16_t Flags = 0;
		uint16_t PolygonId = 0;
		// Same-landblock cell low half. Flag 4 marks an outdoor portal.
		uint16_t OtherCellId = 0;
		int16_t OtherPortalId = 0;
	};

	struct FDatStaticObject
	{
		uint32_t Id = 0;
		FDatFrame Position{};
	};

	struct FDatBuildingEntrance
	{
		uint16_t Flags = 0;
		uint16_t OtherCellId = 0;
		int16_t OtherPortalId = -1;
		std::vector<uint16_t> VisibleCells;
	};

	struct FDatBuilding
	{
		uint32_t ModelId = 0;
		FDatFrame Position{};
		std::vector<FDatBuildingEntrance> Entrances;
	};

	struct FDatEnvCell
	{
		uint32_t Id = 0;
		uint32_t Flags = 0;
		uint32_t EnvironmentId = 0;
		uint16_t CellStructure = 0;
		FDatFrame Position{};
		std::vector<uint32_t> Surfaces;
		std::vector<FDatCellPortal> Portals;
		std::vector<uint16_t> VisibleCells;
		std::vector<FDatStaticObject> StaticObjects;
		uint32_t RestrictionObjectId = 0;
	};

	struct FDatLandBlock
	{
		uint32_t Id = 0;
		bool bHasObjects = false;
		// Column-major (9 * x + y). Heights are indices in the region height table.
		std::array<uint16_t, 81> Terrain{};
		std::array<uint8_t, 81> Heights{};
	};

	struct FDatLandBlockInfo
	{
		uint32_t Id = 0;
		std::vector<FDatStaticObject> Statics;
		std::vector<FDatBuilding> Buildings;
	};

	struct FDatHoldingLocation
	{
		uint32_t PartId = 0;
		FDatFrame Frame{};
	};

	struct FDatSetup
	{
		uint32_t Id = 0;
		uint32_t Flags = 0;
		std::vector<uint32_t> Parts;
		std::vector<FDatVector> PartScales;
		std::map<uint32_t, FDatHoldingLocation> HoldingLocations;
		std::map<uint32_t, std::vector<FDatFrame>> Placements;
		std::vector<FDatCylinder> Cylinders;
		std::vector<FDatSphere> Spheres;
		FDatSphere SortingSphere{};
		// What the client frames when the object is selected (CPhysicsObj::GetSelectionSphere).
		FDatSphere SelectionSphere{};
		float Height = 0;
		float Radius = 0;
		float StepUpHeight = 0;
		float StepDownHeight = 0;
		uint32_t LightCount = 0;
		uint32_t DefaultMotionTableId = 0;
		uint32_t DefaultAnimationId = 0;
		uint32_t DefaultScriptId = 0;
		uint32_t DefaultScriptTableId = 0;
		uint32_t DefaultSoundTableId = 0;
	};

	// Parse complete records and clear the output on failure. Drawing-only fields are
	// consumed but omitted from the results.
	bool DecodeDatGfxObj(const uint8_t* Bytes, size_t Size, FDatGfxObj& OutRecord);
	AC_CORE_API bool DecodeDatEnvironment(const uint8_t* Bytes, size_t Size, FDatEnvironment& OutRecord);
	AC_CORE_API bool DecodeDatEnvironmentDrawing(const uint8_t* Bytes, size_t Size, FDatEnvironment& OutRecord);
	AC_CORE_API bool DecodeDatEnvCell(const uint8_t* Bytes, size_t Size, FDatEnvCell& OutRecord);
	AC_CORE_API bool DecodeDatLandBlockInfo(const uint8_t* Bytes, size_t Size, FDatLandBlockInfo& OutRecord);
	AC_CORE_API bool DecodeDatLandBlock(const uint8_t* Bytes, size_t Size, FDatLandBlock& OutRecord);
	AC_CORE_API bool DecodeDatSetup(const uint8_t* Bytes, size_t Size, FDatSetup& OutRecord);
	AC_CORE_API bool DecodeDatGfxObjDrawing(const uint8_t* Bytes, size_t Size, FDatGfxObjDrawing& OutDrawing,
		FDatGfxObjSurfaceData* OutSurfaceData = nullptr);
	AC_CORE_API bool DecodeDatBuildingEntrances(const uint8_t* Bytes, size_t Size, std::vector<FDatBuilding>& OutBuildings);
	AC_CORE_API bool DoesDatCellContainPoint(const FDatCellStruct& Cell, FDatVector Point);

	// The height table is a prefix of the version-3 region. Later region fields, such as
	// weather and scenery, are outside this reader.
	AC_CORE_API bool DecodeDatLandHeightTable(const uint8_t* Bytes, size_t Size, std::array<float, 256>& OutHeights);
}
