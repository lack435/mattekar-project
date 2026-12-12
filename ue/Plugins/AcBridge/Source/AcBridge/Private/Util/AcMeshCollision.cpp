#include "Util/AcMeshCollision.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"
#include "MaterialShared.h"
#include "Materials/MaterialInterface.h"
#include "PhysicsEngine/BodySetup.h"

namespace AcUtil
{
	bool IsHiddenCameraBody(const UPrimitiveComponent& Component)
	{
		return Component.ComponentHasTag(CameraProxyTag) || Component.ComponentHasTag(ArtPreviewCameraBodyTag);
	}

	void PrepareCameraBodySetup(UStaticMesh* StaticMesh)
	{
		UBodySetup* BodySetup = StaticMesh ? StaticMesh->GetBodySetup() : nullptr;
		if (!BodySetup)
		{
			return;
		}
		const bool bAuthoredCore = BodySetup->CollisionTraceFlag == CTF_UseSimpleAsComplex &&
			BodySetup->AggGeom.GetElementCount() > 0;
		if (!bAuthoredCore && BodySetup->CollisionTraceFlag != CTF_UseComplexAsSimple)
		{
			BodySetup->CollisionTraceFlag = CTF_UseComplexAsSimple;
		}
		if (!BodySetup->bDoubleSidedGeometry)
		{
			BodySetup->bDoubleSidedGeometry = true;
		}
	}

	void EnableCameraCollision(UStaticMeshComponent* Mesh)
	{
		if (Mesh == nullptr)
		{
			return;
		}
		PrepareCameraBodySetup(Mesh->GetStaticMesh());
		Mesh->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Mesh->SetCollisionObjectType(ECC_WorldStatic);
		Mesh->SetCollisionResponseToAllChannels(ECR_Ignore);
		Mesh->SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Mesh->SetCollisionResponseToChannel(ECC_GameTraceChannel1, ECR_Block); // WeatherBlocker
		// Existing registered components already built a body using their earlier defaults and must
		// recreate it. A streaming component configured before RegisterComponent has no body yet;
		// registration will build it once with the final flags and responses, avoiding a duplicate
		// synchronous complex-collision build on the game thread.
		if (Mesh->IsRegistered())
		{
			Mesh->RecreatePhysicsState();
		}
	}

	void PrepareCameraBody(UStaticMeshComponent& Mesh)
	{
		PrepareCameraBodySetup(Mesh.GetStaticMesh());
		Mesh.SetCollisionObjectType(ECC_WorldStatic);
		Mesh.SetCollisionResponseToAllChannels(ECR_Ignore);
		Mesh.SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Mesh.ComponentTags.Remove(NoCameraCollisionTag);
	}

	void UseCameraCore(UStaticMeshComponent& Mesh, const FKBoxElem& Core)
	{
		UStaticMesh* StaticMesh = Mesh.GetStaticMesh();
		UBodySetup* BodySetup = StaticMesh ? StaticMesh->GetBodySetup() : nullptr;
		if (!BodySetup)
		{
			return;
		}
		if (BodySetup->CollisionTraceFlag == CTF_UseSimpleAsComplex && BodySetup->AggGeom.GetElementCount() > 0)
		{
			return;
		}
		BodySetup->AggGeom.EmptyElements();
		BodySetup->AggGeom.BoxElems.Add(Core);
		BodySetup->CollisionTraceFlag = CTF_UseSimpleAsComplex;
		BodySetup->InvalidatePhysicsData();
		BodySetup->CreatePhysicsMeshes();
		if (Mesh.IsRegistered())
		{
			Mesh.RecreatePhysicsState();
		}
	}

	void UseBoundsAsCameraCore(UStaticMeshComponent& Mesh)
	{
		const UStaticMesh* StaticMesh = Mesh.GetStaticMesh();
		if (!StaticMesh)
		{
			return;
		}
		const FBox Bounds = StaticMesh->GetBoundingBox();
		const FVector Size = Bounds.GetSize();
		FKBoxElem Core(Size.X, Size.Y, Size.Z);
		Core.Center = Bounds.GetCenter();
		UseCameraCore(Mesh, Core);
	}

	void OptOutOfCameraCollision(UPrimitiveComponent& Mesh)
	{
		Mesh.SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
		Mesh.ComponentTags.AddUnique(NoCameraCollisionTag);
	}

	void SetDrawnWithCameraBody(UPrimitiveComponent& Mesh, bool bDrawn)
	{
		Mesh.SetVisibility(bDrawn);
		const ECollisionEnabled::Type Wanted = bDrawn && Mesh.GetCollisionResponseToChannel(ECC_Camera) == ECR_Block
			? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision;
		if (Mesh.GetCollisionEnabled() != Wanted)
		{
			Mesh.SetCollisionEnabled(Wanted);
		}
	}

	void ReleaseSourceCamera(UPrimitiveComponent& Source, bool& bInOutSourceBlockedCamera)
	{
		const ECollisionResponse Response = Source.GetCollisionResponseToChannel(ECC_Camera);
		if (IsHiddenCameraBody(Source) || Response == ECR_Ignore)
		{
			return;
		}
		bInOutSourceBlockedCamera = Response == ECR_Block;
		Source.SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
	}

	void RestoreSourceCamera(UPrimitiveComponent& Source, bool& bInOutSourceBlockedCamera)
	{
		if (bInOutSourceBlockedCamera)
		{
			Source.SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
			bInOutSourceBlockedCamera = false;
		}
	}

	bool LacksCameraBody(const UPrimitiveComponent& Mesh)
	{
		if (!Mesh.IsVisible() || Mesh.ComponentHasTag(NoCameraCollisionTag))
		{
			return false;
		}
		return !CollisionEnabledHasQuery(Mesh.GetCollisionEnabled()) ||
			Mesh.GetCollisionResponseToChannel(ECC_Camera) != ECR_Block;
	}

	bool IsOpaqueCameraBlocker(const FHitResult& Hit)
	{
		const UPrimitiveComponent* Component = Hit.GetComponent();
		if (Component == nullptr || (!Component->IsVisible() && !IsHiddenCameraBody(*Component)))
		{
			return false;
		}
		int32 SectionIndex = INDEX_NONE;
		if (UMaterialInterface* Material = Component->GetMaterialFromCollisionFaceIndex(
			Hit.FaceIndex, SectionIndex))
		{
			return !IsTranslucentBlendMode(Material->GetBlendMode());
		}
		return true;
	}
}
