#pragma once

#include "AcWorldPick.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

class AActor;
class UAcCharacterPresentationDomain;
class UAcRuntimeSkeletalCacheDomain;
class USkeletalMesh;
class USkinnedMeshComponent;
struct FAcRuntimeSkeletalBoundsBasis;

/** One object's shapes for the cursor pick, gathered from what draws it (AcBridgeSubsystemPicking.cpp). */
namespace AcWorldPick
{
	/** One object's pick geometry against the ray. */
	struct FObjectGeometry
	{
		EShapeSource Source = EShapeSource::None;
		TArray<FPickBox, TInlineAllocator<8>> Boxes;
		/** Parallel to Boxes: the box only bounds finer geometry (triangles, collision) that the exact test used. */
		TArray<bool, TInlineAllocator<8>> BoxIsProxy;
		bool bExactHit = false;
		double HitDistance = 0.0;
		bool bHaveTriangle = false;
		FVector Triangle[3] = {FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector};
		FString MeshName;
	};

	/** Where the per-bone boxes of a runtime mesh live: a Classic rig's in the skeletal cache, a Restored
	 *  outfit's with the outfits. Their bounds cover every pose ever measured, far too big to pick by. */
	struct FSkinnedBasisSources
	{
		const UAcRuntimeSkeletalCacheDomain* SkeletalCache = nullptr;
		const UAcCharacterPresentationDomain* Characters = nullptr;

		const FAcRuntimeSkeletalBoundsBasis* Find(const USkeletalMesh& Mesh) const;
	};

	/** The remastered body drawn in place of an object's own rig. It lives on an actor of its own, so the
	 *  object's actor does not lead to it. */
	struct FDrawnBody
	{
		const USkinnedMeshComponent* Component = nullptr;
		const FAcRuntimeSkeletalBoundsBasis* Basis = nullptr;
	};

	/**
	 * The pick geometry of every rendered mesh on the actor, and of the Body drawn for it. Where Body gives shapes,
	 * the rig it hides gives none (#10302): a fallen water golem's lumps lie apart, and its hidden rig is one small
	 * quad between them. Particle emitters and other effects (NoPickTag) never count: a spell aura, a lifestone's
	 * glow, a portal's swirl bound or a forge's smoke volume would otherwise swallow clicks meant for its neighbours.
	 */
	void GatherObjectGeometry(const AActor& Actor, const FDrawnBody& Body, const FSkinnedBasisSources& BasisSources,
		const FVector& Origin, const FVector& Direction, FObjectGeometry& Geometry);
}
