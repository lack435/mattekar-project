#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Util/AcMeshCollision.h"

// #2804: a presentation owner's drawn Remastered state leaves nothing the player can see that the
// camera, audio occlusion and picking pass through, unless the piece opts out explicitly. Call it from
// an owner test once the remaster is applied and drawn: it fails on every visible mesh on Actor that
// has neither a camera body nor the opt-out tag. A new owner's test calls it too, so the owner cannot
// ship a gap that only the runtime warning would mention.
//
// NativeSource names the mirrored native mesh the owner presents over, when it stays IsVisible() for
// animation, sockets or dissolve while the owner stops drawing it. It follows the native rule instead
// (a mirrored rig never blocks; a door's own camera proxies do), so the walk skips it.
inline void ExpectCameraBodies(FAutomationTestBase& Test, const AActor& Actor,
	const UMeshComponent* NativeSource = nullptr)
{
	TArray<UMeshComponent*> Meshes;
	Actor.GetComponents(Meshes);
	int32 Drawn = 0;
	for (const UMeshComponent* Mesh : Meshes)
	{
		if (!Mesh->IsVisible() || Mesh == NativeSource)
		{
			continue;
		}
		++Drawn;
		if (AcUtil::LacksCameraBody(*Mesh))
		{
			const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Mesh);
			Test.AddError(FString::Printf(TEXT("%s (%s) on %s is drawn with no camera body and no opt-out (#2804)"),
				*Mesh->GetName(), Static ? *GetNameSafe(Static->GetStaticMesh()) : *Mesh->GetClass()->GetName(),
				*Actor.GetName()));
		}
	}
	Test.TestTrue(*FString::Printf(TEXT("%s draws meshes to check for camera bodies"), *Actor.GetName()), Drawn > 0);
}

// #3682: ExpectCameraBodies accepts every opt-out, so an owner that hides its source and opts out
// every drawn piece passes it while nothing stops the camera. Call this too from an owner test for
// architecture the camera must not pass through (a tent, a cave): it fails unless some mesh on Actor
// answers camera queries and is either drawn or a CameraProxyTag stand-in.
inline void ExpectCameraBlocker(FAutomationTestBase& Test, const AActor& Actor)
{
	TArray<UMeshComponent*> Meshes;
	Actor.GetComponents(Meshes);
	const bool bBlocked = Meshes.ContainsByPredicate([](const UMeshComponent* Mesh)
	{
		return (Mesh->IsVisible() || Mesh->ComponentHasTag(AcUtil::CameraProxyTag)) &&
			CollisionEnabledHasQuery(Mesh->GetCollisionEnabled()) &&
			Mesh->GetCollisionResponseToChannel(ECC_Camera) == ECR_Block;
	});
	Test.TestTrue(*FString::Printf(TEXT("Something on %s stops the camera (#3682)"), *Actor.GetName()), bBlocked);
}
#endif
