#include "MkBrickTriangles.h"

#include "MkEmbreeScene.h"

namespace MattekarMeshRep
{

FVoteDirections::FVoteDirections(TConstArrayView<FVector3f> InDirections)
{
	check(InDirections.Num() <= MaxDirections);
	Directions.Append(InDirections.GetData(), InDirections.Num());
	for (int32 First = 0; First < Directions.Num(); First += 4)
	{
		alignas(16) float Lanes[3][4] = {};
		for (int32 Lane = 0; Lane < 4 && First + Lane < Directions.Num(); ++Lane)
		{
			Lanes[0][Lane] = Directions[First + Lane].X;
			Lanes[1][Lane] = Directions[First + Lane].Y;
			Lanes[2][Lane] = Directions[First + Lane].Z;
		}
		X.Add(VectorLoadAligned(Lanes[0]));
		Y.Add(VectorLoadAligned(Lanes[1]));
		Z.Add(VectorLoadAligned(Lanes[2]));
	}
}

FVoteTriangles::FVoteTriangles(const FEmbreeGeometryAsset& Asset, const FVoteDirections& InDirections)
	: Directions(InDirections)
{
	Triangles.Reserve(Asset.NumTriangles);
	for (uint32 Index = 0; Index < Asset.NumTriangles; ++Index)
	{
		FTriangle& Triangle = Triangles.AddDefaulted_GetRef();
		Triangle.V0 = Asset.VertexArray[Asset.IndexArray[Index * 3 + 0]];
		Triangle.V1 = Asset.VertexArray[Asset.IndexArray[Index * 3 + 1]];
		Triangle.V2 = Asset.VertexArray[Asset.IndexArray[Index * 3 + 2]];
		Triangle.Normal = FVector3f(FVector::CrossProduct(FVector(Triangle.V1) - FVector(Triangle.V2),
			FVector(Triangle.V0) - FVector(Triangle.V2)).GetSafeNormal());
		Triangle.Bounds += Triangle.V0;
		Triangle.Bounds += Triangle.V1;
		Triangle.Bounds += Triangle.V2;
		for (int32 Direction = 0; Direction < Directions.Directions.Num(); ++Direction)
		{
			const float Cosine = FVector3f::DotProduct(Directions.Directions[Direction], Triangle.Normal);
			for (int32 Step = 0; Step < FTriangle::NumCosines && Cosine * FTriangle::NumCosines > Step - 0.01f; ++Step)
			{
				Triangle.Leaving[Step].Add(Direction);
			}
			for (int32 Step = 0; Step < FTriangle::NumCosines && -Cosine * FTriangle::NumCosines > Step - 0.01f; ++Step)
			{
				Triangle.Entering[Step].Add(Direction);
			}
		}
	}
}

FBrickTriangles::FBrickTriangles(const FVoteTriangles& InMesh, const FBox3f& Brick, float InReach)
	: Mesh(InMesh)
	, Origin(Brick.GetCenter())
	, Reach(InReach)
{
	const FVector3f Extent = Brick.GetExtent();
	// Wider than the reach by more than any rounding here.
	const float Limit = Reach * 1.001f + 1.0f;
	const FBox3f Reachable = Brick.ExpandBy(Limit);
	for (const FVoteTriangles::FTriangle& Triangle : Mesh.Triangles)
	{
		if (Reachable.Intersect(Triangle.Bounds) &&
			FMath::Abs(FVector3f::DotProduct(Origin - Triangle.V0, Triangle.Normal)) <=
				FVector3f::DotProduct(Extent, Triangle.Normal.GetAbs()) + Limit)
		{
			Near.Add(&Triangle);
		}
	}

	for (int32 First = 0; First < Near.Num(); First += 4)
	{
		alignas(16) float Lanes[10][4];
		for (int32 Lane = 0; Lane < 4; ++Lane)
		{
			// A short last group repeats its last triangle, which the scans leave out.
			const FVoteTriangles::FTriangle& Triangle = *Near[FMath::Min(First + Lane, Near.Num() - 1)];
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				Lanes[Axis][Lane] = Triangle.Normal[Axis];
				Lanes[4 + Axis][Lane] = Triangle.Bounds.Min[Axis] - Origin[Axis];
				Lanes[7 + Axis][Lane] = Triangle.Bounds.Max[Axis] - Origin[Axis];
			}
			Lanes[3][Lane] = FVector3f::DotProduct(Triangle.V0 - Origin, Triangle.Normal);
		}
		FGroup& Group = Groups.AddDefaulted_GetRef();
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			Group.Normal[Axis] = VectorLoadAligned(Lanes[Axis]);
			Group.Min[Axis] = VectorLoadAligned(Lanes[4 + Axis]);
			Group.Max[Axis] = VectorLoadAligned(Lanes[7 + Axis]);
		}
		Group.Plane = VectorLoadAligned(Lanes[3]);
		Group.LaneMask = Near.Num() - First >= 4 ? 15 : (1 << (Near.Num() - First)) - 1;
	}
	Behind.SetNumUninitialized(Groups.Num());
	BoxDistanceSquared.SetNumUninitialized(Groups.Num());
}

void FBrickTriangles::MoveTo(const FVector3f& InPoint)
{
	Point = InPoint;
	const FVector3f Local = Point - Origin;
	const VectorRegister4Float Position[3] = {VectorSetFloat1(Local.X), VectorSetFloat1(Local.Y), VectorSetFloat1(Local.Z)};
	for (int32 Index = 0; Index < Groups.Num(); ++Index)
	{
		const FGroup& Group = Groups[Index];
		VectorRegister4Float Along = VectorZeroFloat();
		VectorRegister4Float Squared = VectorZeroFloat();
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			Along = VectorMultiplyAdd(Position[Axis], Group.Normal[Axis], Along);
			const VectorRegister4Float Outside = VectorMax(VectorZeroFloat(),
				VectorMax(VectorSubtract(Group.Min[Axis], Position[Axis]), VectorSubtract(Position[Axis], Group.Max[Axis])));
			Squared = VectorMultiplyAdd(Outside, Outside, Squared);
		}
		Behind[Index] = VectorSubtract(Group.Plane, Along);
		BoxDistanceSquared[Index] = Squared;
	}
}

FORCEINLINE int32 FBrickTriangles::FindWithin(int32 Group, float Distance) const
{
	return Groups[Group].LaneMask & VectorMaskBits(VectorBitwiseAnd(
		VectorCompareLE(VectorAbs(Behind[Group]), VectorSetFloat1(Distance)),
		VectorCompareLE(BoxDistanceSquared[Group], VectorSetFloat1(Distance * Distance))));
}

float FBrickTriangles::FindClosestDistance()
{
	// The limit lies past the closest triangle found so far by more than rounding: none may be dropped that is closer.
	auto GetLimit = [](float Distance) { return Distance * 1.0001f + 0.01f; };
	float Closest = Reach * 1.001f;
	float ClosestSquared = FMath::Square(Closest);
	auto Test = [&](int32 Index)
	{
		const FVoteTriangles::FTriangle& Triangle = *Near[Index];
		const FVector3f OnTriangle = FVector3f(FMath::ClosestPointOnTriangleToPoint(
			FVector(Point), FVector(Triangle.V0), FVector(Triangle.V1), FVector(Triangle.V2)));
		const float DistanceSquared = (OnTriangle - Point).SizeSquared();
		if (DistanceSquared < ClosestSquared)
		{
			ClosestSquared = DistanceSquared;
			Closest = FMath::Sqrt(ClosestSquared);
			ClosestIndex = Index;
		}
	};
	// The last voxel's closest is likely this one's too, and rules out most of the others.
	const int32 Guess = ClosestIndex;
	Test(Guess);
	for (int32 Group = 0; Group < Groups.Num(); ++Group)
	{
		for (int32 Lanes = FindWithin(Group, GetLimit(Closest)); Lanes; Lanes &= Lanes - 1)
		{
			const int32 Index = Group * 4 + FMath::CountTrailingZeros(static_cast<uint32>(Lanes));
			if (Index != Guess)
			{
				Test(Index);
			}
		}
	}
	return Closest;
}

// One triangle seen from one point, for testing many directions against it.
class FTriangleFromPoint
{
public:
	FTriangleFromPoint(const FVoteTriangles::FTriangle& Triangle, const FVector3f& Point, float Reach)
	{
		const FVector3f A = Triangle.V0 - Point;
		const FVector3f B = Triangle.V1 - Point;
		const FVector3f C = Triangle.V2 - Point;
		// A direction's products with these three share the sign of their sum where its line crosses the triangle.
		Set(EdgeA, FVector3f::CrossProduct(B, C));
		Set(EdgeB, FVector3f::CrossProduct(C, A));
		Set(EdgeC, FVector3f::CrossProduct(A, B));
		Set(Normal, Triangle.Normal);
		Behind = VectorSetFloat1(FVector3f::DotProduct(A, Triangle.Normal) / Reach);
	}

	// Which of a group's four lines cross the triangle.
	FORCEINLINE VectorRegister4Float Crosses(const FVoteDirections& Directions, int32 Group) const
	{
		const VectorRegister4Float X = Directions.X[Group], Y = Directions.Y[Group], Z = Directions.Z[Group];
		const VectorRegister4Float U = Dot(X, Y, Z, EdgeA);
		const VectorRegister4Float V = Dot(X, Y, Z, EdgeB);
		const VectorRegister4Float W = Dot(X, Y, Z, EdgeC);
		return VectorBitwiseOr(VectorCompareGE(VectorMin(U, VectorMin(V, W)), VectorZeroFloat()),
			VectorCompareLE(VectorMax(U, VectorMax(V, W)), VectorZeroFloat()));
	}

	// How far along each line its plane is, as a fraction of Reach. No comparison holds for a line in the plane.
	FORCEINLINE VectorRegister4Float GetDistance(const FVoteDirections& Directions, int32 Group) const
	{
		return VectorDivide(Behind, Dot(Directions.X[Group], Directions.Y[Group], Directions.Z[Group], Normal));
	}

private:
	static void Set(VectorRegister4Float (&Out)[3], const FVector3f& Value)
	{
		Out[0] = VectorSetFloat1(Value.X);
		Out[1] = VectorSetFloat1(Value.Y);
		Out[2] = VectorSetFloat1(Value.Z);
	}

	static FORCEINLINE VectorRegister4Float Dot(const VectorRegister4Float& X, const VectorRegister4Float& Y,
		const VectorRegister4Float& Z, const VectorRegister4Float (&Vector)[3])
	{
		return VectorMultiplyAdd(X, Vector[0], VectorMultiplyAdd(Y, Vector[1], VectorMultiply(Z, Vector[2])));
	}

	VectorRegister4Float EdgeA[3];
	VectorRegister4Float EdgeB[3];
	VectorRegister4Float EdgeC[3];
	VectorRegister4Float Normal[3];
	VectorRegister4Float Behind;
};

TOptional<bool> FBrickTriangles::IsInside(float VotesNeeded, float Pullback) const
{
	using FTriangle = FVoteTriangles::FTriangle;
	struct FReachable
	{
		const FTriangle* Triangle;
		// The directions steep enough to reach its plane.
		const FVoteSet* Directions;
	};
	auto GetStep = [this](float PlaneDistance)
	{
		return FMath::Clamp(FMath::FloorToInt(PlaneDistance / Reach * FTriangle::NumCosines), 0, FTriangle::NumCosines - 1);
	};
	// Only a triangle whose plane the point is behind can show a ray its back. The slack covers the pullback, which
	// can start a ray on the plane's other side, and rounding.
	const float Slack = Pullback * Reach * 2.0f + 0.01f;
	TArray<FReachable, TInlineAllocator<64>> BackTriangles;
	TArray<FReachable, TInlineAllocator<64>> FrontTriangles;
	FVoteSet MayLeave;
	// A point on the edge between two faces has no side: rounding picks the face each ray meets, so Embree decides.
	constexpr float Touching = 0.01f;
	const FTriangle* Touched = nullptr;
	for (int32 Group = 0; Group < Groups.Num(); ++Group)
	{
		int32 Lanes = FindWithin(Group, Reach + Slack);
		if (!Lanes)
		{
			continue;
		}
		alignas(16) float BehindLanes[4];
		VectorStoreAligned(Behind[Group], BehindLanes);
		for (; Lanes; Lanes &= Lanes - 1)
		{
			const int32 Lane = FMath::CountTrailingZeros(static_cast<uint32>(Lanes));
			const FTriangle* Triangle = Near[Group * 4 + Lane];
			if (FMath::Abs(BehindLanes[Lane]) < Touching &&
				Triangle->Bounds.ComputeSquaredDistanceToPoint(Point) < Touching * Touching)
			{
				if (Touched && FVector3f::DotProduct(Touched->Normal, Triangle->Normal) < 0.999f)
				{
					return TOptional<bool>();
				}
				Touched = Triangle;
			}
			if (BehindLanes[Lane] > -Slack)
			{
				const FVoteSet& Leaving = Triangle->Leaving[GetStep(BehindLanes[Lane] - Slack)];
				BackTriangles.Add({Triangle, &Leaving});
				MayLeave.Append(Leaving);
			}
			if (BehindLanes[Lane] < Slack)
			{
				FrontTriangles.Add({Triangle, &Triangle->Entering[GetStep(-BehindLanes[Lane] - Slack)]});
			}
		}
	}
	if (MayLeave.Num() <= VotesNeeded)
	{
		return false;
	}
	// The closest triangle takes up the most directions, so it settles most points alone.
	for (int32 Index = 1; Index < BackTriangles.Num(); ++Index)
	{
		if (BackTriangles[Index].Triangle == Near[ClosestIndex])
		{
			BackTriangles.Swap(0, Index);
			break;
		}
	}

	// The nearest back found along each direction, as a fraction of Reach.
	const FVoteDirections& Directions = Mesh.Directions;
	const VectorRegister4Float First = VectorSetFloat1(-Pullback);
	const VectorRegister4Float Last = VectorSetFloat1(1.0f - Pullback);
	VectorRegister4Float Nearest[FVoteDirections::MaxDirections / 4];
	for (int32 Group = 0; Group < Directions.X.Num(); ++Group)
	{
		Nearest[Group] = Last;
	}
	FVoteSet Votes;
	// Whether enough votes stay once those whose ray meets a front face first are taken away: one closer than
	// the back by more than Ahead, as a fraction of Reach.
	auto HasEnoughVotes = [&](float Ahead)
	{
		const VectorRegister4Float Lead = VectorSetFloat1(Ahead);
		FVoteSet Left = Votes;
		for (int32 Index = 0; Index < FrontTriangles.Num() && Left.Num() > VotesNeeded; ++Index)
		{
			if (!Left.Intersects(*FrontTriangles[Index].Directions))
			{
				continue;
			}
			const FTriangleFromPoint Front(*FrontTriangles[Index].Triangle, Point, Reach);
			for (int32 Group = 0; Group < Directions.X.Num(); ++Group)
			{
				if (const int32 Lanes = Left.GetGroup(Group) & FrontTriangles[Index].Directions->GetGroup(Group))
				{
					const VectorRegister4Float Crosses = Front.Crosses(Directions, Group);
					if (!(VectorMaskBits(Crosses) & Lanes))
					{
						continue;
					}
					const VectorRegister4Float Distance = Front.GetDistance(Directions, Group);
					const VectorRegister4Float Hits = VectorBitwiseAnd(Crosses, VectorBitwiseAnd(
						VectorCompareGE(Distance, First), VectorCompareLT(VectorAdd(Distance, Lead), Nearest[Group])));
					Left.RemoveGroup(Group, VectorMaskBits(Hits) & Lanes);
				}
			}
		}
		return Left.Num() > VotesNeeded;
	};
	// Adds the votes a back triangle gives to the directions GetLanes names.
	auto AddVotes = [&](const FReachable& Back, auto&& GetLanes)
	{
		const FTriangleFromPoint Triangle(*Back.Triangle, Point, Reach);
		for (int32 Group = 0; Group < Directions.X.Num(); ++Group)
		{
			const int32 Lanes = GetLanes(Group);
			if (!Lanes)
			{
				continue;
			}
			const VectorRegister4Float Crosses = Triangle.Crosses(Directions, Group);
			if (!(VectorMaskBits(Crosses) & Lanes))
			{
				continue;
			}
			const VectorRegister4Float Distance = Triangle.GetDistance(Directions, Group);
			const VectorRegister4Float Hits = VectorBitwiseAnd(Crosses, VectorBitwiseAnd(
				VectorCompareGE(Distance, First), VectorCompareLE(Distance, Nearest[Group])));
			Nearest[Group] = VectorSelect(Hits, Distance, Nearest[Group]);
			Votes.AddGroup(Group, VectorMaskBits(Hits) & Lanes);
		}
	};
	// First only the directions without a vote, until there are enough of them.
	for (int32 Index = 0; Index < BackTriangles.Num() && Votes.Num() <= VotesNeeded; ++Index)
	{
		const FReachable& Back = BackTriangles[Index];
		if (!Votes.Contains(*Back.Directions))
		{
			AddVotes(Back, [&](int32 Group) { return Back.Directions->GetGroup(Group) & ~Votes.GetGroup(Group); });
		}
	}
	if (Votes.Num() <= VotesNeeded)
	{
		return false;
	}
	// The other triangles can only add votes, or bring a back closer than the front that hid it.
	constexpr float Coincident = 1.e-4f;
	if (HasEnoughVotes(-Coincident))
	{
		return true;
	}
	for (const FReachable& Back : BackTriangles)
	{
		AddVotes(Back, [&Back](int32 Group) { return Back.Directions->GetGroup(Group); });
	}
	if (HasEnoughVotes(-Coincident))
	{
		return true;
	}
	return HasEnoughVotes(Coincident) ? TOptional<bool>() : TOptional<bool>(false);
}

} // namespace MattekarMeshRep
