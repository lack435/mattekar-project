#include "AcDungeonPatchMesh.h"

#include "AcEnvCellPatch.h"
#include "AcWorldStreamerTypes.h"
#include "ProceduralMeshComponent.h"

static FProcMeshVertex InterpolatePatch(const FProcMeshVertex& A, const FProcMeshVertex& B, double Alpha)
{
	FProcMeshVertex Result = A;
	Result.Position = FMath::Lerp(A.Position, B.Position, Alpha);
	Result.Normal = FMath::Lerp(A.Normal, B.Normal, Alpha).GetSafeNormal();
	Result.Tangent.TangentX = FMath::Lerp(A.Tangent.TangentX, B.Tangent.TangentX, Alpha).GetSafeNormal();
	Result.UV0 = FMath::Lerp(A.UV0, B.UV0, Alpha);
	Result.UV1 = FMath::Lerp(A.UV1, B.UV1, Alpha);
	Result.Color = FMath::Lerp(FLinearColor(A.Color), FLinearColor(B.Color), Alpha).ToFColor(true);
	return Result;
}

void AcDungeonPatchMesh::Clip(const TArray<FProcMeshSection>& Source, const FAcEnvCellPatch& Patch,
	const FVector2D& Offset, FProcMeshSection& Out, bool bMotionPlane, const FTransform& Transform)
{
	const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
	const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
	const FVector Origin = Patch.Normal * Patch.Distance * 100.0;
	auto Direction = [&Along, &Up, &Patch](const FVector& Vector)
	{
		return (Along * Vector.X - Up * Vector.Y + Patch.Normal * Vector.Z) * FVector(1, -1, 1);
	};
	for (const FProcMeshSection& Section : Source)
	{
		for (int32 Index = 0; Index + 2 < Section.ProcIndexBuffer.Num(); Index += 3)
		{
			TArray<FProcMeshVertex, TInlineAllocator<40>> Polygon;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				FProcMeshVertex Vertex = Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index + Corner]];
				Vertex.Position = Transform.TransformPosition(Vertex.Position);
				Vertex.Normal = Transform.TransformVectorNoScale(Vertex.Normal / Transform.GetScale3D()).GetSafeNormal();
				Vertex.Tangent.TangentX = Transform.TransformVector(Vertex.Tangent.TangentX).GetSafeNormal();
				// Module UE (u,-v,depth) -> canonical plane coordinates before clipping.
				Vertex.Position = FVector(Vertex.Position.X + Offset.X, -Vertex.Position.Y + Offset.Y, Vertex.Position.Z);
				Polygon.Add(Vertex);
			}
			for (int32 Edge = 0; Edge < Patch.Outline.Num() && !Polygon.IsEmpty(); ++Edge)
			{
				const FVector2D A = Patch.Outline[Edge] * 100.0;
				const FVector2D B = Patch.Outline[(Edge + 1) % Patch.Outline.Num()] * 100.0;
				auto Distance = [&A, &B](const FProcMeshVertex& Vertex)
				{
					return FVector2D::CrossProduct(B - A, FVector2D(Vertex.Position.X, Vertex.Position.Y) - A);
				};
				TArray<FProcMeshVertex, TInlineAllocator<40>> Clipped;
				FProcMeshVertex Previous = Polygon.Last();
				double Before = Distance(Previous);
				for (const FProcMeshVertex& Current : Polygon)
				{
					const double After = Distance(Current);
					if ((Before >= 0) != (After >= 0)) { Clipped.Add(InterpolatePatch(Previous, Current, Before / (Before - After))); }
					if (After >= 0) { Clipped.Add(Current); }
					Previous = Current; Before = After;
				}
				Polygon = MoveTemp(Clipped);
			}
			for (int32 Corner = 1; Corner + 1 < Polygon.Num(); ++Corner)
			{
				if (FVector::CrossProduct(Polygon[Corner].Position - Polygon[0].Position,
					Polygon[Corner + 1].Position - Polygon[0].Position).SizeSquared() < 1e-10) { continue; }
				for (const int32 Point : {0, Corner, Corner + 1})
				{
					FProcMeshVertex Vertex = Polygon[Point];
					Vertex.Position = (Origin + Along * Vertex.Position.X + Up * Vertex.Position.Y + Patch.Normal * Vertex.Position.Z) * FVector(1, -1, 1);
					if (bMotionPlane) { Vertex.UV1 = FVector2D(Patch.Normal.X, -Patch.Normal.Y); }
					Vertex.Normal = Direction(Vertex.Normal).GetSafeNormal();
					Vertex.Tangent.TangentX = Direction(Vertex.Tangent.TangentX).GetSafeNormal();
					Out.ProcIndexBuffer.Add(Out.ProcVertexBuffer.Num());
					Out.ProcVertexBuffer.Add(Vertex);
				}
			}
		}
	}
}

