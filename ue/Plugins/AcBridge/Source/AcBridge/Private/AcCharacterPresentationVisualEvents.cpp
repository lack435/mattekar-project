// Effect bindings and the retail source-pose snow contact frame.

#include "AcCharacterPresentationDomain.h"
#include "AcCharacterPresentationParticipants.h"
#include "AcCharacterPresentationUtilities.h"

#include "AcBridgeSubsystem.h"
#include "AcBridgeLog.h"
#include "AcObjectMirrorEffectsInternal.h"
#include "AcPartFollowerComponent.h"
#include "AcLegacyViewDomain.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalCacheDomain.h"
#include "AcRuntimeAnimSequence.h"
#include "Util/AcManifest.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "MattekarPlayerSettings.h"
#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/SkeletalMeshActor.h"
#include "Containers/Ticker.h"
#include "Misc/Crc.h"
#include "HAL/PlatformTime.h"
#include "Engine/GameInstance.h"
#include "Engine/StreamableManager.h"
#include "UObject/StrongObjectPtr.h"

void UAcCharacterPresentationDomain::PublishLegacySnowBoneContactFrame(
	const FAcFrameContextV2& Ctx, const FAcCoherentPresentationFrameV1& Presentation)
{
	FLegacySnowBoneContactFrameV1 Next;
	Next.SourceEpoch = Presentation.SourceEpoch;
	Next.SourceFrameIndex = Presentation.SourceFrameIndex;
	Next.ObjectId = Presentation.PlayerGuid;
	Next.PoseGeneration = NextLegacySnowPoseGeneration++;
	if (NextLegacySnowPoseGeneration == 0)
	{
		UE_LOG(LogAcCharacter, Fatal, TEXT("legacy snow pose generation exhausted"));
	}

	const FAcAnimatedObjectPresentationFrameV1* Player =
		Presentation.FindObject(Presentation.PlayerGuid);
	if (!Ctx.bInWorld || !Presentation.bCoherent || !Presentation.bObjectTableComplete ||
		!Presentation.bHavePlayerPose || Player == nullptr || Player->ObjectEpoch == 0 ||
		Ctx.World == nullptr || Mirror == nullptr)
	{
		LegacySnowBoneContactFrame = MoveTemp(Next);
		return;
	}
	Next.ObjectEpoch = Player->ObjectEpoch;

	const FIntVector Origin = Ctx.World->OriginLocation;
	auto ToAbsolute = [&Origin](const FVector& Position)
	{
		return FVector(Position.X + static_cast<double>(Origin.X),
			Position.Y + static_cast<double>(Origin.Y),
			Position.Z + static_cast<double>(Origin.Z));
	};
	AActor* PlayerActor = Mirror->FindMirroredActor(Presentation.PlayerGuid);
	USkeletalMeshComponent* Mesh = nullptr;
	if (ASkeletalMeshActor* SkeletalActor = Cast<ASkeletalMeshActor>(PlayerActor))
	{
		Mesh = SkeletalActor->GetSkeletalMeshComponent();
	}
	if (Mesh == nullptr && PlayerActor != nullptr)
	{
		Mesh = PlayerActor->FindComponentByClass<USkeletalMeshComponent>();
	}

	// The frozen source-part selection: feet are parts 4 and 8, knees 2 and 6. Cookless runtime
	// rigs name them PartNN and imported assets bone_NN; the resolver accepts either, so the
	// runtime rig no longer silently drops to the nominal (non-animating) feet.
	using AcEffectsDomainPrivate::ResolvePartAttachmentBone;
	const FName LeftFootBone = ResolvePartAttachmentBone(Mesh, 4);
	const FName RightFootBone = ResolvePartAttachmentBone(Mesh, 8);
	const FName LeftKneeBone = ResolvePartAttachmentBone(Mesh, 2);
	const FName RightKneeBone = ResolvePartAttachmentBone(Mesh, 6);
	const bool bHaveSourceBones = !LeftFootBone.IsNone() && !RightFootBone.IsNone() &&
		!LeftKneeBone.IsNone() && !RightKneeBone.IsNone();
	if (bHaveSourceBones)
	{
		Next.LeftFootAbsoluteCm = ToAbsolute(
			Mesh->GetBoneLocation(LeftFootBone, EBoneSpaces::WorldSpace));
		Next.RightFootAbsoluteCm = ToAbsolute(
			Mesh->GetBoneLocation(RightFootBone, EBoneSpaces::WorldSpace));
		Next.LeftKneeAbsoluteCm = ToAbsolute(
			Mesh->GetBoneLocation(LeftKneeBone, EBoneSpaces::WorldSpace));
		Next.RightKneeAbsoluteCm = ToAbsolute(
			Mesh->GetBoneLocation(RightKneeBone, EBoneSpaces::WorldSpace));
		Next.Confidence = ELegacySnowContactConfidenceV1::LegacySourceBone;
	}
	else
	{
		const FVector PlayerAbsolute = ToAbsolute(Presentation.PlayerUeLocation);
		const float YawRad = FMath::DegreesToRadians(Presentation.PlayerUeYaw);
		// Matches ADR 0016's accepted source-rig nominal fallback exactly.
		const FVector VisualRight(FMath::Cos(YawRad), FMath::Sin(YawRad), 0.0f);
		Next.LeftFootAbsoluteCm = PlayerAbsolute - VisualRight * 18.0f;
		Next.RightFootAbsoluteCm = PlayerAbsolute + VisualRight * 18.0f;
		Next.LeftKneeAbsoluteCm = Next.LeftFootAbsoluteCm;
		Next.RightKneeAbsoluteCm = Next.RightFootAbsoluteCm;
		Next.Confidence = ELegacySnowContactConfidenceV1::LegacyNominalFoot;
	}

	const bool bFinite = !Next.LeftFootAbsoluteCm.ContainsNaN() &&
		!Next.RightFootAbsoluteCm.ContainsNaN() &&
		!Next.LeftKneeAbsoluteCm.ContainsNaN() &&
		!Next.RightKneeAbsoluteCm.ContainsNaN();
	Next.bValid = bFinite;
	if (!bFinite)
	{
		Next.Confidence = ELegacySnowContactConfidenceV1::Invalid;
	}
	LegacySnowBoneContactFrame = MoveTemp(Next);
}

bool UAcCharacterPresentationDomain::GetEffectBinding(
	uint32 ObjectId, FCharacterEffectBindingV1& OutBinding) const
{
	const FCharacterEffectBindingV1* Binding = EffectBindings.Find(ObjectId);
	if (Binding == nullptr || Mirror == nullptr || !Binding->Root.IsValid() ||
		Binding->ActorHostGeneration == 0 ||
		Mirror->GetActorHostGeneration(ObjectId) != Binding->ActorHostGeneration)
	{
		return false;
	}
	OutBinding = *Binding;
	return true;
}

void UAcCharacterPresentationDomain::RebuildEffectBinding(
	const FAcAnimatedObjectPresentationFrameV1& Published,
	uint64 HostGeneration,
	AActor& Actor)
{
	// Reuse the binding while nothing it captured moved (issue #1268): same source/object epochs,
	// host and presentation generations, the same root actor, and the actor's mesh components are
	// exactly the gathered pointers, in order (a follower added, destroyed or replaced -- even by
	// one that keeps the count equal -- fails the walk and rebuilds).
	if (const FCharacterEffectBindingV1* Existing = EffectBindings.Find(Published.Object.object_id))
	{
		bool bSteady = Existing->SourceEpoch == EffectBindingSourceEpoch &&
			Existing->ObjectEpoch == Published.ObjectEpoch &&
			Existing->ActorHostGeneration == HostGeneration &&
			Existing->PresentationGeneration == PresentationGeneration &&
			Existing->SetupId == Published.Object.setup_id &&
			Existing->Root.Get() == &Actor;
		int32 MeshIndex = 0;
		for (UActorComponent* Component : Actor.GetComponents())
		{
			if (!bSteady) { break; }
			if (UMeshComponent* Mesh = Cast<UMeshComponent>(Component))
			{
				bSteady = Existing->MeshComponents.IsValidIndex(MeshIndex) &&
					Existing->MeshComponents[MeshIndex].Get() == Mesh;
				++MeshIndex;
			}
		}
		if (bSteady && MeshIndex == Existing->MeshComponents.Num())
		{
			return;
		}
	}
	FCharacterEffectBindingV1 Binding;
	Binding.SourceEpoch = EffectBindingSourceEpoch;
	Binding.ObjectEpoch = Published.ObjectEpoch;
	Binding.ActorHostGeneration = HostGeneration;
	Binding.PresentationGeneration = PresentationGeneration;
	Binding.ObjectId = Published.Object.object_id;
	Binding.SetupId = Published.Object.setup_id;
	Binding.Root = &Actor;
	for (UActorComponent* Component : Actor.GetComponents())
	{
		if (UMeshComponent* Mesh = Cast<UMeshComponent>(Component))
		{
			Binding.MeshComponents.Add(Mesh);
		}
	}
	EffectBindings.Add(Binding.ObjectId, MoveTemp(Binding));
}
