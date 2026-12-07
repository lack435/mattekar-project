#include "AcCore/AcSphereTransition.h"

#include "AcObjectFrame.h"
#include "AcTransitionGeometry.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace AcCore
{
	using namespace TransitionGeometry;

	struct FShadowBounds
	{
		static constexpr float Infinity = std::numeric_limits<float>::infinity();
		FDatVector Min{Infinity, Infinity, Infinity};
		FDatVector Max{-Infinity, -Infinity, -Infinity};

		void Include(FDatVector Point)
		{
			Min = {std::min(Min.X, Point.X), std::min(Min.Y, Point.Y), std::min(Min.Z, Point.Z)};
			Max = {std::max(Max.X, Point.X), std::max(Max.Y, Point.Y), std::max(Max.Z, Point.Z)};
		}

		FShadowBounds Transformed(const FDatFrame& Frame, const FDatFrame& Destination) const
		{
			FShadowBounds Bounds;
			const FCellTransform From(Frame);
			const FCellTransform To(Destination);
			for (float X : {Min.X, Max.X})
			{
				for (float Y : {Min.Y, Max.Y})
				{
					for (float Z : {Min.Z, Max.Z})
					{
						Bounds.Include(To.ToLocalPoint(Add(Frame.Origin, From.ToBlockVector({X, Y, Z}))));
					}
				}
			}
			return Bounds;
		}

		double FurthestDistance(FDatPlane Plane) const
		{
			return Distance(Plane, {Plane.Normal.X >= 0 ? Max.X : Min.X,
				Plane.Normal.Y >= 0 ? Max.Y : Min.Y, Plane.Normal.Z >= 0 ? Max.Z : Min.Z});
		}
	};

	struct FShadowPartBounds
	{
		FDatFrame Frame{};
		FShadowBounds Local{};
	};

	static bool ShadowBoxOverlapsCell(const FDatBspNode* Root, const FShadowBounds& Bounds)
	{
		for (const FDatBspNode* Node = Root; Node; Node = Node->Positive.get())
		{
			if (Bounds.FurthestDistance(Node->SplittingPlane) < 0)
			{
				return false;
			}
		}
		return Root != nullptr;
	}

	bool FSphereTransitionWorld::HasCell(uint32_t Id) const
	{
		const uint32_t Number = Id & 0xFFFF;
		return Number > 0 && (Number < 0x100 ?
			Number <= 64 && LandBlocks.count(Id >> 16) != 0 : InteriorCells.count(Id) != 0);
	}

	std::vector<uint32_t> FSphereTransitionWorld::FindObjectCells(uint32_t HomeCell,
		const std::vector<FDatSphere>& BlockSpheres, const std::vector<FTransitionCollisionPart>& Parts) const
	{
		std::vector<uint32_t> Cells;
		const auto HasCandidate = [&Cells](uint32_t Id)
		{
			return std::find(Cells.begin(), Cells.end(), Id) != Cells.end();
		};
		const auto AddCandidate = [&](uint32_t Id)
		{
			if (HasCell(Id) && !HasCandidate(Id))
			{
				Cells.push_back(Id);
			}
		};
		AddCandidate(HomeCell);
		for (const FDatSphere& Sphere : BlockSpheres)
		{
			for (uint32_t Id : FindSphereCells(HomeCell, Sphere))
			{
				AddCandidate(Id);
			}
		}
		std::vector<FShadowPartBounds> Bounds;
		for (const FTransitionCollisionPart& Part : Parts)
		{
			const auto Model = GfxObjects.find(Part.GfxObjId);
			if (Model != GfxObjects.end() && !Model->second.Vertices.empty())
			{
				FShadowPartBounds& Box = Bounds.emplace_back();
				Box.Frame = Part.Position;
				// The retail membership query uses the GfxObj box in the rigid part frame.
				for (const auto& Vertex : Model->second.Vertices)
				{
					Box.Local.Include(Vertex.second);
				}
			}
		}
		if (Bounds.empty())
		{
			return Cells;
		}

		bool bAddedOutdoor = false;
		const auto AddOutdoor = [&]()
		{
			if (bAddedOutdoor)
			{
				return;
			}
			bAddedOutdoor = true;
			FShadowBounds BlockBounds;
			BlockBounds.Include(Bounds.front().Frame.Origin);
			for (const FShadowPartBounds& Part : Bounds)
			{
				const FShadowBounds Box = Part.Local.Transformed(Part.Frame, ObjectFrame::Identity);
				BlockBounds.Include(Box.Min);
				BlockBounds.Include(Box.Max);
			}
			const auto GridIndex = [](float Local, uint32_t Block)
			{
				return static_cast<int>(std::clamp(std::floor(static_cast<double>(Local) / 24.0) + 8 * Block,
					-1.0, 2040.0));
			};
			const uint32_t BlockX = HomeCell >> 24;
			const uint32_t BlockY = (HomeCell >> 16) & 0xFF;
			const int MaxX = std::min(2039, GridIndex(BlockBounds.Max.X, BlockX));
			const int MaxY = std::min(2039, GridIndex(BlockBounds.Max.Y, BlockY));
			for (int X = std::max(0, GridIndex(BlockBounds.Min.X, BlockX)); X <= MaxX; ++X)
			{
				for (int Y = std::max(0, GridIndex(BlockBounds.Min.Y, BlockY)); Y <= MaxY; ++Y)
				{
					const uint32_t Id = (static_cast<uint32_t>(X / 8) << 24) |
						(static_cast<uint32_t>(Y / 8) << 16) | (1 + (X % 8) * 8 + Y % 8);
					AddCandidate(Id);
				}
			}
		};
		const auto BoxTouchesCell = [&](const FShadowPartBounds& Part, uint32_t Id)
		{
			const auto Cell = InteriorCells.find(Id);
			if (Cell == InteriorCells.end())
			{
				return false;
			}
			const FDatCellStruct* Shape = FindShape(Cell->second);
			if (!Shape)
			{
				return false;
			}
			FDatFrame Destination = Cell->second.Position;
			Destination.Origin = ObjectFrame::GetOffset({HomeCell, {}}, {Id, Destination.Origin});
			return ShadowBoxOverlapsCell(Shape->CellBsp.get(), Part.Local.Transformed(Part.Frame, Destination));
		};
		if ((HomeCell & 0xFFFF) < 0x100)
		{
			AddOutdoor();
		}
		for (size_t Index = 0; Index < Cells.size(); ++Index)
		{
			const uint32_t Id = Cells[Index];
			if ((Id & 0xFFFF) < 0x100)
			{
				const auto [First, End] = BuildingEntrances.equal_range(Id);
				for (auto Entrance = First; Entrance != End; ++Entrance)
				{
					if (!HasCandidate(Entrance->second) && std::any_of(Bounds.begin(), Bounds.end(),
						[&](const FShadowPartBounds& Part) { return BoxTouchesCell(Part, Entrance->second); }))
					{
						AddCandidate(Entrance->second);
					}
				}
				continue;
			}
			const FDatEnvCell& Cell = InteriorCells.at(Id);
			const FDatCellStruct* Shape = FindShape(Cell);
			if (!Shape)
			{
				continue;
			}
			FDatFrame Destination = Cell.Position;
			Destination.Origin = ObjectFrame::GetOffset({HomeCell, {}}, {Id, Destination.Origin});
			for (const FDatCellPortal& Portal : Cell.Portals)
			{
				const bool bOutdoor = (Portal.Flags & 4) != 0;
				const uint32_t OtherId = (Id & 0xFFFF0000) | Portal.OtherCellId;
				const auto Polygon = Shape->Polygons.find(Portal.PolygonId);
				if ((bOutdoor ? bAddedOutdoor : HasCandidate(OtherId)) || Polygon == Shape->Polygons.end())
				{
					continue;
				}
				const FPolygon Face = ReadPolygon(Shape->Vertices, Polygon->second);
				if (Face.Vertices.size() < 3)
				{
					continue;
				}
				FDatPlane BeyondPortal = Face.Plane;
				if ((Portal.Flags & 2) == 0)
				{
					BeyondPortal = {Scale(BeyondPortal.Normal, -1), -BeyondPortal.Distance};
				}
				for (const FShadowPartBounds& Part : Bounds)
				{
					if (Part.Local.Transformed(Part.Frame, Destination).FurthestDistance(BeyondPortal) >= 0 &&
						(bOutdoor || BoxTouchesCell(Part, OtherId)))
					{
						if (bOutdoor)
						{
							AddOutdoor();
						}
						else
						{
							AddCandidate(OtherId);
						}
						break;
					}
				}
			}
		}
		return Cells;
	}
}
