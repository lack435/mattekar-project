#include "AcRuntimeSkeletalMesh.h"

#include "AcDomainProfile.h"
#include "AcBridgeLog.h"
#include "AcRuntimeAnimCodec.h"
#include "AcRuntimeAnimSequence.h"
#include "AcReferenceMeshBounds.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "ReferenceSkeleton.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Templates/RefCounting.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace
{
	bool BuildReferenceSkeleton(
		const FAcRuntimeSkeletalMeshData& Data, USkeleton* Skeleton,
		FReferenceSkeleton& OutRefSkeleton, FString& OutError)
	{
		OutRefSkeleton.Empty(Data.Bones.Num());
		{
			// The modifier commits on destruction, so its scope is the build.
			FReferenceSkeletonModifier Modifier(OutRefSkeleton, Skeleton);
			for (int32 BoneIndex = 0; BoneIndex < Data.Bones.Num(); ++BoneIndex)
			{
				const FAcRuntimeSkeletalBone& Bone = Data.Bones[BoneIndex];
				if (Bone.ParentIndex >= BoneIndex)
				{
					OutError = FString::Printf(
						TEXT("bone %d parent %d is not earlier in the array"),
						BoneIndex, Bone.ParentIndex);
					return false;
				}
				Modifier.Add(FMeshBoneInfo(Bone.Name, Bone.Name.ToString(), Bone.ParentIndex),
					Bone.Pose);
			}
		}
		return true;
	}

	void PopulateVertexBuffers(
		FSkeletalMeshLODRenderData& LodRenderData, const FAcRuntimeSkeletalMeshData& Data, int32 MaxInfluences,
		bool bKeepGeometry)
	{
		const int32 VertexCount = Data.Vertices.Num();
		LodRenderData.StaticVertexBuffers.PositionVertexBuffer.Init(VertexCount, bKeepGeometry);
		const int32 TexCoords = FMath::Clamp(Data.NumTexCoords, 1, 2);
		LodRenderData.StaticVertexBuffers.StaticMeshVertexBuffer.Init(VertexCount, TexCoords, bKeepGeometry);

		TArray<FSkinWeightInfo> SkinWeights;
		SkinWeights.SetNumZeroed(VertexCount);
		for (int32 VertexIndex = 0; VertexIndex < VertexCount; ++VertexIndex)
		{
			const FAcRuntimeSkinnedVertex& Vertex = Data.Vertices[VertexIndex];
			LodRenderData.StaticVertexBuffers.PositionVertexBuffer.VertexPosition(VertexIndex) =
				Vertex.Position;
			const FVector3f TangentY =
				FVector3f::CrossProduct(Vertex.TangentZ, Vertex.TangentX).GetSafeNormal() * Vertex.TangentSign;
			LodRenderData.StaticVertexBuffers.StaticMeshVertexBuffer.SetVertexTangents(
				VertexIndex, Vertex.TangentX, TangentY, Vertex.TangentZ);
			LodRenderData.StaticVertexBuffers.StaticMeshVertexBuffer.SetVertexUV(
				VertexIndex, 0, Vertex.UV);
			if (TexCoords > 1)
			{
				LodRenderData.StaticVertexBuffers.StaticMeshVertexBuffer.SetVertexUV(
					VertexIndex, 1, Vertex.UV1);
			}

			int32 RemainingWeight = 65535;
			int32 Largest = 0;
			for (int32 Influence = 0; Influence < 4; ++Influence)
			{
				SkinWeights[VertexIndex].InfluenceBones[Influence] = static_cast<uint8>(Vertex.InfluenceBone(Influence));
				const int32 Weight = FMath::RoundToInt(Vertex.BoneWeights[Influence] * 65535.0f);
				SkinWeights[VertexIndex].InfluenceWeights[Influence] = static_cast<uint16>(Weight);
				RemainingWeight -= Weight;
				if (Vertex.BoneWeights[Influence] > Vertex.BoneWeights[Largest]) { Largest = Influence; }
			}
			SkinWeights[VertexIndex].InfluenceWeights[Largest] += RemainingWeight;
		}

		if (Data.bVertexColors)
		{
			TArray<FColor> Colors;
			Colors.Reserve(VertexCount);
			for (const FAcRuntimeSkinnedVertex& Vertex : Data.Vertices)
			{
				Colors.Add(Vertex.Color);
			}
			LodRenderData.StaticVertexBuffers.ColorVertexBuffer.InitFromColorArray(Colors.GetData(), VertexCount,
				sizeof(FColor), bKeepGeometry);
		}
		else
		{
			// A stride of 0 repeats the one colour.
			LodRenderData.StaticVertexBuffers.ColorVertexBuffer.InitFromColorArray(&FColor::White, VertexCount, 0, bKeepGeometry);
		}
		LodRenderData.SkinWeightVertexBuffer.SetMaxBoneInfluences(MaxInfluences);
		LodRenderData.SkinWeightVertexBuffer.SetUse16BitBoneWeight(MaxInfluences > 1);
		LodRenderData.SkinWeightVertexBuffer.SetNeedsCPUAccess(bKeepGeometry);
		LodRenderData.SkinWeightVertexBuffer = SkinWeights;
	}
}

USkeletalMesh* FAcRuntimeSkeletalMesh::Build(
	const FAcRuntimeSkeletalMeshData& Data, USkeleton*& OutSkeleton, FString& OutError)
{
	return Build(Data, TConstArrayView<UMaterialInterface*>(), OutSkeleton, OutError);
}

USkeletalMesh* FAcRuntimeSkeletalMesh::Build(
	const FAcRuntimeSkeletalMeshData& Data,
	TConstArrayView<UMaterialInterface*> SlotMaterials,
	USkeleton*& OutSkeleton, FString& OutError)
{
	return Build(Data, {}, SlotMaterials, OutSkeleton, OutError);
}

USkeletalMesh* FAcRuntimeSkeletalMesh::Build(
	const FAcRuntimeSkeletalMeshData& Data,
	TConstArrayView<FAcRuntimeSkeletalMeshLod> CoarserLods,
	TConstArrayView<UMaterialInterface*> SlotMaterials,
	USkeleton*& OutSkeleton, FString& OutError)
{
	OutSkeleton = nullptr;
	// DAT-derived geometry and reference poses must remain local runtime data even
	// if an editor tool later reparents these objects into a saveable package.
	USkeleton* Skeleton = NewObject<USkeleton>(GetTransientPackage(), NAME_None, RF_Transient);
	USkeletalMesh* Mesh = BuildWithSkeleton(Data, CoarserLods, SlotMaterials, *Skeleton, OutError);
	OutSkeleton = Mesh ? Skeleton : nullptr;
	return Mesh;
}

namespace
{
	// One level of detail's checked layout: its section partition and the influences its vertices use.
	struct FAcRuntimeSkeletalLodLayout
	{
		TArray<FAcRuntimeSkeletalMeshSection> Sections;
		int32 MaxInfluences = 1;
	};
}

struct FAcRuntimeSkeletalPrepared
{
	/** Finest first. BuildPrepared hands the render data to the mesh; the engine counts references to it and refuses a
	 *  plain delete, so a read dropped before its build lets go of these the same way. */
	TArray<TRefCountPtr<FSkeletalMeshLODRenderData>> Lods;
	TArray<FAcRuntimeSkeletalLodLayout> Layouts;
	TArray<float> ScreenSizes;
	/** Around every level's vertices. */
	FBox Bounds{ForceInit};
};

static bool AcCheckSkeletalLod(const FAcRuntimeSkeletalMeshData& Data, FAcRuntimeSkeletalLodLayout& OutLayout, FString& OutError)
{
	if (Data.Bones.IsEmpty() || Data.Vertices.IsEmpty() || Data.Indices.Num() % 3 != 0)
	{
		OutError = FString::Printf(
			TEXT("invalid input bones=%d vertices=%d indices=%d"),
			Data.Bones.Num(), Data.Vertices.Num(), Data.Indices.Num());
		return false;
	}

	// Resolve the section layout: an explicit A2b partition, or one whole-mesh default section for a
	// legacy/untextured build. Validate the partition is contiguous, gapless, and covers every index
	// -- render sections index the shared buffer directly, so a gap or overlap would drop or
	// double-draw triangles.
	TArray<FAcRuntimeSkeletalMeshSection> Sections;
	if (Data.Sections.IsEmpty())
	{
		Sections.Add({0, 0, static_cast<uint32>(Data.Indices.Num()), 0});
	}
	else
	{
		Sections = Data.Sections;
		uint32 ExpectedFirst = 0;
		for (const FAcRuntimeSkeletalMeshSection& Section : Sections)
		{
			if (Section.FirstIndex != ExpectedFirst || Section.IndexCount == 0
				|| Section.IndexCount % 3 != 0 || Section.MaterialIndex < 0
				|| Section.IndexCount > static_cast<uint32>(Data.Indices.Num()) - Section.FirstIndex)
			{
				OutError = FString::Printf(
					TEXT("section table is non-canonical at first=%u count=%u slot=%d indices=%d"),
					Section.FirstIndex, Section.IndexCount, Section.MaterialIndex,
					Data.Indices.Num());
				return false;
			}
			ExpectedFirst += Section.IndexCount;
		}
		if (ExpectedFirst != static_cast<uint32>(Data.Indices.Num()))
		{
			OutError = FString::Printf(
				TEXT("sections cover %u of %d indices"), ExpectedFirst, Data.Indices.Num());
			return false;
		}
	}
	// The skin-weight buffer stores an 8-bit section-local bone index, so a
	// rig past 256 bones would silently wrap (Vertex.BoneIndex is uint16 and the rig decoder
	// permits far more parts than that). Reject it rather than bind vertices to the wrong bone.
	if (Data.Bones.Num() > 256)
	{
		OutError = FString::Printf(
			TEXT("rig has %d bones; the 8-bit skin-weight index supports at most 256"),
			Data.Bones.Num());
		return false;
	}
	// The bone bindings and triangle indices are copied straight into GPU buffers, so an
	// out-of-range value would corrupt skinning or read past the vertex buffer. Validate both
	// against their arrays before anything is populated.
	int32 MaxInfluences = 1;
	for (int32 VertexIndex = 0; VertexIndex < Data.Vertices.Num(); ++VertexIndex)
	{
		const FAcRuntimeSkinnedVertex& Vertex = Data.Vertices[VertexIndex];
		float TotalWeight = 0.0f;
		for (int32 Influence = 0; Influence < 4; ++Influence)
		{
			const float Weight = Vertex.BoneWeights[Influence];
			if (!FMath::IsFinite(Weight) || Weight < 0.0f || Weight > 1.0f ||
				Vertex.InfluenceBone(Influence) >= Data.Bones.Num())
			{
				OutError = FString::Printf(TEXT("vertex %d has an invalid skin influence"), VertexIndex);
				return false;
			}
			TotalWeight += Weight;
			if (Influence > 0 && Weight > 0) { MaxInfluences = 4; }
		}
		if (!FMath::IsNearlyEqual(TotalWeight, 1.0f, 0.0001f))
		{
			OutError = FString::Printf(TEXT("vertex %d weights are not normalized"), VertexIndex);
			return false;
		}
	}
	for (int32 IndexPosition = 0; IndexPosition < Data.Indices.Num(); ++IndexPosition)
	{
		if (Data.Indices[IndexPosition] >= static_cast<uint32>(Data.Vertices.Num()))
		{
			OutError = FString::Printf(
				TEXT("index %d references vertex %u outside the %d-vertex buffer"),
				IndexPosition, Data.Indices[IndexPosition], Data.Vertices.Num());
			return false;
		}
	}

	OutLayout.Sections = MoveTemp(Sections);
	OutLayout.MaxInfluences = MaxInfluences;
	return true;
}

static void AcFillIndexBuffer(FMultiSizeIndexContainer& Container, const TArray<uint32>& Indices, bool bKeepGeometry)
{
	if (bKeepGeometry)
	{
		Container.RebuildIndexBuffer(sizeof(uint32), Indices);
		return;
	}
	// Only loading makes an index buffer that lets go of its indices once they are uploaded, so load it from memory.
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	uint8 IndexSize = sizeof(uint32);
	Writer << IndexSize;
	TArray<uint32> Source = Indices;
	Source.BulkSerialize(Writer);
	FMemoryReader Reader(Bytes);
	Container.Serialize(Reader, /*bNeedsCPUAccess*/ false);
}

static TRefCountPtr<FSkeletalMeshLODRenderData> AcMakeSkeletalLod(const FAcRuntimeSkeletalMeshData& Data,
	const FAcRuntimeSkeletalLodLayout& Layout, bool bKeepGeometry)
{
	TRefCountPtr<FSkeletalMeshLODRenderData> LodRenderData(new FSkeletalMeshLODRenderData(/*bAddRef*/ false));
	PopulateVertexBuffers(*LodRenderData, Data, Layout.MaxInfluences, bKeepGeometry);
	AcFillIndexBuffer(LodRenderData->MultiSizeIndexContainer, Data.Indices, bKeepGeometry);

	// The LOD carries one BoneMap over every bone; each render section reuses it, so a vertex's
	// global influence indices are also section-local indices (identity map).
	TArray<FBoneIndexType> IdentityBoneMap;
	IdentityBoneMap.Reserve(Data.Bones.Num());
	for (int32 BoneIndex = 0; BoneIndex < Data.Bones.Num(); ++BoneIndex)
	{
		IdentityBoneMap.Add(static_cast<FBoneIndexType>(BoneIndex));
		LodRenderData->ActiveBoneIndices.Add(static_cast<FBoneIndexType>(BoneIndex));
		LodRenderData->RequiredBones.Add(static_cast<FBoneIndexType>(BoneIndex));
	}
	// One render section per surface partition, all indexing the shared vertex buffer.
	for (const FAcRuntimeSkeletalMeshSection& Source : Layout.Sections)
	{
		FSkelMeshRenderSection Section;
		Section.BaseIndex = Source.FirstIndex;
		Section.NumTriangles = Source.IndexCount / 3;
		Section.BaseVertexIndex = 0;
		Section.NumVertices = Data.Vertices.Num();
		Section.MaxBoneInfluences = Layout.MaxInfluences;
		Section.MaterialIndex = static_cast<uint16>(Source.MaterialIndex);
		Section.BoneMap = IdentityBoneMap;
		LodRenderData->RenderSections.Add(Section);
	}
	return LodRenderData;
}

USkeletalMesh* FAcRuntimeSkeletalMesh::BuildWithSkeleton(
	const FAcRuntimeSkeletalMeshData& Data,
	TConstArrayView<UMaterialInterface*> SlotMaterials,
	USkeleton& Skeleton, FString& OutError)
{
	return BuildWithSkeleton(Data, {}, SlotMaterials, Skeleton, OutError);
}

USkeletalMesh* FAcRuntimeSkeletalMesh::BuildWithSkeleton(
	const FAcRuntimeSkeletalMeshData& Data,
	TConstArrayView<FAcRuntimeSkeletalMeshLod> CoarserLods,
	TConstArrayView<UMaterialInterface*> SlotMaterials,
	USkeleton& Skeleton, FString& OutError)
{
	const TSharedPtr<FAcRuntimeSkeletalPrepared> Prepared = Prepare(Data, CoarserLods, OutError);
	return Prepared ? BuildPrepared(Data, *Prepared, SlotMaterials, Skeleton, OutError) : nullptr;
}

TSharedPtr<FAcRuntimeSkeletalPrepared> FAcRuntimeSkeletalMesh::Prepare(const FAcRuntimeSkeletalMeshData& Data,
	TConstArrayView<FAcRuntimeSkeletalMeshLod> CoarserLods, FString& OutError, bool bKeepGeometry)
{
	TSharedRef<FAcRuntimeSkeletalPrepared> Prepared = MakeShared<FAcRuntimeSkeletalPrepared>();
	TArray<FAcRuntimeSkeletalLodLayout>& Layouts = Prepared->Layouts;
	if (!AcCheckSkeletalLod(Data, Layouts.AddDefaulted_GetRef(), OutError))
	{
		return nullptr;
	}
	float PreviousScreenSize = 1.0f;
	Prepared->ScreenSizes.Add(PreviousScreenSize);
	for (int32 Lod = 0; Lod < CoarserLods.Num(); ++Lod)
	{
		const FAcRuntimeSkeletalMeshLod& Coarser = CoarserLods[Lod];
		// Every level draws on the same skeleton, at a screen size below the finer one's.
		if (!Coarser.Data || Coarser.Data->Bones.Num() != Data.Bones.Num() || !(Coarser.ScreenSize > 0.0f) ||
			Coarser.ScreenSize >= PreviousScreenSize)
		{
			OutError = FString::Printf(TEXT("LOD%d needs the same %d bones and a screen size below %.3f"), Lod + 1,
				Data.Bones.Num(), PreviousScreenSize);
			return nullptr;
		}
		PreviousScreenSize = Coarser.ScreenSize;
		Prepared->ScreenSizes.Add(Coarser.ScreenSize);
		FString Error;
		if (!AcCheckSkeletalLod(*Coarser.Data, Layouts.AddDefaulted_GetRef(), Error))
		{
			OutError = FString::Printf(TEXT("LOD%d: %s"), Lod + 1, *Error);
			return nullptr;
		}
	}
	for (int32 Lod = 0; Lod < Layouts.Num(); ++Lod)
	{
		const FAcRuntimeSkeletalMeshData& Level = Lod == 0 ? Data : *CoarserLods[Lod - 1].Data;
		for (const FAcRuntimeSkinnedVertex& Vertex : Level.Vertices)
		{
			Prepared->Bounds += FVector(Vertex.Position);
		}
		Prepared->Lods.Add(AcMakeSkeletalLod(Level, Layouts[Lod], bKeepGeometry));
	}
	return Prepared;
}

USkeletalMesh* FAcRuntimeSkeletalMesh::BuildPrepared(const FAcRuntimeSkeletalMeshData& Data,
	FAcRuntimeSkeletalPrepared& Prepared, TConstArrayView<UMaterialInterface*> SlotMaterials, USkeleton& Skeleton,
	FString& OutError)
{
	check(IsInGameThread());
	const TArray<FAcRuntimeSkeletalLodLayout>& Layouts = Prepared.Layouts;
	USkeletalMesh* Mesh = NewObject<USkeletalMesh>(GetTransientPackage(), NAME_None, RF_Transient);

	FReferenceSkeleton RefSkeleton;
	if (!BuildReferenceSkeleton(Data, &Skeleton, RefSkeleton, OutError))
	{
		return nullptr;
	}
	Mesh->SetRefSkeleton(RefSkeleton);
	Mesh->CalculateInvRefMatrices();

	Mesh->SetImportedBounds(FBoxSphereBounds(Prepared.Bounds));

	Mesh->AllocateResourceForRendering();
	FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering();
	if (RenderData == nullptr)
	{
		OutError = TEXT("AllocateResourceForRendering produced no render data");
		return nullptr;
	}
	for (const TRefCountPtr<FSkeletalMeshLODRenderData>& Lod : Prepared.Lods)
	{
		// The mesh's render data owns one reference to each level, released with it.
		Lod->AddRef();
		RenderData->LODRenderData.Add(Lod.GetReference());
	}
	Prepared.Lods.Reset();

	// A runtime-built mesh has no streamed bulk data behind it, so the streamer must be
	// told every LOD is already resident. Without this the proxy is created but the renderer
	// never selects a LOD, and the mesh draws nothing while reporting visible.
	Mesh->SetHasVertexColors(Data.bVertexColors);
	Mesh->NeverStream = true;
	RenderData->bReadyForStreaming = true;
	RenderData->CurrentFirstLODIdx = 0;

	for (const float ScreenSize : Prepared.ScreenSizes)
	{
		FSkeletalMeshLODInfo& Info = Mesh->AddLODInfo();
		Info.ScreenSize = FPerPlatformFloat(ScreenSize);
	}
	// One material slot per section MaterialIndex over every level. A null or absent slot (an untextured/legacy rig,
	// or a surface whose binding did not resolve) falls back to the engine default surface material, so the mesh
	// always has something to draw with.
	int32 SlotCount = 1;
	TArray<FName> SlotNames;
	for (const FAcRuntimeSkeletalLodLayout& Layout : Layouts)
	{
		for (const FAcRuntimeSkeletalMeshSection& Source : Layout.Sections)
		{
			SlotCount = FMath::Max(SlotCount, Source.MaterialIndex + 1);
		}
	}
	SlotNames.Init(NAME_None, SlotCount);
	for (const FAcRuntimeSkeletalLodLayout& Layout : Layouts)
	{
		for (const FAcRuntimeSkeletalMeshSection& Source : Layout.Sections)
		{
			if (Source.SurfaceId != 0)
			{
				SlotNames[Source.MaterialIndex] = FName(*FString::Printf(TEXT("surface_0x%08X"), Source.SurfaceId));
			}
		}
	}
	UMaterialInterface* DefaultMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	for (int32 SlotIndex = 0; SlotIndex < SlotCount; ++SlotIndex)
	{
		UMaterialInterface* SlotMaterial =
			SlotMaterials.IsValidIndex(SlotIndex) && SlotMaterials[SlotIndex] != nullptr
				? SlotMaterials[SlotIndex] : DefaultMaterial;
		// Keep the same source-surface identity as static scenery. Authored finishes
		// must survive a setup gaining default animation without relying on slot order.
		Mesh->GetMaterials().Add(FSkeletalMaterial(SlotMaterial, true, false, SlotNames[SlotIndex]));
	}
#if WITH_EDITOR
	{
		// InitResources would measure every material's UV density itself, in the editor only: a cooked build skips it, so
		// it is timed apart from what players pay.
		AcDomainProfile::FStep Step(TEXT("editor UV density"));
		Mesh->UpdateUVChannelData(false);
	}
#endif
	{
		AcDomainProfile::FStep Step(TEXT("mesh resources"));
		Mesh->InitResources();
	}

	if (!Skeleton.MergeAllBonesToBoneTree(Mesh))
	{
		OutError = TEXT("MergeAllBonesToBoneTree rejected the runtime mesh");
		return nullptr;
	}
	Mesh->SetSkeleton(&Skeleton);
	return Mesh;
}

FAcRuntimeSkeletalBoundsBasis FAcRuntimeSkeletalMesh::MakeBoundsBasis(const FAcRuntimeSkeletalMeshData& Data)
{
	FAcRuntimeSkeletalBoundsBasis Basis;
	const int32 BoneCount = Data.Bones.Num();
	TArray<FTransform> ComponentPoses;
	ComponentPoses.Reserve(BoneCount);
	for (const FAcRuntimeSkeletalBone& Bone : Data.Bones)
	{
		const bool bHasParent = ComponentPoses.IsValidIndex(Bone.ParentIndex);
		ComponentPoses.Add(bHasParent ? Bone.Pose * ComponentPoses[Bone.ParentIndex] : Bone.Pose);
		Basis.ParentIndices.Add(bHasParent ? Bone.ParentIndex : INDEX_NONE);
		Basis.ReferencePoses.Add(Bone.Pose);
	}
	Basis.BoneBoxes.Init(FBox3f(ForceInit), BoneCount);
	// Each bone's rest inverted once: a creature body has tens of thousands of vertices, and a transform's
	// own inverse per influence cost the binding most of its time.
	TArray<FMatrix44f> ToBone;
	ToBone.Reserve(BoneCount);
	for (const FTransform& Pose : ComponentPoses) { ToBone.Add(FMatrix44f(Pose.ToInverseMatrixWithScale())); }
	for (const FAcRuntimeSkinnedVertex& Vertex : Data.Vertices)
	{
		for (int32 Influence = 0; Influence < 4; ++Influence)
		{
			const int32 BoneIndex = Vertex.InfluenceBone(Influence);
			if (Vertex.BoneWeights[Influence] > 0.0f && Basis.BoneBoxes.IsValidIndex(BoneIndex))
			{
				Basis.BoneBoxes[BoneIndex] += FVector3f(ToBone[BoneIndex].TransformPosition(Vertex.Position));
			}
		}
	}
	return Basis;
}

FBox FAcRuntimeSkeletalMesh::MeasurePoseStream(const FAcRuntimeSkeletalBoundsBasis& Basis,
	TConstArrayView<uint8> Stream, int32 TrackCount, int32 KeyCount)
{
	FBox Result(ForceInit);
	const int32 BoneCount = Basis.ParentIndices.Num();
	if (TrackCount <= 0 || KeyCount <= 0 || BoneCount != Basis.ReferencePoses.Num()
		|| BoneCount != Basis.BoneBoxes.Num()
		|| Stream.Num() != static_cast<int64>(TrackCount) * KeyCount * sizeof(FTransform3f))
	{
		return Result;
	}
	const int32 SampledTracks = FMath::Min(TrackCount, BoneCount);
	TArray<FTransform3f> Previous;
	TArray<FTransform3f> Current;
	TArray<FTransform3f> Midpoint;
	Previous.SetNum(SampledTracks);
	Current.SetNum(SampledTracks);
	Midpoint.SetNum(SampledTracks);
	TArray<FTransform> ComponentPoses;
	ComponentPoses.SetNum(BoneCount);
	auto IncludePose = [&Basis, &ComponentPoses, &Result, BoneCount](TConstArrayView<FTransform3f> Tracks)
	{
		for (int32 BoneIndex = 0; BoneIndex < BoneCount; ++BoneIndex)
		{
			const FTransform Local = Tracks.IsValidIndex(BoneIndex)
				? FTransform(Tracks[BoneIndex]) : Basis.ReferencePoses[BoneIndex];
			const int32 Parent = Basis.ParentIndices[BoneIndex];
			ComponentPoses[BoneIndex] = Parent != INDEX_NONE ? Local * ComponentPoses[Parent] : Local;
		}
		Result += MeasureComponentPose(Basis, ComponentPoses);
	};
	for (int32 KeyIndex = 0; KeyIndex < KeyCount; ++KeyIndex)
	{
		const uint8* Key = Stream.GetData() + static_cast<int64>(KeyIndex) * TrackCount * sizeof(FTransform3f);
		FMemory::Memcpy(Current.GetData(), Key, SampledTracks * sizeof(FTransform3f));
		IncludePose(Current);
		if (KeyIndex > 0)
		{
			// Playback blends adjacent keys; the halfway pose catches a part that swings far
			// between two keys, which neither key's box would hold.
			for (int32 TrackIndex = 0; TrackIndex < SampledTracks; ++TrackIndex)
			{
				Midpoint[TrackIndex].Blend(Previous[TrackIndex], Current[TrackIndex], 0.5f);
			}
			IncludePose(Midpoint);
		}
		Swap(Previous, Current);
	}
	return Result;
}

FBox FAcRuntimeSkeletalMesh::MeasureComponentPose(const FAcRuntimeSkeletalBoundsBasis& Basis,
	TConstArrayView<FTransform> ComponentPoses)
{
	FBox Result(ForceInit);
	if (ComponentPoses.Num() != Basis.BoneBoxes.Num())
	{
		return Result;
	}
	for (int32 BoneIndex = 0; BoneIndex < ComponentPoses.Num(); ++BoneIndex)
	{
		if (Basis.BoneBoxes[BoneIndex].IsValid)
		{
			Result += FBox(Basis.BoneBoxes[BoneIndex]).TransformBy(ComponentPoses[BoneIndex]);
		}
	}
	return Result;
}

FBox FAcRuntimeSkeletalMesh::MeasureDrawnPose(const FAcRuntimeSkeletalBoundsBasis& Basis, const USkinnedMeshComponent& Component)
{
	FBox Result(ForceInit);
	if (Component.GetNumBones() != Basis.BoneBoxes.Num())
	{
		return Result;
	}
	for (int32 BoneIndex = 0; BoneIndex < Basis.BoneBoxes.Num(); ++BoneIndex)
	{
		if (Basis.BoneBoxes[BoneIndex].IsValid)
		{
			Result += FBox(Basis.BoneBoxes[BoneIndex]).TransformBy(Component.GetBoneTransform(BoneIndex));
		}
	}
	return Result;
}

void FAcRuntimeSkeletalMesh::IncludeBounds(USkeletalMesh& Mesh, const FBox& Box)
{
	const FBox Current = Mesh.GetImportedBounds().GetBox();
	if (!Box.IsValid || (Current.IsInsideOrOn(Box.Min) && Current.IsInsideOrOn(Box.Max)))
	{
		return;
	}
	if (!Mesh.GetAssetUserData<UAcReferenceMeshBounds>())
	{
		UAcReferenceMeshBounds* Reference = NewObject<UAcReferenceMeshBounds>(&Mesh);
		Reference->Initialize(Mesh.GetBounds());
		Mesh.AddAssetUserData(Reference);
	}
	Mesh.SetImportedBounds(FBoxSphereBounds(Current + Box));
	// Components cache their bounds and refresh them only when their animation finalizes; a
	// held pose (a door left open) may never do that again, so refresh every user now.
	for (USkinnedMeshComponent* Component : TObjectRange<USkinnedMeshComponent>())
	{
		if (Component->GetSkinnedAsset() == &Mesh && Component->IsRegistered())
		{
			Component->InvalidateCachedBounds();
			Component->UpdateBounds();
			Component->MarkRenderTransformDirty();
		}
	}
}

namespace
{
	TWeakObjectPtr<USkeletalMeshComponent> GSpawnedComponent;
	TWeakObjectPtr<UAcRuntimeAnimSequence> GSpawnedSequence;

	/** Two bones, one quad each, matching the headless proof's fixture. */
	void BuildSpawnFixture(FAcRuntimeSkeletalMeshData& OutData)
	{
		OutData.Bones.Add({TEXT("Root"), INDEX_NONE, FTransform::Identity});
		OutData.Bones.Add({TEXT("Child"), 0, FTransform(FVector(0.0, 0.0, 50.0))});
		for (int32 BoneIndex = 0; BoneIndex < 2; ++BoneIndex)
		{
			const float BaseZ = static_cast<float>(BoneIndex) * 50.0f;
			const int32 BaseVertex = OutData.Vertices.Num();
			for (int32 Corner = 0; Corner < 4; ++Corner)
			{
				FAcRuntimeSkinnedVertex Vertex;
				Vertex.Position = FVector3f(
					(Corner == 1 || Corner == 2) ? 25.0f : -25.0f,
					0.0f,
					BaseZ + ((Corner >= 2) ? 25.0f : -25.0f));
				Vertex.TangentX = FVector3f(1.0f, 0.0f, 0.0f);
				Vertex.TangentZ = FVector3f(0.0f, -1.0f, 0.0f);
				Vertex.UV = FVector2f(
					(Corner == 1 || Corner == 2) ? 1.0f : 0.0f, (Corner >= 2) ? 1.0f : 0.0f);
				Vertex.BoneIndex = static_cast<uint16>(BoneIndex);
				OutData.Vertices.Add(Vertex);
			}
			const uint32 Base = static_cast<uint32>(BaseVertex);
			OutData.Indices.Append({Base, Base + 1, Base + 2, Base, Base + 2, Base + 3});
		}
	}

	// Spike-only: spawns the runtime-built mesh in front of the PIE camera so the
	// -nullrhi construction proof can be confirmed against a real RHI.
	//
	// The mesh renders here, but the ANIMATION cannot be verified from the editor.
	// UAnimSequence::GetCompressedData_Internal (AnimSequence.cpp:2024) ignores the
	// CompressedData member for an uncooked package and reads CurrentPlatformData /
	// DataByPlatformKeyHash instead, falling back to a static empty default. Only the
	// non-const overload returns CompressedData, which is what a runtime build reads and
	// what BuildRuntime populates. So in PIE the pose is always identity by design, and
	// animated playback has to be verified in a game or packaged target.
	FAutoConsoleCommandWithWorld GRuntimeSkeletalSpawnCmd(
		TEXT("ac.RuntimeSkeletalSpawn"),
		TEXT("Build a skeletal mesh at runtime and spawn it in front of the camera."),
		FConsoleCommandWithWorldDelegate::CreateLambda(
			[](UWorld* World)
			{
				if (World == nullptr)
				{
					UE_LOG(LogAcRuntimeContent, Error,
						TEXT("AC_RUNTIME_SKELETAL_SPAWN FAIL reason=no-world"));
					return;
				}

				FAcRuntimeSkeletalMeshData MeshData;
				BuildSpawnFixture(MeshData);
				USkeleton* Skeleton = nullptr;
				FString Error;
				USkeletalMesh* Mesh =
					FAcRuntimeSkeletalMesh::Build(MeshData, Skeleton, Error);
				if (Mesh == nullptr)
				{
					UE_LOG(LogAcRuntimeContent, Error,
						TEXT("AC_RUNTIME_SKELETAL_SPAWN FAIL reason=build error=%s"), *Error);
					return;
				}

				FVector ViewLocation = FVector::ZeroVector;
				FRotator ViewRotation = FRotator::ZeroRotator;
				if (APlayerController* Controller = World->GetFirstPlayerController())
				{
					Controller->GetPlayerViewPoint(ViewLocation, ViewRotation);
				}
				// Offset laterally as well as forward: spawning straight ahead puts it
				// behind the player character, which occludes it.
				const FVector SpawnLocation = ViewLocation + ViewRotation.Vector() * 250.0
					+ FRotationMatrix(ViewRotation).GetScaledAxis(EAxis::Y) * 150.0
					- FVector(0.0, 0.0, 40.0);

				// The quad's normal is local -Y, so yaw it back a quarter turn from the view
				// direction or it spawns edge-on to the camera and renders nothing.
				const FRotator SpawnRotation(0.0, ViewRotation.Yaw - 90.0, 0.0);
				AActor* Actor = World->SpawnActor<AActor>(SpawnLocation, SpawnRotation);
				if (Actor == nullptr)
				{
					UE_LOG(LogAcRuntimeContent, Error,
						TEXT("AC_RUNTIME_SKELETAL_SPAWN FAIL reason=spawn"));
					return;
				}

				USkeletalMeshComponent* Component =
					NewObject<USkeletalMeshComponent>(Actor);
				Actor->SetRootComponent(Component);
				Component->SetSkeletalMesh(Mesh);
				Component->SetVisibility(true);
				Component->RegisterComponent();

				GSpawnedComponent = Component;

				// Build a matching two-track clip and play it, so the runtime mesh is
				// driven by a runtime sequence rather than standing in the bind pose.
				constexpr int32 AnimKeyCount = 9;
				TArray<uint8> Stream;
				Stream.SetNumUninitialized(static_cast<int32>(
					FAcRuntimeCompressedAnimData::ExpectedByteCount(2, AnimKeyCount)));
				int64 Offset = 0;
				for (int32 KeyIndex = 0; KeyIndex < AnimKeyCount; ++KeyIndex)
				{
					const float Alpha =
						static_cast<float>(KeyIndex) / static_cast<float>(AnimKeyCount - 1);
					// Monotonic ramp, not a sine: a sine returns to zero at both ends, so a
					// stuck playhead reads identical to a pose that is never applied.
					const float Angle = Alpha * 60.0f;
					const FTransform3f Samples[2] = {
						FTransform3f::Identity,
						FTransform3f(
							FQuat4f(FVector3f(1.0f, 0.0f, 0.0f), FMath::DegreesToRadians(Angle)),
							FVector3f(0.0f, 0.0f, 50.0f), FVector3f(1.0f))};
					for (const FTransform3f& Sample : Samples)
					{
						FMemory::Memcpy(Stream.GetData() + Offset, &Sample, sizeof(FTransform3f));
						Offset += sizeof(FTransform3f);
					}
				}

				UAcRuntimeAnimSequence* Sequence = UAcRuntimeAnimSequence::CreateRuntime();
				UAcRuntimeAnimCodec* Codec =
					NewObject<UAcRuntimeAnimCodec>(GetTransientPackage());
				FString AnimError;
				if (Sequence->BuildRuntime(
						Skeleton, Codec, MoveTemp(Stream), 2, AnimKeyCount,
						FFrameRate(AnimKeyCount - 1, 1), 1.0, AnimError))
				{
					GSpawnedSequence = Sequence;
					Component->PlayAnimation(Sequence, /*bLooping*/ true);
				}
				else
				{
					UE_LOG(LogAcRuntimeContent, Error,
						TEXT("AC_RUNTIME_SKELETAL_SPAWN anim build failed: %s"), *AnimError);
				}

				UE_LOG(LogAcRuntimeContent, Display,
					TEXT("AC_RUNTIME_SKELETAL_SPAWN OK location=%s bounds_radius=%.1f ")
					TEXT("registered=%d visible=%d world=%d proxy=%d lods=%d"),
					*SpawnLocation.ToCompactString(),
					Component->Bounds.SphereRadius,
					Component->IsRegistered() ? 1 : 0,
					Component->IsVisible() ? 1 : 0,
					static_cast<int32>(World->WorldType),
					Component->SceneProxy != nullptr ? 1 : 0,
					Mesh->GetLODNum());
			}));

	// The decisive signal: a primitive that rasterized has a scene proxy and a
	// LastRenderTime that tracks world time. Visible+registered alone prove neither.
	FAutoConsoleCommandWithWorld GRuntimeSkeletalCheckCmd(
		TEXT("ac.RuntimeSkeletalCheck"),
		TEXT("Report whether the spawned runtime skeletal mesh is actually being drawn."),
		FConsoleCommandWithWorldDelegate::CreateLambda(
			[](UWorld* World)
			{
				USkeletalMeshComponent* Component = GSpawnedComponent.Get();
				if (World == nullptr || Component == nullptr)
				{
					UE_LOG(LogAcRuntimeContent, Error,
						TEXT("AC_RUNTIME_SKELETAL_CHECK FAIL reason=no-component"));
					return;
				}

				const float WorldTime = World->GetTimeSeconds();
				const float LastRender = Component->GetLastRenderTime();

				// The bone transform proves the pose is actually being driven: if playback
				// were inert this would sit at the bind pose every time it is sampled.
				const FTransform ChildBone =
					Component->GetBoneTransform(1, FTransform::Identity);
				// Sample the sequence directly at the component's own playhead. If this
				// moves while the component's bone does not, the codec is fine and the gap
				// is in component evaluation; if neither moves, the gap is upstream.
				// Axis-agnostic magnitude, sampled at a fixed time rather than the moving
				// playhead: the ramp reaches 30 degrees at the clip midpoint.
				float SequenceAngle = -1.0f;
				float SequenceZ = 0.0f;
				int32 SequenceValid = -1;
				int32 SequenceKeys = -1;
				float SequenceLength = -1.0f;
				int32 SequenceSkeletonMatches = -1;
				if (UAcRuntimeAnimSequence* Sequence = GSpawnedSequence.Get())
				{
					SequenceValid = Sequence->IsCompressedDataValid() ? 1 : 0;
					SequenceKeys = Sequence->GetNumberOfSampledKeys();
					SequenceLength = Sequence->GetPlayLength();
					SequenceSkeletonMatches =
						Sequence->GetSkeleton() == Component->GetSkeletalMeshAsset()->GetSkeleton()
							? 1 : 0;
					FTransform Sampled;
					Sequence->GetBoneTransform(
						Sampled, FSkeletonPoseBoneIndex(1), FAnimExtractContext(0.5),
						/*bUseRawData*/ false);
					SequenceAngle = FMath::RadiansToDegrees(Sampled.GetRotation().GetAngle());
					SequenceZ = static_cast<float>(Sampled.GetTranslation().Z);
				}

				UE_LOG(LogAcRuntimeContent, Display,
					TEXT("AC_RUNTIME_SKELETAL_CHECK proxy=%d last_render=%.2f world_time=%.2f ")
					TEXT("delta=%.2f visible=%d bounds_radius=%.1f playing=%d position=%.3f ")
					TEXT("component_angle=%.2f component_z=%.1f sequence_angle=%.2f ")
					TEXT("sequence_z=%.1f bones=%d valid=%d seq_keys=%d seq_len=%.3f ")
					TEXT("skeleton_match=%d"),
					Component->SceneProxy != nullptr ? 1 : 0, LastRender, WorldTime,
					WorldTime - LastRender, Component->IsVisible() ? 1 : 0,
					Component->Bounds.SphereRadius,
					Component->IsPlaying() ? 1 : 0, Component->GetPosition(),
					FMath::RadiansToDegrees(ChildBone.GetRotation().GetAngle()),
					ChildBone.GetTranslation().Z, SequenceAngle, SequenceZ,
					Component->GetNumBones(), SequenceValid, SequenceKeys, SequenceLength,
					SequenceSkeletonMatches);
			}));
}
