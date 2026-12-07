// Rigid pose solving for Remastered items (AcItemReplacement::SolvePoseTransform): a wield pose is the Classic
// canonical mesh re-posed, so the transform between the two places the payload.

#include "AcItemReplacement.h"

#include "AcRuntimeStaticMesh.h"
#include "Math/Matrix.h"
#include "Math/Quat.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Templates/Function.h"

// An orthonormal frame on three well-spread vertices: the one farthest from the centroid, the one
// farthest from it, and the one farthest from the line between them.
static bool AcFrameVertices(const FAcRuntimeStaticMeshData& Mesh, int32 OutIndices[3])
{
	FVector Centroid = FVector::ZeroVector;
	for (const FAcRuntimeStaticMeshVertex& Vertex : Mesh.Vertices)
	{
		Centroid += FVector(Vertex.Position);
	}
	Centroid /= Mesh.Vertices.Num();
	auto Farthest = [&Mesh](TFunctionRef<double(const FVector&)> Score)
	{
		int32 Best = 0;
		double BestScore = -1.0;
		for (int32 Index = 0; Index < Mesh.Vertices.Num(); ++Index)
		{
			const double Value = Score(FVector(Mesh.Vertices[Index].Position));
			if (Value > BestScore)
			{
				BestScore = Value;
				Best = Index;
			}
		}
		return Best;
	};
	OutIndices[0] = Farthest([&Centroid](const FVector& P) { return FVector::DistSquared(P, Centroid); });
	const FVector A(Mesh.Vertices[OutIndices[0]].Position);
	OutIndices[1] = Farthest([&A](const FVector& P) { return FVector::DistSquared(P, A); });
	const FVector Axis = (FVector(Mesh.Vertices[OutIndices[1]].Position) - A).GetSafeNormal();
	OutIndices[2] = Farthest([&A, &Axis](const FVector& P)
	{
		const FVector Offset = P - A;
		return (Offset - Axis * FVector::DotProduct(Offset, Axis)).SizeSquared();
	});
	return !Axis.IsNearlyZero() && OutIndices[2] != OutIndices[0] && OutIndices[2] != OutIndices[1];
}

static void AcFrameAxes(const FAcRuntimeStaticMeshData& Mesh, const int32 Indices[3], FVector OutAxes[3])
{
	const FVector A(Mesh.Vertices[Indices[0]].Position);
	OutAxes[0] = (FVector(Mesh.Vertices[Indices[1]].Position) - A).GetSafeNormal();
	const FVector Offset = FVector(Mesh.Vertices[Indices[2]].Position) - A;
	OutAxes[1] = (Offset - OutAxes[0] * FVector::DotProduct(Offset, OutAxes[0])).GetSafeNormal();
	OutAxes[2] = FVector::CrossProduct(OutAxes[0], OutAxes[1]);
}

bool AcItemReplacement::SolvePoseTransform(const FAcRuntimeStaticMeshData& Canonical,
	const FAcRuntimeStaticMeshData& Posed, FTransform& OutTransform)
{
	if (Canonical.Vertices.Num() < 3 || Canonical.Vertices.Num() != Posed.Vertices.Num())
	{
		return false;
	}
	int32 Indices[3];
	if (!AcFrameVertices(Canonical, Indices))
	{
		return false;
	}
	FVector From[3], To[3];
	AcFrameAxes(Canonical, Indices, From);
	AcFrameAxes(Posed, Indices, To);
	// Rotation R = To * From^T maps each canonical axis onto its posed axis. UE matrices transform row
	// vectors, so the matrix holds R transposed: row r is the image of basis vector r.
	FMatrix Rotation = FMatrix::Identity;
	for (int32 Row = 0; Row < 3; ++Row)
	{
		for (int32 Column = 0; Column < 3; ++Column)
		{
			double Sum = 0.0;
			for (int32 K = 0; K < 3; ++K)
			{
				Sum += To[K][Column] * From[K][Row];
			}
			Rotation.M[Row][Column] = Sum;
		}
	}
	const FQuat Quat(Rotation);
	const FVector Translation = FVector(Posed.Vertices[Indices[0]].Position) -
		Quat.RotateVector(FVector(Canonical.Vertices[Indices[0]].Position));
	const FTransform Candidate(Quat, Translation);
	// Accept only a true rigid correspondence (same vertices re-posed): every vertex within 0.1 mm.
	for (int32 Index = 0; Index < Canonical.Vertices.Num(); ++Index)
	{
		const FVector Mapped = Candidate.TransformPosition(FVector(Canonical.Vertices[Index].Position));
		if (FVector::DistSquared(Mapped, FVector(Posed.Vertices[Index].Position)) > 0.01 * 0.01)
		{
			return false;
		}
	}
	OutTransform = Candidate;
	return true;
}
