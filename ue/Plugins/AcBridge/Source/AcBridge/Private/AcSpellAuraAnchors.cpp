#include "AcSpellAuraAnchors.h"

#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Actor.h"
#include "NiagaraComponent.h"

static const FName AcSpellAuraAnchorCountParameter(TEXT("User.AnchorCount"));
static const FName AcSpellAuraAnchorParameters[AcSpellAuraAnchors::MaxCount] = {
	FName(TEXT("User.Anchor0")), FName(TEXT("User.Anchor1")), FName(TEXT("User.Anchor2")), FName(TEXT("User.Anchor3")),
	FName(TEXT("User.Anchor4")), FName(TEXT("User.Anchor5")), FName(TEXT("User.Anchor6")), FName(TEXT("User.Anchor7"))};

TArray<int32, TInlineAllocator<AcSpellAuraAnchors::MaxCount>> AcSpellAuraAnchors::ChooseBones(const AActor& Actor)
{
	TArray<int32, TInlineAllocator<MaxCount>> Chosen;
	const USkeletalMeshComponent* Body = Actor.FindComponentByClass<USkeletalMeshComponent>();
	const int32 BoneCount = Body ? Body->GetNumBones() : 0;
	if (BoneCount <= 0)
	{
		return Chosen;
	}
	// By height: a spell that climbs or sinks along the body passes each in turn.
	TArray<TPair<double, int32>, TInlineAllocator<64>> ByHeight;
	for (int32 Bone = 0; Bone < BoneCount; ++Bone)
	{
		ByHeight.Emplace(Body->GetBoneTransform(Bone).GetLocation().Z, Bone);
	}
	ByHeight.Sort([](const TPair<double, int32>& A, const TPair<double, int32>& B)
	{
		return A.Key < B.Key || (A.Key == B.Key && A.Value < B.Value);
	});
	const int32 Count = FMath::Min(MaxCount, BoneCount);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		// The middle of each of Count equal runs of the sorted bones.
		Chosen.Add(ByHeight[((2 * Index + 1) * BoneCount) / (2 * Count)].Value);
	}
	return Chosen;
}

void AcSpellAuraAnchors::Drive(UNiagaraComponent& Aura, const AActor& Actor, TConstArrayView<int32> Bones)
{
	const USkeletalMeshComponent* Body = Actor.FindComponentByClass<USkeletalMeshComponent>();
	int32 Count = 0;
	if (Body)
	{
		const FTransform& Space = Aura.GetComponentTransform();
		for (const int32 Bone : Bones)
		{
			if (Count < MaxCount && Bone >= 0 && Bone < Body->GetNumBones())
			{
				Aura.SetVariableVec3(AcSpellAuraAnchorParameters[Count],
					Space.InverseTransformPosition(Body->GetBoneTransform(Bone).GetLocation()));
				++Count;
			}
		}
	}
	Aura.SetVariableFloat(AcSpellAuraAnchorCountParameter, static_cast<float>(Count));
}
