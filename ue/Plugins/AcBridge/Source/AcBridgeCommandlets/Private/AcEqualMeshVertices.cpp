#include "AcEqualMeshVertices.h"

#include "Engine/StaticMesh.h"
#include "PackedNormal.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshCompiler.h"
#include "StaticMeshResources.h"

// Fewer vertices than this share of the mesh's are not worth storing its reduced levels.
static constexpr double MinimumGain = 0.05;

namespace
{
	/** What the vertex buffers hold for one vertex, as bits. */
	using FVertexBits = TArray<uint32, TInlineAllocator<16>>;
}

static void AddBits(FVertexBits& Bits, float Value)
{
	Bits.Add(BitCast<uint32>(Value));
}

static FVertexBits ReadVertex(const FStaticMeshLODResources& Level, uint32 Vertex)
{
	const FStaticMeshVertexBuffer& Attributes = Level.VertexBuffers.StaticMeshVertexBuffer;
	const FColorVertexBuffer& Colors = Level.VertexBuffers.ColorVertexBuffer;
	FVertexBits Bits;
	const FVector3f& Position = Level.VertexBuffers.PositionVertexBuffer.VertexPosition(Vertex);
	for (const FVector4f& Value : {FVector4f(Position), Attributes.VertexTangentX(Vertex), Attributes.VertexTangentZ(Vertex)})
	{
		AddBits(Bits, Value.X);
		AddBits(Bits, Value.Y);
		AddBits(Bits, Value.Z);
		AddBits(Bits, Value.W);
	}
	Bits.Add(Colors.GetNumVertices() > 0 ? Colors.VertexColor(Vertex).DWColor() : 0);
	for (uint32 Channel = 0; Channel < Attributes.GetNumTexCoords(); ++Channel)
	{
		const FVector2f UV = Attributes.GetVertexUV(Vertex, Channel);
		AddBits(Bits, UV.X);
		AddBits(Bits, UV.Y);
	}
	return Bits;
}

/**
 * A unit vector that packs to Packed's bytes. The build normalizes what it is given, and the bytes themselves are not quite
 * unit length: normalized, about one in a hundred would round to a neighbor. Searches between the nearest and the farthest
 * point of the bytes' cell, which lie on either side of the unit sphere since Packed came from a unit vector.
 */
static bool FindUnitVector(const FVector3f& Packed, FVector3f& OutUnit)
{
	static constexpr float HalfCell = 0.4999f / MAX_int8;
	static constexpr int32 Steps = 24;
	FVector3f Near{FVector3f::ZeroVector};
	FVector3f Far{FVector3f::ZeroVector};
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		const float Side = Packed[Axis] < 0.0f ? -1.0f : 1.0f;
		Near[Axis] = Side * FMath::Max(FMath::Abs(Packed[Axis]) - HalfCell, 0.0f);
		Far[Axis] = Side * (FMath::Abs(Packed[Axis]) + HalfCell);
	}
	for (int32 Step = 0; Step < Steps; ++Step)
	{
		const FVector3f Middle = (Near + Far) * 0.5f;
		(Middle.SizeSquared() < 1.0f ? Near : Far) = Middle;
	}
	OutUnit = Near.GetSafeNormal();
	return FPackedNormal(OutUnit) == FPackedNormal(Packed);
}

/**
 * The builder also merges vertices whose UVs are within a thousandth, which would move one of them. Give a vertex that differs
 * from Others only in its UVs a normal the builder tells apart from theirs, though it packs to the same bytes.
 */
static bool FindDistinctNormal(const TArray<FVector3f>& Others, FVector3f& InOutNormal)
{
	static constexpr float Nudge = 0.00005f;
	static constexpr int32 MaxNudges = 20;
	const FVector3f Normal = InOutNormal;
	for (int32 Step = 0; Step <= MaxNudges; ++Step)
	{
		for (const FVector3f& Axis : {FVector3f(FVector3f::XAxisVector), FVector3f(FVector3f::YAxisVector), FVector3f(FVector3f::ZAxisVector)})
		{
			for (const float Side : {1.0f, -1.0f})
			{
				InOutNormal = (Normal + Axis * (Side * Nudge * Step)).GetSafeNormal();
				if (FPackedNormal(InOutNormal) == FPackedNormal(Normal) && !Others.ContainsByPredicate([&InOutNormal](const FVector3f& Other)
					{ return InOutNormal.Equals(Other, 1.5f * THRESH_NORMALS_ARE_SAME); }))
				{
					return true;
				}
			}
		}
	}
	return false;
}

/** The vertices of a level that differ, or none when it cannot be written back as it is drawn. */
static int32 CountDistinct(const UStaticMesh& Mesh, int32 Level)
{
	const FStaticMeshLODResources& Drawn = Mesh.GetRenderData()->LODResources[Level];
	const FStaticMeshVertexBuffer& Attributes = Drawn.VertexBuffers.StaticMeshVertexBuffer;
	const FMeshBuildSettings& Settings = Mesh.GetSourceModel(Level).BuildSettings;
	if (Attributes.GetUseHighPrecisionTangentBasis() || Settings.bUseHighPrecisionTangentBasis || Settings.bGenerateLightmapUVs ||
		!Settings.BuildScale3D.Equals(FVector::OneVector, 0.0))
	{
		return 0;
	}
	TSet<FVertexBits> Distinct;
	for (uint32 Vertex = 0; Vertex < static_cast<uint32>(Drawn.GetNumVertices()); ++Vertex)
	{
		Distinct.Add(ReadVertex(Drawn, Vertex));
	}
	return Distinct.Num();
}

/** The level's triangles with values that pack to the bytes its vertex buffers hold. Returns false when a vertex has none. */
static bool DescribeLevel(const UStaticMesh& Mesh, int32 Level, FMeshDescription& OutDescription)
{
	const FStaticMeshLODResources& Drawn = Mesh.GetRenderData()->LODResources[Level];
	const FStaticMeshVertexBuffer& Buffer = Drawn.VertexBuffers.StaticMeshVertexBuffer;
	const FColorVertexBuffer& ColorBuffer = Drawn.VertexBuffers.ColorVertexBuffer;
	TArray<uint32> Indices;
	Drawn.IndexBuffer.GetCopy(Indices);

	TArray<FVector3f> UnitNormals;
	TArray<FVector3f> UnitTangents;
	TMap<FVertexBits, FVector3f> NormalOf;
	TMap<FVertexBits, TArray<FVector3f>> NormalsBesideUVs;
	for (uint32 Vertex = 0; Vertex < static_cast<uint32>(Drawn.GetNumVertices()); ++Vertex)
	{
		FVector3f& Normal = UnitNormals.AddZeroed_GetRef();
		if (!FindUnitVector(FVector3f(Buffer.VertexTangentX(Vertex)), UnitTangents.AddZeroed_GetRef()) ||
			!FindUnitVector(FVector3f(Buffer.VertexTangentZ(Vertex)), Normal))
		{
			return false;
		}
		const FVertexBits Bits = ReadVertex(Drawn, Vertex);
		if (const FVector3f* Known = NormalOf.Find(Bits))
		{
			Normal = *Known;
			continue;
		}
		FVertexBits BesideUVs = Bits;
		BesideUVs.SetNum(Bits.Num() - 2 * Buffer.GetNumTexCoords());
		TArray<FVector3f>& Others = NormalsBesideUVs.FindOrAdd(MoveTemp(BesideUVs));
		if (!FindDistinctNormal(Others, Normal))
		{
			return false;
		}
		Others.Add(Normal);
		NormalOf.Add(Bits, Normal);
	}

	FMeshDescription& Description = OutDescription;
	FStaticMeshAttributes Attributes(Description);
	Attributes.Register();
	const TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
	const TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
	const TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
	const TVertexInstanceAttributesRef<float> Signs = Attributes.GetVertexInstanceBinormalSigns();
	const TVertexInstanceAttributesRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();
	const TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
	UVs.SetNumChannels(Buffer.GetNumTexCoords());

	TMap<FVector3f, FVertexID> VertexAt;
	for (const FStaticMeshSection& Section : Drawn.Sections)
	{
		const FPolygonGroupID Group = Description.CreatePolygonGroup();
		const TArray<FStaticMaterial>& Slots = Mesh.GetStaticMaterials();
		Attributes.GetPolygonGroupMaterialSlotNames()[Group] = Slots.IsValidIndex(Section.MaterialIndex)
			? Slots[Section.MaterialIndex].ImportedMaterialSlotName : NAME_None;
		for (uint32 First = Section.FirstIndex; First < Section.FirstIndex + 3 * Section.NumTriangles; First += 3)
		{
			TArray<FVertexInstanceID, TInlineAllocator<3>> Corners;
			for (uint32 Index = First; Index < First + 3; ++Index)
			{
				const uint32 Vertex = Indices[Index];
				const FVector3f& Position = Drawn.VertexBuffers.PositionVertexBuffer.VertexPosition(Vertex);
				FVertexID* Place = VertexAt.Find(Position);
				if (!Place)
				{
					Place = &VertexAt.Add(Position, Description.CreateVertex());
					Positions[*Place] = Position;
				}
				const FVertexInstanceID Corner = Corners.Add_GetRef(Description.CreateVertexInstance(*Place));
				Normals[Corner] = UnitNormals[Vertex];
				Tangents[Corner] = UnitTangents[Vertex];
				Signs[Corner] = Buffer.VertexTangentZ(Vertex).W < 0.0f ? -1.0f : 1.0f;
				Colors[Corner] = FVector4f(FLinearColor(ColorBuffer.GetNumVertices() > 0 ? ColorBuffer.VertexColor(Vertex) : FColor::White));
				for (uint32 Channel = 0; Channel < Buffer.GetNumTexCoords(); ++Channel)
				{
					UVs.Set(Corner, Channel, Buffer.GetVertexUV(Vertex, Channel));
				}
			}
			Description.CreateTriangle(Group, Corners);
		}
	}
	return true;
}

bool AcEqualMeshVertices::Merge(UStaticMesh& Mesh)
{
	const FStaticMeshRenderData* Render = Mesh.GetRenderData();
	if (!Render || Render->LODResources.Num() != Mesh.GetNumSourceModels() || Mesh.GetNaniteSettings().bEnabled)
	{
		return false;
	}
	int64 Built = 0;
	int64 Distinct = 0;
	for (int32 Level = 0; Level < Mesh.GetNumSourceModels(); ++Level)
	{
		const int32 Kept = CountDistinct(Mesh, Level);
		if (Kept == 0)
		{
			return false;
		}
		Built += Render->LODResources[Level].GetNumVertices();
		Distinct += Kept;
	}
	if (Built - Distinct < MinimumGain * Built)
	{
		return false;
	}

	TArray<FMeshDescription> Levels;
	for (int32 Level = 0; Level < Mesh.GetNumSourceModels(); ++Level)
	{
		if (!DescribeLevel(Mesh, Level, Levels.AddDefaulted_GetRef()))
		{
			return false;
		}
	}
	for (int32 Level = 0; Level < Levels.Num(); ++Level)
	{
		FStaticMeshSourceModel& Source = Mesh.GetSourceModel(Level);
		Source.BuildSettings.bRecomputeNormals = false;
		Source.BuildSettings.bRecomputeTangents = false;
		Source.ReductionSettings.PercentTriangles = 1.0f;
		Source.ReductionSettings.PercentVertices = 1.0f;
		Source.ReductionSettings.MaxDeviation = 0.0f;
		Source.ReductionSettings.BaseLODModel = Level;
		Mesh.CreateMeshDescription(Level, MoveTemp(Levels[Level]));
		Mesh.CommitMeshDescription(Level);
	}
	Mesh.PostEditChange();
	FStaticMeshCompilingManager::Get().FinishCompilation({&Mesh});
	return true;
}
