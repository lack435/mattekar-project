#pragma once

#include "AcOriginalViewRaster.h"
#include "AcOriginalViewSkySchedule.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/Transform.h"
#include "Templates/Function.h"

class UAcAssetLibrary;
class FAcNativeParticleState;
class UAcEffectsDomain;
class UAcRuntimeContentCacheDomain;
class UAcWorldStreamer;
class UStaticMesh;
class UTexture2D;
struct FAcFrameContextV2;
struct FAcNativeEnvironment;
struct FAcParticleDrawPolicy;
struct FAcParticleViewSettings;
struct FAcRuntimeMaterialBindingData;
struct FConvexVolume;
struct AcOriginalViewEntityPart;
class FAcRuntimeContentArchive;

namespace AcOriginalView
{
	class FEntities;
	class FScenery;
	struct FEntityDraw;
	class FPicking;
	struct FFrameTexturePins;
	struct FLocalLight;
}

namespace AcOriginalViewScenePrivate
{
	struct FObjectDrawReport;
	struct FParticleEmitterDrawReport;
#if WITH_DEV_AUTOMATION_TESTS
	void AuditDrawnMeshArchive(const FAcRuntimeContentArchive* Archive, uint32 Model, uint32 Variant,
		int32 DrawCountBefore, AcOriginalView::FFrame& OutFrame);
	void AppendUnexpectedFrameAssets(TConstArrayView<FString> Unresolved, TConstArrayView<FString> MeshArchives,
		TArray<FString>& OutAssets);
#endif
	struct FParticleDraw
	{
		AcOriginalView::FPortalWindowRange Windows;
		float Opacity = 1.0f;
		AcOriginalView::FFrameTexturePins& Textures;
		bool bSky = false;
		bool bStaticParticle = false;
		FParticleEmitterDrawReport* Report = nullptr;
	};

	struct FOriginalViewPlacement
	{
		uint32 Model = 0;
		FTransform Transform{FTransform::Identity};
		double ForwardDistance = 0.0;
		bool bScenery = false;
		bool bBuilding = false;
		// Only server-fixture fallbacks have an object identity; DAT placements keep zero.
		uint32 ObjectId = 0;
		bool bDatPlacement = false;
	};

	struct FOriginalViewRoomLighting
	{
		AcOriginalView::FPortalWindowRange Windows;
		FVector3f Ambient{FVector3f::ZeroVector};
		TConstArrayView<AcOriginalView::FLocalLight> DeviceLights;
		TConstArrayView<AcOriginalView::FLocalLight> StaticLights;
		/**
		 * Admit a placed mesh by its bounding sphere against Windows and then draw it whole, as retail's DrawMesh
		 * does after its view-cone check, instead of clipping its pixels to Windows.
		 */
		bool bAdmitWhole = false;
	};

	struct FOriginalViewPlacedTextures
	{
		AcOriginalView::FFrameTexturePins& Pins;
		bool bPreferStandardDetail = false;
	};

	struct FSkyDraw
	{
		FVector2f Offset{FVector2f::ZeroVector};
		TOptional<float> ScheduledOpacity{};
		AcOriginalView::ESkyLayer Layer = AcOriginalView::ESkyLayer::Translucent;
		TOptional<AcOriginalView::FCloudLighting> CloudLighting{};
		bool bMovingCloud = false;
	};

	struct FOriginalViewObjectTextures
	{
		const AcOriginalView::FScenery& Scenery;
		uint32& Pending;
		AcOriginalView::FFrameTexturePins& Pins;
	};

	struct FOriginalViewParticlePlacement
	{
		uint32 Model = 0;
		uint32 Variant = 0;
		FTransform Transform{FTransform::Identity};
		float Opacity = 1.0f;
		double ViewDepth = 0.0;
		bool bStaticParticle = false;
		int32 ReportIndex = INDEX_NONE;
		// A census row's owner and creating script, named when Original View drops it.
		uint32 OwnerId = 0;
		uint32 ScriptId = 0;
		uint32 InfoId = 0;
	};

	FVector3f OriginalViewPackedColor(uint32 Argb);

	/** Logs, rate-limited, why a script-driven emitter's particles left the Original View frame. */
	void NoteDroppedScriptParticles(const TCHAR* Reason, uint32 OwnerId, uint32 ScriptId, uint32 InfoId, uint32 GfxId);

	void AppendOriginalViewGeometry(const UStaticMesh& Mesh, const FTransform& Transform,
		const FVector& Camera, AcOriginalView::FFrame& OutFrame, uint32& OutMissingDraws,
		TFunctionRef<bool(int32, FAcRuntimeMaterialBindingData&, UTexture2D*&, AcOriginalView::FDraw&)> ResolveSurface,
		const FOriginalViewRoomLighting* Room, const FSkyDraw* Sky = nullptr, bool bSceneryArchive = false,
		const FParticleDraw* Particle = nullptr, const FOriginalViewObjectTextures* ObjectTextures = nullptr,
		const AcOriginalView::FEntityDraw* Entity = nullptr, const AcOriginalView::FDetailTexture* Detail = nullptr);

	// Draws the landscape under the server's fog (#9654): its light, its fog and the fogged sky.
	void ApplyNativeEnvironment(const FAcNativeEnvironment& Environment, AcOriginalView::FFrame& OutFrame);
	// The light on terrain leaves out the share the sun's strength adds to objects.
	FVector3f OriginalViewTerrainAmbient(uint32 SourceColor, float AmbientLevel, const FVector3f& LightDirection);

	void AppendOriginalViewMesh(UAcRuntimeContentCacheDomain& Cache,
		const FOriginalViewPlacement& Placement, const FVector& Camera, AcOriginalView::FFrame& OutFrame,
		uint32& OutPending, uint32& OutMissing, const FOriginalViewRoomLighting* Room = nullptr,
		const FSkyDraw* Sky = nullptr, const FConvexVolume* VisibleFrustum = nullptr, bool bSceneryArchive = false,
		const FOriginalViewObjectTextures* ObjectTextures = nullptr,
		const FOriginalViewPlacedTextures* PlacedTextures = nullptr, UAcWorldStreamer* WorldStreamer = nullptr);

	void AppendOriginalViewServerFixture(const FOriginalViewPlacement& Placement,
		TArray<FOriginalViewPlacement>& Placements);
	uint32 RemoveOriginalViewEntityOwnedFixtures(TArray<AcOriginalView::FDraw>& Draws);

	void AppendOriginalViewEntities(AcOriginalView::FEntities& Entities, UAcRuntimeContentCacheDomain& WorldCache,
		uint32 RoomCell, const FVector& Camera,
		AcOriginalView::FFrameTexturePins& TexturePins, AcOriginalView::FFrame& OutFrame,
		TSet<const AcOriginalViewEntityPart*>& AdmittedParts, uint32& OutPending, uint32& OutMissing, uint32& OutDraws,
		AcOriginalView::FPicking& Picking, const FOriginalViewRoomLighting* Room = nullptr,
		FObjectDrawReport* Report = nullptr);

	FOriginalViewParticlePlacement MakeOriginalViewParticlePlacement(const FAcParticleDrawPolicy& Policy, uint32 BaseModel,
		FTransform Transform, const FVector& SortCenter, const FVector& EmitterOrigin, const FVector& Camera,
		const FAcParticleViewSettings& ViewSettings, float Scale, float Opacity);

	void SortOriginalViewCellParticles(TMap<uint32, TArray<FOriginalViewParticlePlacement>>& ByCell,
		const FVector& Camera, const FVector& Forward);

	/** Every present census owner's drawn rows, by cell. An owner need not be in the presentation object list: a
	 *  ground item a script event re-owned is drawn in this pass like a held or animated one (#7120). */
	void CollectOriginalViewCensusParticles(const FAcNativeParticleState& Census,
		TFunctionRef<const FAcParticleDrawPolicy*(uint32)> FindPolicy, const FIntVector& WorldOrigin,
		const FAcParticleViewSettings& ViewSettings, const FVector& Camera, TFunctionRef<bool(uint32)> IsVisibleCell,
		TMap<uint32, TArray<FOriginalViewParticlePlacement>>& OutByCell,
		FObjectDrawReport* Report = nullptr, bool bRooms = false);

	TMap<uint32, TArray<FOriginalViewParticlePlacement>> CollectOriginalViewCellParticles(
		const UAcEffectsDomain& Effects, const UAcAssetLibrary& Assets, const FAcFrameContextV2& Context,
		const FVector& Camera, const FVector& Forward, TFunctionRef<bool(uint32)> IsVisibleCell,
		FObjectDrawReport* Report, bool bRooms);

	/** Append in the supplied order; return the number of static-program draws for diagnostics. */
	uint32 AppendOriginalViewParticles(UAcRuntimeContentCacheDomain& Cache,
		TConstArrayView<FOriginalViewParticlePlacement> Particles, AcOriginalView::FPortalWindowRange Windows,
		const FVector& Camera, AcOriginalView::FFrame& Frame, AcOriginalView::FFrameTexturePins& OutTextures,
		uint32& OutPending, uint32& OutMissing, bool bSky = false,
		UAcRuntimeContentCacheDomain* ExtraTextures = nullptr, FObjectDrawReport* Report = nullptr);

	void SortOriginalViewDraws(TArrayView<AcOriginalView::FDraw> Draws);
}
