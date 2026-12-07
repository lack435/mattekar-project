#pragma once

#include "AcCore/AcPhysicsDat.h"

namespace AcCore::TransitionGeometry
{
	inline constexpr float Epsilon = 0.0002f;

	FDatVector Add(FDatVector Left, FDatVector Right);
	FDatVector Subtract(FDatVector Left, FDatVector Right);
	FDatVector Scale(FDatVector Vector, double Scalar);
	double Dot(FDatVector Left, FDatVector Right);
	FDatVector Cross(FDatVector Left, FDatVector Right);
	double Distance(const FDatPlane& Plane, FDatVector Point);
	FDatPlane PolygonPlane(const FDatVector* Vertices, size_t Count);
	bool ContainsTriangle(const std::array<FDatVector, 3>& Vertices, FDatVector Point);
	using FTerrainTriangles = std::array<std::array<FDatVector, 3>, 2>;
	std::optional<FTerrainTriangles> ReadOutdoorTerrainTriangles(const FDatLandBlock& Block,
		const std::array<float, 256>& Heights, uint32_t CellId);
	std::optional<FDatPlane> OutdoorTerrainPlane(const FDatLandBlock& Block, const std::array<float, 256>& Heights,
		uint32_t CellId, FDatVector Point);
	struct FTerrainWater
	{
		float Depth = 0;
		bool bWet = false;
		bool bWholeBlockWet = false;
	};
	FTerrainWater TerrainWater(const FDatLandBlock& Block, uint32_t CellId, FDatVector Center);
	std::optional<FDatVector> NormalizeCollisionNormal(FDatVector Normal);
	bool CanPlayersOverlap(uint32_t MovingFlags, uint32_t TargetFlags);

	struct FPrimitiveObstacle
	{
		FDatVector Center{};
		float Radius = 0;
		std::optional<float> CylinderHeight;

		bool Overlaps(FDatVector Relative, float CombinedRadius, float MovingRadius) const;
	};

	struct FCellTransform
	{
		explicit FCellTransform(const FDatFrame& Frame);
		FDatVector ToLocalPoint(FDatVector Point) const;
		FDatVector ToLocalVector(FDatVector Vector) const;
		FDatVector ToBlockVector(FDatVector Vector) const;
		FDatPlane ToBlockPlane(const FDatPlane& Plane) const;
		bool OverlapsPortalPlane(const FDatPlane& Plane, FDatSphere Sphere) const;

	private:
		FDatVector Origin{};
		std::array<FDatVector, 3> Axes{};
	};

	struct FPolygon
	{
		std::vector<FDatVector> Vertices;
		FDatPlane Plane{};
	};

	struct FPhysicsBsp
	{
		const FDatBspNode& Root;
		const std::map<uint16_t, FDatVector>& Vertices;
		const std::map<uint16_t, FDatPolygon>& Polygons;
	};

	FPolygon ReadPolygon(const std::map<uint16_t, FDatVector>& Vertices, const FDatPolygon& Polygon);
	bool ContainsPoint(const FDatBspNode* Root, FDatVector Point);
	bool OverlapsCell(const FDatBspNode* Root, const FDatSphere& Sphere);
	bool SpheresOverlap(const FDatSphere& First, const FDatSphere& Second);
	struct FSpherePolygonHit
	{
		std::optional<FDatPlane> Plane;
		bool bForward = false;
	};

	FSpherePolygonHit FindCollision(const FPhysicsBsp& Shape, const FDatSphere& Sphere, FDatVector Displacement);
	std::optional<FDatVector> ClipViewerSphere(const FPhysicsBsp& Shape, const FDatSphere& Sphere,
		FDatVector Start, FDatPlane Plane);
	bool IntersectsSolid(const FPhysicsBsp& Shape, const FDatSphere& Sphere, bool bCheckSolid);
	bool TryClearPlacement(const FPhysicsBsp& Shape, FDatSphere Primary, std::optional<FDatSphere> Secondary,
		bool bCheckSolid, FDatVector& OutAdjustment);
	bool OverlapsWalkablePolygon(const FPolygon& Polygon, FDatSphere Sphere, FDatVector Up);
	bool IsBspWalkable(const FPhysicsBsp& Shape, const FDatSphere& Sphere, FDatVector Up, float MinimumSlope);
	std::optional<FDatVector> FindCrossedEdge(const FPolygon& Polygon, FDatVector Center, FDatVector Up);
	std::optional<FPolygon> FindWalkable(const FPhysicsBsp& Shape, FDatSphere& Sphere,
		FDatVector Displacement, FDatVector Up, float MinimumSlope, float& InOutFraction);
}
