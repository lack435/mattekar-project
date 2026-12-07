#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Transform.h"

struct FReferenceSkeleton;

/** What each mesh bone of a runtime rig takes when the legs play another clip than the body (#7283). */
enum class EAcLowerBodyRole : uint8
{
	None,   // the root: untouched
	Lower,  // a leg: posed from the locomotion clip
	Pelvis, // the part the legs and the torso hang from: halfway between the two
	Upper,  // the rest: the action's pose, carried rigidly by the pelvis
};

/**
 * #7283 (ADR 0060 gameplay.modern.server_path): an attack on the move plays on the upper body while the legs keep the
 * locomotion cycle. The split comes from the Setup's part tree (the runtime rig itself is flat: every part bone hangs
 * off Root) and its rest pose. Only a biped splits: one root part (the pelvis) with exactly two child chains that
 * reach the ground (the legs) and at least one that does not (the torso). Quadrupeds, fliers and anything else keep
 * the whole-body action.
 */
struct FAcLowerBodySplit
{
	/** By mesh bone index. */
	TArray<EAcLowerBodyRole> Roles;
	int32 PelvisBone = INDEX_NONE;
	/** How far the pelvis follows the legs rather than the action (0-1); the upper body rides it. */
	float PelvisShare = 0.5f;

	bool IsValid() const { return PelvisBone != INDEX_NONE; }

	/**
	 * PartParents is the Setup's joint table (each part's parent part, or INDEX_NONE); part i is mesh bone i + 1. Fails
	 * with the reason when the rig is not a biped this can split.
	 */
	static bool Build(const FReferenceSkeleton& RefSkeleton, TConstArrayView<int32> PartParents, FAcLowerBodySplit& Out,
		FString& OutReason);

	/**
	 * Pose (local bone transforms, as the clip evaluated them) with the legs from Legs by Weight: the legs blend toward
	 * the locomotion, the pelvis goes PelvisShare of the way, and the upper body rides the pelvis rigidly, so a lunge
	 * over running legs stays one body. Legs is by mesh bone index.
	 */
	template <typename PoseType>
	void Apply(PoseType& Pose, TConstArrayView<FTransform> Legs, float Weight) const;
};

/** Pose is anything indexable by mesh bone that yields FTransform& (a test array, or a compact-pose adapter). */
template <typename PoseType>
void FAcLowerBodySplit::Apply(PoseType& Pose, TConstArrayView<FTransform> Legs, float Weight) const
{
	if (!IsValid() || Weight <= 0.0f || Legs.Num() < Roles.Num())
	{
		return;
	}
	const FTransform* ActionPelvis = Pose.Find(PelvisBone);
	if (!ActionPelvis)
	{
		return;
	}
	const FTransform From = *ActionPelvis;
	FTransform Pelvis = From;
	Pelvis.BlendWith(Legs[PelvisBone], PelvisShare * Weight);
	for (int32 Bone = 0; Bone < Roles.Num(); ++Bone)
	{
		FTransform* Target = Pose.Find(Bone);
		if (!Target)
		{
			continue;
		}
		if (Roles[Bone] == EAcLowerBodyRole::Lower)
		{
			Target->BlendWith(Legs[Bone], Weight);
		}
		else if (Roles[Bone] == EAcLowerBodyRole::Upper)
		{
			*Target = Target->GetRelativeTransform(From) * Pelvis;
		}
	}
	*Pose.Find(PelvisBone) = Pelvis;
}
