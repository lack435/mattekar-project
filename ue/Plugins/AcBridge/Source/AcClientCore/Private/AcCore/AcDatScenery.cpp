#include "AcDatScenery.h"

#include "AcCore/AcDatLandScenery.h"
#include "AcDatReader.h"
#include "AcObjectFrame.h"
#include "AcTransitionGeometry.h"

#include <cmath>
#include <unordered_map>
#include <utility>

namespace AcCore
{
	void SkipDatRegionGameTime(FDatReader& Reader)
	{
		Reader.Skip(20);
		Reader.SkipPackedString();
		const size_t Periods = Reader.Count(12);
		for (size_t Index = 0; Index < Periods && Reader.IsValid(); ++Index)
		{
			Reader.Skip(8);
			Reader.SkipPackedString();
		}
		const size_t Days = Reader.Count(4);
		for (size_t Index = 0; Index < Days && Reader.IsValid(); ++Index)
		{
			Reader.SkipPackedString();
		}
		const size_t Seasons = Reader.Count(8);
		for (size_t Index = 0; Index < Seasons && Reader.IsValid(); ++Index)
		{
			Reader.Skip(4);
			Reader.SkipPackedString();
		}
	}

	void SkipDatRegionSky(FDatReader& Reader)
	{
		Reader.Skip(16);
		const size_t Groups = Reader.Count(16);
		for (size_t Group = 0; Group < Groups && Reader.IsValid(); ++Group)
		{
			Reader.Skip(4);
			Reader.SkipPackedString();
			Reader.Skip(Reader.Count(36) * 36);
			const size_t Periods = Reader.Count(48);
			for (size_t Period = 0; Period < Periods && Reader.IsValid(); ++Period)
			{
				Reader.Skip(44);
				Reader.Skip(Reader.Count(24) * 24);
			}
		}
	}

	static void ReadIndices(FDatReader& Reader, std::vector<uint32_t>& OutIndices)
	{
		OutIndices.resize(Reader.Count(4));
		for (uint32_t& Index : OutIndices)
		{
			Index = Reader.U32();
		}
	}

	bool ReadDatSceneryLookup(FDatReader& Reader, FDatSceneryLookup& OutLookup,
		std::vector<FDatAmbientProfile>& OutAmbient)
	{
		OutLookup = {};
		OutAmbient.clear();
		SkipDatRegionGameTime(Reader);
		const uint32_t Parts = Reader.U32();
		if (!(Parts & 0x02u) || !Reader.IsValid())
		{
			return Reader.IsValid();
		}
		if (Parts & 0x10u)
		{
			SkipDatRegionSky(Reader);
		}
		std::vector<FDatAmbientProfile> Ambient;
		if (Parts & 0x01u)
		{
			Ambient.resize(Reader.Count(8));
			for (FDatAmbientProfile& Profile : Ambient)
			{
				Profile.SoundTableId = Reader.U32();
				Profile.Sounds.resize(Reader.Count(20));
				for (FDatAmbientSound& Sound : Profile.Sounds)
				{
					Sound = {Reader.U32(), Reader.Float(), Reader.Float(), Reader.Float(), Reader.Float()};
				}
			}
		}

		FDatSceneryLookup Lookup;
		Lookup.ScenesByType.resize(Reader.Count(8));
		Lookup.AmbientProfileBySceneType.reserve(Lookup.ScenesByType.size());
		for (std::vector<uint32_t>& Scenes : Lookup.ScenesByType)
		{
			Lookup.AmbientProfileBySceneType.push_back(Reader.U32());
			ReadIndices(Reader, Scenes);
		}
		Lookup.SceneTypesByTerrain.resize(Reader.Count(12));
		for (std::vector<uint32_t>& SceneTypes : Lookup.SceneTypesByTerrain)
		{
			Reader.SkipPackedString();
			Reader.Skip(4);
			ReadIndices(Reader, SceneTypes);
		}
		if (!Reader.IsValid())
		{
			return false;
		}
		OutLookup = std::move(Lookup);
		OutAmbient = std::move(Ambient);
		return true;
	}

	// Each is tried on every cell the scene covers. The most in retail: 40.
	static constexpr size_t MaximumSceneObjects = 1024;

	bool DecodeDatSceneryScene(const uint8_t* Bytes, size_t Size, FDatSceneryScene& OutScene)
	{
		OutScene.clear();
		FDatReader Reader(Bytes, Size);
		if ((Reader.U32() >> 24) != 0x12)
		{
			return false;
		}
		FDatSceneryScene Scene(Reader.LimitedCount(76, MaximumSceneObjects));
		for (FDatSceneryObject& Object : Scene)
		{
			Object.Base = {Reader.U32(), Reader.Frame()};
			Object.Frequency = Reader.Float();
			Object.DisplaceX = Reader.Float();
			Object.DisplaceY = Reader.Float();
			Object.MinScale = Reader.Float();
			Object.MaxScale = Reader.Float();
			Object.MaxRotation = Reader.Float();
			Object.MinSlope = Reader.Float();
			Object.MaxSlope = Reader.Float();
			Object.bAlign = Reader.U32() != 0;
			Reader.Skip(4); // Orient.
			Object.WeenieId = Reader.U32();
		}
		if (!Reader.IsValid())
		{
			return false;
		}
		OutScene = std::move(Scene);
		return true;
	}

	static constexpr double DrawScale = 1.0 / 4294967296.0;

	std::optional<uint32_t> FDatSceneryLookup::FindSceneType(uint16_t Terrain) const
	{
		const size_t TerrainType = (Terrain >> 2) & 0x1Fu;
		const size_t Slot = Terrain >> 11;
		if (TerrainType >= SceneTypesByTerrain.size() || Slot >= SceneTypesByTerrain[TerrainType].size())
		{
			return std::nullopt;
		}
		const uint32_t SceneType = SceneTypesByTerrain[TerrainType][Slot];
		return SceneType < ScenesByType.size() ? std::optional<uint32_t>(SceneType) : std::nullopt;
	}

	static uint32_t SelectScene(const FDatSceneryLookup& Lookup, uint16_t Terrain, uint32_t X, uint32_t Y)
	{
		const std::optional<uint32_t> SceneType = Lookup.FindSceneType(Terrain);
		if (!SceneType || Lookup.ScenesByType[*SceneType].empty())
		{
			return 0;
		}
		const std::vector<uint32_t>& Scenes = Lookup.ScenesByType[*SceneType];
		const uint32_t Hash = (X * 0x2A7F2B89u + 0x6C1AC587u) * Y - X * 0x421BE3BDu + 0x7F8CDA01u;
		const size_t Pick = static_cast<size_t>(Hash * DrawScale * static_cast<double>(Scenes.size()));
		return Scenes[Pick < Scenes.size() ? Pick : 0];
	}

	static double SceneryDraw(uint32_t X, uint32_t Y, uint32_t Salt)
	{
		const uint32_t Hash = Y * 0x6C1AC587u - X * 0x421BE3BDu - (X * Y * 0x5111BFEFu + 0x70892FB7u) * Salt;
		return Hash * DrawScale;
	}

	static bool IsRoad(const FDatLandBlock& Land, size_t CellX, size_t CellY, FDatVector Point)
	{
		const size_t Vertex = 9 * CellX + CellY;
		const uint32_t Road = ((Land.Terrain[Vertex] & 3) ? 1u : 0u) |
			((Land.Terrain[Vertex + 1] & 3) ? 2u : 0u) | ((Land.Terrain[Vertex + 9] & 3) ? 4u : 0u) |
			((Land.Terrain[Vertex + 10] & 3) ? 8u : 0u);
		const double X = Point.X - static_cast<double>(CellX * 24);
		const double Y = static_cast<float>(Point.Y - static_cast<double>(CellY * 24));
		switch (Road)
		{
		case 1: return X + Y < 5.0;
		case 2: return 24.0 + X - Y < 5.0;
		case 3: return X < 5.0;
		case 4: return 24.0 - X + Y < 5.0;
		case 5: return Y < 5.0;
		case 6: return std::abs(X + Y - 24.0) < 5.0;
		case 7: return X < 5.0 || Y < 5.0;
		case 8: return 48.0 - X - Y < 5.0;
		case 9: return std::abs(X - Y) < 5.0;
		case 10: return Y > 19.0;
		case 11: return X < 5.0 || Y > 19.0;
		case 12: return X > 19.0;
		case 13: return X > 19.0 || Y < 5.0;
		case 14: return X > 19.0 || Y > 19.0;
		default: return Road == 15;
		}
	}

	static std::optional<FDatSceneryPlacement> PlaceScenery(const FDatLandBlock& Land,
		const std::array<float, 256>& Heights, const std::array<bool, 64>& BuildingCells,
		const FDatSceneryObject& Object, uint32_t VertexX, uint32_t VertexY, uint32_t Index)
	{
		const uint32_t X = (Land.Id >> 24) * 8 + VertexX;
		const uint32_t Y = ((Land.Id >> 16) & 0xFF) * 8 + VertexY;
		if (Object.WeenieId || !(SceneryDraw(X, Y, Index + 0x5B67u) < Object.Frequency))
		{
			return std::nullopt;
		}
		FDatFrame Frame = Object.Base.Position;
		const float OffsetX = Object.DisplaceX > 0.0f
			? static_cast<float>(Frame.Origin.X + SceneryDraw(X, Y, Index + 0xB2CDu) * Object.DisplaceX) : Frame.Origin.X;
		const float OffsetY = Object.DisplaceY > 0.0f
			? static_cast<float>(Frame.Origin.Y + SceneryDraw(X, Y, Index + 0x11C0Fu) * Object.DisplaceY) : Frame.Origin.Y;
		const std::array<FDatVector, 4> QuarterTurns{{{OffsetX, OffsetY, 0}, {-OffsetY, OffsetX, 0},
			{-OffsetX, -OffsetY, 0}, {OffsetY, -OffsetX, 0}}};
		Frame.Origin = QuarterTurns[static_cast<size_t>(4.0 * SceneryDraw(X, Y, 0xE7EBu))];
		Frame.Origin.X += static_cast<float>(VertexX * 24);
		Frame.Origin.Y += static_cast<float>(VertexY * 24);
		if (!(Frame.Origin.X >= 0 && Frame.Origin.X < 192 && Frame.Origin.Y >= 0 && Frame.Origin.Y < 192))
		{
			return std::nullopt;
		}
		const uint32_t CellX = static_cast<uint32_t>(Frame.Origin.X / 24.0);
		const uint32_t CellY = static_cast<uint32_t>(Frame.Origin.Y / 24.0);
		const uint32_t CellIndex = 8 * CellX + CellY;
		if (BuildingCells[CellIndex] || IsRoad(Land, CellX, CellY, Frame.Origin))
		{
			return std::nullopt;
		}
		const uint32_t CellId = (Land.Id & 0xFFFF0000u) | (CellIndex + 1);
		const std::optional<FDatPlane> Plane = TransitionGeometry::OutdoorTerrainPlane(Land, Heights, CellId, Frame.Origin);
		if (!Plane || !(Plane->Normal.Z > 0 && Plane->Normal.Z >= Object.MinSlope && Plane->Normal.Z <= Object.MaxSlope))
		{
			return std::nullopt;
		}
		Frame.Origin.Z = static_cast<float>(-TransitionGeometry::Distance(*Plane, Frame.Origin) / Plane->Normal.Z);
		if (Object.bAlign || Object.MaxRotation > 0.0f)
		{
			constexpr double RadiansPerDegree = 0.017453292519943295;
			const float Degrees = static_cast<float>(SceneryDraw(X, Y, Index + 0xF697u) * Object.MaxRotation);
			double Heading = Degrees * RadiansPerDegree;
			if (Object.bAlign)
			{
				Heading = std::hypot(Plane->Normal.X, Plane->Normal.Y) < ObjectFrame::Epsilon ? 0.0 :
					std::atan2(-static_cast<double>(Plane->Normal.X), -static_cast<double>(Plane->Normal.Y));
			}
			const float Up = ObjectFrame::Rotate(Frame, {0, 1, 0}).Z;
			ObjectFrame::SetFacing(Frame, {static_cast<float>(std::sin(Heading)), static_cast<float>(std::cos(Heading)), Up});
		}
		const float Scale = Object.MinScale == Object.MaxScale ? Object.MaxScale :
			static_cast<float>(Object.MinScale * std::pow(static_cast<double>(Object.MaxScale) / Object.MinScale,
				SceneryDraw(X, Y, Index + 0x7F51u)));
		return FDatSceneryPlacement{CellId, {Object.Base.Id, Frame}, Scale};
	}

	std::vector<FDatSceneryPlacement> GenerateDatScenery(const FDatLandBlock& Land,
		const std::array<float, 256>& Heights, const std::array<bool, 64>& BuildingCells,
		const FDatSceneryLookup& Lookup, const FFindDatSceneryScene& FindScene)
	{
		std::vector<FDatSceneryPlacement> Placements;
		for (uint32_t VertexX = 0; VertexX < 9; ++VertexX)
		{
			for (uint32_t VertexY = 0; VertexY < 9; ++VertexY)
			{
				const uint32_t SceneId = SelectScene(Lookup, Land.Terrain[9 * VertexX + VertexY],
					(Land.Id >> 24) * 8 + VertexX, ((Land.Id >> 16) & 0xFF) * 8 + VertexY);
				if (!SceneId)
				{
					continue;
				}
				const FDatSceneryScene& Scene = FindScene(SceneId);
				for (size_t Index = 0; Index < Scene.size(); ++Index)
				{
					if (const std::optional<FDatSceneryPlacement> Placement = PlaceScenery(Land, Heights, BuildingCells,
						Scene[Index], VertexX, VertexY, static_cast<uint32_t>(Index)))
					{
						Placements.push_back(*Placement);
					}
				}
			}
		}
		return Placements;
	}

	std::optional<uint32_t> FindBuildingCell(const FDatVector& Origin)
	{
		if (!(Origin.X >= 0.0f && Origin.X < 192.0f && Origin.Y >= 0.0f && Origin.Y < 192.0f))
		{
			return std::nullopt;
		}
		return 8u * static_cast<uint32_t>(Origin.X / 24.0) + static_cast<uint32_t>(Origin.Y / 24.0);
	}

	std::array<bool, 64> FindBuildingCells(const std::vector<FDatBuilding>& Buildings)
	{
		std::array<bool, 64> Cells{};
		for (const FDatBuilding& Building : Buildings)
		{
			if (const std::optional<uint32_t> Cell = FindBuildingCell(Building.Position.Origin))
			{
				Cells[*Cell] = true;
			}
		}
		return Cells;
	}

	struct FDatLandScenery::FTables
	{
		std::array<float, 256> Heights{};
		FDatSceneryLookup Lookup;
		std::unordered_map<uint32_t, FDatSceneryScene> Scenes;
	};

	FDatLandScenery::FDatLandScenery(FReadRecord InReadPortal)
		: ReadPortal(std::move(InReadPortal)), Tables(std::make_unique<FTables>())
	{
		constexpr uint32_t RegionId = 0x13000000;
		std::vector<uint8_t> Bytes;
		if (ReadPortal(RegionId, Bytes))
		{
			FDatReader Region(Bytes.data(), Bytes.size());
			std::vector<FDatAmbientProfile> Ambient;
			if (ReadDatRegionHeights(Region, Tables->Heights))
			{
				ReadDatSceneryLookup(Region, Tables->Lookup, Ambient);
			}
		}
	}

	FDatLandScenery::~FDatLandScenery() = default;

	std::vector<FDatGrownObject> FDatLandScenery::Grow(const FDatLandBlock& Land, const std::vector<FDatBuilding>& Buildings)
	{
		std::vector<FDatGrownObject> Grown;
		if (Tables->Lookup.ScenesByType.empty())
		{
			return Grown;
		}
		const std::vector<FDatSceneryPlacement> Placements = GenerateDatScenery(Land, Tables->Heights,
			FindBuildingCells(Buildings), Tables->Lookup, [this](uint32_t Id) -> const FDatSceneryScene&
			{
				const auto [Entry, bNew] = Tables->Scenes.try_emplace(Id);
				std::vector<uint8_t> Bytes;
				if (bNew && ReadPortal(Id, Bytes))
				{
					DecodeDatSceneryScene(Bytes.data(), Bytes.size(), Entry->second);
				}
				return Entry->second;
			});
		Grown.reserve(Placements.size());
		for (const FDatSceneryPlacement& Placement : Placements)
		{
			Grown.push_back({Placement.Object, Placement.Scale});
		}
		return Grown;
	}
}
