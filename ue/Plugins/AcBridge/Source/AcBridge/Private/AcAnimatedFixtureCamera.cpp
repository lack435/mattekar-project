#include "AcAnimatedFixtureCamera.h"
#include "AcBridgeLog.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Util/AcMeshCollision.h"

// Finds this unit's proxies among the actor's components (they share it with the rig and followers).
static constexpr const TCHAR* FixtureCameraProxyTag = TEXT("MattekarFixtureCameraProxy");

static FName FixtureCameraProxyBone(int32 Part)
{
	return FName(*FString::Printf(TEXT("Part%02d"), Part));
}

// Every part with geometry and a bone gets a proxy, or none do: a door with part of its leaf missing
// would still let the camera through where it is drawn. False while a part mesh is loading. A part the
// corpus cannot build (missing or failed, not empty by design) abandons the whole build, logged, rather
// than retrying every frame; the next time the door closes tries again.
static bool BuildFixtureCameraProxies(ASkeletalMeshActor& Actor, USkeletalMeshComponent& Rig,
	const FAcRuntimeSkeletalCompose& Compose, UAcRuntimeContentCacheDomain& Content)
{
	TArray<TPair<int32, UStaticMesh*>> Parts;
	bool bPending = false;
	uint32 FailedGfx = 0;
	for (int32 Part = 0; Part < Compose.PartGfx.Num(); ++Part)
	{
		const uint32 Gfx = Compose.PartGfx[Part];
		if (Gfx == 0 || Content.IsStaticMeshEmptyByDesign(Gfx, 0) || !Rig.DoesSocketExist(FixtureCameraProxyBone(Part)))
		{
			continue;
		}
		if (UStaticMesh* Mesh = Content.FindBoundStaticMesh(Gfx))
		{
			Parts.Emplace(Part, Mesh);
			continue;
		}
		// Queued is pending; a refused request is pending too unless it failed for good.
		EAcRuntimeContentRequestFailure Failure = EAcRuntimeContentRequestFailure::None;
		FString Error;
		if (Content.ContainsBoundStaticMesh(Gfx, 0) && (Content.RequestBoundStaticMesh(Gfx) ||
			!Content.GetRequestFailure(Gfx, 0u, Failure, Error) || Failure == EAcRuntimeContentRequestFailure::BudgetPressure))
		{
			bPending = true;
		}
		else
		{
			FailedGfx = Gfx;
		}
	}
	if (FailedGfx != 0)
	{
		UE_LOG(LogAcObjectMirror, Warning, TEXT("Fixture %s gets no camera body: part GfxObj 0x%08X cannot be built"),
			*Actor.GetName(), FailedGfx);
		return true;
	}
	if (bPending)
	{
		return false;
	}
	for (const TPair<int32, UStaticMesh*>& Part : Parts)
	{
		UStaticMeshComponent* Proxy = NewObject<UStaticMeshComponent>(&Actor,
			MakeUniqueObjectName(&Actor, UStaticMeshComponent::StaticClass(),
				*FString::Printf(TEXT("AcCameraProxy_%02d"), Part.Key)),
			RF_Transient);
		Proxy->ComponentTags.Add(FixtureCameraProxyTag);
		Proxy->ComponentTags.Add(AcUtil::CameraProxyTag);
		Proxy->SetMobility(EComponentMobility::Movable);
		Proxy->SetStaticMesh(Part.Value);
		Proxy->SetVisibility(false);
		Proxy->SetCastShadow(false);
		Proxy->SetGenerateOverlapEvents(false);
		Proxy->SetCanEverAffectNavigation(false);
		// The native static fixture's body (camera and weather shelter), off until the mirror wants it.
		AcUtil::EnableCameraCollision(Proxy);
		Proxy->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		// The part's scale is baked into the rig vertices but not the bone (as for part-swap followers).
		const FVector Scale = Compose.PartScales.IsValidIndex(Part.Key)
			? FVector(Compose.PartScales[Part.Key]) : FVector::OneVector;
		Proxy->SetRelativeTransform(FTransform(FQuat::Identity, FVector::ZeroVector, Scale));
		Proxy->AttachToComponent(&Rig, FAttachmentTransformRules::KeepRelativeTransform,
			FixtureCameraProxyBone(Part.Key));
		Proxy->RegisterComponent();
	}
	return true;
}

bool AcAnimatedFixtureCamera::SetBlocking(ASkeletalMeshActor& Actor, bool bBlocks,
	const FAcRuntimeSkeletalCompose* Compose, UAcRuntimeContentCacheDomain& Content)
{
	USkeletalMeshComponent* Rig = Actor.GetSkeletalMeshComponent();
	if (!Rig)
	{
		return !bBlocks;
	}
	TInlineComponentArray<UStaticMeshComponent*> Proxies;
	Actor.GetComponents(Proxies);
	Proxies.RemoveAll([](const UStaticMeshComponent* Mesh) { return !Mesh->ComponentHasTag(FixtureCameraProxyTag); });
	if (bBlocks && Proxies.IsEmpty())
	{
		if (!Compose || !BuildFixtureCameraProxies(Actor, *Rig, *Compose, Content))
		{
			return false;
		}
		Actor.GetComponents(Proxies);
		Proxies.RemoveAll([](const UStaticMeshComponent* Mesh) { return !Mesh->ComponentHasTag(FixtureCameraProxyTag); });
	}
	for (UStaticMeshComponent* Proxy : Proxies)
	{
		if (bBlocks)
		{
			// Detach first: a same-name re-attach can early-out without resolving the current mesh's bone.
			const FName Bone = Proxy->GetAttachSocketName();
			Proxy->DetachFromComponent(FDetachmentTransformRules::KeepRelativeTransform);
			Proxy->AttachToComponent(Rig, FAttachmentTransformRules::KeepRelativeTransform, Bone);
		}
		Proxy->SetCollisionEnabled(bBlocks ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
	}
	return true;
}
