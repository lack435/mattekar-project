#include "AcCharacterPresentationDomain.h"

#include "AcBodyPipelines.h"
#include "AcDomainProfile.h"
#include "AcRuntimeAnimSequence.h"
#include "AcRetainedPartAnimInstance.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcTeleportGate.h"
#include "AcWorldTeardownHelpers.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/SkeletalMesh.h"

static void ClearRuntimeBindingReferences(
	USkeletalMeshComponent& Component, USkeletalMesh* Mesh, UAcRuntimeAnimSequence* Sequence)
{
	// SetAnimation(nullptr) does nothing when animation is disabled. Clear the instance directly,
	// and also its saved animation: a subsequent InitAnim may otherwise restore the released asset.
	if (UAnimSingleNodeInstance* SingleNode = Component.GetSingleNodeInstance();
		SingleNode && SingleNode->GetAnimationAsset() == Sequence)
	{
		SingleNode->SetAnimationAsset(nullptr);
	}
	if (Component.AnimationData.AnimToPlay == Sequence)
	{
		Component.AnimationData.AnimToPlay = nullptr;
	}
	if (Component.GetSkeletalMeshAsset() == Mesh)
	{
		Component.EmptyOverrideMaterials();
		Component.SetSkeletalMesh(nullptr);
		Component.ClearAnimScriptInstance();
	}
}

bool UAcCharacterPresentationDomain::BindRuntimeSkeletalAnimation(
	USkeletalMeshComponent& Component, uint32 SetupId, uint32 MotionKey, bool bLooping,
	bool bMirroredActor, uint32 ObjectId)
{
	check(IsInGameThread());
	if (!RuntimeSkeletalCache || !Component.bEnableAnimation)
	{
		return false;
	}
	const TWeakObjectPtr<USkeletalMeshComponent> ComponentKey(&Component);
	FRuntimeSkeletalBinding* Previous = RuntimeSkeletalBindings.Find(ComponentKey);
	// The binding records the PRESENTED mesh (a Restored outfit or the Classic rig, issue #2722); a
	// change of that choice for the same (Setup, Motion) must rebind, not keep the previous mesh.
	USkeletalMesh* ExpectedMesh = PresentedRuntimeMesh(
		SetupId, MotionKey, RuntimeSkeletalCache->FindBoundSkeletalMesh(SetupId, MotionKey));
	if (Previous && Previous->SetupId == SetupId && Previous->MotionKey == MotionKey &&
		Previous->bMirroredActor == bMirroredActor && Component.GetSkeletalMeshAsset() == Previous->Mesh.Get() &&
		(ExpectedMesh == nullptr || ExpectedMesh == Previous->Mesh.Get()))
	{
		const UAnimSingleNodeInstance* SingleNode = Cast<UAcRetainedPartAnimInstance>(Component.GetAnimInstance());
		if ((SingleNode && SingleNode->GetAnimationAsset() == Previous->Sequence.Get()) ||
			(!Component.IsRegistered() && Component.AnimationData.AnimToPlay == Previous->Sequence.Get() &&
				Component.GetAnimClass() == UAcRetainedPartAnimInstance::StaticClass() &&
				Component.GetAnimationMode() == EAnimationMode::AnimationBlueprint))
		{
			Previous->ObjectId = ObjectId != 0 ? ObjectId : Previous->ObjectId;
			return true;
		}
	}
	USkeletalMesh* RigidMesh = RuntimeSkeletalCache->AcquireBoundSkeletalMesh(SetupId, MotionKey);
	if (!RigidMesh)
	{
		return false;
	}
	// The pin is on the cache's Classic rig; a Restored outfit shares its skeleton and sequences.
	USkeletalMesh* Mesh = PresentedRuntimeMesh(SetupId, MotionKey, RigidMesh);
	UAcRuntimeAnimSequence* Sequence = RuntimeSkeletalCache->FindBoundSkeletalSequence(SetupId, MotionKey);
	if (!Sequence)
	{
		RuntimeSkeletalCache->ReleaseBoundSkeletalMesh(SetupId, MotionKey);
		return false;
	}
	// Acquire before replacing any component references. Both sequences stay accounted during the
	// swap, even when they share the same rig; only after replacement can the prior pin be released.
	const TOptional<FRuntimeSkeletalBinding> PreviousBinding = Previous
		? TOptional<FRuntimeSkeletalBinding>(*Previous) : TOptional<FRuntimeSkeletalBinding>();
	FSingleAnimationPlayData PreviousPlayback = Component.AnimationData;
	if (PreviousBinding.IsSet())
	{
		if (UAnimSingleNodeInstance* PreviousInstance = Component.GetSingleNodeInstance())
		{
			PreviousPlayback.PopulateFrom(PreviousInstance);
		}
	}
	Component.AnimationData.AnimToPlay = Sequence;
	Component.AnimationData.bSavedLooping = bLooping;
	Component.AnimationData.bSavedPlaying = true;
	// Mirrored actors wait for retail phase; local scenery owns its default animation clock.
	Component.AnimationData.SavedPlayRate = bMirroredActor ? 0.0f : 1.0f;
	Component.AnimationData.SavedPosition = 0.0f;
	AcDomainProfile::FStep Step(TEXT("bind mesh"));
	Component.SetSkeletalMesh(Mesh);
	AcBodyPipelines::Request(Component, Assets);
	Component.SetAnimInstanceClass(UAcRetainedPartAnimInstance::StaticClass());
	if (Component.IsRegistered())
	{
		if (UAnimSingleNodeInstance* Instance = Component.GetSingleNodeInstance())
		{
			Component.AnimationData.Initialize(Instance);
		}
	}
	const UAnimSingleNodeInstance* SingleNode = Component.GetSingleNodeInstance();
	const bool bBound = Component.GetSkeletalMeshAsset() == Mesh &&
		((SingleNode && SingleNode->GetAnimationAsset() == Sequence) ||
			(!Component.IsRegistered() && Component.AnimationData.AnimToPlay == Sequence));
	if (!bBound)
	{
		if (PreviousBinding.IsSet())
		{
			// Retain the prior pin until a replacement actually binds. Saved playback also restores
			// the held pose if registration/animation initialization is currently unavailable.
			Component.AnimationData = PreviousPlayback;
			Component.SetSkeletalMesh(PreviousBinding->Mesh.Get());
			Component.SetAnimInstanceClass(UAcRetainedPartAnimInstance::StaticClass());
			if (Component.IsRegistered() && !Component.GetSingleNodeInstance())
			{
				Component.InitAnim(true);
			}
			if (UAnimSingleNodeInstance* PreviousInstance = Component.GetSingleNodeInstance())
			{
				PreviousPlayback.Initialize(PreviousInstance);
			}
		}
		else
		{
			ClearRuntimeBindingReferences(Component, Mesh, Sequence);
		}
		RuntimeSkeletalCache->ReleaseBoundSkeletalMesh(SetupId, MotionKey);
		return false;
	}
	if (PreviousBinding.IsSet())
	{
		RuntimeSkeletalCache->ReleaseBoundSkeletalMesh(
			PreviousBinding->SetupId, PreviousBinding->MotionKey);
	}
	FRuntimeSkeletalBinding Binding;
	Binding.SetupId = SetupId;
	Binding.MotionKey = MotionKey;
	Binding.bMirroredActor = bMirroredActor;
	Binding.ObjectId = ObjectId;
	if (bMirroredActor && Binding.ObjectId == 0 && Mirror)
	{
		for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : Mirror->GetMirroredActors())
		{
			if (Pair.Value.Get() == Component.GetOwner())
			{
				Binding.ObjectId = Pair.Key;
				break;
			}
		}
	}
	Binding.Mesh = Mesh;
	Binding.Sequence = Sequence;
	if (bMirroredActor) { MirroredSkeletalBindings.Add(ComponentKey); }
	RuntimeSkeletalBindings.Add(ComponentKey, MoveTemp(Binding));
	return true;
}

void UAcCharacterPresentationDomain::SwapRuntimeBody(USkeletalMeshComponent& Component, USkeletalMesh& Body)
{
	check(IsInGameThread());
	FRuntimeSkeletalBinding* Binding = RuntimeSkeletalBindings.Find(TWeakObjectPtr<USkeletalMeshComponent>(&Component));
	if (!Binding)
	{
		return;
	}
	FSingleAnimationPlayData Playback = Component.AnimationData;
	if (UAnimSingleNodeInstance* Instance = Component.GetSingleNodeInstance())
	{
		Playback.PopulateFrom(Instance);
	}
	Component.EmptyOverrideMaterials();
	Component.SetSkeletalMesh(&Body);
	Component.AnimationData = Playback;
	AcBodyPipelines::Request(Component, Assets);
	Component.SetAnimInstanceClass(UAcRetainedPartAnimInstance::StaticClass());
	if (UAnimSingleNodeInstance* Instance = Component.GetSingleNodeInstance())
	{
		Playback.Initialize(Instance);
	}
	Binding->Mesh = &Body;
	// An attachment keeps following the old mesh's bone until it is made again.
	for (USceneComponent* Child : TArray<TObjectPtr<USceneComponent>>(Component.GetAttachChildren()))
	{
		if (const FName Socket = Child ? Child->GetAttachSocketName() : NAME_None; !Socket.IsNone())
		{
			Child->DetachFromComponent(FDetachmentTransformRules::KeepRelativeTransform);
			Child->AttachToComponent(&Component, FAttachmentTransformRules::KeepRelativeTransform, Socket);
		}
	}
	if (Component.IsRegistered())
	{
		Component.TickAnimation(0.0f, false);
		Component.RefreshBoneTransforms();
	}
}

void UAcCharacterPresentationDomain::DetachRuntimeSkeletalBinding(USkeletalMeshComponent& Component)
{
	check(IsInGameThread());
	const TWeakObjectPtr<USkeletalMeshComponent> ComponentKey(&Component);
	if (const FRuntimeSkeletalBinding* Binding = RuntimeSkeletalBindings.Find(ComponentKey))
	{
		ClearRuntimeBindingReferences(Component, Binding->Mesh.Get(), Binding->Sequence.Get());
		if (RuntimeSkeletalCache)
		{
			RuntimeSkeletalCache->ReleaseBoundSkeletalMesh(Binding->SetupId, Binding->MotionKey);
		}
		RuntimeSkeletalBindings.Remove(ComponentKey);
	}
}

void UAcCharacterPresentationDomain::ForEachPresentedCharacter(
	TFunctionRef<void(USkeletalMeshComponent& Component, uint32 ObjectId)> Visit) const
{
	for (const TWeakObjectPtr<USkeletalMeshComponent>& Key : MirroredSkeletalBindings)
	{
		USkeletalMeshComponent* Component = Key.Get();
		const FRuntimeSkeletalBinding* Binding = Component ? RuntimeSkeletalBindings.Find(Key) : nullptr;
		if (Binding && Binding->bMirroredActor && Binding->ObjectId != 0 &&
			Component->GetSkeletalMeshAsset() == Binding->Mesh.Get())
		{
			Visit(*Component, Binding->ObjectId);
		}
	}
}

void UAcCharacterPresentationDomain::DetachRuntimeSkeletalBinding(ASkeletalMeshActor& Actor)
{
	if (USkeletalMeshComponent* Component = Actor.GetSkeletalMeshComponent())
	{
		DetachRuntimeSkeletalBinding(*Component);
	}
}

/** The actor is retired, but destruction is deferred. End socket attachments while the
 *  rig still has its mesh, keeping the children's last real pose until they are destroyed.
 *  A later transform update must not query PartNN on the released rig. */
static void EndSocketAttachments(USkeletalMeshComponent& Rig)
{
	const TArray<TObjectPtr<USceneComponent>> Children = Rig.GetAttachChildren();
	for (USceneComponent* Child : Children)
	{
		if (Child && !Child->GetAttachSocketName().IsNone())
		{
			Child->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
		}
	}
}

void UAcCharacterPresentationDomain::ReleaseRetiredActorBindings(AActor& Actor)
{
	check(IsInGameThread());
	if (RuntimeSkeletalBindings.IsEmpty())
	{
		return;
	}
	Actor.ForEachComponent<USkeletalMeshComponent>(false, [this](USkeletalMeshComponent* Component)
	{
		if (RuntimeSkeletalBindings.Contains(TWeakObjectPtr<USkeletalMeshComponent>(Component)))
		{
			EndSocketAttachments(*Component);
		}
		DetachRuntimeSkeletalBinding(*Component);
	});
}

void UAcCharacterPresentationDomain::DetachAllRuntimeSkeletalBindings(const AActor* PreservedPreview)
{
	check(IsInGameThread());
	for (auto Iterator = RuntimeSkeletalBindings.CreateIterator(); Iterator; ++Iterator)
	{
		const FRuntimeSkeletalBinding& Binding = Iterator.Value();
		if (USkeletalMeshComponent* Component = Iterator.Key().Get())
		{
			if (PreservedPreview != nullptr && Component->GetOwner() == PreservedPreview) { continue; }
			if (!AcWorldTeardown::IsWorldTearingDown(Component->GetWorld()))
			{
				// The world left behind goes in slices, so its rigs stand a moment longer without their mesh.
				if (TeleportGate && TeleportGate->HidesWorldLeft()) { EndSocketAttachments(*Component); }
				ClearRuntimeBindingReferences(*Component, Binding.Mesh.Get(), Binding.Sequence.Get());
			}
		}
		if (RuntimeSkeletalCache)
		{
			RuntimeSkeletalCache->ReleaseBoundSkeletalMesh(Binding.SetupId, Binding.MotionKey);
		}
		Iterator.RemoveCurrent();
	}
}

bool UAcCharacterPresentationDomain::ReleaseStaleBinding(
	const TWeakObjectPtr<USkeletalMeshComponent>& Key, const FRuntimeSkeletalBinding& Binding)
{
	USkeletalMeshComponent* Component = Key.Get();
	const bool bRetired = Component && Binding.bMirroredActor && Binding.ObjectId != 0 && Mirror &&
		Mirror->FindMirroredActor(Binding.ObjectId) != Component->GetOwner() &&
		Mirror->FindDyingCreatureActor(Binding.ObjectId) != Component->GetOwner();
	if (bRetired)
	{
		ClearRuntimeBindingReferences(*Component, Binding.Mesh.Get(), Binding.Sequence.Get());
	}
	if (Component && !bRetired)
	{
		const UAnimSingleNodeInstance* SingleNode = Component->GetSingleNodeInstance();
		const bool bUsesMesh = Component->GetSkeletalMeshAsset() == Binding.Mesh.Get();
		const bool bUsesSequence = SingleNode && SingleNode->GetAnimationAsset() == Binding.Sequence.Get();
		if (bUsesMesh || bUsesSequence)
		{
			return false;  // includes held poses and an incomplete external swap
		}
		if (Component->AnimationData.AnimToPlay == Binding.Sequence.Get())
		{
			Component->AnimationData.AnimToPlay = nullptr;
		}
	}
	if (RuntimeSkeletalCache)
	{
		RuntimeSkeletalCache->ReleaseBoundSkeletalMesh(Binding.SetupId, Binding.MotionKey);
	}
	return true;
}

bool UAcCharacterPresentationDomain::ReconcileRuntimeSkeletalBindings(bool bIncludeLocalBindings)
{
	check(IsInGameThread());
	bool bReleased = false;
	// An actor can be retired/replaced before the character domain receives its next coherent
	// object table. Compare component identities even on early-out ticks, not only applied tags.
	for (auto Iterator = RuntimeSkeletalBindings.CreateIterator(); Iterator; ++Iterator)
	{
		const FRuntimeSkeletalBinding& Binding = Iterator.Value();
		// A local binding whose component is gone is released on every pass: the weak-key check
		// is cheap. Only the per-component checks for a still-live one (an external swap) wait.
		if (!bIncludeLocalBindings && !Binding.bMirroredActor && Iterator.Key().IsValid())
		{
			continue;
		}
		if (ReleaseStaleBinding(Iterator.Key(), Binding))
		{
			Iterator.RemoveCurrent();
			bReleased = true;
		}
	}
	return bReleased;
}

void UAcCharacterPresentationDomain::ReconcileMirroredSkeletalBindings()
{
	check(IsInGameThread());
	for (auto Iterator = MirroredSkeletalBindings.CreateIterator(); Iterator; ++Iterator)
	{
		const FRuntimeSkeletalBinding* Binding = RuntimeSkeletalBindings.Find(*Iterator);
		if (Binding && Binding->bMirroredActor && !ReleaseStaleBinding(*Iterator, *Binding)) { continue; }
		if (Binding && Binding->bMirroredActor) { RuntimeSkeletalBindings.Remove(*Iterator); }
		Iterator.RemoveCurrent();
	}
}
