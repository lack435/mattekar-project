#include "AcCore/AcSphereTransition.h"

#include "AcObjectFrame.h"
#include "AcTransitionGeometry.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace AcCore
{
	void FSphereTransitionWorld::AddLandBlock(FDatLandBlock Block)
	{
		LandBlocks[Block.Id >> 16] = std::move(Block);
	}

	const FDatLandBlock* FSphereTransitionWorld::FindLandBlock(uint32_t LandBlockId) const
	{
		const auto Block = LandBlocks.find(LandBlockId >> 16);
		return Block != LandBlocks.end() ? &Block->second : nullptr;
	}

	std::optional<float> FSphereTransitionWorld::FindTerrainHeight(const FTransitionPosition& Position) const
	{
		constexpr uint32_t LastOutdoorCell = 64;
		const uint32_t Cell = Position.CellId & 0xFFFFu;
		const FDatLandBlock* Block = Cell >= 1 && Cell <= LastOutdoorCell ? FindLandBlock(Position.CellId) : nullptr;
		if (!Block)
		{
			return std::nullopt;
		}
		const std::optional<FDatPlane> Plane =
			TransitionGeometry::OutdoorTerrainPlane(*Block, HeightTable, Position.CellId, Position.Origin);
		if (!Plane || Plane->Normal.Z == 0.0f)
		{
			return std::nullopt;
		}
		return static_cast<float>(Position.Origin.Z -
			TransitionGeometry::Distance(*Plane, Position.Origin) / Plane->Normal.Z);
	}

	void FSphereTransitionWorld::AddEnvironment(FDatEnvironment Environment)
	{
		Environments[Environment.Id] = std::move(Environment);
	}

	void FSphereTransitionWorld::AddInteriorCell(FDatEnvCell Cell)
	{
		InteriorCells[Cell.Id] = std::move(Cell);
	}

	bool FSphereTransitionWorld::IsInteriorCellVisibleFrom(uint32_t ViewerCellId, uint32_t SourceCellId) const
	{
		const auto Viewer = InteriorCells.find(ViewerCellId);
		if (Viewer == InteriorCells.end() || (ViewerCellId >> 16) != (SourceCellId >> 16))
		{
			return false;
		}
		const auto& VisibleCells = Viewer->second.VisibleCells;
		return ViewerCellId == SourceCellId || std::find(VisibleCells.begin(), VisibleCells.end(),
			static_cast<uint16_t>(SourceCellId)) != VisibleCells.end();
	}

	void FSphereTransitionWorld::AddOutdoorRestriction(uint32_t CellId, uint32_t MarkerId)
	{
		const uint32_t Number = CellId & 0xffffu;
		if (Number >= 1 && Number <= 64 && MarkerId)
		{
			OutdoorRestrictions.insert_or_assign(CellId, MarkerId);
		}
	}

	bool FSphereTransitionWorld::IsHouseEntryBlocked(uint32_t CellId, const FTransitionPosition& Current,
		const FSphereTransitionInput& Input, std::optional<FDatVector>& OutNormal) const
	{
		if (!Input.CheckHouseEntry)
		{
			return false;
		}
		const uint32_t Number = CellId & 0xffffu;
		const bool bOutside = Number < 0x100u;
		uint32_t MarkerId = 0;
		if (bOutside)
		{
			if (const auto Found = OutdoorRestrictions.find(CellId); Found != OutdoorRestrictions.end())
			{
				MarkerId = Found->second;
			}
		}
		else
		{
			MarkerId = InteriorCells.at(CellId).RestrictionObjectId;
		}
		if (!MarkerId)
		{
			return false;
		}
		const EHouseEntryResult Entry = (*Input.CheckHouseEntry)(MarkerId, Input.PreviousVelocity);
		if (Entry == EHouseEntryResult::Denied && bOutside)
		{
			constexpr float Width = 24.0f;
			constexpr float HalfWidth = Width * 0.5f;
			const uint32_t Index = Number - 1;
			const FTransitionPosition Center{CellId, {static_cast<float>(Index / 8) * Width + HalfWidth,
				static_cast<float>(Index % 8) * Width + HalfWidth, 0}};
			const FDatVector Offset = ObjectFrame::GetOffset(Center, Current);
			if (std::abs(Offset.Y) > HalfWidth)
			{
				OutNormal = FDatVector{0, Offset.Y < 0 ? -1.0f : 1.0f, 0};
			}
			else
			{
				OutNormal = FDatVector{Offset.X < -HalfWidth ? -1.0f : 1.0f, 0, 0};
			}
		}
		return Entry != EHouseEntryResult::Allowed;
	}

	bool FSphereTransitionWorld::IsEnclosedCell(uint32_t CellId) const
	{
		constexpr uint32_t SeenOutside = 0x01u;
		const auto Cell = InteriorCells.find(CellId);
		return Cell != InteriorCells.end() && !(Cell->second.Flags & SeenOutside);
	}

	const std::vector<uint16_t>* FSphereTransitionWorld::FindEnclosedVisibleCells(uint32_t CellId) const
	{
		return IsEnclosedCell(CellId) ? &InteriorCells.at(CellId).VisibleCells : nullptr;
	}

	void FSphereTransitionWorld::AddBuildingEntrance(uint32_t OutdoorCellId, uint32_t InteriorCellId)
	{
		BuildingEntrances.emplace(OutdoorCellId, InteriorCellId);
	}

	void FSphereTransitionWorld::AddGfxObj(FDatGfxObj Object)
	{
		GfxObjects[Object.Id] = std::move(Object);
	}

	void FSphereTransitionWorld::SetBuildingCollision(uint32_t OutdoorCellId, FTransitionCollisionPart Part)
	{
		BuildingCollision[OutdoorCellId] = Part;
	}

	void FSphereTransitionWorld::SetCollisionObjects(uint32_t CellId, std::vector<FTransitionCollisionObject> Objects)
	{
		if (Objects.empty())
		{
			CollisionObjects.erase(CellId);
		}
		else
		{
			CollisionObjects.insert_or_assign(CellId, std::move(Objects));
		}
	}

	FTransitionPosition FSphereTransitionWorld::ResolveOutdoorDestination(FTransitionPosition Position,
		std::optional<FTransitionPosition>* OutMissingDestination) const
	{
		constexpr float CellWidth = 24;
		constexpr float BlockWidth = 192;
		constexpr int WorldCells = 2040;

		if (std::abs(Position.Origin.X) < TransitionGeometry::Epsilon)
		{
			Position.Origin.X = 0;
		}
		if (std::abs(Position.Origin.Y) < TransitionGeometry::Epsilon)
		{
			Position.Origin.Y = 0;
		}
		const double X = (Position.CellId >> 24) * 8 +
			std::floor(static_cast<double>(Position.Origin.X) / CellWidth);
		const double Y = ((Position.CellId >> 16) & 0xFF) * 8 +
			std::floor(static_cast<double>(Position.Origin.Y) / CellWidth);
		if (!(X >= 0 && X < WorldCells && Y >= 0 && Y < WorldCells))
		{
			return {};
		}
		const uint32_t CellX = static_cast<uint32_t>(X);
		const uint32_t CellY = static_cast<uint32_t>(Y);
		Position.CellId = ((CellX / 8) << 24) | ((CellY / 8) << 16) | (1 + (CellX % 8) * 8 + CellY % 8);
		Position.Origin.X = static_cast<float>(Position.Origin.X -
			std::floor(static_cast<double>(Position.Origin.X) / BlockWidth) * BlockWidth);
		Position.Origin.Y = static_cast<float>(Position.Origin.Y -
			std::floor(static_cast<double>(Position.Origin.Y) / BlockWidth) * BlockWidth);
		if (LandBlocks.count(Position.CellId >> 16) == 0)
		{
			if (OutMissingDestination)
			{
				*OutMissingDestination = Position;
			}
			return {};
		}
		return Position;
	}

	FTransitionPosition FSphereTransitionWorld::ResolvePlacementDestination(
		FTransitionPosition Position, FDatVector SphereCenter,
		std::optional<FTransitionPosition>* OutMissingDestination) const
	{
		using namespace TransitionGeometry;
		if (OutMissingDestination)
		{
			OutMissingDestination->reset();
		}
		if (!std::isfinite(Position.Origin.X) || !std::isfinite(Position.Origin.Y) || !std::isfinite(Position.Origin.Z))
		{
			return {};
		}
		const uint32_t Number = Position.CellId & 0xFFFF;
		if (Number >= 1 && Number <= 64)
		{
			return ResolveOutdoorDestination(Position, OutMissingDestination);
		}
		if (Number < 0x100 || Number == 0xFFFE)
		{
			return {};
		}
		const FDatVector Center = Add(Position.Origin, SphereCenter);
		if (!std::isfinite(Center.X) || !std::isfinite(Center.Y) || !std::isfinite(Center.Z))
		{
			return {};
		}
		const auto Cell = InteriorCells.find(Position.CellId);
		if (Cell == InteriorCells.end() || !FindShape(Cell->second))
		{
			if (OutMissingDestination)
			{
				*OutMissingDestination = Position;
			}
			return {};
		}
		const auto Contains = [&](const FDatEnvCell& Candidate)
		{
			const FDatCellStruct* Shape = FindShape(Candidate);
			return Shape && Shape->CellBsp &&
				ContainsPoint(Shape->CellBsp.get(), FCellTransform(Candidate.Position).ToLocalPoint(Center));
		};
		if (Contains(Cell->second))
		{
			return Position;
		}
		for (const uint16_t Visible : Cell->second.VisibleCells)
		{
			const uint32_t Id = (Position.CellId & 0xFFFF0000) | Visible;
			const auto Child = InteriorCells.find(Id);
			if (Child != InteriorCells.end() && Contains(Child->second))
			{
				return {Id, Position.Origin};
			}
		}
		return (Cell->second.Flags & 1)
			? ResolveOutdoorDestination(Position, OutMissingDestination)
			: FTransitionPosition{};
	}

	const FDatCellStruct* FSphereTransitionWorld::FindShape(const FDatEnvCell& Cell) const
	{
		const auto Environment = Environments.find(Cell.EnvironmentId);
		if (Environment == Environments.end())
		{
			return nullptr;
		}
		const auto Shape = Environment->second.Cells.find(Cell.CellStructure);
		return Shape == Environment->second.Cells.end() ? nullptr : &Shape->second;
	}
}
