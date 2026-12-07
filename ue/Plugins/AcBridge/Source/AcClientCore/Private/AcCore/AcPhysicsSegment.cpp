#include "AcCore/AcSphereTransition.h"

#include "AcObjectFrame.h"
#include "AcTransitionGeometry.h"
#include <algorithm>
#include <cmath>

namespace AcCore
{
	namespace
	{
		struct FSegmentRay
		{
			FDatVector Origin{};
			FDatVector Direction{};
			double First = 0;
			double Last = 1;
		};

		struct FLocalSegmentHit
		{
			double Fraction = 1;
			FDatVector Normal{};
		};
	}

	using TransitionGeometry::Add;
	using TransitionGeometry::Cross;
	using TransitionGeometry::Distance;
	using TransitionGeometry::Dot;
	using TransitionGeometry::FCellTransform;
	using TransitionGeometry::FPhysicsBsp;
	using TransitionGeometry::FPolygon;
	using TransitionGeometry::NormalizeCollisionNormal;
	using TransitionGeometry::ReadPolygon;
	using TransitionGeometry::Scale;
	using TransitionGeometry::Subtract;

	static bool IsFiniteSegmentPoint(FDatVector Value)
	{
		return std::isfinite(Value.X) && std::isfinite(Value.Y) && std::isfinite(Value.Z);
	}

	static std::optional<FLocalSegmentHit> TracePlanePolygon(const FSegmentRay& Ray, const FDatPlane& Plane,
		const FDatVector* Vertices, size_t Count)
	{
		const double Heading = Dot(Plane.Normal, Ray.Direction);
		if (Count < 3 || std::abs(Heading) < TransitionGeometry::Epsilon)
		{
			return {};
		}
		const double Fraction = -Distance(Plane, Ray.Origin) / Heading;
		if (!(Fraction >= Ray.First && Fraction <= Ray.Last))
		{
			return {};
		}
		const FDatVector Point = Add(Ray.Origin, Scale(Ray.Direction, Fraction));
		FDatVector Previous = Vertices[Count - 1];
		for (size_t Index = 0; Index < Count; ++Index)
		{
			const FDatVector Vertex = Vertices[Index];
			if (Dot(Cross(Subtract(Vertex, Previous), Subtract(Point, Previous)), Plane.Normal) <
				-TransitionGeometry::Epsilon)
			{
				return {};
			}
			Previous = Vertex;
		}
		return FLocalSegmentHit{Fraction, Heading > 0 ? Scale(Plane.Normal, -1) : Plane.Normal};
	}

	static void TracePhysicsBsp(const FDatBspNode* Node, const FPhysicsBsp& Shape, FSegmentRay Ray,
		std::optional<FLocalSegmentHit>& OutHit)
	{
		if (!Node)
		{
			return;
		}
		if (OutHit)
		{
			Ray.Last = std::min(Ray.Last, OutHit->Fraction);
		}
		for (uint16_t Id : Node->PolygonIds)
		{
			const auto Record = Shape.Polygons.find(Id);
			if (Record == Shape.Polygons.end())
			{
				continue;
			}
			const FPolygon Polygon = ReadPolygon(Shape.Vertices, Record->second);
			if (const std::optional<FLocalSegmentHit> Hit = TracePlanePolygon(
				Ray, Polygon.Plane, Polygon.Vertices.data(), Polygon.Vertices.size()))
			{
				OutHit = Hit;
				Ray.Last = Hit->Fraction;
			}
		}
		const double Initial = Distance(Node->SplittingPlane, Ray.Origin);
		const double Change = Dot(Node->SplittingPlane.Normal, Ray.Direction);
		const double First = Initial + Change * Ray.First;
		const double Last = Initial + Change * Ray.Last;
		if (std::max(First, Last) >= -TransitionGeometry::Epsilon)
		{
			TracePhysicsBsp(Node->Positive.get(), Shape, Ray, OutHit);
		}
		if (std::min(First, Last) <= TransitionGeometry::Epsilon)
		{
			TracePhysicsBsp(Node->Negative.get(), Shape, Ray, OutHit);
		}
	}

	static std::optional<FLocalSegmentHit> TracePlacedBsp(const FSegmentRay& Ray, uint32_t BasisCell,
		const FPhysicsBsp& Shape, const FDatFrame& Frame, uint32_t FrameCell, float ScaleFactor)
	{
		const FCellTransform Transform(Frame);
		const FDatVector FrameOrigin = ObjectFrame::GetOffset({FrameCell, {}}, {BasisCell, Ray.Origin});
		const FSegmentRay Local{Scale(Transform.ToLocalPoint(FrameOrigin), 1.0 / ScaleFactor),
			Scale(Transform.ToLocalVector(Ray.Direction), 1.0 / ScaleFactor), Ray.First, Ray.Last};
		std::optional<FLocalSegmentHit> Hit;
		TracePhysicsBsp(&Shape.Root, Shape, Local, Hit);
		if (Hit)
		{
			Hit->Normal = Transform.ToBlockVector(Hit->Normal);
		}
		return Hit;
	}

	// The parameter interval for the inside of |Offset + t * Direction| <= Radius.
	static bool ClipSphereInterval(FDatVector Offset, FDatVector Direction, double Radius,
		double& OutFirst, double& OutLast)
	{
		const double Constant = Dot(Offset, Offset) - Radius * Radius;
		const double Quadratic = Dot(Direction, Direction);
		if (!(Quadratic > 0))
		{
			return Constant <= 0;
		}
		const double Linear = Dot(Offset, Direction);
		const double Discriminant = Linear * Linear - Quadratic * Constant;
		if (!(Discriminant >= 0))
		{
			return false;
		}
		const double Root = std::sqrt(Discriminant);
		OutFirst = std::max(OutFirst, (-Linear - Root) / Quadratic);
		OutLast = std::min(OutLast, (-Linear + Root) / Quadratic);
		return OutFirst <= OutLast;
	}

	static std::optional<FLocalSegmentHit> TracePrimitive(const FSegmentRay& Ray, FDatVector Center,
		double Radius, std::optional<double> Height)
	{
		const FDatVector Offset = Subtract(Ray.Origin, Center);
		FDatVector RadialOffset = Offset;
		FDatVector RadialDirection = Ray.Direction;
		if (Height)
		{
			RadialOffset.Z = 0;
			RadialDirection.Z = 0;
		}
		double First = Ray.First;
		double Last = Ray.Last;
		if (!(Radius > 0) || !ClipSphereInterval(RadialOffset, RadialDirection, Radius, First, Last))
		{
			return {};
		}
		FDatVector CapNormal{};
		if (Height)
		{
			if (Ray.Direction.Z == 0)
			{
				if (Offset.Z < 0 || Offset.Z > *Height)
				{
					return {};
				}
			}
			else
			{
				const double Bottom = -Offset.Z / Ray.Direction.Z;
				const double Top = (*Height - Offset.Z) / Ray.Direction.Z;
				const double Cap = std::min(Bottom, Top);
				if (Cap > First)
				{
					First = Cap;
					CapNormal.Z = Ray.Direction.Z > 0 ? -1.0f : 1.0f;
				}
				Last = std::min(Last, std::max(Bottom, Top));
			}
		}
		if (First > Last)
		{
			return {};
		}
		const FDatVector Normal = CapNormal.Z ? CapNormal :
			NormalizeCollisionNormal(Add(RadialOffset, Scale(RadialDirection, First))).value_or(FDatVector{});
		return FLocalSegmentHit{First, Normal};
	}

	FPhysicsSegmentResult FSphereTransitionWorld::TracePhysicsCell(uint32_t CellId, const FPhysicsSegment& Segment,
		const std::function<bool(const FTransitionCollisionObject&)>& IncludeObject) const
	{
		if (!Segment.Start.CellId || !HasCell(CellId) || !IsFiniteSegmentPoint(Segment.Start.Origin) ||
			!IsFiniteSegmentPoint(Segment.EndInStartingBlock) ||
			!(Segment.FirstFraction >= 0 && Segment.FirstFraction <= Segment.LastFraction && Segment.LastFraction <= 1))
		{
			return {};
		}
		FSegmentRay Ray{ObjectFrame::GetOffset({CellId, {}}, Segment.Start),
			Subtract(Segment.EndInStartingBlock, Segment.Start.Origin), Segment.FirstFraction, Segment.LastFraction};
		FPhysicsSegmentResult Result{EPhysicsSegmentState::Clear, Segment.LastFraction, {}, CellId};
		const auto KeepHit = [&](const std::optional<FLocalSegmentHit>& Hit, EPhysicsHitSource Source,
			uint32_t ObjectId = 0, uint32_t ModelId = 0, size_t PlacementIndex = 0)
		{
			if (Hit && (Result.State != EPhysicsSegmentState::Hit || Hit->Fraction < Result.Fraction))
			{
				Result = {EPhysicsSegmentState::Hit, Hit->Fraction, Hit->Normal, CellId, Source,
					ObjectId, ModelId, PlacementIndex};
				Ray.Last = Hit->Fraction;
			}
		};
		const auto TracePart = [&](const FTransitionCollisionPart& Part, EPhysicsHitSource Source,
			uint32_t ObjectId, size_t Index)
		{
			const auto Model = GfxObjects.find(Part.GfxObjId);
			if (Model == GfxObjects.end() || !(Part.Scale > 0) || !std::isfinite(Part.Scale))
			{
				return false;
			}
			const FDatGfxObj& Shape = Model->second;
			if (Shape.PhysicsBsp)
			{
				KeepHit(TracePlacedBsp(Ray, CellId, {*Shape.PhysicsBsp, Shape.Vertices, Shape.PhysicsPolygons},
					Part.Position, Part.CellId, Part.Scale), Source, ObjectId, Part.GfxObjId, Index);
			}
			return true;
		};
		if ((CellId & 0xffffu) < 0x100u)
		{
			const std::optional<TransitionGeometry::FTerrainTriangles> Terrain =
				TransitionGeometry::ReadOutdoorTerrainTriangles(LandBlocks.at(CellId >> 16), HeightTable, CellId);
			if (!Terrain)
			{
				return {};
			}
			for (const std::array<FDatVector, 3>& Triangle : *Terrain)
			{
				KeepHit(TracePlanePolygon(Ray, TransitionGeometry::PolygonPlane(Triangle.data(), Triangle.size()),
					Triangle.data(), Triangle.size()), EPhysicsHitSource::Terrain);
			}
			if (const auto Building = BuildingCollision.find(CellId); Building != BuildingCollision.end() &&
				!TracePart(Building->second, EPhysicsHitSource::Building, 0, 0))
			{
				return {};
			}
		}
		else
		{
			const FDatEnvCell& Cell = InteriorCells.at(CellId);
			const FDatCellStruct* Shape = FindShape(Cell);
			if (!Shape)
			{
				return {};
			}
			if (Shape->PhysicsBsp)
			{
				KeepHit(TracePlacedBsp(Ray, CellId, {*Shape->PhysicsBsp, Shape->Vertices, Shape->PhysicsPolygons},
					Cell.Position, CellId, 1), EPhysicsHitSource::Room, 0, Cell.EnvironmentId);
			}
		}
		const auto PlacementList = CollisionObjects.find(CellId);
		if (PlacementList == CollisionObjects.end())
		{
			return Result;
		}
		for (size_t Index = 0; Index < PlacementList->second.size(); ++Index)
		{
			const FTransitionCollisionObject& Object = PlacementList->second[Index];
			if ((IncludeObject && !IncludeObject(Object)) || !(Object.Scale > 0) || !std::isfinite(Object.Scale))
			{
				continue;
			}
			const EPhysicsHitSource Source = Object.bStatic ? EPhysicsHitSource::StaticPlacement :
				EPhysicsHitSource::DynamicObject;
			if (!Object.Parts.empty())
			{
				for (const FTransitionCollisionPart& Part : Object.Parts)
				{
					if (!TracePart(Part, Source, Object.ObjectId, Index))
					{
						return {};
					}
				}
				continue;
			}
			const FCellTransform Transform(Object.Position);
			const FDatVector Origin = ObjectFrame::GetOffset({Object.CellId, {}}, {CellId, Ray.Origin});
			const double InverseScale = 1.0 / Object.Scale;
			const FSegmentRay Local{Scale(Transform.ToLocalPoint(Origin), InverseScale),
				Scale(Transform.ToLocalVector(Ray.Direction), InverseScale), Ray.First, Ray.Last};
			const auto KeepPrimitive = [&](std::optional<FLocalSegmentHit> Hit)
			{
				if (Hit)
				{
					Hit->Normal = Transform.ToBlockVector(Hit->Normal);
					KeepHit(Hit, Source, Object.ObjectId, 0, Index);
				}
			};
			for (const FDatCylinder& Shape : Object.Cylinders)
			{
				KeepPrimitive(TracePrimitive(Local, Shape.LowPoint, Shape.Radius, Shape.Height));
			}
			if (Object.Cylinders.empty())
			{
				for (const FDatSphere& Shape : Object.Spheres)
				{
					KeepPrimitive(TracePrimitive(Local, Shape.Center, Shape.Radius, {}));
				}
			}
		}
		return Result;
	}
}
