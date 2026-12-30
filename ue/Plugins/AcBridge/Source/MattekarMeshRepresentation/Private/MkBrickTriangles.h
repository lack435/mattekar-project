// The distance and sign queries of the distance-field builder for meshes with few triangles near a brick, such as a
// landblock's ground (#10415): the same answers as the Embree queries without a tree walk per ray.

#pragma once

#include "Containers/ArrayView.h"
#include "Math/Box.h"
#include "Math/Vector.h"
#include "Math/VectorRegister.h"
#include "Misc/Optional.h"

namespace MattekarMeshRep
{

struct FEmbreeGeometryAsset;

// A set of vote directions.
struct FVoteSet
{
	uint64 Bits[2] = {0, 0};

	void Add(int32 Index) { Bits[Index >> 6] |= 1ull << (Index & 63); }
	// The four directions of a group, a bit each. A group never straddles the two words.
	int32 GetGroup(int32 Group) const { return static_cast<int32>(Bits[Group >> 4] >> ((Group & 15) * 4)) & 15; }
	void AddGroup(int32 Group, int32 Lanes) { Bits[Group >> 4] |= static_cast<uint64>(Lanes) << ((Group & 15) * 4); }
	void RemoveGroup(int32 Group, int32 Lanes) { Bits[Group >> 4] &= ~(static_cast<uint64>(Lanes) << ((Group & 15) * 4)); }
	void Append(const FVoteSet& Other) { Bits[0] |= Other.Bits[0]; Bits[1] |= Other.Bits[1]; }
	bool Contains(const FVoteSet& Other) const { return ((Other.Bits[0] & ~Bits[0]) | (Other.Bits[1] & ~Bits[1])) == 0; }
	bool Intersects(const FVoteSet& Other) const { return ((Bits[0] & Other.Bits[0]) | (Bits[1] & Other.Bits[1])) != 0; }
	int32 Num() const { return FMath::CountBits(Bits[0]) + FMath::CountBits(Bits[1]); }
};

// The vote's sample directions, in the layout the ray test reads. At most 128.
class FVoteDirections
{
public:
	explicit FVoteDirections(TConstArrayView<FVector3f> InDirections);

	static constexpr int32 MaxDirections = 128;

	TArray<FVector3f, TInlineAllocator<MaxDirections>> Directions;
	TArray<VectorRegister4Float, TInlineAllocator<MaxDirections / 4>> X;
	TArray<VectorRegister4Float, TInlineAllocator<MaxDirections / 4>> Y;
	TArray<VectorRegister4Float, TInlineAllocator<MaxDirections / 4>> Z;
};

// A mesh's triangles with what every brick's queries need of them.
class FVoteTriangles
{
public:
	FVoteTriangles(const FEmbreeGeometryAsset& Asset, const FVoteDirections& InDirections);

	struct FTriangle
	{
		FVector3f V0{FVector3f::ZeroVector};
		FVector3f V1{FVector3f::ZeroVector};
		FVector3f V2{FVector3f::ZeroVector};
		// Unit normal toward the front, FEmbreeRay::GetHitNormal's convention.
		FVector3f Normal{FVector3f::ZeroVector};
		FBox3f Bounds{ForceInit};
		// Entry I holds every direction whose cosine with Normal is at least I / NumCosines.
		static constexpr int32 NumCosines = 32;
		FVoteSet Leaving[NumCosines];
		// The same for the opposite of Normal: the directions that can meet the front.
		FVoteSet Entering[NumCosines];
	};

	TArray<FTriangle> Triangles;
	const FVoteDirections& Directions;
};

// The triangles that can matter to the voxels of one brick.
class FBrickTriangles
{
public:
	// Reach is the longest distance a voxel asks for.
	FBrickTriangles(const FVoteTriangles& InMesh, const FBox3f& Brick, float InReach);

	int32 Num() const { return Near.Num(); }

	// The point the next two answer for, in the brick or on its border.
	void MoveTo(const FVector3f& InPoint);

	// The distance to the closest triangle, or anything above Reach when none is within it.
	float FindClosestDistance();

	// Whether more than VotesNeeded of the directions first hit a triangle's back within Reach. Pullback is
	// how far behind the point each ray starts, as a fraction of Reach. Unset where faces that coincide back to
	// front decide it, or the point is on an edge between two faces: there Embree meets either first, and the field
	// must not depend on who was asked.
	TOptional<bool> IsInside(float VotesNeeded, float Pullback) const;

private:
	// Four triangles' planes and boxes, relative to Origin.
	struct FGroup
	{
		VectorRegister4Float Normal[3];
		VectorRegister4Float Plane;
		VectorRegister4Float Min[3];
		VectorRegister4Float Max[3];
		// Which lanes hold a triangle.
		int32 LaneMask = 0;
	};

	// The triangles of a group whose plane and box are both within Distance of the point.
	int32 FindWithin(int32 Group, float Distance) const;

	const FVoteTriangles& Mesh;
	FVector3f Origin{FVector3f::ZeroVector};
	float Reach = 0.0f;
	TArray<const FVoteTriangles::FTriangle*, TInlineAllocator<64>> Near;
	TArray<FGroup, TInlineAllocator<16>> Groups;

	FVector3f Point{FVector3f::ZeroVector};
	// For each group, how far the point is behind each plane, and its squared distance to each box.
	TArray<VectorRegister4Float, TInlineAllocator<16>> Behind;
	TArray<VectorRegister4Float, TInlineAllocator<16>> BoxDistanceSquared;
	int32 ClosestIndex = 0;
};

} // namespace MattekarMeshRep
