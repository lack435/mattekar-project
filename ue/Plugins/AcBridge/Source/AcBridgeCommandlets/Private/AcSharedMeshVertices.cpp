#include "AcSharedMeshVertices.h"
#include "AcEqualMeshVertices.h"
#include "AcRenditionCommandletLog.h"

#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionVertexTangentWS.h"
#include "Materials/MaterialInterface.h"
#include "PackedNormal.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshCompiler.h"
#include "StaticMeshOperations.h"
#include "StaticMeshResources.h"

// A finish's charts are private when the UVs alone multiply its unique corners this much (an ordinary unwrap's seams stay
// under 1.3), or when nearly every corner is unique with them and some would not be without (many small flat pieces).
static constexpr double PrivateRatio = 1.5;
static constexpr double PrivateCorners = 0.9;
static constexpr double PrivateGain = 1.05;
// A level that would lose fewer vertices than this share of its corners is not worth a new set of tangents.
static constexpr double LevelGain = 0.01;
// surface_weather_graph.py: the damp-cloth gate opens above this porosity.
static constexpr float PorousThreshold = 0.78f;
// How much further a face must turn toward the next axis before it changes projection. Faces at exactly 45 degrees are
// common in these buildings; without a margin, rounding would scatter one flat wall over two projections.
static constexpr double AxisMargin = 1.2;
// How far a shared tangent may turn the shaded normal: the vertex format alone moves it by up to 0.6.
static const float ShadingTolerance = FMath::Cos(FMath::DegreesToRadians(1.0f));

namespace
{
	/** What a finish needs from the vertices it is drawn with. */
	struct FFinishUse
	{
		bool bReadsUVs = true;
		bool bNeedsTangents = true;
		bool bPorous = false;
		int32 HighestUVChannel = INDEX_NONE;

		bool IsPlain() const { return !bReadsUVs && !bNeedsTangents; }
	};

	struct FCornerKey
	{
		FVector3f Position = FVector3f::ZeroVector;
		uint32 Normal = 0;
		uint32 Color = 0;
		int32 Section = 0;
		FVector2f UV = FVector2f::ZeroVector;
		uint32 Tangent = 0;

		bool operator==(const FCornerKey& Other) const
		{
			return Position == Other.Position && Normal == Other.Normal && Color == Other.Color &&
				Section == Other.Section && UV == Other.UV && Tangent == Other.Tangent;
		}
		friend uint32 GetTypeHash(const FCornerKey& Key)
		{
			uint32 Hash = HashCombineFast(GetTypeHash(Key.Position), Key.Normal);
			Hash = HashCombineFast(HashCombineFast(Hash, Key.Color), GetTypeHash(Key.Section));
			return HashCombineFast(HashCombineFast(Hash, GetTypeHash(Key.UV)), Key.Tangent);
		}
	};

	/** What sharing gives one corner. */
	struct FSharedCorner
	{
		FVertexInstanceID ID;
		int32 Section = 0;
		FVector3f Normal = FVector3f::ZeroVector;
		FVector3f Tangent = FVector3f::ZeroVector;
		float Sign = 1.0f;
		FVector2f UV = FVector2f::ZeroVector;
	};
}

/** The weather stage's Customs that take UV0. Any continuous metric UV serves them; ShareVertices leaves them one. */
static bool IsWeatherBreakup(const UMaterialExpression& Expression)
{
	const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(&Expression);
	return Custom && (Custom->Description == TEXT("Stable porous damp-cloth breakup") ||
		Custom->Description == TEXT("Sparse stable damp-cloth water beads") ||
		Custom->Description == TEXT("Stable granular snow breakup"));
}

/** Reads the finish's graph; anything it cannot place counts as a use. */
static FFinishUse ReadFinish(const UMaterialInterface* Finish)
{
	FFinishUse Use;
	const UMaterial* Material = Finish ? Finish->GetMaterial() : nullptr;
	if (!Material)
	{
		return Use;
	}
	Use.bReadsUVs = false;
	Use.bNeedsTangents = Material->bTangentSpaceNormal && Material->GetEditorOnlyData()->Normal.IsConnected();
	TArray<UMaterialExpression*> Expressions;
	Material->GetAllExpressionsInMaterialAndFunctionsOfType(Expressions);
	for (UMaterialExpression* Expression : Expressions)
	{
		if (const UMaterialExpressionTextureCoordinate* Coordinate = Cast<UMaterialExpressionTextureCoordinate>(Expression))
		{
			Use.HighestUVChannel = FMath::Max(Use.HighestUVChannel, Coordinate->CoordinateIndex);
			continue;
		}
		if (const UMaterialExpressionTextureSample* Sample = Cast<UMaterialExpressionTextureSample>(Expression);
			Sample && !Sample->Coordinates.IsConnected() && !Sample->IsA<UMaterialExpressionTextureObjectParameter>())
		{
			Use.bReadsUVs = true;
			Use.HighestUVChannel = FMath::Max<int32>(Use.HighestUVChannel, Sample->ConstCoordinate);
		}
		if (const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expression))
		{
			if (Custom->Code.Contains(TEXT("TexCoords")))
			{
				Use.bReadsUVs = true;
				Use.HighestUVChannel = MAX_STATIC_TEXCOORDS;
			}
			Use.bNeedsTangents |= Custom->Code.Contains(TEXT("TangentToWorld"));
		}
		Use.bNeedsTangents |= Expression->IsA<UMaterialExpressionVertexTangentWS>();
		// Nodes that fall back to UV0 when their coordinate is left open.
		const FString Class = Expression->GetClass()->GetName();
		if (Class.Contains(TEXT("Panner")) || Class.Contains(TEXT("Rotator")) || Class.Contains(TEXT("BumpOffset")))
		{
			const FExpressionInput* Coordinate = Expression->GetInput(0);
			Use.bReadsUVs |= !Coordinate || !Coordinate->IsConnected();
		}
		if (!IsWeatherBreakup(*Expression))
		{
			for (FExpressionInputIterator Input(Expression); Input; ++Input)
			{
				Use.bReadsUVs |= Input->Expression && Input->Expression->IsA<UMaterialExpressionTextureCoordinate>();
			}
		}
	}
	float Porosity = 0.0f;
	Use.bPorous = Finish->GetScalarParameterValue(FName(TEXT("SurfacePorosity")), Porosity) && Porosity > PorousThreshold;
	return Use;
}

/** The tangent a normal implies: smooth over every direction but straight down (Duff et al. 2017, one branch). */
static FVector3f TangentOf(const FVector3f& Normal)
{
	if (Normal.Z < -0.9999f)
	{
		return FVector3f(1.0f, 0.0f, 0.0f);
	}
	const float A = -1.0f / (1.0f + Normal.Z);
	return FVector3f(1.0f + Normal.X * Normal.X * A, Normal.X * Normal.Y * A, -Normal.X).GetSafeNormal();
}

/**
 * The world normal a finish shades with after the weather stage takes it to tangent space and back. The interpolated basis
 * is not orthonormal, so where normals bend within a triangle the result depends on the tangents.
 */
static FVector3f ShadedNormal(const FVector3f& Weights, const FVector3f (&Normals)[3], const FVector3f (&Tangents)[3],
	float Sign, const FVector3f& World)
{
	const FVector3f Normal = Normals[0] * Weights.X + Normals[1] * Weights.Y + Normals[2] * Weights.Z;
	const FVector3f Tangent = Tangents[0] * Weights.X + Tangents[1] * Weights.Y + Tangents[2] * Weights.Z;
	const FVector3f Binormal = FVector3f::CrossProduct(Normal, Tangent) * Sign;
	return (Tangent * World.Dot(Tangent) + Binormal * World.Dot(Binormal) + Normal * World.Dot(Normal)).GetSafeNormal();
}

/** Whether the triangle shades the same with either set of tangents, straight on and with a detail normal's tilt. */
static bool ShadesAlike(const FVector3f (&Normals)[3], const FVector3f (&Before)[3], float SignBefore, const FVector3f (&After)[3])
{
	static const FVector3f Samples[] = {FVector3f(1.0f / 3.0f), FVector3f(0.6f, 0.2f, 0.2f), FVector3f(0.2f, 0.6f, 0.2f),
		FVector3f(0.2f, 0.2f, 0.6f), FVector3f(0.5f, 0.5f, 0.0f), FVector3f(0.0f, 0.5f, 0.5f), FVector3f(0.5f, 0.0f, 0.5f)};
	static constexpr float DetailTilt = 0.27f;
	for (const FVector3f& Weights : Samples)
	{
		const FVector3f Normal = (Normals[0] * Weights.X + Normals[1] * Weights.Y + Normals[2] * Weights.Z).GetSafeNormal();
		const FVector3f Across = TangentOf(Normal);
		for (const FVector3f& Tilt : {FVector3f(FVector3f::ZeroVector), Across, FVector3f::CrossProduct(Normal, Across)})
		{
			const FVector3f World = (Normal + Tilt * DetailTilt).GetSafeNormal();
			if (ShadedNormal(Weights, Normals, Before, SignBefore, World).Dot(
				ShadedNormal(Weights, Normals, After, 1.0f, World)) < ShadingTolerance)
			{
				return false;
			}
		}
	}
	return true;
}

/** Metres in the plane the face is closest to. */
static FVector2f ProjectMetric(const FVector3f& Position, const FVector3f& FaceNormal)
{
	const double X = FMath::Abs(FaceNormal.X), Y = FMath::Abs(FaceNormal.Y), Z = FMath::Abs(FaceNormal.Z);
	const FVector3f Metres = Position * 0.01f;
	if (Z > AxisMargin * FMath::Max(X, Y))
	{
		return FVector2f(Metres.X, Metres.Y);
	}
	return Y > AxisMargin * X ? FVector2f(Metres.X, Metres.Z) : FVector2f(Metres.Y, Metres.Z);
}

/**
 * Metres seen along a slant: one projection for every face, so it splits no vertex, and only a face along the slant itself
 * sees a line. The snow grain reads UV0 on a moving object (SurfaceSnowWorldProjection 0), where a constant would be one texel.
 */
static FVector2f ProjectSlanted(const FVector3f& Position)
{
	return FVector2f(Position.X + 0.5f * Position.Z, Position.Y + 0.7f * Position.Z) * 0.01f;
}

/** bTangentsRebuilt: this level, or one reduced from it, recomputes its tangents from the UVs. */
static bool SharesLevel(UStaticMesh& Mesh, int32 Level, bool bTangentsRebuilt, const TArray<FFinishUse>& Finishes,
	TSet<int32>& OutSlots, FString& OutReport)
{
	FMeshBuildSettings& Settings = Mesh.GetSourceModel(Level).BuildSettings;
	FMeshDescription* Description = Mesh.GetMeshDescription(Level);
	if (!Description || Settings.bRecomputeNormals)
	{
		return false;
	}
	FStaticMeshAttributes Attributes(*Description);
	const TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
	const TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
	const TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
	const TVertexInstanceAttributesRef<float> Signs = Attributes.GetVertexInstanceBinormalSigns();
	const TVertexInstanceAttributesConstRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();
	const TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
	const bool bSpareChannels = UVs.GetNumChannels() > 1;
	if (bSpareChannels && Finishes.ContainsByPredicate([](const FFinishUse& Use) { return Use.HighestUVChannel > 0; }))
	{
		return false;
	}

	// The builder numbers sections by polygon group.
	TMap<FPolygonGroupID, int32> SectionOf;
	TArray<int32> SlotOf;
	for (const FPolygonGroupID Group : Description->PolygonGroups().GetElementIDs())
	{
		SectionOf.Add(Group, SlotOf.Num());
		SlotOf.Add(Mesh.GetSectionInfoMap().Get(Level, SlotOf.Num()).MaterialIndex);
	}
	const auto IsPlain = [&Finishes, &SlotOf](int32 Section)
	{
		return Finishes.IsValidIndex(SlotOf[Section]) && Finishes[SlotOf[Section]].IsPlain();
	};
	const auto KeyOf = [&](FVertexInstanceID Corner, int32 Section)
	{
		FCornerKey Key;
		Key.Position = Positions[Description->GetVertexInstanceVertex(Corner)];
		Key.Normal = FPackedNormal(Normals[Corner]).Vector.Packed;
		Key.Color = FLinearColor(Colors[Corner]).ToFColor(true).DWColor();
		Key.Section = Section;
		return Key;
	};

	TArray<TSet<FCornerKey>> WithUVs, WithoutUVs;
	WithUVs.SetNum(SlotOf.Num());
	WithoutUVs.SetNum(SlotOf.Num());
	TArray<int32> Corners;
	Corners.SetNumZeroed(SlotOf.Num());
	for (const FTriangleID Triangle : Description->Triangles().GetElementIDs())
	{
		const int32 Section = SectionOf[Description->GetTrianglePolygonGroup(Triangle)];
		if (IsPlain(Section))
		{
			for (const FVertexInstanceID Corner : Description->GetTriangleVertexInstances(Triangle))
			{
				FCornerKey Key = KeyOf(Corner, Section);
				++Corners[Section];
				WithoutUVs[Section].Add(Key);
				Key.UV = UVs.Get(Corner, 0);
				WithUVs[Section].Add(Key);
			}
		}
	}
	TArray<bool> Private;
	bool bAllPlain = true;
	for (int32 Section = 0; Section < SlotOf.Num(); ++Section)
	{
		const int32 With = WithUVs[Section].Num(), Without = WithoutUVs[Section].Num();
		Private.Add(With > PrivateRatio * Without || (With > PrivateCorners * Corners[Section] && With > PrivateGain * Without));
		bAllPlain &= IsPlain(Section);
		UE_LOG(LogAcRenditionCommandlet, Verbose, TEXT("%s LOD%d section %d (%s): plain %d, private %d, %d corners, %d unique, %d without UVs"),
			*Mesh.GetName(), Level, Section, Mesh.GetStaticMaterials().IsValidIndex(SlotOf[Section])
				? *Mesh.GetStaticMaterials()[SlotOf[Section]].MaterialSlotName.ToString() : TEXT("no slot"),
			IsPlain(Section), Private[Section], Corners[Section], WithUVs[Section].Num(), WithoutUVs[Section].Num());
	}
	if (!Private.Contains(true))
	{
		return false;
	}
	if (bTangentsRebuilt && !bAllPlain)
	{
		OutReport += FString::Printf(TEXT(" LOD%d left alone: a finish needs its recomputed tangents."), Level);
		return false;
	}

	// Give the corners the tangents they are drawn with today: the build recomputes them from the UVs this replaces.
	if (Settings.bRecomputeTangents)
	{
		const float Threshold = Settings.bRemoveDegenerates ? THRESH_POINTS_ARE_SAME : 0.0f;
		EComputeNTBsFlags Flags = EComputeNTBsFlags::BlendOverlappingNormals | EComputeNTBsFlags::Tangents;
		Flags |= Settings.bUseMikkTSpace ? EComputeNTBsFlags::UseMikkTSpace : EComputeNTBsFlags::None;
		Flags |= Settings.bRemoveDegenerates ? EComputeNTBsFlags::IgnoreDegenerateTriangles : EComputeNTBsFlags::None;
		FStaticMeshOperations::ComputeTriangleTangentsAndNormals(*Description, Threshold);
		FStaticMeshOperations::ComputeTangentsAndNormals(*Description, Flags);
	}

	// The first corner of each group speaks for all: its normal differs from theirs below what the vertex buffer keeps.
	TMap<FCornerKey, FVector3f> NormalOf;
	TArray<FSharedCorner> SharedCorners;
	TArray<TSet<FCornerKey>> Drawn, Proposed;
	Drawn.SetNum(SlotOf.Num());
	Proposed.SetNum(SlotOf.Num());
	const auto TangentKeyOf = [](const FVector3f& Tangent, float Sign)
	{
		return HashCombineFast(FPackedNormal(Tangent).Vector.Packed, Sign < 0.0f ? 1u : 0u);
	};
	for (const FTriangleID Triangle : Description->Triangles().GetElementIDs())
	{
		const int32 Section = SectionOf[Description->GetTrianglePolygonGroup(Triangle)];
		if (!Private[Section])
		{
			// Keeps its UVs and tangents; the build must still find a tangent on every corner, or it recomputes them all.
			for (const FVertexInstanceID Corner : Description->GetTriangleVertexInstances(Triangle))
			{
				if (Settings.bRecomputeTangents && Tangents[Corner].IsNearlyZero())
				{
					Tangents[Corner] = TangentOf(Normals[Corner]);
				}
			}
			continue;
		}
		const TArrayView<const FVertexInstanceID> TriangleCorners = Description->GetTriangleVertexInstances(Triangle);
		FVector3f P[3], CornerNormals[3], Before[3], After[3];
		bool bHasTangents = true;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const FVertexInstanceID Corner = TriangleCorners[Index];
			P[Index] = Positions[Description->GetVertexInstanceVertex(Corner)];
			CornerNormals[Index] = NormalOf.FindOrAdd(KeyOf(Corner, Section), Normals[Corner]);
			Before[Index] = Tangents[Corner];
			After[Index] = TangentOf(CornerNormals[Index]);
			bHasTangents &= !Before[Index].IsNearlyZero();
		}
		const FVector3f FaceNormal = FVector3f::CrossProduct(P[2] - P[0], P[1] - P[0]).GetSafeNormal();
		const bool bKeepTangents = bHasTangents &&
			!ShadesAlike(CornerNormals, Before, Signs[TriangleCorners[0]], After);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			FSharedCorner& Shared = SharedCorners.AddDefaulted_GetRef();
			Shared.ID = TriangleCorners[Index];
			Shared.Section = Section;
			Shared.Normal = CornerNormals[Index];
			Shared.Tangent = bKeepTangents ? Before[Index] : After[Index];
			Shared.Sign = bKeepTangents ? Signs[Shared.ID] : 1.0f;
			Shared.UV = Finishes[SlotOf[Section]].bPorous ? ProjectMetric(P[Index], FaceNormal) : ProjectSlanted(P[Index]);

			FCornerKey Key = KeyOf(Shared.ID, Section);
			Key.UV = UVs.Get(Shared.ID, 0);
			Key.Tangent = TangentKeyOf(Before[Index], Signs[Shared.ID]);
			Drawn[Section].Add(Key);
			Key.UV = Shared.UV;
			Key.Tangent = TangentKeyOf(Shared.Tangent, Shared.Sign);
			Proposed[Section].Add(Key);
		}
	}
	// Rounded stone can need so many of its own tangents that sharing the rest gains nothing.
	const auto Gains = [&Drawn, &Proposed](int32 Section)
	{
		return Drawn[Section].Num() > PrivateGain * Proposed[Section].Num();
	};
	int32 Gained = 0;
	for (int32 Section = 0; Section < SlotOf.Num(); ++Section)
	{
		Gained += Gains(Section) ? Drawn[Section].Num() - Proposed[Section].Num() : 0;
	}
	const bool bChanged = Gained > LevelGain * 3 * Description->Triangles().Num();
	if (!bChanged && !bSpareChannels)
	{
		return false;
	}
	for (const FSharedCorner& Shared : SharedCorners)
	{
		if (bChanged && Gains(Shared.Section))
		{
			Normals[Shared.ID] = Shared.Normal;
			Tangents[Shared.ID] = Shared.Tangent;
			Signs[Shared.ID] = Shared.Sign;
			UVs.Set(Shared.ID, 0, Shared.UV);
			OutSlots.Add(SlotOf[Shared.Section]);
		}
		else if (Tangents[Shared.ID].IsNearlyZero())
		{
			Tangents[Shared.ID] = TangentOf(Normals[Shared.ID]);
		}
	}
	Settings.bRecomputeTangents = false;
	if (bSpareChannels)
	{
		UVs.SetNumChannels(1);
		Mesh.SetLightMapCoordinateIndex(0);
	}
	Mesh.CommitMeshDescription(Level);
	return true;
}

static int32 BuiltVertices(const UStaticMesh& Mesh, int32 Level)
{
	const FStaticMeshRenderData* Render = Mesh.GetRenderData();
	return Render && Render->LODResources.IsValidIndex(Level) ? Render->LODResources[Level].GetNumVertices() : 0;
}

/** Bounds around every level, as a loaded mesh computes them. Committing level 0 makes the editor cache that level's alone, and a reduced level can stand out past it. */
static void CoverEveryLevel(UStaticMesh& Mesh)
{
	const FStaticMeshRenderData* Render = Mesh.GetRenderData();
	if (Render && Mesh.GetNegativeBoundsExtension().IsZero() && Mesh.GetPositiveBoundsExtension().IsZero())
	{
		Mesh.SetExtendedBounds(Render->Bounds);
	}
}

FString UAcSharedMeshVertices::ShareVertices(UStaticMesh* Mesh)
{
	if (!Mesh)
	{
		return FString();
	}
	FStaticMeshCompilingManager::Get().FinishCompilation({Mesh});
	TArray<FFinishUse> Finishes;
	TArray<FMeshUVChannelInfo> Densities;
	for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
	{
		Finishes.Add(ReadFinish(Slot.MaterialInterface));
		Densities.Add(Slot.UVChannelData);
	}

	FString Report;
	TArray<int32> Before;
	for (int32 Level = 0; Level < Mesh->GetNumSourceModels(); ++Level)
	{
		Before.Add(BuiltVertices(*Mesh, Level));
	}
	Mesh->Modify(false);
	TSet<int32> Slots;
	TArray<bool> Shared;
	for (int32 Level = 0; Level < Mesh->GetNumSourceModels(); ++Level)
	{
		FStaticMeshSourceModel& Source = Mesh->GetSourceModel(Level);
		const int32 Base = Source.ReductionSettings.BaseLODModel;
		if (Mesh->IsMeshDescriptionValid(Level))
		{
			bool bTangentsRebuilt = Source.BuildSettings.bRecomputeTangents;
			for (int32 Reduced = Level + 1; Reduced < Mesh->GetNumSourceModels(); ++Reduced)
			{
				const FStaticMeshSourceModel& Other = Mesh->GetSourceModel(Reduced);
				bTangentsRebuilt |= !Mesh->IsMeshDescriptionValid(Reduced) && Other.ReductionSettings.BaseLODModel == Level &&
					Other.BuildSettings.bRecomputeTangents;
			}
			Shared.Add(SharesLevel(*Mesh, Level, bTangentsRebuilt, Finishes, Slots, Report));
			continue;
		}
		// A level reduced from a shared one keeps the tangents it is given.
		Shared.Add(Shared.IsValidIndex(Base) && Shared[Base] && !Source.BuildSettings.bRecomputeNormals);
		if (Shared.Last())
		{
			Source.BuildSettings.bRecomputeTangents = false;
		}
	}
	const bool bCleared = ClearLightmapChannel(Mesh);
	const bool bShared = Shared.Contains(true);
	if (bShared || bCleared)
	{
		// These finishes sample by position at a density their old charts happened to report. Keep it, or texture streaming
		// would read the dropped UVs as "never sampled" and hold the lowest mips.
		for (const int32 Slot : Slots)
		{
			FMeshUVChannelInfo& Channel = Mesh->GetStaticMaterials()[Slot].UVChannelData;
			Channel = Densities[Slot];
			Channel.bInitialized = true;
			Channel.bOverrideDensities = true;
		}
		Mesh->PostEditChange();
		FStaticMeshCompilingManager::Get().FinishCompilation({Mesh});
	}
	const bool bMerged = !bShared && AcEqualMeshVertices::Merge(*Mesh);
	if (!bShared && !bCleared && !bMerged)
	{
		return Report.TrimStart();
	}
	CoverEveryLevel(*Mesh);
	Mesh->MarkPackageDirty();
	for (int32 Level = 0; Level < Before.Num(); ++Level)
	{
		Report += FString::Printf(TEXT(" LOD%d %d->%d vertices"), Level, Before[Level], BuiltVertices(*Mesh, Level));
	}
	Report += bMerged ? TEXT(", equal vertices merged") : TEXT("");
	Report += bCleared ? TEXT(", lightmap channel dropped") : TEXT("");
	return Report.TrimStart();
}

bool UAcSharedMeshVertices::ClearLightmapChannel(UStaticMesh* Mesh)
{
	if (!Mesh)
	{
		return false;
	}
	int32 Generated = INDEX_NONE;
	for (int32 Level = 0; Level < Mesh->GetNumSourceModels(); ++Level)
	{
		const FMeshBuildSettings& Settings = Mesh->GetSourceModel(Level).BuildSettings;
		if (Settings.bGenerateLightmapUVs)
		{
			Generated = Generated == INDEX_NONE ? Settings.DstLightmapIndex : FMath::Min(Generated, Settings.DstLightmapIndex);
		}
	}
	if (Generated == INDEX_NONE)
	{
		return false;
	}
	for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
	{
		if (Slot.MaterialInterface && ReadFinish(Slot.MaterialInterface).HighestUVChannel >= Generated)
		{
			return false;
		}
	}
	for (int32 Level = 0; Level < Mesh->GetNumSourceModels(); ++Level)
	{
		Mesh->GetSourceModel(Level).BuildSettings.bGenerateLightmapUVs = false;
	}
	if (Mesh->GetLightMapCoordinateIndex() >= Generated)
	{
		Mesh->SetLightMapCoordinateIndex(0);
	}
	return true;
}
