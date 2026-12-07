#include "AcDungeonRegionMesh.h"

#include "AcWorldStreamerTypes.h"
#include "Engine/StaticMesh.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"

bool AcDungeonRegionMesh::Read(const UStaticMesh& Mesh, TArray<TArray<FProcMeshSection>>& OutLods)
{
	OutLods.Reset();
	// A cooked build frees a mesh's CPU copy after upload unless it allows CPU access; the editor
	// keeps it regardless, so only the flag counts (PIE then behaves like a packaged game).
	const FStaticMeshRenderData* Data = Mesh.GetRenderData();
	if (!Mesh.bAllowCPUAccess || !Data || Data->LODResources.IsEmpty()) { return false; }
	for (const FStaticMeshLODResources& Lod : Data->LODResources)
	{
		const FPositionVertexBuffer& Positions = Lod.VertexBuffers.PositionVertexBuffer;
		const FStaticMeshVertexBuffer& Vertices = Lod.VertexBuffers.StaticMeshVertexBuffer;
		const FColorVertexBuffer& Colors = Lod.VertexBuffers.ColorVertexBuffer;
		if (!Positions.GetVertexData() || !Vertices.GetTangentData() || !Vertices.GetTexCoordData()) { return false; }
		TArray<uint32> Indices;
		Lod.IndexBuffer.GetCopy(Indices);
		TArray<FProcMeshSection>& Sections = OutLods.AddDefaulted_GetRef();
		Sections.SetNum(Mesh.GetStaticMaterials().Num());
		for (const FStaticMeshSection& Section : Lod.Sections)
		{
			if (!Sections.IsValidIndex(Section.MaterialIndex)) { return false; }
			if (static_cast<uint64>(Section.FirstIndex) + Section.NumTriangles * 3ull > static_cast<uint64>(Indices.Num())) { return false; }
			FProcMeshSection& Out = Sections[Section.MaterialIndex];
			TMap<uint32, uint32> Local;
			for (uint32 Corner = 0; Corner < Section.NumTriangles * 3; ++Corner)
			{
				const uint32 Index = Indices[Section.FirstIndex + Corner];
				if (Index >= Positions.GetNumVertices()) { return false; }
				uint32* Existing = Local.Find(Index);
				if (!Existing)
				{
					Existing = &Local.Add(Index, Out.ProcVertexBuffer.Num());
					FProcMeshVertex& Vertex = Out.ProcVertexBuffer.AddDefaulted_GetRef();
					Vertex.Position = FVector(Positions.VertexPosition(Index));
					Vertex.Normal = FVector(Vertices.VertexTangentZ(Index));
					Vertex.Tangent = FProcMeshTangent(FVector(Vertices.VertexTangentX(Index)), Vertices.VertexTangentZ(Index).W < 0);
					Vertex.Color = Colors.GetNumVertices() == Positions.GetNumVertices() && Colors.GetVertexData() ? Colors.VertexColor(Index) : FColor::White;
					FVector2D* Channels[] = {&Vertex.UV0, &Vertex.UV1, &Vertex.UV2, &Vertex.UV3};
					for (uint32 Channel = 0; Channel < FMath::Min(Vertices.GetNumTexCoords(), 4u); ++Channel)
					{
						*Channels[Channel] = FVector2D(Vertices.GetVertexUV(Index, Channel));
					}
				}
				Out.ProcIndexBuffer.Add(*Existing);
			}
		}
	}
	return true;
}

static FProcMeshVertex InterpolateRegionVertex(const FProcMeshVertex& A, const FProcMeshVertex& B, double Alpha)
{
	FProcMeshVertex Out = A;
	Out.Position = FMath::Lerp(A.Position, B.Position, Alpha);
	Out.Normal = FMath::Lerp(A.Normal, B.Normal, Alpha).GetSafeNormal();
	Out.Tangent.TangentX = FMath::Lerp(A.Tangent.TangentX, B.Tangent.TangentX, Alpha).GetSafeNormal();
	Out.UV0 = FMath::Lerp(A.UV0, B.UV0, Alpha);
	Out.UV1 = FMath::Lerp(A.UV1, B.UV1, Alpha);
	Out.UV2 = FMath::Lerp(A.UV2, B.UV2, Alpha);
	Out.UV3 = FMath::Lerp(A.UV3, B.UV3, Alpha);
	Out.Color = FMath::Lerp(FLinearColor(A.Color), FLinearColor(B.Color), Alpha).ToFColor(true);
	return Out;
}

void AcDungeonRegionMesh::Clip(const TArray<FProcMeshSection>& Source, const FAcEnvCellRegion& Region, TArray<FProcMeshSection>& OutSections)
{
	OutSections.Reset();
	OutSections.SetNum(Source.Num());
	for (int32 SectionIndex = 0; SectionIndex < Source.Num(); ++SectionIndex)
	{
		TArray<int32> Triangles;
		for (int32 Triangle = 0; Triangle * 3 + 2 < Source[SectionIndex].ProcIndexBuffer.Num(); ++Triangle) { Triangles.Add(Triangle); }
		Clip(Source[SectionIndex], Triangles, Region, OutSections[SectionIndex]);
	}
}

void AcDungeonRegionMesh::Clip(const FProcMeshSection& Section, TConstArrayView<int32> Triangles, const FAcEnvCellRegion& Region,
	FProcMeshSection& Out)
{
	if (Region.Outline.Num() < 3) { return; }
	// A corner the clip keeps is the source's own vertex: share it, as the source does; cut points are new.
	TMap<uint32, uint32> Shared;
	for (const int32 Triangle : Triangles)
	{
		const int32 Index = Triangle * 3;
		TArray<FProcMeshVertex> Polygon;
		TArray<int64> Sources;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			Polygon.Add(Section.ProcVertexBuffer[Section.ProcIndexBuffer[Index + Corner]]);
			Sources.Add(Section.ProcIndexBuffer[Index + Corner]);
		}
		for (int32 Edge = 0; Edge < Region.Outline.Num() && !Polygon.IsEmpty(); ++Edge)
		{
			const FVector2D A = Region.Outline[Edge] * FVector2D(100, -100);
			const FVector2D B = Region.Outline[(Edge + 1) % Region.Outline.Num()] * FVector2D(100, -100);
			const auto Distance = [A, B](const FProcMeshVertex& Vertex)
			{
				return (B.Y - A.Y) * (Vertex.Position.X - A.X) - (B.X - A.X) * (Vertex.Position.Y - A.Y);
			};
			TArray<FProcMeshVertex> Clipped;
			TArray<int64> ClippedSources;
			int32 Previous = Polygon.Num() - 1;
			double PreviousDistance = Distance(Polygon[Previous]);
			for (int32 Current = 0; Current < Polygon.Num(); ++Current)
			{
				const double CurrentDistance = Distance(Polygon[Current]);
				if ((CurrentDistance >= 0) != (PreviousDistance >= 0))
				{
					Clipped.Add(InterpolateRegionVertex(Polygon[Previous], Polygon[Current], PreviousDistance / (PreviousDistance - CurrentDistance)));
					ClippedSources.Add(INDEX_NONE);
				}
				if (CurrentDistance >= 0)
				{
					Clipped.Add(Polygon[Current]);
					ClippedSources.Add(Sources[Current]);
				}
				Previous = Current;
				PreviousDistance = CurrentDistance;
			}
			Polygon = MoveTemp(Clipped);
			Sources = MoveTemp(ClippedSources);
		}
		const auto Emit = [&Out, &Shared, &Polygon, &Sources](int32 Point)
		{
			if (Sources[Point] == INDEX_NONE)
			{
				Out.ProcIndexBuffer.Add(Out.ProcVertexBuffer.Add(Polygon[Point]));
				return;
			}
			const uint32 Source = static_cast<uint32>(Sources[Point]);
			const uint32* Known = Shared.Find(Source);
			Out.ProcIndexBuffer.Add(Known ? *Known : Shared.Add(Source, static_cast<uint32>(Out.ProcVertexBuffer.Add(Polygon[Point]))));
		};
		for (int32 Corner = 1; Corner + 1 < Polygon.Num(); ++Corner)
		{
			if (FVector::CrossProduct(Polygon[Corner].Position - Polygon[0].Position,
				Polygon[Corner + 1].Position - Polygon[0].Position).SizeSquared() < 1e-10) { continue; }
			for (const int32 Point : {0, Corner, Corner + 1}) { Emit(Point); }
		}
	}
}
