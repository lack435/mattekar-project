#pragma once

#include "AcRuntimeSkeletalMesh.h"
#include "Engine/AssetUserData.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "AcGarmentSeams.generated.h"

struct FAcCreaturePilotSplit;
class USkeletalMesh;

/**
 * A Restored outfit cut at the retail parts it blends across (#4520), as a remastered creature's body is
 * (AcCreaturePilotSeams). Retail's parts are separate rigid meshes, so its body comes apart cleanly when a clip carries a
 * part out of its socket (the Undead death); an outfit vertex blended between two parts -- a garment's, or a body piece's
 * within its joint band (AcRestoredCharacterParts) -- stretched across the gap. Each triangle now belongs to the part its
 * corners weigh most toward, and weight on another part's bone moves to a ghost of that bone: one appended after the
 * rig's, posed each evaluation (AcRetainedPartAnimInstance) where its source part is while their joint holds (so the
 * outfit skins exactly as baked) and, once retail carries the two apart (FAcCreaturePilotFit::SeamOpening), where the
 * source would be if it rode the island's own part. Cut edges stay open: a garment is open cloth, where a cap would span
 * a skirt's hem. ac.CreaturePilot.Seams 0 keeps every joint closed, for A/B.
 */
struct FAcGarmentSeams
{
	struct FGhost
	{
		/** The ghost's mesh bone. */
		int32 Bone = INDEX_NONE;
		/** The part bone it copies. */
		int32 Source = INDEX_NONE;
		/** The part bone of the island it serves. */
		int32 Island = INDEX_NONE;
		/** Its index in Joints. */
		int32 Joint = INDEX_NONE;
	};
	/** Two parts a garment blends across, and where it does (the mean rest position of the vertices it blends there). */
	struct FJoint
	{
		int32 BoneA = INDEX_NONE;
		int32 BoneB = INDEX_NONE;
		FVector Anchor = FVector::ZeroVector;
	};
	TArray<FGhost> Ghosts;
	TArray<FJoint> Joints;
	/** Every mesh bone's reference pose against the root (the rig is flat: every part hangs off it). */
	TArray<FTransform> Reference;
	/** The rig's size at rest (its parts' largest extent): a joint's separation is measured against it. */
	double Scale = 0;

	/** The seams of Outfit (before the split) cut as Split, or null when nothing in it blends across parts. */
	static TSharedPtr<const FAcGarmentSeams> Build(const FAcRuntimeSkeletalMeshData& Outfit, const FAcCreaturePilotSplit& Split);
	/** Each ghost's pose against the root, in Ghosts' order, from each part bone's (PoseOf, by mesh bone). */
	void Pose(TFunctionRef<FTransform(int32 Bone)> PoseOf, TArray<FTransform>& OutGhosts) const;
};

/** The rig's own bones in Mesh (Root and its parts): its reference skeleton less the seam ghosts a Restored outfit
 *  appends after them. Code that counts parts from a presented mesh reads this, not the skeleton's size. */
int32 AcRigBoneCount(const USkeletalMesh& Mesh);

/** An outfit mesh's garment seams, which its animation poses (AcRetainedPartAnimInstance). */
UCLASS(Transient)
class UAcGarmentSeamData final : public UAssetUserData
{
	GENERATED_BODY()

public:
	void SetSeams(TSharedPtr<const FAcGarmentSeams> InSeams) { Seams = MoveTemp(InSeams); }
	TSharedPtr<const FAcGarmentSeams> GetSeams() const { return Seams; }

private:
	TSharedPtr<const FAcGarmentSeams> Seams;
};
