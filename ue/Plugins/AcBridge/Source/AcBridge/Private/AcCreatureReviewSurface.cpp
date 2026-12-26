#include "AcCreatureReviewSurface.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"

namespace
{
	// Null when the body kept no geometry of its own to read (a packaged game's).
	const FSkeletalMeshLODRenderData* SurfaceLOD(USkinnedMeshComponent& Component)
	{
		const USkinnedAsset* Mesh = Component.GetSkinnedAsset();
		const FSkeletalMeshRenderData* Data = Mesh ? Mesh->GetResourceForRendering() : nullptr;
		// The independent runtime creature's detail level (LOD0), with retained CPU buffers: the authored surface and UVs
		// the review edits, whichever level it draws now (its coarser levels, #4527, ride the same bones).
		return Data && !Data->LODRenderData.IsEmpty() && Component.GetSkinWeightBuffer(0)
			&& Data->LODRenderData[0].StaticVertexBuffers.PositionVertexBuffer.GetAllowCPUAccess()
			&& Component.GetComponentSpaceTransforms().Num() > 0 ? &Data->LODRenderData[0] : nullptr;
	}
}

bool AcPickCreatureReviewSurface(USkinnedMeshComponent& Component, const FVector& RayOrigin,
	const FVector& RayDirection, FAcCreatureReviewSurfacePoint& OutPoint)
{
	OutPoint = {};
	const auto* LOD = SurfaceLOD(Component);
	if (!LOD || RayOrigin.ContainsNaN() || RayDirection.ContainsNaN() || RayDirection.IsNearlyZero()) { return false; }
	const auto* Indices = LOD->MultiSizeIndexContainer.GetIndexBuffer();
	if (!Indices || LOD->StaticVertexBuffers.StaticMeshVertexBuffer.GetNumTexCoords() == 0) { return false; }
	TArray<FMatrix44f> Matrices;
	Component.GetCurrentRefToLocalMatrices(Matrices, 0);
	TArray<FVector3f> Positions;
	USkinnedMeshComponent::ComputeSkinnedPositions(&Component, Positions, Matrices, *LOD, *Component.GetSkinWeightBuffer(0));
	const FTransform& World = Component.GetComponentTransform();
	const FVector Origin = World.InverseTransformPosition(RayOrigin);
	const FVector Direction = World.InverseTransformVector(RayDirection.GetSafeNormal());
	double Nearest = TNumericLimits<double>::Max();
	for (int32 Index = 0; Index + 2 < Indices->Num(); Index += 3)
	{
		const FIntVector V(Indices->Get(Index), Indices->Get(Index + 1), Indices->Get(Index + 2));
		if (!Positions.IsValidIndex(V.X) || !Positions.IsValidIndex(V.Y) || !Positions.IsValidIndex(V.Z)) { continue; }
		const FVector A(Positions[V.X]), E1 = FVector(Positions[V.Y]) - A, E2 = FVector(Positions[V.Z]) - A;
		const FVector P = FVector::CrossProduct(Direction, E2);
		const double Determinant = FVector::DotProduct(E1, P);
		if (FMath::Abs(Determinant) < 1.e-10) { continue; }
		const FVector T = Origin - A;
		const double U = FVector::DotProduct(T, P) / Determinant;
		if (U < 0 || U > 1) { continue; }
		const FVector Q = FVector::CrossProduct(T, E1);
		const double VWeight = FVector::DotProduct(Direction, Q) / Determinant;
		if (VWeight < 0 || U + VWeight > 1) { continue; }
		const double Distance = FVector::DotProduct(E2, Q) / Determinant;
		if (Distance <= 1.e-6 || Distance >= Nearest) { continue; }
		Nearest = Distance;
		OutPoint.Mesh = Component.GetSkinnedAsset();
		OutPoint.Triangle = Index / 3;
		OutPoint.Vertices = V;
		OutPoint.Barycentric = FVector(1 - U - VWeight, U, VWeight);
		const auto& UVs = LOD->StaticVertexBuffers.StaticMeshVertexBuffer;
		OutPoint.UV = FVector2D(UVs.GetVertexUV(V.X, 0)) * OutPoint.Barycentric.X
			+ FVector2D(UVs.GetVertexUV(V.Y, 0)) * U + FVector2D(UVs.GetVertexUV(V.Z, 0)) * VWeight;
	}
	return OutPoint.Triangle != INDEX_NONE;
}

bool AcCreatureReviewSurfacePosition(USkinnedMeshComponent& Component,
	const FAcCreatureReviewSurfacePoint& Point, FVector& OutWorldPosition)
{
	const auto* LOD = SurfaceLOD(Component);
	if (!LOD || Point.Triangle == INDEX_NONE || Point.Mesh.Get() != Component.GetSkinnedAsset()) { return false; }
	TArray<FMatrix44f> Matrices;
	Component.GetCurrentRefToLocalMatrices(Matrices, 0);
	FVector Position = FVector::ZeroVector;
	for (int32 Corner = 0; Corner < 3; ++Corner)
	{
		const int32 Vertex = Point.Vertices[Corner];
		if (Vertex < 0 || Vertex >= static_cast<int32>(LOD->GetNumVertices())) { return false; }
		Position += FVector(USkinnedMeshComponent::GetSkinnedVertexPosition(&Component, Vertex, *LOD,
			*Component.GetSkinWeightBuffer(0), Matrices)) * Point.Barycentric[Corner];
	}
	OutWorldPosition = Component.GetComponentTransform().TransformPosition(Position);
	return !OutWorldPosition.ContainsNaN();
}
