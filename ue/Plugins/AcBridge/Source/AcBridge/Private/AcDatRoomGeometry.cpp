#include "AcDatRoomGeometry.h"

#include "AcCore/AcPhysicsDat.h"
#include "AcEnvCellPatch.h"
#include "AcRuntimeStaticMesh.h"
#include "Math/Box.h"

static FVector AcPoint(const AcCore::FDatVector& Point)
{
	return FVector(Point.X, Point.Y, Point.Z);
}

static FVector3f MeshVector(const FVector& Vector, float Scale)
{
	return FVector3f(Vector.X * Scale, -Vector.Y * Scale, Vector.Z * Scale);
}

static bool ReadOutline(const std::map<uint16_t, AcCore::FDatVector>& Vertices, const AcCore::FDatPolygon& Polygon,
	TArray<FVector>& OutPoints, FVector& OutNormal)
{
	OutPoints.Reset();
	OutNormal = FVector::ZeroVector;
	for (int16 Index : Polygon.VertexIds)
	{
		const auto Vertex = Vertices.find(static_cast<uint16>(Index));
		if (Vertex == Vertices.end())
		{
			return false;
		}
		const FVector Point = AcPoint(Vertex->second);
		if (Point.ContainsNaN())
		{
			return false;
		}
		OutPoints.Add(Point);
	}
	for (int32 Index = 1; Index + 1 < OutPoints.Num(); ++Index)
	{
		OutNormal += FVector::CrossProduct(OutPoints[Index] - OutPoints[0], OutPoints[Index + 1] - OutPoints[0]);
	}
	OutNormal = OutNormal.GetSafeNormal();
	return !OutNormal.IsNearlyZero();
}

static void AppendMeshFace(const AcCore::FDatCellDrawing& Drawing, const AcCore::FDatPolygon& Polygon,
	const std::vector<uint8>& UvIndices, const TArray<FVector>& Points, const FVector& Normal,
	bool bBackFace, FAcRuntimeStaticMeshData& OutMesh, TArray<uint32>& OutIndices,
	const FTransform* Part = nullptr)
{
	const uint32 First = OutMesh.Vertices.Num();
	for (int32 Corner = 0; Corner < Points.Num(); ++Corner)
	{
		FVector3f VertexNormal = MeshVector(Normal, 1.0f);
		FVector2f Uv = FVector2f::ZeroVector;
		const auto Vertex = Drawing.Vertices.find(static_cast<uint16>(Polygon.VertexIds[Corner]));
		if (Vertex != Drawing.Vertices.end())
		{
			const FVector Authored = AcPoint(Vertex->second.Normal).GetSafeNormal();
			if (!Authored.ContainsNaN() && !Authored.IsNearlyZero())
			{
				VertexNormal = MeshVector(Authored, bBackFace ? -1.0f : 1.0f);
			}
			const size_t UvIndex = static_cast<size_t>(Corner) < UvIndices.size() ? UvIndices[Corner] : 0;
			if (UvIndex < Vertex->second.Uvs.size())
			{
				const std::array<float, 2>& Value = Vertex->second.Uvs[UvIndex];
				if (FMath::IsFinite(Value[0]) && FMath::IsFinite(Value[1]))
				{
					Uv = FVector2f(Value[0], Value[1]);
				}
			}
		}
		FVector3f Position = MeshVector(Points[Corner], 100.0f);
		if (Part)
		{
			Position = FVector3f(Part->TransformPosition(FVector(Position)));
			const FVector NormalInPart = FVector(VertexNormal) / Part->GetScale3D();
			VertexNormal = FVector3f(Part->TransformVectorNoScale(NormalInPart).GetSafeNormal());
		}
		OutMesh.Vertices.Add({Position, VertexNormal, Uv});
	}
	// Mirroring AC Y and Unreal's reversed cross product cancel, as in the installed mesh export.
	const bool bReverse = bBackFace != (Part && Part->GetDeterminant() < 0.0);
	for (uint32 Fan = 1; Fan + 1 < static_cast<uint32>(Points.Num()); ++Fan)
	{
		OutIndices.Add(First);
		OutIndices.Add(First + Fan + (bReverse ? 1 : 0));
		OutIndices.Add(First + Fan + (bReverse ? 0 : 1));
	}
}

static void AppendMapFace(uint16 Slot, const TArray<FVector>& Points, const FVector& Normal,
	bool bBackFace, TArray<FAcEnvCellPatch>& OutPatches)
{
	const FVector Along = AcEnvCellPatch::Along(Normal);
	const FVector Across = FVector::CrossProduct(Normal, Along);
	// The DAT draws concave outlines as fans as well. Keep each map patch convex.
	for (int32 Fan = 1; Fan + 1 < Points.Num(); ++Fan)
	{
		const FVector& Second = Points[Fan + (bBackFace ? 1 : 0)];
		const FVector& Third = Points[Fan + (bBackFace ? 0 : 1)];
		if (FVector::DotProduct(FVector::CrossProduct(Second - Points[0], Third - Points[0]), Normal) <= UE_SMALL_NUMBER)
		{
			continue;
		}
		FAcEnvCellPatch& Patch = OutPatches.AddDefaulted_GetRef();
		Patch.Slot = Slot;
		Patch.Normal = Normal;
		Patch.Distance = FVector::DotProduct(Normal, Points[0]);
		for (const FVector& Point : {Points[0], Second, Third})
		{
			Patch.Outline.Emplace(FVector::DotProduct(Point, Along), FVector::DotProduct(Point, Across));
		}
	}
}

void AcDatRoom::FillGeometry(const AcCore::FDatCellStruct& Shape, FAcEnvCell& OutCell, FAcRuntimeStaticMeshData* OutMesh)
{
	OutCell.Patches.Reset();
	TMap<uint32, TArray<uint32>> Sections;
	for (const auto& [Id, Polygon] : Shape.Polygons)
	{
		TArray<FVector> Points;
		FVector Normal = FVector::ZeroVector;
		if (!ReadOutline(Shape.Vertices, Polygon, Points, Normal))
		{
			continue;
		}
		for (FAcEnvCellPortal& Portal : OutCell.Portals)
		{
			if (Portal.PolygonId != Id)
			{
				continue;
			}
			const FBox Bounds(Points);
			Portal.bHasBounds = true;
			Portal.Min = Bounds.Min;
			Portal.Max = Bounds.Max;
			Portal.bHasPlane = true;
			Portal.PlaneNormal = Normal;
			Portal.PlaneDistance = FVector::DotProduct(Normal, Points[0]);
		}
		const bool bFront = (Polygon.Stippling & 4) == 0;
		const bool bBack = Polygon.Sides == 1 ? bFront :
			Polygon.Sides == 2 && (Polygon.Stippling & 8) == 0 && Polygon.NegativeSurface >= 0;
		const auto Append = [&](int16 Slot, bool bBackFace)
		{
			if (!OutCell.Surfaces.IsValidIndex(Slot))
			{
				return;
			}
			const FVector Facing = bBackFace ? -Normal : Normal;
			AppendMapFace(Slot, Points, Facing, bBackFace, OutCell.Patches);
			if (OutMesh && Shape.Drawing)
			{
				const auto Uvs = Shape.Drawing->Polygons.find(Id);
				if (Uvs != Shape.Drawing->Polygons.end())
				{
					const AcCore::FDatPolygonUvs& Streams = Uvs->second;
					const uint32 Surface = OutCell.Surfaces[Slot];
					AppendMeshFace(*Shape.Drawing, Polygon, bBackFace && Polygon.Sides == 2
						? Streams.Negative : Streams.Positive, Points, Facing, bBackFace,
						*OutMesh, Sections.FindOrAdd(Surface));
				}
			}
		};
		if (bFront)
		{
			Append(Polygon.PositiveSurface, false);
		}
		if (bBack)
		{
			Append(Polygon.NegativeSurface, true);
		}
	}
	if (OutMesh)
	{
		AcDatMeshGeometry::FinishSections(Sections, *OutMesh);
	}
}

void AcDatMeshGeometry::AppendGfxObj(const AcCore::FDatGfxObjDrawing& GfxObj, const AcCore::FDatGfxObjSurfaceData& Surfaces,
	const FTransform& Transform, FAcRuntimeStaticMeshData& OutMesh, FSections& OutSections)
{
	for (const auto& [Id, Polygon] : GfxObj.Polygons)
	{
		TArray<FVector> Points;
		FVector Normal = FVector::ZeroVector;
		const auto Uvs = Surfaces.Drawing.Polygons.find(Id);
		if (Uvs == Surfaces.Drawing.Polygons.end() || !ReadOutline(GfxObj.Vertices, Polygon, Points, Normal))
		{
			continue;
		}
		auto Append = [&](int16 Slot, bool bBackFace, const std::vector<uint8>& Indices)
		{
			if (Slot >= 0 && static_cast<size_t>(Slot) < Surfaces.Surfaces.size())
			{
				AppendMeshFace(Surfaces.Drawing, Polygon, Indices, Points, bBackFace ? -Normal : Normal,
					bBackFace, OutMesh, OutSections.FindOrAdd(Surfaces.Surfaces[Slot]), &Transform);
			}
		};
		const bool bFront = (Polygon.Stippling & 4) == 0;
		if (bFront)
		{
			Append(Polygon.PositiveSurface, false, Uvs->second.Positive);
		}
		if (Polygon.Sides == 1 ? bFront : Polygon.Sides == 2 && (Polygon.Stippling & 8) == 0)
		{
			Append(Polygon.NegativeSurface, true, Polygon.Sides == 2 ? Uvs->second.Negative : Uvs->second.Positive);
		}
	}
}

void AcDatMeshGeometry::FinishSections(FSections& Sections, FAcRuntimeStaticMeshData& OutMesh)
{
	Sections.KeySort(TLess<uint32>());
	for (const TPair<uint32, TArray<uint32>>& Section : Sections)
	{
		OutMesh.Sections.Add({Section.Key, static_cast<uint32>(OutMesh.Indices.Num()), static_cast<uint32>(Section.Value.Num())});
		OutMesh.Indices.Append(Section.Value);
	}
}
