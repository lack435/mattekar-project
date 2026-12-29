#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

class UMaterialInterface;
class USkeletalMesh;
class USkeleton;
class USkinnedMeshComponent;

/**
 * One render section of a runtime skeletal mesh: a contiguous index range sharing a source AC
 * surface (0x08) and therefore one material slot. Zero-cook world-art A2b partitions a rig's
 * concatenated part geometry into these so each part surface can carry its own textured material,
 * instead of the single grey default section A2a shipped.
 */
struct FAcRuntimeSkeletalMeshSection
{
	uint32 SurfaceId = 0;
	uint32 FirstIndex = 0;
	uint32 IndexCount = 0;
	/** Slot into the per-mesh material array (built from SlotMaterials at Build time). */
	int32 MaterialIndex = 0;
	/** Owning AC part (rig part index, i.e. bone Part%02d). Material slots dedup per (part, surface)
	 *  so one part's section can be hidden or recomposed (A2b-2b runtime composition) without
	 *  touching another part that happens to share the same AC surface. INDEX_NONE on legacy meshes. */
	int32 PartIndex = INDEX_NONE;
};

/** One bone of a runtime-built reference skeleton. Parent must precede its children. */
struct FAcRuntimeSkeletalBone
{
	FName Name;
	int32 ParentIndex = INDEX_NONE;
	FTransform Pose = FTransform::Identity;
};

/**
 * Up to four authored influences. Defaults retain the one-influence Local part path.
 */
struct FAcRuntimeSkinnedVertex
{
	FVector3f Position = FVector3f::ZeroVector;
	FVector3f TangentX = FVector3f(1.0f, 0.0f, 0.0f);
	FVector3f TangentZ = FVector3f(0.0f, 0.0f, 1.0f);
	FVector2f UV = FVector2f::ZeroVector;
	/** Second UV channel; written only when FAcRuntimeSkeletalMeshData::NumTexCoords is 2. */
	FVector2f UV1 = FVector2f::ZeroVector;
	/** Vertex colour; uploaded only when FAcRuntimeSkeletalMeshData::bVertexColors is set. */
	FColor Color = FColor::White;
	uint16 BoneIndex = 0;
	uint16 AdditionalBoneIndices[3] = {};
	float BoneWeights[4] = {1.0f, 0.0f, 0.0f, 0.0f};
	float TangentSign = 1.0f;
	uint16 InfluenceBone(int32 Index) const
	{
		return Index == 0 ? BoneIndex : AdditionalBoneIndices[Index - 1];
	}
	/** The bone that moves it most; the first of equals. */
	uint16 StrongestBone() const
	{
		int32 Strongest = 0;
		for (int32 Influence = 1; Influence < 4; ++Influence)
		{
			Strongest = BoneWeights[Influence] > BoneWeights[Strongest] ? Influence : Strongest;
		}
		return InfluenceBone(Strongest);
	}
};

struct FAcRuntimeSkeletalMeshData
{
	TArray<FAcRuntimeSkeletalBone> Bones;
	TArray<FAcRuntimeSkinnedVertex> Vertices;
	TArray<uint32> Indices;
	/** Contiguous, non-overlapping index ranges covering the whole index buffer, each with the
	 *  material slot it draws with. Empty means "one default-material section over everything" --
	 *  the pre-A2b shape, still accepted so legacy/untextured meshes build unchanged. */
	TArray<FAcRuntimeSkeletalMeshSection> Sections;
	/** 1, or 2 when the vertices carry UV1. */
	int32 NumTexCoords = 1;
	/** Upload the per-vertex colours instead of a white buffer. */
	bool bVertexColors = false;
};

/** A coarser level of detail of a runtime-built skeletal mesh: its data (on the LOD0 bones) and the screen size below
 *  which it draws. */
struct FAcRuntimeSkeletalMeshLod
{
	const FAcRuntimeSkeletalMeshData* Data = nullptr;
	float ScreenSize = 0.3f;
};

/**
 * What measuring a pose of a rigid rig needs once its vertices are gone: each bone's parent and
 * parent-relative reference pose, and the box of the vertices that bone moves, in its own space.
 */
struct FAcRuntimeSkeletalBoundsBasis
{
	TArray<int32> ParentIndices;
	TArray<FTransform> ReferencePoses;
	/** Invalid for a bone no vertex follows. */
	TArray<FBox3f> BoneBoxes;
	/**
	 * Each vertex once, with the bone that moves it most: the figure as it is drawn, near enough to frame or point at.
	 * A garment's skirt follows several bones, and BoneBoxes gives each the whole of it. Empty when it was not measured.
	 */
	TArray<FBox3f> OwnBoxes;
	/** A point on the figure's underside, near the lowest it reaches at rest: a person's soles. */
	struct FSole
	{
		int32 Bone = INDEX_NONE;
		/** In the bone's space. */
		FVector3f Point = FVector3f::ZeroVector;
	};
	/** A few centimetres apart. Empty when it was not measured. */
	TArray<FSole> Soles;

	/** The boxes to frame or point at a figure with. */
	const TArray<FBox3f>& GetFigureBoxes() const { return OwnBoxes.IsEmpty() ? BoneBoxes : OwnBoxes; }
};

/** A mesh's checked levels with their render buffers filled, ready for BuildPrepared (FAcRuntimeSkeletalMesh::Prepare). */
struct FAcRuntimeSkeletalPrepared;

/**
 * Builds a USkeletalMesh and its USkeleton with no editor data.
 *
 * FSkeletalMeshLODRenderData::BuildFromLODModel is #if WITH_EDITOR, so the render buffers
 * are populated directly and InitResources is called on them. The primitives that path
 * needs -- AllocateResourceForRendering, InitResources, FReferenceSkeletonModifier -- are
 * all ungated; only the convenience wrapper is editor-only.
 */
class FAcRuntimeSkeletalMesh
{
public:
	/**
	 * Build with one material per section slot. SlotMaterials is indexed by
	 * FAcRuntimeSkeletalMeshSection::MaterialIndex; a null entry (or a section whose slot is out of
	 * range) falls back to the engine default surface material, so an untextured rig still builds.
	 * When Data.Sections is empty the whole mesh is one default-material section.
	 */
	static USkeletalMesh* Build(
		const FAcRuntimeSkeletalMeshData& Data,
		TConstArrayView<UMaterialInterface*> SlotMaterials,
		USkeleton*& OutSkeleton, FString& OutError);

	/**
	 * Build against an existing skeleton whose bones match Data.Bones (same names, parents and
	 * poses), so the new mesh plays that skeleton's sequences unchanged -- a Restored character
	 * skin shares the Classic rig's USkeleton (issue #2718). Fails when the bones disagree.
	 */
	static USkeletalMesh* BuildWithSkeleton(
		const FAcRuntimeSkeletalMeshData& Data,
		TConstArrayView<UMaterialInterface*> SlotMaterials,
		USkeleton& Skeleton, FString& OutError);

	/** As above, with coarser levels of detail after Data (LOD0): each on the same bones, drawing the same material
	 *  slots, below its screen size (UE's bounds-sphere measure, falling from level to level). */
	static USkeletalMesh* BuildWithSkeleton(
		const FAcRuntimeSkeletalMeshData& Data,
		TConstArrayView<struct FAcRuntimeSkeletalMeshLod> CoarserLods,
		TConstArrayView<UMaterialInterface*> SlotMaterials,
		USkeleton& Skeleton, FString& OutError);

	/**
	 * Any thread: the part of BuildWithSkeleton whose cost grows with the mesh -- checking every level, its bounds and
	 * its vertex, weight and index buffers -- with no engine object made. Null with OutError when a level is refused.
	 * With bKeepGeometry false a packaged game frees the buffers' own copy of the geometry once the GPU has it, as it does
	 * for imported meshes; nothing can read the mesh's vertices, weights or triangles after that.
	 */
	static TSharedPtr<FAcRuntimeSkeletalPrepared> Prepare(const FAcRuntimeSkeletalMeshData& Data,
		TConstArrayView<struct FAcRuntimeSkeletalMeshLod> CoarserLods, FString& OutError, bool bKeepGeometry = true);
	/** Game thread: the mesh BuildWithSkeleton makes, from what Prepare filled for the same Data. Takes Prepared's
	 *  buffers, so each is built once. */
	static USkeletalMesh* BuildPrepared(const FAcRuntimeSkeletalMeshData& Data, FAcRuntimeSkeletalPrepared& Prepared,
		TConstArrayView<UMaterialInterface*> SlotMaterials, USkeleton& Skeleton, FString& OutError);

	/** Build with coarser levels of detail after Data (LOD0), as BuildWithSkeleton's, on a new skeleton. */
	static USkeletalMesh* Build(
		const FAcRuntimeSkeletalMeshData& Data,
		TConstArrayView<struct FAcRuntimeSkeletalMeshLod> CoarserLods,
		TConstArrayView<UMaterialInterface*> SlotMaterials,
		USkeleton*& OutSkeleton, FString& OutError);

	/** Convenience: build with the engine default material on every section (the spike/proof path). */
	static USkeletalMesh* Build(
		const FAcRuntimeSkeletalMeshData& Data, USkeleton*& OutSkeleton, FString& OutError);

	static FAcRuntimeSkeletalBoundsBasis MakeBoundsBasis(const FAcRuntimeSkeletalMeshData& Data);

	/**
	 * Component-space box around every key of a key-major FTransform3f pose stream, one
	 * parent-relative track per bone; a bone past the last track holds its reference pose.
	 * Invalid when the stream does not match its counts or no bone carries geometry.
	 */
	static FBox MeasurePoseStream(const FAcRuntimeSkeletalBoundsBasis& Basis,
		TConstArrayView<uint8> Stream, int32 TrackCount, int32 KeyCount);

	/**
	 * Component-space box around one pose given as component-space bone transforms, one per bone
	 * of Basis: for a rig driven pose by pose rather than by a known clip. Invalid when the pose
	 * does not cover every bone or no bone carries geometry.
	 */
	static FBox MeasureComponentPose(const FAcRuntimeSkeletalBoundsBasis& Basis,
		TConstArrayView<FTransform> ComponentPoses);

	/**
	 * World box around the pose Component draws now, from Basis's per-bone boxes. The mesh's own
	 * bounds only ever widen (IncludeBounds) and so cover every pose the rig has played; framing a
	 * shot by them shows a speck (#4389). Invalid when Basis does not match the component's bones or
	 * no bone carries geometry.
	 */
	static FBox MeasureDrawnPose(const FAcRuntimeSkeletalBoundsBasis& Basis, const USkinnedMeshComponent& Component);

	/**
	 * Widen the mesh's bounds to include Box; never shrinks them. A runtime rig has no physics
	 * asset, so the engine bounds every pose with these: left at the reference pose, an open
	 * door's leaf swings outside them and occlusion culls it behind its own closed-door box.
	 */
	static void IncludeBounds(USkeletalMesh& Mesh, const FBox& Box);
};
