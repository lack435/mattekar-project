#include "AcCharacterPresentationDomain.h"
#include "AcGarmentSeams.h"

#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"

// PartNN, built once per part: every held item asks each frame.
static FName AcPartBoneName(uint32 Part)
{
	static TMap<uint32, FName> Names;
	if (const FName* Name = Names.Find(Part))
	{
		return *Name;
	}
	return Names.Add(Part, FName(*FString::Printf(TEXT("Part%02u"), Part)));
}

void UAcCharacterPresentationDomain::SeatAttachments(const FAcCoherentPresentationFrameV1& Presentation)
{
	if (!Mirror)
	{
		return;
	}
	// All character poses have been refreshed for this display frame. Retail UpdateChild
	// composes the attachment with that part's world frame, not an independently chased
	// world position. Keep this stateless: without a current pairing the mirror resumes
	// its ordinary transform path, and authored creature pilots retain their overrides.
	for (const FAcObjectAttachmentV1& Attachment : Presentation.Attachments)
	{
		if (Mirror->HasPresentationTransformOverride(Attachment.ObjectId))
		{
			continue;
		}
		const FAcActorMirrorState* ParentState = PresentationStates.Find(Attachment.ParentId);
		if (!ParentState || !ParentState->bRuntimeSkeletalRig)
		{
			continue;
		}
		ASkeletalMeshActor* Parent = Cast<ASkeletalMeshActor>(Mirror->FindMirroredActor(Attachment.ParentId));
		AActor* Child = Mirror->FindMirroredActor(Attachment.ObjectId);
		if (!Parent || !Child)
		{
			continue;
		}
		USkeletalMeshComponent* Component = Parent->GetSkeletalMeshComponent();
		const USkeletalMesh* Mesh = Component ? Component->GetSkeletalMeshAsset() : nullptr;
		if (!Mesh || Component->GetNumBones() < 2)
		{
			continue;
		}
		// Runtime rigs contain Root followed by the Setup's contiguous PartNN bones (and a Restored outfit's seam
		// ghosts after them). Retail falls back to the parent's object frame for an out-of-range part.
		FTransform PartWorld = Parent->GetActorTransform();
		if (Attachment.ParentPart < static_cast<uint32>(AcRigBoneCount(*Mesh) - 1))
		{
			const int32 BoneIndex = Component->GetBoneIndex(AcPartBoneName(Attachment.ParentPart));
			if (BoneIndex == INDEX_NONE)
			{
				continue;
			}
			PartWorld = Component->GetBoneTransform(BoneIndex);
		}
		// The part origin already includes parent scale. A retail Frame has no scale,
		// so neither the attachment offset nor the item's own size inherits it again.
		PartWorld.SetScale3D(FVector::OneVector);
		FTransform ChildWorld = Attachment.PartRelative * PartWorld;
		ChildWorld.SetScale3D(Child->GetActorScale3D());
		if (!Child->GetActorTransform().Equals(ChildWorld, KINDA_SMALL_NUMBER))
		{
			if (USceneComponent* Root = Child->GetRootComponent())
			{
				Root->SetMobility(EComponentMobility::Movable);
			}
			Child->SetActorTransform(ChildWorld, false, nullptr, ETeleportType::TeleportPhysics);
		}
	}
}
