#include "AcTransitionGeometry.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace AcCore::TransitionGeometry
{
	std::optional<FTerrainTriangles> ReadOutdoorTerrainTriangles(const FDatLandBlock& Block,
		const std::array<float, 256>& Heights, uint32_t CellId)
	{
		const uint32_t Number = (CellId & 0xFFFF) - 1;
		if (Number >= 64)
		{
			return std::nullopt;
		}
		const uint32_t CellX = Number / 8;
		const uint32_t CellY = Number % 8;
		const auto Vertex = [&](uint32_t GridX, uint32_t GridY) -> FDatVector
		{
			return {static_cast<float>(GridX) * 24.0f, static_cast<float>(GridY) * 24.0f,
				Heights[Block.Heights[9 * GridX + GridY]]};
		};
		const FDatVector Southwest = Vertex(CellX, CellY);
		const FDatVector Southeast = Vertex(CellX + 1, CellY);
		const FDatVector Northeast = Vertex(CellX + 1, CellY + 1);
		const FDatVector Northwest = Vertex(CellX, CellY + 1);
		const uint32_t GlobalX = (CellId >> 24) * 8 + CellX;
		const uint32_t GlobalY = ((CellId >> 16) & 0xFF) * 8 + CellY;
		const uint32_t Hash = (GlobalX * 0x0CCAC033u + 0x6C1AC587u) * GlobalY -
			GlobalX * 0x421BE3BDu - 0x519B8F25u;
		const bool bSouthwestToNortheast = (Hash >> 31) != 0;
		const std::array<FDatVector, 3> First{Southwest, Southeast, bSouthwestToNortheast ? Northeast : Northwest};
		const std::array<FDatVector, 3> Second = bSouthwestToNortheast ?
			std::array<FDatVector, 3>{Southwest, Northeast, Northwest} :
			std::array<FDatVector, 3>{Northeast, Northwest, Southeast};
		return FTerrainTriangles{First, Second};
	}

	std::optional<FDatPlane> OutdoorTerrainPlane(const FDatLandBlock& Block, const std::array<float, 256>& Heights,
		uint32_t CellId, FDatVector Point)
	{
		if (const std::optional<FTerrainTriangles> Triangles = ReadOutdoorTerrainTriangles(Block, Heights, CellId))
		{
			for (const std::array<FDatVector, 3>& Triangle : *Triangles)
			{
				if (ContainsTriangle(Triangle, Point))
				{
					return PolygonPlane(Triangle.data(), Triangle.size());
				}
			}
		}
		return std::nullopt;
	}

	static bool IsWaterTerrain(uint16_t TerrainWord)
	{
		const uint16_t Type = (TerrainWord >> 2) & 31;
		return Type >= 16 && Type <= 20;
	}

	FTerrainWater TerrainWater(const FDatLandBlock& Block, uint32_t CellId, FDatVector Center)
	{
		constexpr float CellWidth = 24;
		const uint32_t CellIndex = (CellId & 0xFFFF) - 1;
		const uint32_t X = CellIndex / 8;
		const uint32_t Y = CellIndex % 8;
		const uint32_t Corner = 9 * X + Y;
		const bool bSouthwest = IsWaterTerrain(Block.Terrain[Corner]);
		const bool bNorthwest = IsWaterTerrain(Block.Terrain[Corner + 1]);
		const bool bSoutheast = IsWaterTerrain(Block.Terrain[Corner + 9]);
		const bool bNortheast = IsWaterTerrain(Block.Terrain[Corner + 10]);
		if (!(bSouthwest || bNorthwest || bSoutheast || bNortheast))
		{
			return {};
		}
		if (bSouthwest && bNorthwest && bSoutheast && bNortheast)
		{
			return {0.9f, true, std::all_of(Block.Terrain.begin(), Block.Terrain.end(), IsWaterTerrain)};
		}
		const bool bEast = Center.X > (static_cast<float>(X) + 0.5f) * CellWidth;
		const bool bNorth = Center.Y > (static_cast<float>(Y) + 0.5f) * CellWidth;
		const uint32_t Quadrant = Corner + (bEast ? 9u : 0u) + (bNorth ? 1u : 0u);
		return {IsWaterTerrain(Block.Terrain[Quadrant]) ? 0.45f : 0.1f, true, false};
	}

	bool CanPlayersOverlap(uint32_t MovingFlags, uint32_t TargetFlags)
	{
		constexpr uint32_t Player = 0x8;
		constexpr uint32_t PlayerKiller = 0x20;
		constexpr uint32_t PlayerKillerLite = 0x02000000;
		constexpr uint32_t Impenetrable = 0x00200000;
		return (MovingFlags & TargetFlags & Player) &&
			!((MovingFlags | TargetFlags) & Impenetrable) &&
			!(MovingFlags & TargetFlags & (PlayerKiller | PlayerKillerLite));
	}

	bool FPrimitiveObstacle::Overlaps(FDatVector Relative, float CombinedRadius, float MovingRadius) const
	{
		const double CombinedSquared = static_cast<double>(CombinedRadius) * CombinedRadius;
		if (!CylinderHeight)
		{
			return Dot(Relative, Relative) <= CombinedSquared;
		}
		const double HalfHeight = *CylinderHeight * 0.5;
		return static_cast<double>(Relative.X) * Relative.X + static_cast<double>(Relative.Y) * Relative.Y <=
			CombinedSquared && std::abs(Relative.Z - HalfHeight) <= HalfHeight + MovingRadius - Epsilon;
	}

	bool ContainsTriangle(const std::array<FDatVector, 3>& Vertices, FDatVector Point)
	{
		FDatVector Previous = Vertices.back();
		for (const FDatVector Vertex : Vertices)
		{
			const double X = static_cast<double>(Point.X) - Previous.X;
			const double Y = static_cast<double>(Point.Y) - Previous.Y;
			if ((static_cast<double>(Vertex.X) - Previous.X) * Y < (static_cast<double>(Vertex.Y) - Previous.Y) * X)
			{
				return false;
			}
			Previous = Vertex;
		}
		return true;
	}

	std::optional<FDatVector> NormalizeCollisionNormal(FDatVector Normal)
	{
		const double Length = std::sqrt(static_cast<double>(Normal.X) * Normal.X +
			static_cast<double>(Normal.Y) * Normal.Y + static_cast<double>(Normal.Z) * Normal.Z);
		if (!(Length >= Epsilon))
		{
			return std::nullopt;
		}
		return Scale(Normal, 1 / Length);
	}

	FDatVector Add(FDatVector Left, FDatVector Right)
	{
		return {Left.X + Right.X, Left.Y + Right.Y, Left.Z + Right.Z};
	}

	FDatVector Subtract(FDatVector Left, FDatVector Right)
	{
		return {Left.X - Right.X, Left.Y - Right.Y, Left.Z - Right.Z};
	}

	FDatVector Scale(FDatVector Vector, double Scalar)
	{
		return {static_cast<float>(Vector.X * Scalar), static_cast<float>(Vector.Y * Scalar),
			static_cast<float>(Vector.Z * Scalar)};
	}

	double Dot(FDatVector Left, FDatVector Right)
	{
		return (static_cast<double>(Left.Z) * Right.Z + static_cast<double>(Left.Y) * Right.Y) +
			static_cast<double>(Left.X) * Right.X;
	}

	FDatVector Cross(FDatVector Left, FDatVector Right)
	{
		return {
			static_cast<float>(static_cast<double>(Left.Y) * Right.Z - static_cast<double>(Left.Z) * Right.Y),
			static_cast<float>(static_cast<double>(Left.Z) * Right.X - static_cast<double>(Left.X) * Right.Z),
			static_cast<float>(static_cast<double>(Left.X) * Right.Y - static_cast<double>(Left.Y) * Right.X)};
	}

	double Distance(const FDatPlane& Plane, FDatVector Point)
	{
		return Dot(Plane.Normal, Point) + Plane.Distance;
	}

	FDatPlane PolygonPlane(const FDatVector* Vertices, size_t Count)
	{
		double SumX = 0;
		double SumY = 0;
		float SumZ = 0;
		for (size_t Index = 2; Index < Count; ++Index)
		{
			const FDatVector Previous = Vertices[Index - 1];
			const FDatVector Next = Vertices[Index];
			const double PreviousX = Previous.X - Vertices[0].X;
			const double PreviousY = Previous.Y - Vertices[0].Y;
			const double PreviousZ = static_cast<double>(Previous.Z) - Vertices[0].Z;
			const double NextX = static_cast<double>(Next.X) - Vertices[0].X;
			const double NextY = static_cast<double>(Next.Y) - Vertices[0].Y;
			const double NextZ = static_cast<double>(Next.Z) - Vertices[0].Z;
			SumX += static_cast<float>(PreviousY * NextZ - PreviousZ * NextY);
			SumY += static_cast<float>(PreviousZ * NextX - PreviousX * NextZ);
			SumZ = static_cast<float>(static_cast<double>(SumZ) + PreviousX * NextY - PreviousY * NextX);
		}
		const double Length = std::sqrt((static_cast<double>(SumZ) * SumZ + SumY * SumY) + SumX * SumX);
		if (!(Length > 0))
		{
			return {};
		}
		const double Inverse = 1 / Length;
		// X uses the reciprocal still in the FP register. Y and Z reload the float store.
		const double StoredInverse = static_cast<float>(Inverse);
		const FDatVector Normal{static_cast<float>(SumX * Inverse), static_cast<float>(SumY * StoredInverse),
			static_cast<float>(SumZ * StoredInverse)};
		double Offset = 0;
		for (size_t Index = 0; Index < Count; ++Index)
		{
			Offset += Dot(Normal, Vertices[Index]);
		}
		return {Normal, static_cast<float>(-Offset / static_cast<double>(Count))};
	}

	FCellTransform::FCellTransform(const FDatFrame& Frame) : Origin(Frame.Origin)
	{
		const double X = Frame.X;
		const double Y = Frame.Y;
		const double Z = Frame.Z;
		const double W = Frame.W;
		Axes = {{
			{static_cast<float>(1 - 2 * (Y * Y + Z * Z)), static_cast<float>(2 * (X * Y + W * Z)),
				static_cast<float>(2 * (X * Z - W * Y))},
			{static_cast<float>(2 * (X * Y - W * Z)), static_cast<float>(1 - 2 * (X * X + Z * Z)),
				static_cast<float>(2 * (Y * Z + W * X))},
			{static_cast<float>(2 * (X * Z + W * Y)), static_cast<float>(2 * (Y * Z - W * X)),
				static_cast<float>(1 - 2 * (X * X + Y * Y))}}};
	}

	FDatVector FCellTransform::ToLocalPoint(FDatVector Point) const
	{
		return ToLocalVector(Subtract(Point, Origin));
	}

	FDatVector FCellTransform::ToLocalVector(FDatVector Vector) const
	{
		return {static_cast<float>(Dot(Axes[0], Vector)), static_cast<float>(Dot(Axes[1], Vector)),
			static_cast<float>(Dot(Axes[2], Vector))};
	}

	FDatVector FCellTransform::ToBlockVector(FDatVector Vector) const
	{
		return {
			static_cast<float>(Dot({Axes[0].X, Axes[1].X, Axes[2].X}, Vector)),
			static_cast<float>(Dot({Axes[0].Y, Axes[1].Y, Axes[2].Y}, Vector)),
			static_cast<float>(Dot({Axes[0].Z, Axes[1].Z, Axes[2].Z}, Vector))};
	}

	FDatPlane FCellTransform::ToBlockPlane(const FDatPlane& Plane) const
	{
		const FDatVector Normal = ToBlockVector(Plane.Normal);
		return {Normal, static_cast<float>(Plane.Distance - Dot(Normal, Origin))};
	}

	bool FCellTransform::OverlapsPortalPlane(const FDatPlane& Plane, FDatSphere Sphere) const
	{
		const double X = static_cast<double>(Sphere.Center.X) - Origin.X;
		const double Y = static_cast<double>(Sphere.Center.Y) - Origin.Y;
		const double Z = static_cast<double>(Sphere.Center.Z) - Origin.Z;
		const float LocalX = static_cast<float>(X * Axes[0].X + Z * Axes[0].Z + Y * Axes[0].Y);
		const float LocalY = static_cast<float>(X * Axes[1].X + Z * Axes[1].Z + Y * Axes[1].Y);
		// Retail keeps local Z in the FP register until after multiplying by the normal.
		const double LocalZ = Z * Axes[2].Z + Y * Axes[2].Y + X * Axes[2].X;
		const double Gap = LocalZ * Plane.Normal.Z + static_cast<double>(LocalY) * Plane.Normal.Y +
			static_cast<double>(LocalX) * Plane.Normal.X + Plane.Distance;
		const float Reach = Sphere.Radius + Epsilon;
		return -Reach < Gap && Gap < Reach;
	}

	FPolygon ReadPolygon(const std::map<uint16_t, FDatVector>& Vertices, const FDatPolygon& Polygon)
	{
		FPolygon Result{};
		Result.Vertices.reserve(Polygon.VertexIds.size());
		for (const int16_t Id : Polygon.VertexIds)
		{
			const auto Vertex = Vertices.find(static_cast<uint16_t>(Id));
			if (Vertex == Vertices.end())
			{
				return {};
			}
			Result.Vertices.push_back(Vertex->second);
		}
		Result.Plane = PolygonPlane(Result.Vertices.data(), Result.Vertices.size());
		return Result;
	}

	bool ContainsPoint(const FDatBspNode* Root, FDatVector Point)
	{
		for (const FDatBspNode* Node = Root; Node; Node = Node->Positive.get())
		{
			if (Distance(Node->SplittingPlane, Point) < -Epsilon)
			{
				return false;
			}
		}
		return true;
	}

	bool OverlapsCell(const FDatBspNode* Root, const FDatSphere& Sphere)
	{
		const double Margin = static_cast<double>(Sphere.Radius) + 0.01f;
		for (const FDatBspNode* Node = Root; Node; Node = Node->Positive.get())
		{
			if (Distance(Node->SplittingPlane, Sphere.Center) <= -Margin)
			{
				return false;
			}
		}
		return true;
	}

	static bool TouchesProjectedPolygon(const FPolygon& Polygon, FDatVector Projected, float DiscSquared)
	{
		bool bInside = true;
		FDatVector Previous = Polygon.Vertices.back();
		for (const FDatVector Vertex : Polygon.Vertices)
		{
			const FDatVector Edge = Subtract(Vertex, Previous);
			const FDatVector Inward = Cross(Polygon.Plane.Normal, Edge);
			if (Dot(Subtract(Projected, Previous), Inward) < 0)
			{
				bInside = false;
				break;
			}
			Previous = Vertex;
		}
		if (bInside)
		{
			return true;
		}

		Previous = Polygon.Vertices.back();
		for (const FDatVector Vertex : Polygon.Vertices)
		{
			const FDatVector Edge = Subtract(Vertex, Previous);
			const FDatVector Inward = Cross(Polygon.Plane.Normal, Edge);
			const FDatVector Offset = Subtract(Projected, Previous);
			const double NormalDistance = Dot(Offset, Inward);
			if (NormalDistance < 0)
			{
				if (Dot(Inward, Inward) * DiscSquared < NormalDistance * NormalDistance)
				{
					return false;
				}
				const double Segment = Dot(Offset, Edge);
				if (Segment >= 0 && Segment <= Dot(Edge, Edge))
				{
					return true;
				}
			}
			if (Dot(Offset, Offset) <= DiscSquared)
			{
				return true;
			}
			Previous = Vertex;
		}
		return false;
	}

	static bool TouchesPolygon(const FPolygon& Polygon, const FDatSphere& Sphere)
	{
		if (Polygon.Vertices.size() < 3)
		{
			return false;
		}
		const double PlaneDistance = Distance(Polygon.Plane, Sphere.Center);
		const double Radius = static_cast<double>(Sphere.Radius) - Epsilon;
		if (std::abs(PlaneDistance) > Radius)
		{
			return false;
		}
		const float DiscSquared = static_cast<float>(Radius * Radius - PlaneDistance * PlaneDistance);
		const FDatVector Projected = Subtract(Sphere.Center, Scale(Polygon.Plane.Normal, PlaneDistance));
		return TouchesProjectedPolygon(Polygon, Projected, DiscSquared);
	}

	bool OverlapsWalkablePolygon(const FPolygon& Polygon, FDatSphere Sphere, FDatVector Up)
	{
		const double Along = Dot(Polygon.Plane.Normal, Up);
		if (Polygon.Vertices.size() < 3 || std::abs(Along) < Epsilon)
		{
			return false;
		}
		const FDatVector Projected = Subtract(Sphere.Center, Scale(Up, Distance(Polygon.Plane, Sphere.Center) / Along));
		return TouchesProjectedPolygon(Polygon, Projected, Sphere.Radius * Sphere.Radius);
	}

	std::optional<FDatVector> FindCrossedEdge(const FPolygon& Polygon, FDatVector Center, FDatVector Up)
	{
		const double Along = Dot(Polygon.Plane.Normal, Up);
		if (Polygon.Vertices.size() < 3 || std::abs(Along) < Epsilon)
		{
			return std::nullopt;
		}
		const FDatVector Projected = Subtract(Center, Scale(Up, Distance(Polygon.Plane, Center) / Along));
		FDatVector Previous = Polygon.Vertices.back();
		for (const FDatVector Vertex : Polygon.Vertices)
		{
			const FDatVector Inward = Cross(Polygon.Plane.Normal, Subtract(Vertex, Previous));
			if (Dot(Subtract(Projected, Previous), Inward) < 0)
			{
				return Scale(Inward, 1 / std::sqrt(Dot(Inward, Inward)));
			}
			Previous = Vertex;
		}
		return std::nullopt;
	}

	bool SpheresOverlap(const FDatSphere& First, const FDatSphere& Second)
	{
		const double X = static_cast<double>(First.Center.X) - Second.Center.X;
		const double Y = static_cast<double>(First.Center.Y) - Second.Center.Y;
		const double Z = static_cast<double>(First.Center.Z) - Second.Center.Z;
		const double Radius = static_cast<double>(First.Radius) + Second.Radius;
		return (X * X + Z * Z) + Y * Y - Radius * Radius < Epsilon;
	}

	template <typename TestType>
	static bool VisitPhysics(const FDatBspNode* Node, const FPhysicsBsp& Shape, const FDatSphere& Sphere,
		bool bCheckSolid, const TestType& Test)
	{
		if (!Node)
		{
			return false;
		}
		if (Node->Tag == 0x4C454146)
		{
			if (Node->PolygonIds.empty())
			{
				return false;
			}
			if (bCheckSolid && Node->bSolid)
			{
				return true;
			}
			if (Node->Sphere && !SpheresOverlap(*Node->Sphere, Sphere))
			{
				return false;
			}
			for (const uint16_t Id : Node->PolygonIds)
			{
				const auto Polygon = Shape.Polygons.find(Id);
				if (Polygon != Shape.Polygons.end() && Test(ReadPolygon(Shape.Vertices, Polygon->second)))
				{
					return true;
				}
			}
			return false;
		}
		if (Node->Sphere && !SpheresOverlap(*Node->Sphere, Sphere))
		{
			return false;
		}
		const double Offset = Distance(Node->SplittingPlane, Sphere.Center);
		const double Radius = static_cast<double>(Sphere.Radius) - Epsilon;
		if (Offset >= Radius)
		{
			return VisitPhysics(Node->Positive.get(), Shape, Sphere, bCheckSolid, Test);
		}
		if (Offset <= -Radius)
		{
			return VisitPhysics(Node->Negative.get(), Shape, Sphere, bCheckSolid, Test);
		}
		return VisitPhysics(Node->Positive.get(), Shape, Sphere, bCheckSolid && Offset >= 0, Test) ||
			VisitPhysics(Node->Negative.get(), Shape, Sphere, bCheckSolid && Offset < 0, Test);
	}

	FSpherePolygonHit FindCollision(const FPhysicsBsp& Shape, const FDatSphere& Sphere, FDatVector Displacement)
	{
		std::optional<FDatPlane> Plane;
		const bool bForward = VisitPhysics(&Shape.Root, Shape, Sphere, false, [&](const FPolygon& Polygon)
		{
			if (!TouchesPolygon(Polygon, Sphere))
			{
				return false;
			}
			Plane = Polygon.Plane;
			return Dot(Plane->Normal, Displacement) < 0;
		});
		return {Plane, bForward};
	}

	bool IntersectsSolid(const FPhysicsBsp& Shape, const FDatSphere& Sphere, bool bCheckSolid)
	{
		return VisitPhysics(&Shape.Root, Shape, Sphere, bCheckSolid, [&](const FPolygon& Polygon)
		{
			return TouchesPolygon(Polygon, Sphere);
		});
	}

	struct FPlacementOverlap
	{
		std::optional<FDatPlane> Plane;
		bool bSolid = false;
	};

	static bool FindPlacementOverlap(const FDatBspNode* Node, const FPhysicsBsp& Shape,
		const FDatSphere& Sphere, float PushRadius, bool bCheckSolid, FPlacementOverlap& OutHit)
	{
		if (!Node)
		{
			return false;
		}
		const bool bOverlaps = !Node->Sphere || SpheresOverlap(*Node->Sphere, Sphere);
		if (Node->Tag == 0x4C454146)
		{
			if (Node->PolygonIds.empty())
			{
				return false;
			}
			OutHit.bSolid |= bCheckSolid && Node->bSolid;
			if (bOverlaps)
			{
				for (const uint16_t Id : Node->PolygonIds)
				{
					const auto Polygon = Shape.Polygons.find(Id);
					if (Polygon != Shape.Polygons.end())
					{
						const FPolygon Face = ReadPolygon(Shape.Vertices, Polygon->second);
						if (TouchesPolygon(Face, Sphere))
						{
							OutHit.Plane = Face.Plane;
							return true;
						}
					}
				}
			}
			return OutHit.bSolid;
		}
		if (!bOverlaps)
		{
			return false;
		}
		const double Offset = Distance(Node->SplittingPlane, Sphere.Center);
		const double Reach = static_cast<double>(PushRadius) - Epsilon;
		if (Offset >= Reach)
		{
			return FindPlacementOverlap(Node->Positive.get(), Shape, Sphere, PushRadius, bCheckSolid, OutHit);
		}
		if (Offset <= -Reach)
		{
			return FindPlacementOverlap(Node->Negative.get(), Shape, Sphere, PushRadius, bCheckSolid, OutHit);
		}
		const bool bPositive = Offset >= 0;
		const FDatBspNode* Near = bPositive ? Node->Positive.get() : Node->Negative.get();
		const FDatBspNode* Far = bPositive ? Node->Negative.get() : Node->Positive.get();
		FindPlacementOverlap(Near, Shape, Sphere, PushRadius, bCheckSolid, OutHit);
		return OutHit.Plane ? OutHit.bSolid : FindPlacementOverlap(Far, Shape, Sphere, PushRadius, false, OutHit);
	}

	bool TryClearPlacement(const FPhysicsBsp& Shape, FDatSphere Primary, std::optional<FDatSphere> Secondary,
		bool bCheckSolid, FDatVector& OutAdjustment)
	{
		const FDatVector OriginalCenter = Primary.Center;
		float PushRadius = Primary.Radius;
		for (unsigned Attempt = 0; Attempt < 20; ++Attempt)
		{
			FDatVector Center = Primary.Center;
			FPlacementOverlap Hit{};
			bool bObstructed = FindPlacementOverlap(&Shape.Root, Shape, Primary, PushRadius, bCheckSolid, Hit);
			if (!bObstructed && Secondary)
			{
				Center = Secondary->Center;
				bObstructed = FindPlacementOverlap(&Shape.Root, Shape, *Secondary, PushRadius, bCheckSolid, Hit);
			}
			if (!bObstructed)
			{
				OutAdjustment = Subtract(Primary.Center, OriginalCenter);
				return true;
			}
			if (!Hit.Plane)
			{
				PushRadius *= 2;
				continue;
			}
			const double Gap = Distance(*Hit.Plane, Center);
			const bool bFlip = bCheckSolid && (Hit.bSolid != (Gap <= 0));
			const double Delta = (bFlip ? -PushRadius : PushRadius) - Gap;
			const FDatVector Normal = Hit.Plane->Normal;
			const FDatVector Offset = Scale(Normal, Delta);
			const auto Move = [&](FDatSphere& Sphere)
			{
				Sphere.Center = {static_cast<float>(Sphere.Center.X + Normal.X * Delta),
					Sphere.Center.Y + Offset.Y, Sphere.Center.Z + Offset.Z};
			};
			Move(Primary);
			if (Secondary)
			{
				Move(*Secondary);
			}
			PushRadius = Primary.Radius;
		}
		return false;
	}

	bool IsBspWalkable(const FPhysicsBsp& Shape, const FDatSphere& Sphere, FDatVector Up, float MinimumSlope)
	{
		return VisitPhysics(&Shape.Root, Shape, Sphere, false, [&](const FPolygon& Polygon)
		{
			return Dot(Polygon.Plane.Normal, Up) > MinimumSlope && TouchesPolygon(Polygon, Sphere) &&
				OverlapsWalkablePolygon(Polygon, {Sphere.Center, Sphere.Radius * 0.5f}, Up);
		});
	}

	std::optional<FPolygon> FindWalkable(const FPhysicsBsp& Shape, FDatSphere& Sphere,
		FDatVector Displacement, FDatVector Up, float MinimumSlope, float& InOutFraction)
	{
		std::optional<FPolygon> Face;
		VisitPhysics(&Shape.Root, Shape, Sphere, false, [&](FPolygon Polygon)
		{
			if (Dot(Polygon.Plane.Normal, Up) <= MinimumSlope || !TouchesPolygon(Polygon, Sphere))
			{
				return false;
			}
			const double Along = Dot(Polygon.Plane.Normal, Displacement);
			if (std::abs(Along) <= Epsilon)
			{
				return false;
			}
			const double Gap = Distance(Polygon.Plane, Sphere.Center);
			const double Time = (Along < 0 ? Gap - Sphere.Radius : -Sphere.Radius - Gap) / Along;
			const double Fraction = (1 - Time) * InOutFraction;
			if (Fraction < InOutFraction && Fraction >= -0.5)
			{
				Sphere.Center = Subtract(Sphere.Center, Scale(Displacement, Time));
				InOutFraction = static_cast<float>(Fraction);
				Face = std::move(Polygon);
			}
			return false;
		});
		return Face;
	}
}
