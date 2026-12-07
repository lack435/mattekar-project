#include "AcCore/AcDatPartPicking.h"

#include "AcTransitionGeometry.h"
#include <cmath>

namespace AcCore
{
	using TransitionGeometry::Add;
	using TransitionGeometry::Cross;
	using TransitionGeometry::Distance;
	using TransitionGeometry::Dot;
	using TransitionGeometry::Epsilon;
	using TransitionGeometry::FPolygon;
	using TransitionGeometry::ReadPolygon;
	using TransitionGeometry::Scale;
	using TransitionGeometry::Subtract;

	static std::optional<double> DrawingSphereDistance(const FDatSphere& Sphere, FDatVector Origin,
		FDatVector Direction)
	{
		const FDatVector Relative = Subtract(Origin, Sphere.Center);
		const double Outside = Dot(Relative, Relative) - static_cast<double>(Sphere.Radius) * Sphere.Radius;
		const double DirectionLengthSquared = Dot(Direction, Direction);
		if (!(Outside > 0) || !(DirectionLengthSquared >= Epsilon))
		{
			return std::nullopt;
		}
		const double Projection = -Dot(Relative, Direction);
		const double Discriminant = Projection * Projection - Outside * DirectionLengthSquared;
		if (!(Discriminant >= 0))
		{
			return std::nullopt;
		}
		const double Root = std::sqrt(Discriminant);
		const double Bound = Projection > Root ? Projection - Root : Projection + Root;
		return Bound / DirectionLengthSquared;
	}

	static std::optional<double> DrawingPolygonDistance(const FDatGfxObjDrawing& Drawing,
		const FDatPolygon& Record, FDatVector Origin, FDatVector Direction)
	{
		const FPolygon Polygon = ReadPolygon(Drawing.Vertices, Record);
		const double DirectionDot = Dot(Direction, Polygon.Plane.Normal);
		if (!(std::abs(DirectionDot) >= Epsilon) || (Record.Sides == 0 && DirectionDot > 0))
		{
			return std::nullopt;
		}
		const double Time = -Distance(Polygon.Plane, Origin) / DirectionDot;
		if (!(Time >= 0))
		{
			return std::nullopt;
		}
		const FDatVector Point = Add(Origin, Scale(Direction, Time));
		FDatVector Previous = Polygon.Vertices.back();
		for (const FDatVector Vertex : Polygon.Vertices)
		{
			if (Dot(Cross(Subtract(Vertex, Previous), Subtract(Point, Previous)), Polygon.Plane.Normal) < 0)
			{
				return std::nullopt;
			}
			Previous = Vertex;
		}
		return Time;
	}

	void FDatPartPicker::ConsiderPart(uint32_t ObjectId, uint32_t PartIndex, const FDatGfxObjDrawing& Drawing,
		FDatVector RayOrigin, FDatVector RayDirection)
	{
		if (!ObjectId || !Drawing.DrawingSphere)
		{
			return;
		}
		const std::optional<double> SphereDistance = DrawingSphereDistance(*Drawing.DrawingSphere, RayOrigin,
			RayDirection);
		if (!SphereDistance || (ExactPick && *SphereDistance > ExactPick->Distance))
		{
			return;
		}
		if (!SpherePick || *SphereDistance < SpherePick->Distance)
		{
			SpherePick = FDatPartPick{ObjectId, PartIndex, *SphereDistance};
		}
		for (const uint16_t PolygonId : Drawing.PolygonOrder)
		{
			const auto Entry = Drawing.Polygons.find(PolygonId);
			if (Entry == Drawing.Polygons.end())
			{
				continue;
			}
			if (const std::optional<double> PolygonDistance = DrawingPolygonDistance(Drawing, Entry->second,
				RayOrigin, RayDirection))
			{
				if (!ExactPick || *PolygonDistance < ExactPick->Distance)
				{
					ExactPick = FDatPartPick{ObjectId, PartIndex, *PolygonDistance};
				}
				return;
			}
		}
	}

	std::optional<FDatPartPick> FDatPartPicker::GetHit() const
	{
		return ExactPick ? ExactPick : SpherePick;
	}
}
