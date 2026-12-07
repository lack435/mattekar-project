#pragma once

#include "AcRuntimeSkeletalMesh.h"
#include "AcRuntimeStaticMesh.h"
#include "Containers/ArrayView.h"

struct FReferenceSkeleton;

/**
 * A decoded ACPJ v1 joint table (issue #2722; written by datpipe RuntimeContentArchive.RestoredParts.cs,
 * validated by tools/runtime_content_archive.py): each part's parent part in the Setup hierarchy, or
 * INDEX_NONE. The runtime rig hangs every part bone off Root, so this is the only source of joints.
 */
struct FAcRestoredPartJoints
{
	uint32 SetupId = 0;
	TArray<int32> Parents;

	static bool Decode(TConstArrayView<uint8> Payload, uint32 ExpectedSetupId,
		FAcRestoredPartJoints& Out, FString& OutError);
};

/** One part of a Restored outfit: its Restored piece (part-local, unscaled, as the Classic follower
 *  mesh) and the outfit material slot each of the piece's sections draws with. */
struct FAcRestoredOutfitPiece
{
	int32 PartIndex = INDEX_NONE;
	const FAcRuntimeStaticMeshData* Mesh = nullptr;
	FVector3f Scale = FVector3f(1.0f);
	/** Parallel to Mesh->Sections. */
	TArray<int32> SectionSlots;
};

namespace AcRestoredCharacterParts
{
	/** The joint band's upper bound; a piece's band is also capped at a quarter of its reach. */
	inline constexpr float BlendCm = 10.0f;

	/**
	 * A Restored outfit (issue #2722) as one skinned mesh on the Classic rig's bones: every piece
	 * placed at its part's bind pose exactly as the Classic assembler places a part, each vertex on
	 * its own part's bone, blending toward a joint neighbour's bone within the piece's band of
	 * that joint's pivot (50/50 at the pivot). A joint's neighbour is the nearest ancestor that has
	 * a piece, and any child piece hanging from it; the pivot is the child part's bind origin.
	 * Fails when the joint table disagrees with the rig or a piece names a part out of range, and when no
	 * piece has geometry unless bAllowEmpty (worn garments, ADR 0056, will add the geometry).
	 */
	bool MakeOutfitMeshData(const FReferenceSkeleton& RigBones, const FAcRestoredPartJoints& Joints,
		TConstArrayView<FAcRestoredOutfitPiece> Pieces, FAcRuntimeSkeletalMeshData& Out, FString& OutError,
		bool bAllowEmpty = false);
}
