#pragma once

#include "HAL/Platform.h"

class UPrimitiveComponent;
class UStaticMesh;
class UStaticMeshComponent;
struct FHitResult;
struct FKBoxElem;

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
	// Passable outdoor models still answer picking and sight queries on ECC_Camera.
	// Only the follow camera ignores these placements.
	inline constexpr const TCHAR* PassablePlacementTag = TEXT("MattekarPassablePlacement");
	// ArtPreviewCameraBodyTag: a source an editor art audition (ue/Tools/art_preview_session.py) hides
	// under collision-free copies stays the camera body, like CameraProxyTag (#4009). Only that tool
	// writes it, so a presentation owner reconciling CameraProxyTag on the same source cannot clear it.
	inline constexpr const TCHAR* ArtPreviewCameraBodyTag = TEXT("MattekarArtPreviewCameraBody");

	// A hidden component that still answers for the camera, audio occlusion and picking.
	bool IsHiddenCameraBody(const UPrimitiveComponent& Component);

	// Render triangles answer queries unless a saved simple-as-complex body supplies a deliberate
	// camera core: foliage saves its trunk (AcFoliageCameraCore), so it does not stop the camera at every
	// leaf, and a plant with no trunk saves an empty core. Bodies remain
	// two-sided: DAT world geometry is frequently authored as a one-sided interior shell, the rendered
	// material is visible from both sides, and camera sweeps approach buildings from outside. Set on the
	// shared mesh asset's BodySetup once -- guarded so we don't re-dirty the asset on every spawn.
	void PrepareCameraBodySetup(UStaticMesh* StaticMesh);

	// Mirrored meshes answer weather shelter queries. Solid geometry also stops the camera,
	// while thin WorldArt opts out. Shared by the object mirror and the world streamer.
	void EnableCameraCollision(UStaticMeshComponent* Mesh);

	// A native DAT-exported scenery plant stops the camera at its trunk, not its leaves (#8963), as
	// Remastered foliage does. A native mesh with a cut-out (masked) section is a plant: its camera body
	// becomes the trunk core of its geometry (AcFoliageTrunkCore), simple-as-complex, and its cut-out
	// triangles become its canopy (UAcFoliageCanopy), so the weather shelter test still finds the crown
	// once it finds the trunk on WeatherBlocker. A mesh with a saved simple-as-complex core (Remastered
	// foliage) or no masked section is left alone. Set once on the shared transient asset, before the
	// component builds its physics state. True when the mesh carries the native foliage core.
	bool UseNativeFoliageCameraCore(UStaticMesh& StaticMesh);

	// The camera body of an authored Remastered mesh: its saved core or the two-sided triangle body native
	// geometry gets, answering ECC_Camera only (weather shelter stays with the native source). Collision
	// stays disabled here; the presentation owner enables the query while the mesh is drawn.
	void PrepareCameraBody(UStaticMeshComponent& Mesh);

	// A ceiling lining whose underside is a lattice (beams under boards) meets the camera as one smooth
	// soffit: Core, a box in the mesh's own space, becomes the mesh's only camera body, so the camera
	// does not drop under every beam it passes and spring back between them (#4401). Set once on the
	// shared asset; afterwards PrepareCameraBodySetup keeps it as an authored core. Call after
	// PrepareCameraBody. Whatever else the mesh carries stops answering the camera, so give a core only
	// to a mesh whose other parts lie against surfaces that still block.
	void UseCameraCore(UStaticMeshComponent& Mesh, const FKBoxElem& Core);

	// A flat lattice ceiling's camera core: its bounding box.
	void UseBoundsAsCameraCore(UStaticMeshComponent& Mesh);

	// The explicit opt-out for a drawn mesh that must not stop the camera (see NoCameraCollisionTag).
	void OptOutOfCameraCollision(UPrimitiveComponent& Mesh);

	// Draw or hide an authored mesh together with its camera query: a body prepared by PrepareCameraBody
	// answers the camera only while the mesh is drawn. Cheap to call every tick; the physics state is
	// rebuilt only when the query actually turns on or off.
	void SetDrawnWithCameraBody(UPrimitiveComponent& Mesh, bool bDrawn);

	// A hidden source that hands the camera to its replacement leaves camera queries entirely. Rejecting
	// its hits is not enough: the rejected hit is still the nearest, and the camera's walk past it steps
	// over a replacement face lying on the same surface (the Cragstone hall's ceiling, #2804). Records
	// whether the source blocked the camera, for RestoreSourceCamera; self-heals if a reconcile
	// re-enables the response, so call it every tick the source stays hidden.
	void ReleaseSourceCamera(UPrimitiveComponent& Source, bool& bInOutSourceBlockedCamera);

	void RestoreSourceCamera(UPrimitiveComponent& Source, bool& bInOutSourceBlockedCamera);

	// True when a drawn mesh neither answers camera queries nor opts out: the camera, audio occlusion
	// and picking all pass through something the player can see.
	bool LacksCameraBody(const UPrimitiveComponent& Mesh);

	// True when a hit on a camera-collision mesh is a real sight blocker. EnvCell drawing meshes carry
	// portal/render-only triangles alongside the client's physics polygons; those translucent sections
	// (and hidden meshes other than IsHiddenCameraBody stand-ins) are not walls. A source a remaster
	// hides without either tag hands the camera to its replacement, so the camera agrees with what is drawn.
	// The trace must request FaceIndex so the exact section hit is tested. Shared by the follow camera
	// and Modern audio occlusion (#1567), which both walk a ray past rejected faces.
	bool IsOpaqueCameraBlocker(const FHitResult& Hit);
}
