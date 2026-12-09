#include "AcCore/AcPhysicsDat.h"

#include <cassert>
#include <cstring>
#include <initializer_list>
#include <utility>

using AcCore::DecodeDatEnvCell;
using AcCore::DecodeDatEnvironment;
using AcCore::DecodeDatGfxObj;
using AcCore::DecodeDatLandBlock;
using AcCore::DecodeDatLandHeightTable;
using AcCore::DecodeDatSetup;
using AcCore::FDatBspNode;
using AcCore::FDatCellPortal;
using AcCore::FDatCellStruct;
using AcCore::FDatEnvCell;
using AcCore::FDatEnvironment;
using AcCore::FDatGfxObj;
using AcCore::FDatLandBlock;
using AcCore::FDatPolygon;
using AcCore::FDatSetup;

class FRecord final
{
public:
	void Byte(uint8_t Value) { Bytes.push_back(Value); }
	void Half(uint16_t Value)
	{
		Byte(static_cast<uint8_t>(Value));
		Byte(static_cast<uint8_t>(Value >> 8));
	}
	void Word(uint32_t Value)
	{
		Half(static_cast<uint16_t>(Value));
		Half(static_cast<uint16_t>(Value >> 16));
	}
	void Words(std::initializer_list<uint32_t> Values)
	{
		for (uint32_t Value : Values)
		{
			Word(Value);
		}
	}
	void Float(float Value)
	{
		uint32_t Bits = 0;
		std::memcpy(&Bits, &Value, sizeof(Value));
		Word(Bits);
	}
	void Floats(std::initializer_list<float> Values)
	{
		for (float Value : Values)
		{
			Float(Value);
		}
	}
	void Zeros(size_t Count) { Bytes.resize(Bytes.size() + Count); }
	void Align() { Zeros((4 - (Bytes.size() % 4)) % 4); }

	std::vector<uint8_t> Bytes;
};

template <typename RecordType, typename CheckType>
static void CheckRecord(FRecord Record, bool (*Decode)(const uint8_t*, size_t, RecordType&), CheckType Check)
{
	RecordType Value{};
	assert(Decode(Record.Bytes.data(), Record.Bytes.size(), Value));
	Check(Value);
	for (size_t Size = 0; Size < Record.Bytes.size(); ++Size)
	{
		assert(!Decode(Record.Bytes.data(), Size, Value));
		assert(!Value.Id);
	}
	Record.Byte(0);
	assert(!Decode(Record.Bytes.data(), Record.Bytes.size(), Value));
	assert(!Value.Id);
}

static void WriteVertices(FRecord& Record)
{
	Record.Words({1, 1});
	Record.Half(0xFFFE);
	Record.Half(1);
	Record.Floats({10.5f, 20.5f, 30.5f, 0, 0, 1, 0.5f, 0.75f});
}

static void WritePolygon(FRecord& Record, uint16_t Id = 7)
{
	Record.Half(Id);
	Record.Byte(2);
	Record.Byte(0);
	Record.Word(1); // Two sides share one surface and UV list.
	Record.Half(3);
	Record.Half(99);
	Record.Half(0xFFFE);
	Record.Half(0xFFFE);
	Record.Byte(1);
	Record.Byte(0);
}

static void WritePhysicsLeaf(FRecord& Record)
{
	Record.Words({0x4C454146, 3, 1});
	Record.Floats({1, 2, 3, 4});
	Record.Word(1);
	Record.Half(7);
}

static void CheckGfxObj()
{
	FRecord Record;
	Record.Words({0x01000001, 0xB});
	Record.Byte(0x80);
	Record.Byte(1); // Surface count in two-byte packed form.
	Record.Word(0x08000001);
	WriteVertices(Record);
	Record.Byte(1);
	WritePolygon(Record);
	Record.Word(0x42506E6E); // BPnn has only a positive child.
	Record.Floats({0, 0, 1, 5});
	WritePhysicsLeaf(Record);
	Record.Floats({1, 2, 3, 8});
	Record.Floats({7, 8, 9});
	Record.Byte(2);
	WritePolygon(Record);
	WritePolygon(Record, 2);
	Record.Word(0x504F5254); // Drawing PORT with an exterior entrance reference.
	Record.Floats({0, 0, 1, 5});
	Record.Words({0x4C454146, 0, 0x4C454146, 1});
	Record.Floats({1, 2, 3, 4});
	Record.Words({1, 1});
	Record.Half(7);
	Record.Half(7);
	Record.Half(2);
	Record.Word(0x11000001);
	AcCore::FDatGfxObjDrawing Drawing{};
	assert(AcCore::DecodeDatGfxObjDrawing(Record.Bytes.data(), Record.Bytes.size(), Drawing));
	assert((Drawing.PolygonOrder == std::vector<uint16_t>{7, 2}));
	assert(Drawing.DrawingSphere);
	assert(Drawing.DrawingSphere->Center.X == 1 && Drawing.DrawingSphere->Center.Y == 2 &&
		Drawing.DrawingSphere->Center.Z == 3 && Drawing.DrawingSphere->Radius == 4);
	assert(Drawing.Portals.at(0).PolygonId == 7 && Drawing.Portals.at(0).EntranceIndex == 2);
	assert(Drawing.Polygons.at(7).PositiveSurface == 3 && Drawing.Vertices.at(0xFFFE).Z == 30.5f);
	AcCore::FDatGfxObjSurfaceData SurfaceData{};
	assert(AcCore::DecodeDatGfxObjDrawing(Record.Bytes.data(), Record.Bytes.size(), Drawing, &SurfaceData));
	assert(Drawing.Id == 0x01000001);
	assert((SurfaceData.Surfaces == std::vector<uint32_t>{0x08000001}));
	assert(SurfaceData.Drawing.Vertices.at(0xFFFE).Normal.Z == 1.0f);
	assert(SurfaceData.Drawing.Vertices.at(0xFFFE).Uvs.at(0)[1] == 0.75f);
	assert((SurfaceData.Drawing.Polygons.at(7).Positive == std::vector<uint8_t>{1, 0}));
	assert(SurfaceData.Drawing.Polygons.at(7).Negative.empty());
	assert(!AcCore::DecodeDatGfxObjDrawing(Record.Bytes.data(), Record.Bytes.size() - 5, Drawing, &SurfaceData));
	assert(Drawing.Portals.empty() && Drawing.Polygons.empty());
	assert(Drawing.Id == 0 && SurfaceData.Surfaces.empty() && SurfaceData.Drawing.Vertices.empty());
	CheckRecord<FDatGfxObj>(std::move(Record), DecodeDatGfxObj, [](const FDatGfxObj& Value)
	{
		assert(Value.Id == 0x01000001 && Value.Flags == 0xB);
		assert(Value.Vertices.at(0xFFFE).Z == 30.5f);
		const FDatPolygon& Polygon = Value.PhysicsPolygons.at(7);
		assert((Polygon.VertexIds == std::vector<int16_t>{-2, -2}));
		assert(Polygon.PositiveSurface == 3 && Polygon.NegativeSurface == 3);
		const FDatBspNode& Root = *Value.PhysicsBsp;
		assert(Root.SplittingPlane.Normal.Z == 1 && Root.SplittingPlane.Distance == 5);
		assert(!Root.Negative && Root.Sphere->Radius == 8);
		assert(Root.Positive->LeafIndex == 3 && Root.Positive->bSolid);
		assert(Root.Positive->Sphere->Center.Y == 2 && Root.Positive->PolygonIds.at(0) == 7);
	});
}

static void CheckEnvironment()
{
	FRecord Record;
	Record.Words({0x0D000001, 1, 15, 1, 1, 1});
	WriteVertices(Record);
	WritePolygon(Record);
	Record.Half(7);
	Record.Align();
	Record.Word(0x4250464C); // BPFL is a terminal cell plane.
	Record.Floats({0, 1, 0, 5});
	WritePolygon(Record);
	WritePhysicsLeaf(Record);
	Record.Word(1); // Drawing BSP follows.
	Record.Word(0x504F5254);
	Record.Floats({0, 0, 1, 5});
	Record.Words({0x4C454146, 0, 0x4C454146, 1});
	Record.Floats({1, 2, 3, 4});
	Record.Words({1, 1});
	Record.Half(7);
	Record.Half(7);
	Record.Half(0);
	Record.Align();
	CheckRecord<FDatEnvironment>(Record, AcCore::DecodeDatEnvironmentDrawing, [](const FDatEnvironment& Value)
	{
		const AcCore::FDatCellDrawing& Drawing = *Value.Cells.at(15).Drawing;
		assert(Drawing.Vertices.at(0xFFFE).Normal.Z == 1);
		assert((Drawing.Vertices.at(0xFFFE).Uvs.at(0) == std::array<float, 2>{0.5f, 0.75f}));
		assert((Drawing.Polygons.at(7).Positive == std::vector<uint8_t>{1, 0}));
		assert(Drawing.Polygons.at(7).Negative.empty()); // Shared sides only store positive UV indices.
	});
	CheckRecord<FDatEnvironment>(std::move(Record), DecodeDatEnvironment, [](const FDatEnvironment& Value)
	{
		const FDatCellStruct& Cell = Value.Cells.at(15);
		assert(!Cell.Drawing);
		assert(Cell.Vertices.at(0xFFFE).X == 10.5f && Cell.Portals.at(0) == 7);
		assert(Cell.Polygons.at(7).Sides == 1 && Cell.PhysicsPolygons.at(7).Sides == 1);
		assert(Cell.CellBsp->SplittingPlane.Normal.Y == 1 && !Cell.CellBsp->Sphere);
		assert(!Cell.CellBsp->Positive && !Cell.CellBsp->Negative);
		assert(Cell.PhysicsBsp->bSolid);
		assert(AcCore::DoesDatCellContainPoint(Cell, {1, -4, 0}));
		assert(!AcCore::DoesDatCellContainPoint(Cell, {1, -6, 0}));
	});
}

static void CheckBuildingEntrances()
{
	FRecord Record;
	Record.Words({0x1234FFFE, 3, 1, 0x02000001});
	Record.Floats({1, 2, 3, 1, 0, 0, 0});
	Record.Words({0x10001, 0x01000001});
	Record.Floats({4, 5, 6, 1, 0, 0, 0});
	Record.Words({1, 1}); // One leaf and one entrance.
	Record.Half(3);
	Record.Half(0x0101);
	Record.Half(0xFFFF);
	Record.Half(1);
	Record.Half(0x0102);
	Record.Align();
	Record.Words({0x00020001, 3, 4});
	CheckRecord<AcCore::FDatLandBlockInfo>(Record, AcCore::DecodeDatLandBlockInfo, [](const AcCore::FDatLandBlockInfo& Info)
	{
		assert(Info.Id == 0x1234FFFE && Info.Statics.size() == 1 && Info.Buildings.size() == 1);
		assert(Info.Statics[0].Id == 0x02000001 && Info.Statics[0].Position.Origin.Z == 3);
		assert(Info.Buildings[0].ModelId == 0x01000001 && Info.Buildings[0].Position.Origin.Z == 6);
	});
	std::vector<AcCore::FDatBuilding> Buildings;
	assert(AcCore::DecodeDatBuildingEntrances(Record.Bytes.data(), Record.Bytes.size(), Buildings));
	const AcCore::FDatBuilding& Building = Buildings.at(0);
	assert(Building.ModelId == 0x01000001 && Building.Position.Origin.Z == 6);
	const AcCore::FDatBuildingEntrance& Entrance = Building.Entrances.at(0);
	assert(Entrance.Flags == 3 && Entrance.OtherCellId == 0x0101 && Entrance.OtherPortalId == -1);
	assert((Entrance.VisibleCells == std::vector<uint16_t>{0x0102}));
	for (size_t Size = 0; Size < Record.Bytes.size(); ++Size)
	{
		assert(!AcCore::DecodeDatBuildingEntrances(Record.Bytes.data(), Size, Buildings));
		assert(Buildings.empty());
	}
}

static void CheckCells()
{
	FRecord Cell;
	Cell.Words({0x12340100, 0xB, 0x12340100});
	Cell.Byte(1);
	Cell.Byte(1);
	Cell.Half(2);
	Cell.Half(321);
	Cell.Half(17);
	Cell.Half(15);
	Cell.Floats({1, 2, 3, 0.5f, 0, 0.5f, 0});
	Cell.Half(4);
	Cell.Half(7);
	Cell.Half(0xFFFF);
	Cell.Half(0xFFFF);
	Cell.Half(0x0101);
	Cell.Half(0x0102);
	Cell.Words({1, 0x02000001});
	Cell.Floats({4, 5, 6, 1, 0, 0, 0});
	Cell.Word(0x1234);
	CheckRecord<FDatEnvCell>(std::move(Cell), DecodeDatEnvCell, [](const FDatEnvCell& Value)
	{
		assert(Value.Flags == 0xB && Value.EnvironmentId == 0x0D000011 && Value.CellStructure == 15);
		assert((Value.Surfaces == std::vector<uint32_t>{0x08000141u}));
		assert(Value.Position.Origin.Z == 3 && Value.Position.W == 0.5f && Value.Position.Y == 0.5f);
		const FDatCellPortal& Portal = Value.Portals.at(0);
		assert(Portal.Flags == 4 && Portal.PolygonId == 7 && Portal.OtherCellId == 0xFFFF && Portal.OtherPortalId == -1);
		assert((Value.VisibleCells == std::vector<uint16_t>{0x0101, 0x0102}));
		assert(Value.StaticObjects.at(0).Id == 0x02000001 && Value.StaticObjects.at(0).Position.Origin.Z == 6);
		assert(Value.RestrictionObjectId == 0x1234);
	});

	FRecord Land;
	Land.Words({0x1234FFFF, 1});
	for (uint16_t Index = 0; Index < 81; ++Index)
	{
		Land.Half(static_cast<uint16_t>(2 * Index));
	}
	for (uint8_t Index = 0; Index < 81; ++Index)
	{
		Land.Byte(static_cast<uint8_t>(255 - Index));
	}
	Land.Align();
	CheckRecord<FDatLandBlock>(std::move(Land), DecodeDatLandBlock, [](const FDatLandBlock& Value)
	{
		assert(Value.bHasObjects && Value.Terrain.at(80) == 160 && Value.Heights.at(80) == 175);
	});

	FRecord Region;
	Region.Words({0x13000000, 1, 3});
	Region.Half(0xFFFF);
	Region.Word(1);
	Region.Byte('A');
	Region.Align();
	Region.Zeros(32);
	for (size_t Index = 0; Index < 256; ++Index)
	{
		Region.Float(static_cast<float>(Index) / 2);
	}
	constexpr size_t HeightCount = 256;
	std::array<float, HeightCount> Heights{};
	for (size_t Size = 0; Size < Region.Bytes.size(); ++Size)
	{
		assert(!DecodeDatLandHeightTable(Region.Bytes.data(), Size, Heights));
	}
	Region.Word(0); // A region has more data after the height table.
	assert(DecodeDatLandHeightTable(Region.Bytes.data(), Region.Bytes.size(), Heights));
	assert(Heights[255] == 127.5f);
}

static void CheckSetup()
{
	FRecord Record;
	Record.Words({0x02000001, 0xB, 1, 0x01000001, 0xFFFFFFFF});
	Record.Floats({1, 2, 3});
	Record.Word(1); // Holding location count.
	Record.Zeros(36);
	Record.Words({0, 1, 27}); // No connection points. One placement with key 27.
	Record.Floats({1, 2, 3, 1, 0, 0, 0});
	Record.Words({0, 1}); // No placement hooks. One cylinder.
	Record.Floats({1, 2, 3, 4, 5});
	Record.Word(1);
	Record.Floats({6, 7, 8, 9});
	Record.Floats({10, 11, 0.75f, 0.5f});
	Record.Zeros(16); // Sorting sphere.
	Record.Floats({0, 0.5f, 1.25f, 0.9f}); // Selection sphere.
	Record.Word(1);
	Record.Zeros(48);
	Record.Words({0x03000624, 0, 0x09000001, 0, 0});
	CheckRecord<FDatSetup>(std::move(Record), DecodeDatSetup, [](const FDatSetup& Value)
	{
		assert(Value.Flags == 0xB && Value.Parts.at(0) == 0x01000001);
		assert(Value.PartScales.at(0).Z == 3);
		assert(Value.Placements.at(27).at(0).Origin.Y == 2 && Value.Placements.at(27).at(0).W == 1);
		assert(Value.Cylinders.at(0).LowPoint.Z == 3 && Value.Cylinders.at(0).Radius == 4);
		assert(Value.Cylinders.at(0).Height == 5 && Value.Spheres.at(0).Center.Y == 7);
		assert(Value.SelectionSphere.Center.Z == 1.25f && Value.SelectionSphere.Radius == 0.9f);
		assert(Value.Spheres.at(0).Radius == 9);
		assert(Value.Height == 10 && Value.Radius == 11 && Value.StepUpHeight == 0.75f && Value.StepDownHeight == 0.5f);
		assert(Value.DefaultAnimationId == 0x03000624 && Value.DefaultMotionTableId == 0x09000001);
	});
}

int main()
{
	CheckGfxObj();
	CheckEnvironment();
	CheckBuildingEntrances();
	CheckCells();
	CheckSetup();
}
