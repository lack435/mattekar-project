#pragma once

#include "AcCoveredWorldRendering.h"
#include "AcOriginalViewEntities.h"
#include "AcOriginalViewEntryContent.h"
#include "AcOriginalViewSkySchedule.h"
#include "AcOriginalViewIndoor.h"
#include "AcOriginalViewPicking.h"
#include "AcOriginalViewScenery.h"
#include "AcOriginalViewTerrain.h"
#include "AcOriginalViewTexturePreferences.h"
#include "AcRetailUserPreferences.h"
#include "AcRuntimeMaterialBinding.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Engine/Texture2D.h"
#include "Math/IntPoint.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"
#include "ac_bridge_protocol.h"

class SWidget;
class UAcBridgeSubsystem;
class UGameViewportClient;
class UAcRuntimeContentCacheDomain;
class UAcWorldStreamer;
class UTextureRenderTarget2D;
struct FAcFrameContextV2;
struct FAcViewSwitchReadiness;
struct FAcParticleProgramLibrary;
struct FAcSkyParticleRoot;
class UAcMarkerMirror;

namespace AcOriginalViewScenePrivate { struct FObjectDrawReport; }

namespace AcOriginalView
{
	struct FFrame;
	struct FPortalWindowRange;

	/** The textures a queued frame draws, kept alive until the render thread has submitted it. */
	struct FFrameTexturePins
	{
		TArray<TStrongObjectPtr<UTexture2D>, TInlineAllocator<4>> Pins;
		TSet<UTexture2D*> Pinned;

		void Pin(UTexture2D& Texture)
		{
			bool bAlreadyPinned = false;
			Pinned.Add(&Texture, &bAlreadyPinned);
			if (!bAlreadyPinned)
			{
				Pins.Emplace(&Texture);
			}
		}
	};

	void AppendWorldTextMarkers(const UAcMarkerMirror& Markers, const FVector& Camera,
		FFrame& Frame, FFrameTexturePins& TexturePins);
	void AppendWorldShapeMarkers(const UAcMarkerMirror& Markers, const FVector& Camera, FFrame& Frame);

	/**
	 * Appends one entity part (a draw of Entities, posed by Draw.Transform) with its appearance: the applied mesh,
	 * surfaces, palette and texture changes, and the part's own lighting. No culling; a mesh still streaming in
	 * counts in OutPending.
	 */
	void AppendEntityPart(FEntities& Entities, UAcRuntimeContentCacheDomain& WorldCache, const FEntityDraw& Draw,
		const FVector& Camera, FFrameTexturePins& TexturePins, FFrame& OutFrame, uint32& OutPending, uint32& OutMissing);

	/**
	 * The native sky's scripted rows: weather follows its enable gate and viewer position; other roots use the
	 * camera block's origin. Property bit 0 selects the after-landscape pass. Slot is the sampled row index.
	 */
	void SelectSkyParticleRoots(const std::vector<AcCore::FRegionSkyRow>& Rows, const FAcParticleProgramLibrary& Programs,
		const FVector& BlockOrigin, const FVector& Camera, bool bWeatherEnabled, TArray<FAcSkyParticleRoot>& OutRoots);

	class FScene final
	{
	public:
		explicit FScene(UAcBridgeSubsystem& InOwner);
		~FScene();
		bool Update(const FAcFrameContextV2& Context, const FIntPoint& CaptureSize);
		bool Show();
		void Hide();
		bool Capture(const FString& FileStem, FString& OutPath) const;
		FIntPoint GetSize() const;
		FString DescribeStaticCoverage() const;
#if !UE_BUILD_SHIPPING
	FAcViewSwitchReadiness GetSwitchReadiness() const;
#endif
		bool CopyRoomVisibility(uint32& OutViewerCell, TArray<uint32>& OutVisibleCells, TArray<uint32>& OutDrawnCells) const;
		/** The step the last Update stopped at, for a log line (empty after a ready frame). */
		const TCHAR* GetLastFailure() const { return LastFailure; }
		/** Whether the last Update stopped only for content still arriving (rooms or landscape streaming in), with the
		 *  last frame's target still bound, so the view can keep it up for a moment. */
		bool IsAwaitingContent() const { return bAwaitingContent; }
		/** Whether the last Update drew the world's entities (or has none to wait for), so entry shows a whole frame. */
		bool HasEntitySource() const { return Entities.HasEntitySource(); }
		/** What the last ready frame drew and still waited on, for the entry's content hold (#7157). */
		FEntryCoverage GetEntryCoverage() const
		{
			// An indoor frame without landscape windows leaves the terrain's pending count from an earlier frame.
			const bool bHasLandscape = !ViewerCell || LandscapeWindows != 0;
			return {TerrainDraws, bHasLandscape ? Dat->Terrain.GetPendingCells() : 0u, StaticDraws, PendingPlacements,
				EntityDraws, EntityPending};
		}
		/** Opens what the first frame would otherwise wait for, without building a frame (#7157). */
		void Prewarm();
		UTextureRenderTarget2D* GetReadyTarget() const;
		bool CanPickAt(FVector2D ViewportFraction) const { return bReady && Dat->Picking.CanPickAt(ViewportFraction); }
		bool WasObjectDrawn(uint32 ObjectId) const { return bReady && Dat->Picking.WasObjectDrawn(ObjectId); }
		uint32 PickObject(FVector2D ViewportFraction, TFunctionRef<bool(uint32)> IsCandidate) const
		{
			return bReady ? Dat->Picking.Pick(ViewportFraction, IsCandidate) : 0;
		}
#if WITH_DEV_AUTOMATION_TESTS
		bool OwnsSurface(const SWidget& Surface) const { return Widget.Get() == &Surface && Target.IsValid(); }
		void AppendUnexpectedAssets(TArray<FString>& OutAssets) const;
#endif

	private:
#if WITH_DEV_AUTOMATION_TESTS
		TArray<FString> UnexpectedAssets;
		TArray<FString> MeshArchives;
#endif
		bool AppendRooms(const FRoomViews& Views, const FAcFrameContextV2& Context, const FVector& Camera,
			const FVector& Forward, FFrame& OutFrame, FFrameTexturePins& OutTexturePins,
			AcOriginalViewScenePrivate::FObjectDrawReport* Report);
		bool AppendLandscape(UAcWorldStreamer& Streamer, UAcRuntimeContentCacheDomain& Cache,
			const FAcFrameContextV2& Context, const FRoomViews& Views, const FVector& Camera, const FVector& Forward,
			FFrame& Frame, FFrameTexturePins& OutTexturePins, AcOriginalViewScenePrivate::FObjectDrawReport* Report);
		void AppendSky(const FAcFrameContextV2& Context, const FVector& Camera,
			const FVector& BlockOrigin, FFrame& OutFrame, FFrameTexturePins& OutTexturePins, bool bAfterLandscape = false);
		void UpdateNativeSkyBackdrop(const AcBridgeFrame& Source);
		void UpdateNativeSkyRoots(UWorld& World, const FVector& BlockOrigin, const FVector& Camera, bool bWeatherEnabled);
		void ClearNativeSkyRoots();
		void RefreshDatSource(const FAcBridgeReader* Reader);

		struct FDatResources
		{
			explicit FDatResources(const FDatSource& Source)
				: Terrain(Source), SkySchedule(Source), Indoor(Source), Picking(Source) {}

			FTerrain Terrain;
			FSkySchedule SkySchedule;
			FIndoor Indoor;
			FPicking Picking;
		};
		UAcBridgeSubsystem& Owner;
		FDatSourceTracker DatSourceTracker;
		TUniquePtr<FDatResources> Dat;
		TMap<uint32, FAcRuntimeMaterialBindingData> RoomSurfaces;
		TWeakPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> RoomArchive;
		FScenery Scenery;
		FEntities Entities;
		AcOriginalViewSky SkyBackground{};
		AcOriginalViewSkyParticleFrame SkyParticles{};
		// The native backend builds the backdrop from the region's sky rows (#5668).
		std::vector<AcCore::FRegionSkyRow> NativeSkyRows;
		AcCore::FSkyTextureScroll NativeCloudScroll;
		TMap<uint32, AcCore::FSkyTextureScroll> NativeWeatherScroll;
		double NativeSkyGameTime = 0.0;
		TStrongObjectPtr<UAcRuntimeContentCacheDomain> SkyCache;
		bool bTriedSkyArchive = false;
		TStrongObjectPtr<UTextureRenderTarget2D> Target;
		TSharedPtr<SWidget> Widget;
		/** Where the world shows in the viewport, as fractions of it: the 3D view's box (#7145). */
		FBox2D ViewFraction = FBox2D(FVector2D::ZeroVector, FVector2D::UnitVector);
		TWeakObjectPtr<UGameViewportClient> Viewport;
		FAcCoveredWorldRendering CoveredWorld;
		uint32 PendingPlacements = 0;
		uint32 MissingDraws = 0;
		uint32 StaticDraws = 0;
		uint32 RoomDraws = 0;
#if WITH_EDITOR
		uint32 LocalLights = 0;
#endif
		uint32 RoomGlowDraws = 0;
		uint32 LandscapeGlowDraws = 0;
		uint32 PortalParticleDraws = 0;
		uint32 SkyParticleDraws = 0;
		uint32 OutdoorParticleDraws = 0;
		uint32 EntityDraws = 0;
		uint32 EntityPending = 0;
		uint32 EntityMissing = 0;
		uint32 ViewerCell = 0;
		TArray<uint32> VisibleRoomCells;
		TArray<uint32> DrawnRoomCells;
		uint32 LandscapeWindows = 0;
		uint32 TerrainDraws = 0;
		FLandscapeCoverage LandscapeCoverage;
		FAcRetailPreferenceReader TexturePreferenceReader;
		FTexturePreferences TexturePreferences;
		FAcRetailPreferenceReader LandscapePreferences;
		int32 LandscapeDrawRadius = 0;
		int32 PreviousFrameVertexCount = 0;
		const TCHAR* LastFailure = TEXT("");
		bool bAwaitingContent = false;
		bool bReady = false;
	};
}
