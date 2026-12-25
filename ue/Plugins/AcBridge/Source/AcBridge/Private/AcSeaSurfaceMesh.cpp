#include "AcSeaSurfaceMesh.h"

#include "AcUploadedMeshComponent.h"
#include "AcWorldStreamer.h"
#include "AcWaterTerrainGrid.h"
#include "Containers/Map.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/IntPoint.h"
#include "ProceduralMeshComponent.h"

// The two tiles sharing an edge must make the same split decision. Use only its midpoint,
// within the matching 17-texel gutter (25.5 m). The distance field also drives the material.
static bool ShouldSplitSurfEdge(const FVector2D& UV, TConstArrayView<uint8> Proximity, int32 Subdivisions)
{
	constexpr int32 Grid = AcWaterTerrainGrid::WaterTroughScanGridSide;
	constexpr int32 Gutter = AcWaterTerrainGrid::WaterOwnershipGutterTexels;
	constexpr int32 Side = Grid + 2 * Gutter;
	checkSlow(Proximity.Num() == Side * Side);
	const int32 X = FMath::Clamp(FMath::RoundToInt(UV.X * Grid + Gutter - 0.5), 0, Side - 1);
	const int32 Y = FMath::Clamp(FMath::RoundToInt(UV.Y * Grid + Gutter - 0.5), 0, Side - 1);
	const uint8 Shore = Proximity[Y * Side + X];
	// 1.5 m on the rising swell, 75 cm through the break, 37.5 cm around the spilling lip.
	if (Subdivisions == 16)
	{
		return Shore >= 98;
	}
	if (Subdivisions == 32)
	{
		return Shore >= 110 && Shore <= 224;
	}
	return Shore >= 125 && Shore <= 203;
}

void AcSeaSurfaceMesh::Subdivide(TArray<FVector>& InOutPositions, TArray<FVector>& InOutNormals,
	TArray<FVector2D>& InOutUVs, TArray<int32>& InOutTriangles, TConstArrayView<uint8> SurfProximity)
{
	const int32 Limit = SurfProximity.IsEmpty() ? SwellSubdivisions : 64;
	TMap<FIntPoint, int32> Midpoints;
	TArray<int32> Next;
	for (int32 Divisions = 2; Divisions <= Limit; Divisions *= 2)
	{
		const bool bUniform = Divisions <= SwellSubdivisions;
		Midpoints.Reset();
		Midpoints.Reserve(InOutTriangles.Num() / 2);
		Next.Reset(InOutTriangles.Num() * (bUniform ? 4 : 2));
		auto SplitEdge = [&](int32 A, int32 B) -> int32
		{
			const FVector2D UV = (InOutUVs[A] + InOutUVs[B]) * 0.5;
			if (!bUniform && !ShouldSplitSurfEdge(UV, SurfProximity, Divisions))
			{
				return INDEX_NONE;
			}
			const FIntPoint Key(FMath::Min(A, B), FMath::Max(A, B));
			if (const int32* Existing = Midpoints.Find(Key))
			{
				return *Existing;
			}
			const int32 Index = InOutPositions.Add((InOutPositions[A] + InOutPositions[B]) * 0.5);
			InOutUVs.Add(UV);
			InOutNormals.Add((InOutNormals[A] + InOutNormals[B]).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector));
			Midpoints.Add(Key, Index);
			return Index;
		};
		for (int32 Index = 0; Index < InOutTriangles.Num(); Index += 3)
		{
			const int32* Vertex = &InOutTriangles[Index];
			const int32 Mid[3] = {SplitEdge(Vertex[0], Vertex[1]), SplitEdge(Vertex[1], Vertex[2]),
				SplitEdge(Vertex[2], Vertex[0])};
			const int32 Count = (Mid[0] != INDEX_NONE) + (Mid[1] != INDEX_NONE) + (Mid[2] != INDEX_NONE);
			if (Count == 0)
			{
				Next.Append(Vertex, 3);
			}
			else if (Count == 3)
			{
				Next.Append({Vertex[0], Mid[0], Mid[2], Mid[0], Vertex[1], Mid[1],
					Mid[2], Mid[1], Vertex[2], Mid[0], Mid[1], Mid[2]});
			}
			else
			{
				// Rotate until AB is split and CA is whole. Stitch the optional BC split
				// without introducing a T-junction or reversing any triangle.
				const int32 A = Mid[0] != INDEX_NONE && Mid[2] == INDEX_NONE ? 0 :
					(Mid[1] != INDEX_NONE && Mid[0] == INDEX_NONE ? 1 : 2);
				const int32 B = (A + 1) % 3;
				const int32 C = (A + 2) % 3;
				Next.Append({Vertex[A], Mid[A], Vertex[C]});
				if (Count == 1)
				{
					Next.Append({Mid[A], Vertex[B], Vertex[C]});
				}
				else
				{
					Next.Append({Mid[A], Vertex[B], Mid[B], Mid[A], Mid[B], Vertex[C]});
				}
			}
		}
		Swap(InOutTriangles, Next);
		if (Midpoints.IsEmpty())
		{
			break;
		}
	}
}

// A stationary strip of launch sites follows the 12 m contour. Each site has
// four coincident corners. Only the vertex shader moves them, so streaming
// and hiding the water also streams and hides its spray, without a tick.
void AcSeaSurfaceMesh::BuildSpraySection(const FProcMeshSection& Water, TConstArrayView<uint8> SurfProximity,
	FProcMeshSection& OutSection)
{
	OutSection.Reset();
	constexpr int32 Grid = AcWaterTerrainGrid::WaterTroughScanGridSide;
	constexpr int32 Gutter = AcWaterTerrainGrid::WaterOwnershipGutterTexels;
	constexpr int32 Side = Grid + 2 * Gutter;
	if (SurfProximity.Num() != Side * Side)
	{
		return;
	}
	for (const FProcMeshVertex& Vertex : Water.ProcVertexBuffer)
	{
		// Half-open UVs keep shared tile edges from emitting twice.
		const FVector2D& UV = Vertex.UV0;
		if (UV.X < 0.0 || UV.Y < 0.0 || UV.X >= 1.0 || UV.Y >= 1.0)
		{
			continue;
		}
		const FVector2D Texel = UV * Grid + FVector2D(Gutter, Gutter);
		const int32 Index = FMath::FloorToInt(Texel.Y) * Side + FMath::FloorToInt(Texel.X);
		// G = 170 at 12 m. A one-texel strip gives about ten sites per
		// metre on the refined mesh, even on diagonal stretches of beach.
		if (FMath::Abs(static_cast<int32>(SurfProximity[Index]) - 170) > 5)
		{
			continue;
		}
		const FVector2D Gradient(SurfProximity[Index + 2] - SurfProximity[Index - 2],
			SurfProximity[Index - 2 * Side] - SurfProximity[Index + 2 * Side]);
		if (Gradient.IsNearlyZero())
		{
			continue;
		}
		const uint32 First = static_cast<uint32>(OutSection.ProcVertexBuffer.Num());
		FProcMeshVertex Site;
		Site.Position = Vertex.Position;
		Site.UV1 = Texel / Side;
		Site.UV2 = Gradient.GetSafeNormal();
		for (int32 Corner = 0; Corner < 4; ++Corner)
		{
			Site.UV0 = FVector2D(Corner & 1, Corner >> 1);
			OutSection.ProcVertexBuffer.Add(Site);
		}
		OutSection.ProcIndexBuffer.Append({First, First + 1, First + 2, First + 2, First + 1, First + 3});
		OutSection.SectionLocalBox += Site.Position;
	}
	if (!OutSection.ProcVertexBuffer.IsEmpty())
	{
		OutSection.SectionLocalBox = OutSection.SectionLocalBox.ExpandBy(FVector(950.0, 950.0, 400.0));
	}
}

void AcSeaSurfaceMesh::PadWaveBounds(FProcMeshSection& Water)
{
	Water.SectionLocalBox = Water.SectionLocalBox.ExpandBy(FVector(0.0, 0.0, WaveBoundsPadCm));
}

void AcSeaSurfaceMesh::AddSpray(
	UAcUploadedMeshComponent& Mesh, UMaterialInstanceDynamic& Surface, const FProcMeshSection& Spray)
{
	if (Spray.ProcVertexBuffer.IsEmpty() || Surface.K2_GetScalarParameterValue(TEXT("WaterQuality")) < 1.5f ||
		Surface.K2_GetScalarParameterValue(TEXT("WaterFoamClassGate")) <= 0.0f)
	{
		return;
	}
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/Water/M_AcBreakerSpray.M_AcBreakerSpray"));
	if (!Material)
	{
		return;
	}
	if (UMaterialInstanceDynamic* Instance = UMaterialInstanceDynamic::Create(Material, &Mesh))
	{
		for (const FName Name : {FName(TEXT("WaterShoreDistance")),
			FName(TEXT("WaterCoverageValidity")), FName(TEXT("WaterSeaExposure"))})
		{
			Instance->SetTextureParameterValue(Name, Surface.K2_GetTextureParameterValue(Name));
		}
		Mesh.SetMaterial(1, Instance);
		Mesh.SetSection(1, Spray);
	}
}
