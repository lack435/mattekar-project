// #7283 (ADR 0060 gameplay.modern.server_path): an attack on the move plays on the upper body while the legs keep the
// locomotion the native worker runs underneath it (AcPresentationLocomotion), so the feet do not skate under a swing.

#include "AcCharacterPresentationDomain.h"

#include "AcBridgeLog.h"
#include "AcCrowdTuning.h"
#include "AcLowerBodySplit.h"
#include "AcMotionCapture.h"
#include "AcNativeServerPath.h"
#include "AcRestoredOutfits.h"
#include "AcRetainedPartAnimInstance.h"
#include "AcRuntimeAnimSequence.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "Animation/AnimTypes.h"
#include "Animation/Skeleton.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "ac_bridge_protocol.h"


/** Each Setup's split, built once from its joint table and its rig's reference pose; unset when it does not split. */
static TMap<uint32, TOptional<FAcLowerBodySplit>> LowerBodySplits;

static const FAcLowerBodySplit* FindLowerBodySplit(uint32 SetupId, const USkeletalMesh& Mesh, UAcRestoredOutfits& Outfits)
{
	if (const TOptional<FAcLowerBodySplit>* Found = LowerBodySplits.Find(SetupId))
	{
		return Found->GetPtrOrNull();
	}
	FAcLowerBodySplit Split;
	FString Reason = TEXT("no joint table");
	bool bPending = false;
	const FAcRestoredPartJoints* Joints = Outfits.FindJoints(SetupId, &bPending);
	if (bPending)
	{
		return nullptr;   // still being read: ask again, and store no answer
	}
	const bool bSplits = Joints && FAcLowerBodySplit::Build(Mesh.GetRefSkeleton(), Joints->Parents, Split, Reason);
	if (bSplits)
	{
		TArray<FString> Legs;
		for (int32 Bone = 0; Bone < Split.Roles.Num(); ++Bone)
		{
			if (Split.Roles[Bone] == EAcLowerBodyRole::Lower)
			{
				Legs.Add(FString::FromInt(Bone - 1));
			}
		}
		UE_LOG(LogAcCharacter, Log, TEXT("lower body split: setup=0x%08X pelvis=part %d legs=parts %s"), SetupId,
			Split.PelvisBone - 1, *FString::Join(Legs, TEXT(",")));
	}
	else
	{
		UE_LOG(LogAcCharacter, Log, TEXT("lower body split: setup=0x%08X keeps whole-body actions (%s)"), SetupId, *Reason);
	}
	TOptional<FAcLowerBodySplit>& Stored = LowerBodySplits.Add(SetupId);
	if (bSplits)
	{
		Stored = MoveTemp(Split);
	}
	return Stored.GetPtrOrNull();
}

void UAcCharacterPresentationDomain::ForgetLowerBodySplits()
{
	LowerBodySplits.Reset();
}

bool UAcCharacterPresentationDomain::ApplyLowerBody(uint32 SetupId, const USkeletalMesh& Mesh,
	USkeletalMeshComponent& Component, FAcActorMirrorState& State, float FramesPerSecond)
{
	UAcRetainedPartAnimInstance* Instance = Cast<UAcRetainedPartAnimInstance>(Component.GetAnimInstance());
	if (!Instance)
	{
		return false;
	}
	const double Now = FPlatformTime::Seconds();
	const double Elapsed = State.LowerBodySeconds > 0.0 ? FMath::Clamp(Now - State.LowerBodySeconds, 0.0, 0.25) : 0.0;
	State.LowerBodySeconds = Now;
	uint32 AnimationId = 0;
	float Frame = 0.0f;
	const FAcLowerBodySplit* Split = nullptr;
	bool bActive = false;
	int32 SequenceBones = 0;
	if (AcCrowdTuning::IsSplitEnabled() && RuntimeSkeletalCache && PresentingObjectId != 0 &&
		(PresentingObjectFlags & (AC_OBJ_IS_CREATURE | AC_OBJ_IS_PLAYER)) == AC_OBJ_IS_CREATURE &&
		AcNativeServerPath::FindLowerBody(PresentingObjectId, AnimationId, Frame) && (AnimationId >> 24) == 0x03)
	{
		if (!RestoredOutfits)
		{
			RestoredOutfits = NewObject<UAcRestoredOutfits>(this);
		}
		Split = FindLowerBodySplit(SetupId, Mesh, *RestoredOutfits);
		UAcRuntimeAnimSequence* Sequence = nullptr;
		if (Split)
		{
			Sequence = RuntimeSkeletalCache->FindBoundSkeletalSequence(SetupId, AnimationId);
			if (!Sequence)
			{
				// Not resident yet (a clip this creature has not played): ask for it, and pose the legs once it is.
				bool bPending = false;
				if (ResolveRuntimeSkeletalMesh(SetupId, AnimationId, &bPending, nullptr))
				{
					Sequence = RuntimeSkeletalCache->FindBoundSkeletalSequence(SetupId, AnimationId);
				}
			}
		}
		const USkeleton* Skeleton = Sequence ? Sequence->GetSkeleton() : nullptr;
		SequenceBones = Skeleton ? Skeleton->GetReferenceSkeleton().GetNum() : (Sequence ? -2 : -1);
		const FReferenceSkeleton& MeshBones = Mesh.GetRefSkeleton();
		if (Skeleton && MeshBones.GetNum() == Split->Roles.Num())
		{
			// The clip's skeleton is shared (it carries other rigs' bones too): find each rig bone in it by name.
			const FReferenceSkeleton& ClipBones = Skeleton->GetReferenceSkeleton();
			const double Time = FMath::Clamp(static_cast<double>(Frame) / FramesPerSecond, 0.0,
				FMath::Max(0.0, static_cast<double>(Sequence->GetPlayLength()) - KINDA_SMALL_NUMBER));
			State.LowerBodyLegs.SetNum(Split->Roles.Num());
			bActive = true;
			for (int32 Bone = 0; bActive && Bone < Split->Roles.Num(); ++Bone)
			{
				if (Split->Roles[Bone] != EAcLowerBodyRole::Lower && Split->Roles[Bone] != EAcLowerBodyRole::Pelvis)
				{
					State.LowerBodyLegs[Bone] = FTransform::Identity;
					continue;
				}
				const int32 ClipBone = ClipBones.FindBoneIndex(MeshBones.GetBoneName(Bone));
				bActive = ClipBone != INDEX_NONE;
				if (bActive)
				{
					Sequence->GetBoneTransform(State.LowerBodyLegs[Bone], FSkeletonPoseBoneIndex(ClipBone),
						FAnimExtractContext(Time), /*bUseRawData=*/false);
				}
			}
		}
	}
	if (AnimationId != 0)
	{
		UE_LOG(LogAcCharacter, VeryVerbose,
			TEXT("lower body trace: obj=0x%08X legs=0x%08X split=%d sequence_bones=%d (split %d) active=%d"),
			PresentingObjectId, AnimationId, Split ? 1 : 0, SequenceBones, Split ? Split->Roles.Num() : 0, bActive ? 1 : 0);
	}
	if (bActive != (State.LowerBodyWeight > 0.0f && State.bLowerBodyApplied))
	{
		UE_LOG(LogAcCharacter, Verbose, TEXT("lower body %s: obj=0x%08X setup=0x%08X legs=0x%08X frame=%.1f"),
			bActive ? TEXT("on") : TEXT("off"), PresentingObjectId, SetupId, AnimationId, Frame);
	}
	const float Step = static_cast<float>(Elapsed / AcCrowdTuning::GetSplitFadeSeconds());
	State.LowerBodyWeight = bActive ? FMath::Min(1.0f, State.LowerBodyWeight + Step)
		: FMath::Max(0.0f, State.LowerBodyWeight - Step);
	if (!Split && State.LowerBodyWeight > 0.0f)
	{
		// Fading out: the split this Setup had.
		const TOptional<FAcLowerBodySplit>* Known = LowerBodySplits.Find(SetupId);
		Split = Known ? Known->GetPtrOrNull() : nullptr;
	}
	if (!Split || State.LowerBodyLegs.Num() != Split->Roles.Num())
	{
		State.LowerBodyWeight = 0.0f;
	}
	if (AcMotionCapture::IsRecording())
	{
		AcMotionCapture::RecordLowerBody(PresentingObjectId, State.LowerBodyWeight);
	}
	if (State.LowerBodyWeight <= 0.0f)
	{
		State.LowerBodyLegs.Reset();
		if (!State.bLowerBodyApplied)
		{
			return false;
		}
		Instance->SetLowerBody({}, FAcLowerBodySplit(), 0.0f);
		State.bLowerBodyApplied = false;
		return true;
	}
	FAcLowerBodySplit Tuned = *Split;
	Tuned.PelvisShare = AcCrowdTuning::GetSplitPelvisShare();
	Instance->SetLowerBody(State.LowerBodyLegs, Tuned, State.LowerBodyWeight);
	State.bLowerBodyApplied = true;
	return true;
}
