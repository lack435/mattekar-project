#pragma once

#include "CoreMinimal.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "PhysicsEngine/BodySetup.h"
#include "Engine/HitResult.h"
#include "Materials/MaterialInterface.h"
#include "MaterialShared.h"

// Stateless mesh-collision helper shared by the domains (ADR 0010): free functions only.
// The moment a helper here wants a cache or any mutable state, it belongs in a domain.
namespace AcUtil
{
	// Tags that decide camera collision for Remastered art (#2804). A drawn mesh owns a camera body
	// unless it carries NoCameraCollisionTag; a hidden mesh is a camera blocker only when it carries
	// CameraProxyTag or ArtPreviewCameraBodyTag (IsHiddenCameraBody). Shared with audio occlusion and
	// picking through IsOpaqueCameraBlocker.
	//
	// CameraProxyTag: a hidden component kept as the camera body for visible art that cannot carry one
	// (a fast-built building shell, a foliage crown, a skeletal rig, a small authored prop).
	inline constexpr const TCHAR* CameraProxyTag = TEXT("MattekarCameraProxy");
	// NoCameraCollisionTag: a drawn mesh that deliberately owns no camera body -- flames and lamps,
	// hanging cloth and rotating sails, or art whose CameraProxyTag source already blocks for it. An
	// owner that hides its source must still leave something blocking (#3682).
	inline constexpr const TCHAR* NoCameraCollisionTag = TEXT("MattekarNoCameraCollision");
	// ArtPreviewCameraBodyTag: a source an editor art audition (ue/Tools/art_preview_session.py) hides
	// under collision-free copies stays the camera body, like CameraProxyTag (#4009). Only that tool
	// writes it, so a presentation owner reconciling CameraProxyTag on the same source cannot clear it.
	inline constexpr const TCHAR* ArtPreviewCameraBodyTag = TEXT("MattekarArtPreviewCameraBody");

	// A hidden component that still answers for the camera, audio occlusion and picking.
	inline bool IsHiddenCameraBody(const UPrimitiveComponent& Component)
	{
		return Component.ComponentHasTag(CameraProxyTag) || Component.ComponentHasTag(ArtPreviewCameraBodyTag);
	}

	// Render triangles answer queries unless an authored simple-as-complex body supplies a deliberate
	// camera core (foliage must not stop the camera at every leaf). Bodies remain
	// two-sided: DAT world geometry is frequently authored as a one-sided interior shell, the rendered
	// material is visible from both sides, and camera sweeps approach buildings from outside. Set on the
	// shared mesh asset's BodySetup once -- guarded so we don't re-dirty the asset on every spawn.
	inline void PrepareCameraBodySetup(UStaticMesh* StaticMesh)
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

	// Make a mirrored mesh block the camera and weather shelter query channels (terrain, buildings),
	// so the third-person camera spherecast can't pass through it -- without affecting any
	// other queries/physics. Shared by the object mirror (still inline
	// in the subsystem) and the world streamer -- hoisted on the second consumer (ADR 0010).
	inline void EnableCameraCollision(UStaticMeshComponent* Mesh)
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

	// The camera body of an authored Remastered mesh: its saved core or the two-sided triangle body native
	// geometry gets, answering ECC_Camera only (weather shelter stays with the native source). Collision
	// stays disabled here; the presentation owner enables the query while the mesh is drawn.
	inline void PrepareCameraBody(UStaticMeshComponent& Mesh)
	{
		PrepareCameraBodySetup(Mesh.GetStaticMesh());
		Mesh.SetCollisionObjectType(ECC_WorldStatic);
		Mesh.SetCollisionResponseToAllChannels(ECR_Ignore);
		Mesh.SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
		Mesh.ComponentTags.Remove(NoCameraCollisionTag);
	}

	// A ceiling lining whose underside is a lattice (beams under boards) meets the camera as one smooth
	// soffit: Core, a box in the mesh's own space, becomes the mesh's only camera body, so the camera
	// does not drop under every beam it passes and spring back between them (#4401). Set once on the
	// shared asset; afterwards PrepareCameraBodySetup keeps it as an authored core. Call after
	// PrepareCameraBody. Whatever else the mesh carries stops answering the camera, so give a core only
	// to a mesh whose other parts lie against surfaces that still block.
	inline void UseCameraCore(UStaticMeshComponent& Mesh, const FKBoxElem& Core)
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

	// A flat lattice ceiling's camera core: its bounding box.
	inline void UseBoundsAsCameraCore(UStaticMeshComponent& Mesh)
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

	// The explicit opt-out for a drawn mesh that must not stop the camera (see NoCameraCollisionTag).
	inline void OptOutOfCameraCollision(UPrimitiveComponent& Mesh)
	{
		Mesh.SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
		Mesh.ComponentTags.AddUnique(NoCameraCollisionTag);
	}

	// Draw or hide an authored mesh together with its camera query: a body prepared by PrepareCameraBody
	// answers the camera only while the mesh is drawn. Cheap to call every tick; the physics state is
	// rebuilt only when the query actually turns on or off.
	inline void SetDrawnWithCameraBody(UPrimitiveComponent& Mesh, bool bDrawn)
	{
		Mesh.SetVisibility(bDrawn);
		const ECollisionEnabled::Type Wanted = bDrawn && Mesh.GetCollisionResponseToChannel(ECC_Camera) == ECR_Block
			? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision;
		if (Mesh.GetCollisionEnabled() != Wanted)
		{
			Mesh.SetCollisionEnabled(Wanted);
		}
	}

	// A hidden source that hands the camera to its replacement leaves camera queries entirely. Rejecting
	// its hits is not enough: the rejected hit is still the nearest, and the camera's walk past it steps
	// over a replacement face lying on the same surface (the Cragstone hall's ceiling, #2804). Records
	// whether the source blocked the camera, for RestoreSourceCamera; self-heals if a reconcile
	// re-enables the response, so call it every tick the source stays hidden.
	inline void ReleaseSourceCamera(UPrimitiveComponent& Source, bool& bInOutSourceBlockedCamera)
	{
		const ECollisionResponse Response = Source.GetCollisionResponseToChannel(ECC_Camera);
		if (IsHiddenCameraBody(Source) || Response == ECR_Ignore)
		{
			return;
		}
		bInOutSourceBlockedCamera = Response == ECR_Block;
		Source.SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
	}

	inline void RestoreSourceCamera(UPrimitiveComponent& Source, bool& bInOutSourceBlockedCamera)
	{
		if (bInOutSourceBlockedCamera)
		{
			Source.SetCollisionResponseToChannel(ECC_Camera, ECR_Block);
			bInOutSourceBlockedCamera = false;
		}
	}

	// True when a drawn mesh neither answers camera queries nor opts out: the camera, audio occlusion
	// and picking all pass through something the player can see.
	inline bool LacksCameraBody(const UPrimitiveComponent& Mesh)
	{
		if (!Mesh.IsVisible() || Mesh.ComponentHasTag(NoCameraCollisionTag))
		{
			return false;
		}
		return !CollisionEnabledHasQuery(Mesh.GetCollisionEnabled()) ||
			Mesh.GetCollisionResponseToChannel(ECC_Camera) != ECR_Block;
	}

	// True when a hit on a camera-collision mesh is a real sight blocker. EnvCell drawing meshes carry
	// portal/render-only triangles alongside the client's physics polygons; those translucent sections
	// (and hidden meshes other than IsHiddenCameraBody stand-ins) are not walls. A source a remaster
	// hides without either tag hands the camera to its replacement, so the camera agrees with what is drawn.
	// The trace must request FaceIndex so the exact section hit is tested. Shared by the follow camera
	// and Modern audio occlusion (#1567), which both walk a ray past rejected faces.
	inline bool IsOpaqueCameraBlocker(const FHitResult& Hit)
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
