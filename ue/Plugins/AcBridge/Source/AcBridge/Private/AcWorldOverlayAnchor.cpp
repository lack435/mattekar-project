#include "AcWorldOverlayAnchor.h"

#include "AcReferenceMeshBounds.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMeshActor.h"
#include "GameFramework/Actor.h"

/** The primary mesh's bounds in world space; false when the actor has none worth measuring. */
static bool AcPrimaryMeshBounds(const AActor& Actor, FBoxSphereBounds& OutBounds)
{
	const USkeletalMeshComponent* Skeletal = nullptr;
	if (const ASkeletalMeshActor* SkeletalActor = Cast<ASkeletalMeshActor>(&Actor))
	{
		// The leader mesh, not an armour follower whose bounds may cover only a boot or a helmet.
		Skeletal = SkeletalActor->GetSkeletalMeshComponent();
	}
	if (!Skeletal)
	{
		Skeletal = Actor.FindComponentByClass<USkeletalMeshComponent>();
	}
	if (Skeletal && Skeletal->GetSkeletalMeshAsset())
	{
		USkeletalMesh& Mesh = *Skeletal->GetSkeletalMeshAsset();
		// Runtime culling bounds grow with admitted clips; overlays keep the box from before that growth.
		const UAcReferenceMeshBounds* Reference = Mesh.GetAssetUserData<UAcReferenceMeshBounds>();
		OutBounds = (Reference ? Reference->GetBounds() : Mesh.GetBounds()).TransformBy(Skeletal->GetComponentTransform());
		return true;
	}
	const UStaticMeshComponent* Static = nullptr;
	if (const AStaticMeshActor* StaticActor = Cast<AStaticMeshActor>(&Actor))
	{
		Static = StaticActor->GetStaticMeshComponent();
	}
	if (!Static)
	{
		Static = Actor.FindComponentByClass<UStaticMeshComponent>();
	}
	if (Static && Static->GetStaticMesh())
	{
		OutBounds = Static->Bounds;
		return true;
	}
	return false;
}

FVector AcWorldOverlayAnchor::HeadOffset(const AActor& Actor)
{
	FBoxSphereBounds Bounds;
	if (AcPrimaryMeshBounds(Actor, Bounds) && Bounds.BoxExtent.Z > 1.0)
	{
		const FVector Top(Bounds.Origin.X, Bounds.Origin.Y, Bounds.Origin.Z + Bounds.BoxExtent.Z);
		return Top - Actor.GetActorLocation();
	}
	return FVector(0.0, 0.0, FallbackHeadHeightCm);
}

FVector AcWorldOverlayAnchor::LegsOffset(const AActor& Actor)
{
	FBoxSphereBounds Bounds;
	if (AcPrimaryMeshBounds(Actor, Bounds) && Bounds.BoxExtent.Z > 1.0)
	{
		const double Bottom = Bounds.Origin.Z - Bounds.BoxExtent.Z;
		const FVector Legs(Bounds.Origin.X, Bounds.Origin.Y, Bottom + 2.0 * Bounds.BoxExtent.Z * LegsShareOfHeight);
		return Legs - Actor.GetActorLocation();
	}
	return FVector(0.0, 0.0, FallbackHeadHeightCm * LegsShareOfHeight);
}
