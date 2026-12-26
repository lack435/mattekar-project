#include "AcOriginalViewScene.h"

#include "AcBridgeLog.h"
#include "AcBridgeInput.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCameraDomain.h"
#include "AcCore/AcClientRuleProfile.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcLegacyViewSurface.h"
#include "AcLobbyDomain.h"
#include "AcMarkerMirror.h"
#include "AcNativeOriginalViewFrame.h"
#include "AcNativeSessionTypes.h"
#include "AcOriginalViewDrawReport.h"
#include "AcOriginalViewRaster.h"
#include "AcOriginalViewSceneDraws.h"
#include "AcPlayerOptionCatalog.h"
#include "AcRetailOptionsConfig.h"
#include "AcRetailUiDomain.h"
#include "AcSettingsDomain.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcTerrainHighlightDomain.h"
#include "AcWorldStreamer.h"
#include "AcViewSwitchTiming.h"
#include "Algo/Count.h"
#include "Async/Async.h"
#include "Brushes/SlateColorBrush.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Math/InverseRotationMatrix.h"
#include "Math/TranslationMatrix.h"
#include "Rendering/DrawElements.h"
#include "RenderingThread.h"
#include "SceneView.h"
#include "Styling/SlateBrush.h"
#include "TextureResource.h"
#include "UnrealClient.h"
#include "Util/AcFrameMath.h"
#include "Widgets/SLeafWidget.h"

namespace
{
	class SAcOriginalViewWorld final : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAcOriginalViewWorld) {}
		SLATE_END_ARGS()

		void Construct(const FArguments&) {}

		void SetTexture(UTextureRenderTarget2D& Texture)
		{
			Brush.SetResourceObject(&Texture);
			Brush.DrawAs = ESlateBrushDrawType::Image;
			Invalidate(EInvalidateWidgetReason::Paint);
		}

		void SetViewFraction(const FBox2D& InViewFraction)
		{
			if (!(ViewFraction == InViewFraction))
			{
				ViewFraction = InViewFraction;
				Invalidate(EInvalidateWidgetReason::Paint);
			}
		}

		int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
			FSlateWindowElementList& Layers, int32 LayerId, const FWidgetStyle&, bool) const override
		{
			const ESlateDrawEffect Effects =
				ESlateDrawEffect::NoBlending | ESlateDrawEffect::IgnoreTextureAlpha | ESlateDrawEffect::NoGamma;
			if (ViewFraction.Min.IsNearlyZero() && ViewFraction.Max.Equals(FVector2D::UnitVector))
			{
				FSlateDrawElement::MakeBox(Layers, LayerId, Geometry.ToPaintGeometry(), &Brush, Effects);
				return LayerId;
			}
			// Retail renders the world only inside the 3D view's box and clears the rest of the screen to black.
			FSlateDrawElement::MakeBox(Layers, LayerId, Geometry.ToPaintGeometry(), &Black, Effects, FLinearColor::Black);
			const FVector2D LocalSize = Geometry.GetLocalSize();
			FSlateDrawElement::MakeBox(Layers, LayerId,
				Geometry.ToPaintGeometry(LocalSize * ViewFraction.GetSize(), FSlateLayoutTransform(LocalSize * ViewFraction.Min)),
				&Brush, Effects);
			return LayerId;
		}

		FVector2D ComputeDesiredSize(float) const override
		{
			return FVector2D::ZeroVector;
		}

	private:
		FSlateBrush Brush;
		FSlateColorBrush Black = FSlateColorBrush(FLinearColor::Black);
		FBox2D ViewFraction = FBox2D(FVector2D::ZeroVector, FVector2D::UnitVector);
	};
}

static void SetOriginalViewLighting(const AcBridgeFrame& Source, AcOriginalView::FFrame& OutFrame)
{
	const AcLighting& Lighting = Source.header.lighting;
	OutFrame.LightDirection = FVector3f(Lighting.sun_direction.x,
		-Lighting.sun_direction.y, Lighting.sun_direction.z);
	OutFrame.LightColor = AcOriginalViewScenePrivate::OriginalViewPackedColor(Lighting.sun_color);
	OutFrame.ObjectAmbient = AcOriginalViewScenePrivate::OriginalViewPackedColor(Lighting.ambient_color);
	OutFrame.TerrainAmbient = ((Lighting.flags & AC_LIGHTING_AMBIENT_VALID) != 0)
		? AcOriginalViewScenePrivate::OriginalViewTerrainAmbient(Lighting.ambient_source_color, Lighting.ambient_level,
			OutFrame.LightDirection)
		: OutFrame.ObjectAmbient;
	const AcWeather& Weather = Source.weather;
	OutFrame.FogColor = AcOriginalViewScenePrivate::OriginalViewPackedColor(Weather.fog_color);
	if ((Weather.flags & AC_WEATHER_VALID) != 0)
	{
		OutFrame.FogRangeCentimeters = FVector2f(Weather.fog_near, Weather.fog_far) * AcUtil::AcToUe;
	}
}

AcOriginalView::FScene::FScene(UAcBridgeSubsystem& InOwner)
	: Owner(InOwner), Dat(MakeUnique<FDatResources>(FDatSource{}))
{
}

AcOriginalView::FScene::~FScene()
{
	Hide();
	ClearNativeSkyRoots();
	if (SkyCache.IsValid())
	{
		SkyCache->Deinitialize();
	}
}

void AcOriginalView::FScene::RefreshDatSource(const FAcBridgeReader* Reader)
{
	const FDatSource Source = FDatSource::Resolve(Reader);
	if (DatSourceTracker.Refresh(Source))
	{
		Dat = MakeUnique<FDatResources>(Source);
		NativeCloudScroll.Reset();
		NativeSkyGameTime = 0.0;
		ClearNativeSkyRoots();
	}
}

void AcOriginalView::FScene::Prewarm()
{
	RefreshDatSource(Owner.GetReader());
	Dat->Indoor.Prewarm();
}

UTextureRenderTarget2D* AcOriginalView::FScene::GetReadyTarget() const
{
	return bReady && HasEntitySource() ? Target.Get() : nullptr;
}

bool AcOriginalView::FScene::Update(const FAcFrameContextV2& Context, const FIntPoint& CaptureSize)
{
	bReady = false;
	bAwaitingContent = false;
	LastFailure = TEXT("not_in_world");
	if (!Context.World || !Context.Frame || !Context.bInWorld)
	{
		SkyBackground = {};
		return false;
	}
	UAcWorldStreamer* Streamer = Owner.GetDomain<UAcWorldStreamer>();
	UAcRuntimeContentCacheDomain* Cache = Owner.GetDomain<UAcRuntimeContentCacheDomain>();
	const UAcCameraDomain* CameraDomain = Owner.GetDomain<UAcCameraDomain>();
	const AActor* CameraActor = CameraDomain ? CameraDomain->GetCameraActor() : nullptr;
	const ULocalPlayer* Player = Context.World->GetFirstLocalPlayerFromController();
	UGameViewportClient* GameViewport = Context.World->GetGameViewport();
	FSceneViewProjectionData Projection;
	if (!Streamer || !Cache || !CameraActor || !Player || !GameViewport || !GameViewport->Viewport ||
		!Player->GetProjectionData(GameViewport->Viewport, Projection))
	{
		LastFailure = TEXT("no_view");
		return false;
	}
	FFrame Frame;
	if (TexturePreferenceReader.Poll(&Owner))
	{
		TexturePreferences = FAcRetailOptionsConfig::ReadTexturePreferences([this](const TCHAR* Name)
		{
			return TexturePreferenceReader.Read(Name);
		});
	}
	Frame.TextureFiltering = TexturePreferences.Filtering;
	Frame.EnvironmentMipReduction = static_cast<uint8>(FMath::Max(0, TexturePreferences.EnvironmentDetail - 1));
	Frame.bMultiPassAlpha = TexturePreferences.bMultiPassAlpha;
	const FAcBridgeReader* Reader = Owner.GetReader();
	RefreshDatSource(Reader);
	Dat->Terrain.SetTextureDetail(TexturePreferences.LandscapeDetail);
	const FIntPoint ViewportSize = GameViewport->Viewport->GetSizeXY();
	// The world renders into the 3D view's box (the SmartBox, #7145), its retail viewport; a capture takes its own size.
	FIntRect ViewBox(FIntPoint::ZeroValue, ViewportSize);
	const UAcRetailUiDomain* RetailUi = Owner.GetDomain<UAcRetailUiDomain>();
	if (CaptureSize == FIntPoint::ZeroValue && RetailUi)
	{
		RetailUi->FindSmartBoxViewBox(ViewportSize, ViewBox);
	}
	Frame.Size = CaptureSize == FIntPoint::ZeroValue ? ViewBox.Size() : CaptureSize;
	if (Frame.Size.X <= 0 || Frame.Size.Y <= 0)
	{
		LastFailure = TEXT("empty_capture");
		return false;
	}
	if (Frame.Size != ViewportSize)
	{
		// Retail received the viewport's vertical FOV. Derive its horizontal FOV
		// from the accepted backbuffer aspect, which can differ after rounding.
		Projection.ProjectionMatrix.M[0][0] = Projection.ProjectionMatrix.M[1][1]
			* static_cast<double>(Frame.Size.Y) / Frame.Size.X;
	}
	// Retail camera matching publishes this actor's pose. Use it on both
	// paths even while the viewport's regular scene renderer is covered.
	const FMatrix CameraToView = FInverseRotationMatrix(CameraActor->GetActorRotation()) * FMatrix(
		FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
	// D3D9 samples at integer pixel centers. Shift half a pixel right and down
	// on the half-integer pixel grid. The clip-space translation scales with W.
	const FTranslationMatrix PixelCenterOffset(FVector(1.0 / Frame.Size.X, -1.0 / Frame.Size.Y, 0.0));
	Frame.ViewProjection = FMatrix44f(CameraToView * Projection.ProjectionMatrix * PixelCenterOffset);
	SetOriginalViewLighting(*Context.Frame, Frame);
	Dat->SkySchedule.ApplyFog(*Context.Frame, Reader && Reader->IsNative(), Frame);
	if (const FAcNativeOriginalViewFrame* const Native = Reader && Reader->IsNative()
		? Reader->ReadNativePresentation(Context.PresentationFrame().SourceFrameIndex) : nullptr; Native && Native->Environment)
	{
		AcOriginalViewScenePrivate::ApplyNativeEnvironment(*Native->Environment, Frame);
	}
	Frame.ClearColor = Frame.FogColor;
	const FVector Camera = CameraActor->GetActorLocation();
	const FVector Absolute = Camera + FVector(Context.World->OriginLocation);
	FRoomViews Views;
	if (!Dat->Indoor.BuildViews(Context.PresentationFrame().PlayerCellId, CameraDomain->GetNativeViewerCell(),
		Absolute, Frame.ViewProjection, Views))
	{
		LastFailure = TEXT("indoor_views");
		bAwaitingContent = true;
		return false;
	}
	PendingPlacements = 0;
	MissingDraws = 0;
	StaticDraws = 0;
	RoomDraws = 0;
	DrawnRoomCells.Reset();
#if WITH_EDITOR
	LocalLights = 0;
#endif
	RoomGlowDraws = 0;
	LandscapeGlowDraws = 0;
	PortalParticleDraws = 0;
	SkyParticleDraws = OutdoorParticleDraws = 0;
	EntityDraws = EntityPending = EntityMissing = 0;
	ViewerCell = Views.ViewerCell;
	VisibleRoomCells.Reset(Views.Rooms.Num());
	for (const FVisibleRoom& Room : Views.Rooms)
	{
		VisibleRoomCells.Add(Room.CellId);
	}
	LandscapeWindows = static_cast<uint32>(Views.Landscape.Num());
	TerrainDraws = 0;
	LandscapeCoverage = {};
	FFrameTexturePins TexturePins;
	if (TexturePreferences.bBuildingDetail)
	{
		const auto LoadDetail = [&](EDetailSurface Surface, FDetailTexture& Detail)
		{
			if (UTexture2D* Texture = Dat->Terrain.FindDetailTexture(Surface, Detail.Tiling); Texture && Texture->GetResource())
			{
				Detail.Texture = &Texture->TextureReference;
				TexturePins.Pin(*Texture);
			}
		};
		LoadDetail(EDetailSurface::Building, Frame.BuildingDetail);
		LoadDetail(EDetailSurface::Environment, Frame.EnvironmentDetail);
		if (const UAcLobbyDomain* Lobby = Owner.GetDomain<UAcLobbyDomain>();
			Lobby && Lobby->GetNativeClientRules().bLandscapeDetailFollowsBuildingDetail)
		{
			LoadDetail(EDetailSurface::Landscape, Frame.LandscapeDetail);
		}
	}
	const FVector Forward = CameraActor->GetActorForwardVector();
	// Avoid reallocating the triangle list as sections are appended. Allow for nearby entities and particles.
	Frame.Vertices.Reserve(PreviousFrameVertexCount + PreviousFrameVertexCount / 8);
	Scenery.Prepare(Context);
	const UAcBridgeInput* Input = Owner.GetInputSource();
	Entities.Prepare(Context, Camera, Forward, Views, 0, TexturePreferences.EnvironmentDetail != 0,
		Input && Input->IsMouseLook());
	AcOriginalViewScenePrivate::FObjectDrawReport ObjectReport;
	ObjectReport.ObjectId = AcOriginalViewScenePrivate::RequestedObjectDrawReport();
	AcOriginalViewScenePrivate::FObjectDrawReport* const Report = ObjectReport.ObjectId ? &ObjectReport : nullptr;
	if (Report)
	{
		for (const FEntityDraw& Draw : Entities.GetDraws())
		{
			if (Draw.Part->object_id == Report->ObjectId)
			{
				Report->EntityOutcomes.FindOrAdd(Draw.Part, TEXT("culled: cell visibility"));
			}
		}
	}
	Dat->Picking.BeginFrame();
	const AcOriginalViewEntityFog ActorFog = Entities.GetFog();
	Frame.bActorFogValid = Views.ViewerCell != 0 && (ActorFog.flags & AC_ORIGINAL_VIEW_ENTITY_FOG_VALID) != 0;
	if (Frame.bActorFogValid && (ActorFog.flags & AC_ORIGINAL_VIEW_ENTITY_FOG_ENABLED) != 0)
	{
		Frame.ActorFogColor = AcOriginalViewScenePrivate::OriginalViewPackedColor(ActorFog.color_argb);
		Frame.ActorFogRangeCentimeters = FVector2f(ActorFog.near_meters, ActorFog.far_meters) * AcUtil::AcToUe;
	}
	bool bDisableDistanceFog = false;
	if (const UAcSettingsDomain* Settings = Owner.GetDomain<UAcSettingsDomain>())
	{
		Settings->ReadPlayerOption(AcPlayerOptionCatalog::DisableDistanceFogOptionId, bDisableDistanceFog);
	}
	if (bDisableDistanceFog || CameraDomain->IsNativeMapView())
	{
		Frame.FogRangeCentimeters = FVector2f::ZeroVector;
		Frame.ActorFogRangeCentimeters = FVector2f::ZeroVector;
		Frame.bFogsSky = false;
	}
	if (!AppendLandscape(*Streamer, *Cache, Context, Views, Camera, Forward, Frame, TexturePins, Report))
	{
		LastFailure = TEXT("landscape");
		bAwaitingContent = true;
		return false;
	}
	if (!AppendRooms(Views, Context, Camera, Forward, Frame, TexturePins, Report))
	{
		// The viewer's room has no shell yet: its cell is still streaming or its mesh is pending.
		LastFailure = TEXT("viewer_room");
		bAwaitingContent = true;
		return false;
	}
	const uint32 RemovedFixtures = AcOriginalViewScenePrivate::RemoveOriginalViewEntityOwnedFixtures(Frame.Draws);
	check(RemovedFixtures <= StaticDraws);
	StaticDraws -= RemovedFixtures;
	if (!ViewerCell)
	{
		// Outdoor entrances share the landscape's deferred-alpha flush.
		AcOriginalViewScenePrivate::SortOriginalViewDraws(Frame.Draws);
	}
	if (const UAcTerrainHighlightDomain* Highlights = Owner.GetDomain<UAcTerrainHighlightDomain>(); Highlights && !ViewerCell)
	{
		// After the terrain and its sort: the tint reads the ground's depth and writes none. Coarse blocks draw other
		// triangles than the tint's, so it stays on the full-detail ones.
		AppendTerrainHighlights(*Highlights, Dat->Terrain.HasCoarseTiles() ? LandscapeFullDetailRadius
			: UAcTerrainHighlightDomain::BlockRadius, Camera, Frame);
	}
	if (const UAcMarkerMirror* Markers = Owner.GetDomain<UAcMarkerMirror>())
	{
		AppendWorldShapeMarkers(*Markers, Camera, Frame);
		AppendWorldTextMarkers(*Markers, Camera, Frame, TexturePins);
	}
	if (!Target.IsValid() || GetSize() != Frame.Size)
	{
		Target.Reset(NewObject<UTextureRenderTarget2D>());
		Target->bForceLinearGamma = true;
		Target->InitCustomFormat(Frame.Size.X, Frame.Size.Y, PF_B8G8R8A8, true);
		if (Widget)
		{
			StaticCastSharedPtr<SAcOriginalViewWorld>(Widget)->SetTexture(*Target.Get());
		}
	}
	FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();
	if (!Resource)
	{
		LastFailure = TEXT("render_target");
		return false;
	}
	Viewport = GameViewport;
	PreviousFrameVertexCount = Frame.Vertices.Num();
	ViewFraction = CaptureSize == FIntPoint::ZeroValue && ViewportSize.X > 0 && ViewportSize.Y > 0
		? FBox2D(FVector2D(ViewBox.Min) / FVector2D(ViewportSize), FVector2D(ViewBox.Max) / FVector2D(ViewportSize))
		: FBox2D(FVector2D::ZeroVector, FVector2D::UnitVector);
	if (Widget)
	{
		StaticCastSharedPtr<SAcOriginalViewWorld>(Widget)->SetViewFraction(ViewFraction);
	}
	Dat->Picking.PublishFrame(Camera, Frame.ViewProjection, Frame.Size, ViewFraction);
#if WITH_DEV_AUTOMATION_TESTS
	UnexpectedAssets = MoveTemp(Frame.UnexpectedAssets);
	MeshArchives = MoveTemp(Frame.MeshArchives);
#endif
	if (Report)
	{
		Report->SubmittedEntitySections = Algo::CountIf(Frame.Draws, [Report](const FDraw& Draw)
		{
			return Draw.EntityObjectId == Report->ObjectId;
		});
		Report->Log(*Context.Frame);
		AcOriginalViewScenePrivate::ClearObjectDrawReportRequest();
	}
	ENQUEUE_RENDER_COMMAND(AcOriginalViewFrame)(
		[Resource, Frame = MoveTemp(Frame), Textures = MoveTemp(TexturePins)](FRHICommandListImmediate& Commands) mutable
		{
			Draw(Commands, Resource->GetRenderTargetTexture(), Frame);
			if (!Textures.Pins.IsEmpty())
			{
				// TextureReference is embedded in its UObject. Keep it through submission.
				AsyncTask(ENamedThreads::GameThread, [Textures = MoveTemp(Textures)]() mutable
				{
					Textures.Pins.Reset();
				});
			}
		});
	LastFailure = TEXT("");
	bReady = true;
	if (const UAcLegacyViewDomain* View = Owner.GetDomain<UAcLegacyViewDomain>();
		View && View->UsesEmulatedWorldPicking())
	{
		View->ObserveSelectionView(EAcNativeSelectionViewEvent::Frame);
	}
	return true;
}

bool AcOriginalView::FScene::Show()
{
	UGameViewportClient* View = Viewport.Get();
	if (!bReady || !Target.IsValid() || !View)
	{
		return false;
	}
	if (!Widget)
	{
		TSharedRef<SAcOriginalViewWorld> WorldImage = SNew(SAcOriginalViewWorld)
			.Visibility(EVisibility::HitTestInvisible);
		WorldImage->SetTexture(*Target.Get());
		WorldImage->SetViewFraction(ViewFraction);
		Widget = WorldImage;
		View->AddViewportWidgetContent(WorldImage, MIN_int32);
		CoveredWorld.SetViewport(View);
	}
	return true;
}

void AcOriginalView::FScene::Hide()
{
	LandscapeDrawRadius = 0;
	CoveredWorld.SetViewport(nullptr);
	if (Widget)
	{
		if (const UAcLegacyViewDomain* LegacyView = Owner.GetDomain<UAcLegacyViewDomain>())
		{
			LegacyView->ObserveSelectionView(EAcNativeSelectionViewEvent::Exit);
		}
		if (UGameViewportClient* View = Viewport.Get())
		{
			View->RemoveViewportWidgetContent(Widget.ToSharedRef());
		}
		Widget.Reset();
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void AcOriginalView::FScene::AppendUnexpectedAssets(TArray<FString>& OutAssets) const
{
	AcOriginalViewScenePrivate::AppendUnexpectedFrameAssets(UnexpectedAssets, MeshArchives, OutAssets);
}

bool UAcLegacyViewDomain::OwnsOriginalViewViewportSurface(const SWidget& Widget) const
{
	const bool bOwnsBrightnessLayer = Surface && Mode == EAcLegacyViewMode::Original &&
		!bUiPreviewActive && Surface->OwnsBrightnessLayer(Widget);
	return bOwnsBrightnessLayer || (Emulation && Emulation->OwnsSurface(Widget)) ||
		(Surface && Surface->OwnsFrameBackdrop(Widget));
}

void UAcLegacyViewDomain::AppendUnexpectedWorldAssets(TArray<FString>& OutAssets) const
{
	if (bEmulationActive && Emulation)
	{
		Emulation->AppendUnexpectedAssets(OutAssets);
	}
}
#endif

bool UAcLegacyViewDomain::CopyOriginalViewRoomVisibility(uint32& OutViewerCell, TArray<uint32>& OutVisibleCells,
	TArray<uint32>& OutDrawnCells) const
{
	return bEmulationActive && Emulation && Emulation->CopyRoomVisibility(OutViewerCell, OutVisibleCells, OutDrawnCells);
}

bool AcOriginalView::FScene::CopyRoomVisibility(uint32& OutViewerCell, TArray<uint32>& OutVisibleCells,
	TArray<uint32>& OutDrawnCells) const
{
	if (!bReady)
	{
		return false;
	}
	OutViewerCell = ViewerCell;
	OutVisibleCells = VisibleRoomCells;
	OutDrawnCells = DrawnRoomCells;
	return true;
}

#if !UE_BUILD_SHIPPING
FAcViewSwitchReadiness AcOriginalView::FScene::GetSwitchReadiness() const
{
	const bool bHasLandscape = !ViewerCell || LandscapeWindows != 0;
	return { bHasLandscape ? Dat->Terrain.GetPendingCells() : 0u, PendingPlacements,
		EntityPending, MissingDraws, EntityMissing, bReady };
}
#endif

FString AcOriginalView::FScene::DescribeStaticCoverage() const
{
	FString Coverage = FString::Printf(TEXT("static_draws=%u static_pending=%u static_missing=%u room_draws=%u viewer_cell=0x%08X landscape_windows=%u portal_particle_draws=%u room_glow_draws=%u landscape_glow_draws=%u sky_particle_draws=%u outdoor_particle_draws=%u entity_draws=%u entity_pending=%u entity_missing=%u terrain_draws=%u terrain_pending=%u terrain_resident_mb=%lld terrain_source=%s %s"),
		StaticDraws, PendingPlacements, MissingDraws, RoomDraws, ViewerCell, LandscapeWindows, PortalParticleDraws,
		RoomGlowDraws, LandscapeGlowDraws, SkyParticleDraws, OutdoorParticleDraws, EntityDraws, EntityPending, EntityMissing,
		TerrainDraws, Dat->Terrain.GetPendingCells(), Dat->Terrain.GetResidentBytes() / (1024 * 1024),
		Dat->Terrain.IsGenerated() ? TEXT("generated") : TEXT("developer"),
		*Entities.DescribeSource());
#if WITH_EDITOR
	Coverage += FString::Printf(TEXT(" indoor_local_lights=%u"), LocalLights);
#endif
	if (LandscapeCoverage.RequestedRadius > 0)
	{
		const FIntRect& Bounds = LandscapeCoverage.Bounds;
		Coverage += FString::Printf(TEXT(" landscape_requested_radius=%d landscape_bounds=%d,%d,%d,%d landscape_archive_clipped=%d landscape_legacy_window=%d"),
			LandscapeCoverage.RequestedRadius, Bounds.Min.X, Bounds.Min.Y, Bounds.Max.X, Bounds.Max.Y,
			LandscapeCoverage.bClippedByArchive, LandscapeCoverage.bLegacyWindow);
	}
#if !UE_BUILD_SHIPPING
	if (const FAcBridgeReader* Reader = Owner.GetReader(); Reader && Reader->IsNative() && SkyBackground.cloud_gfx_id)
	{
		Coverage += FString::Printf(TEXT(" native_cloud_model=0x%08X native_cloud_uv=%.9f,%.9f native_cloud_time=%.6f"),
			SkyBackground.cloud_gfx_id, SkyBackground.cloud_u, SkyBackground.cloud_v, NativeSkyGameTime);
	}
#endif
	return Coverage;
}
