#include "AcMeshTextureDensity.h"

#include "MeshDescription.h"
#include "StaticMeshAttributes.h"

namespace
{
	struct FTriangleUVDensity
	{
		float Density = 0.0f;
		float Weight = 0.0f;
	};
}

// FStaticMeshRenderData::ComputeUVDensities and FUVDensityAccumulator, which are not exported.
void AcMeshTextureDensity::Accumulate(const FMeshDescription& Description, int32 PolygonGroup,
	float& InOutWeightedDensity, float& InOutWeight)
{
	FStaticMeshConstAttributes Attributes(Description);
	const TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
	const TVertexInstanceAttributesConstRef<FVector2f> Texcoords = Attributes.GetVertexInstanceUVs();
	if (Texcoords.GetNumChannels() == 0)
	{
		return;
	}
	TArray<FTriangleUVDensity> Triangles;
	const auto Measure = [&](const FTriangleID Triangle)
	{
		const TArrayView<const FVertexInstanceID> Corners = Description.GetTriangleVertexInstances(Triangle);
		const FVector3f Position0 = Positions[Description.GetVertexInstanceVertex(Corners[0])];
		const FVector3f Position1 = Positions[Description.GetVertexInstanceVertex(Corners[1])];
		const FVector3f Position2 = Positions[Description.GetVertexInstanceVertex(Corners[2])];
		const FVector2f Texcoord01 = Texcoords.Get(Corners[1], 0) - Texcoords.Get(Corners[0], 0);
		const FVector2f Texcoord02 = Texcoords.Get(Corners[2], 0) - Texcoords.Get(Corners[0], 0);
		const float Area = FVector3f::CrossProduct(Position1 - Position0, Position2 - Position0).Size();
		const float UVArea = FMath::Abs(Texcoord01.X * Texcoord02.Y - Texcoord01.Y * Texcoord02.X);
		if (Area > UE_SMALL_NUMBER && UVArea > UE_SMALL_NUMBER)
		{
			Triangles.Add({FMath::Sqrt(Area / UVArea), FMath::Sqrt(Area)});
		}
	};
	if (PolygonGroup == INDEX_NONE)
	{
		Triangles.Reserve(Description.Triangles().Num());
		for (const FTriangleID Triangle : Description.Triangles().GetElementIDs())
		{
			Measure(Triangle);
		}
	}
	else
	{
		const FPolygonGroupID Group(PolygonGroup);
		if (!Description.PolygonGroups().IsValid(Group))
		{
			return;
		}
		Triangles.Reserve(Description.GetNumPolygonGroupTriangles(Group));
		for (const FTriangleID Triangle : Description.GetPolygonGroupTriangles(Group))
		{
			Measure(Triangle);
		}
	}
	Triangles.Sort([](const FTriangleUVDensity& A, const FTriangleUVDensity& B) { return A.Density < B.Density; });
	const int32 Discarded = FMath::FloorToInt32(0.1f * Triangles.Num());
	for (int32 Index = Discarded; Index < Triangles.Num() - Discarded; ++Index)
	{
		InOutWeightedDensity += Triangles[Index].Density * Triangles[Index].Weight;
		InOutWeight += Triangles[Index].Weight;
	}
}

FMeshUVChannelInfo AcMeshTextureDensity::Measured(float WeightedDensity, float Weight)
{
	// Initialized even at zero: a cooked build never fills it in, and the engine's
	// UStaticMesh::GetUVChannelData ensures every slot it hands the streamer is initialized.
	FMeshUVChannelInfo Info;
	Info.bInitialized = true;
	Info.LocalUVDensities[0] = Weight > UE_SMALL_NUMBER ? WeightedDensity / Weight : 0.0f;
	return Info;
}

FMeshUVChannelInfo AcMeshTextureDensity::Projected(float RepeatCentimeters)
{
	FMeshUVChannelInfo Info(RepeatCentimeters);
	Info.bOverrideDensities = true;
	return Info;
}
