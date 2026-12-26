#include "AcOriginalViewScene.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcRetailRenderPreferences.h"
#include "AcEffectsDomain.h"
#include "AcFrameContext.h"
#include "AcObjectMirror.h"
#include "AcOriginalViewRaster.h"
#include "AcOriginalViewSceneDraws.h"
#include "AcParticlePrograms.h"
#include "AcRetailUserPreferences.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "ConvexVolume.h"
#include "Engine/World.h"
#include "Misc/Paths.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"

#include <algorithm>

#if !UE_BUILD_SHIPPING
#include "Containers/UnrealString.h"
#include "HAL/IConsoleManager.h"

static TOptional<FVector2f> NativeCaptureCloudOffset;

static FAutoConsoleCommand NativeCaptureCloudOffsetCommand(
	TEXT("ac.Native.CaptureCloudOffset"),
	TEXT("Hold the native Original View cloud texture offset. Supply U V, or omit both to resume scrolling."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Arguments)
	{
		if (Arguments.IsEmpty())
		{
			NativeCaptureCloudOffset.Reset();
			return;
		}
		float U = 0.0f;
		float V = 0.0f;
		if (Arguments.Num() != 2 || !LexTryParseString(U, *Arguments[0]) || !LexTryParseString(V, *Arguments[1]) ||
			!FMath::IsFinite(U) || !FMath::IsFinite(V))
		{
			UE_LOG(LogAcBridge, Warning, TEXT("ac.Native.CaptureCloudOffset expects two finite numbers or no arguments."));
			return;
		}
		NativeCaptureCloudOffset.Emplace(U, V);
	}));

// Logs every input of the next frame's sky pass once, for comparing the two backends (#5840).
static bool bTraceOriginalViewSky = false;
static FAutoConsoleCommand TraceOriginalViewSkyCommand(
	TEXT("ac.OriginalView.TraceSky"),
	TEXT("Log the next Original View frame's sky inputs: schedule, dome, cloud, bodies and particle placements."),
	FConsoleCommandDelegate::CreateLambda([]()
	{
		bTraceOriginalViewSky = true;
	}));
#endif

void UAcWorldStreamer::VisitOriginalViewPlacements(uint32 LandblockWord,
	TFunctionRef<void(const FAcScenePlacement&, bool)> Visit)
{
	const bool bDatPlacement = UsesDatOutdoors(LandblockWord);
	if (const TArray<FAcScenePlacement>* Objects = ResolveScenePlacements(LandblockWord))
	{
		for (const FAcScenePlacement& Placement : *Objects)
		{
			if (bDatPlacement || State().SceneObjectCells.FindCell(LandblockWord, Placement.PlacementId) == 0)
			{
				Visit(Placement, false);
			}
		}
	}
	if (bDatPlacement)
	{
		return;
	}
	if (const TArray<FAcScenePlacement>* Scenery =
		ResolvePlacementBlock(LandblockWord, State().SceneryBin, State().LandblockScenery))
	{
		for (const FAcScenePlacement& Placement : *Scenery)
		{
			Visit(Placement, true);
		}
	}
}

static void AppendOriginalViewServerFixtures(const FAcCoherentPresentationFrameV1& Presentation,
	const UAcObjectMirror& Mirror, UAcRuntimeContentCacheDomain& Cache, const FIntPoint& Center, const FIntVector& WorldOrigin,
	const FVector& Camera, const FVector& Forward, TArray<AcOriginalViewScenePrivate::FOriginalViewPlacement>& OutPlacements)
{
	if (!Presentation.bInWorld)
	{
		return;
	}

	constexpr uint32 FixtureFlags = AC_OBJ_VISIBLE | AC_OBJ_SOLID;
	constexpr int32 Radius = AcOriginalView::LandscapeBlockRadius;
	for (const FAcAnimatedObjectPresentationFrameV1& Presented : Presentation.Objects)
	{
		const AcObject& Object = Presented.Object;
		const uint32 Cell = Object.cell_id & 0xffffu;
		if ((Object.flags & FixtureFlags) != FixtureFlags || (Object.flags & AC_OBJ_NODRAW) != 0 ||
			Object.playback_anim_id != 0 || Cell == 0 || Cell > 64 ||
			!UAcObjectMirror::WantsStaticPlacement(Object.flags, Mirror.IsHeld(Object.object_id)))
		{
			continue;
		}

		const uint32 Block = Object.cell_id >> 16;
		const int32 BlockX = static_cast<int32>(Block >> 8);
		const int32 BlockY = static_cast<int32>(Block & 0xffu);
		if (FMath::Abs(BlockX - Center.X) > Radius || FMath::Abs(BlockY - Center.Y) > Radius ||
			!Cache.ContainsBoundStaticMesh(Object.setup_id, 0))
		{
			continue;
		}

		const FVector Location(Object.origin.x, Object.origin.y, Object.origin.z);
		const FQuat Rotation(Object.rotation.x, Object.rotation.y, Object.rotation.z, Object.rotation.w);
		const FTransform Transform = AcUtil::PlacementWorldTransform(Block,
			FAcScenePlacement{0, Object.setup_id, Location, Rotation, Object.scale}, WorldOrigin);
		AcOriginalViewScenePrivate::AppendOriginalViewServerFixture({Object.setup_id, Transform,
			FVector::DotProduct(Forward, Transform.GetLocation() - Camera), false, false, Object.object_id}, OutPlacements);
	}
}

void AcOriginalViewScenePrivate::AppendOriginalViewServerFixture(const FOriginalViewPlacement& Placement,
	TArray<FOriginalViewPlacement>& Placements)
{
	if (!Placements.ContainsByPredicate([&](const FOriginalViewPlacement& Existing)
	{
		return (Existing.ObjectId == 0 || Existing.ObjectId == Placement.ObjectId) &&
			Existing.Model == Placement.Model && Existing.Transform.Equals(Placement.Transform);
	}))
	{
		Placements.Add(Placement);
	}
}

static bool AppendOriginalViewLandscape(AcOriginalView::FTerrain& Terrain, AcOriginalView::FScenery& Scenery,
	UAcWorldStreamer& Streamer, UAcRuntimeContentCacheDomain& Cache, const UAcObjectMirror* Mirror,
	const FAcCoherentPresentationFrameV1& Presentation, const FIntVector& WorldOrigin,
	const FVector& Camera, const FVector& Forward, AcOriginalView::FFrame& Frame,
	int32 RequestedRadius, AcOriginalView::FLandscapeCoverage& OutCoverage, uint32& OutTerrainDraws,
	uint32& OutPending, uint32& OutMissing, uint32& OutStaticDraws, AcOriginalView::FFrameTexturePins& OutTexturePins,
	bool bPreferStandardDetail)
{
	const FVector Absolute = Camera + FVector(WorldOrigin);
	constexpr double BlockSize = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	const int32 CenterX = FMath::FloorToInt(Absolute.X / BlockSize);
	const int32 CenterY = FMath::FloorToInt(-Absolute.Y / BlockSize);
	const int32 LoadX = Presentation.bHavePlayerLandblock ? static_cast<int32>(Presentation.PlayerLandblock >> 8) : CenterX;
	const int32 LoadY = Presentation.bHavePlayerLandblock ? static_cast<int32>(Presentation.PlayerLandblock & 255u) : CenterY;
	FConvexVolume VisibleFrustum;
	GetViewFrustumBounds(VisibleFrustum, FMatrix(Frame.ViewProjection), true);
	if (!Terrain.Append(Streamer, FIntPoint(CenterX, CenterY), FIntPoint(LoadX, LoadY),
		RequestedRadius, Absolute, VisibleFrustum, Frame, OutCoverage, OutTerrainDraws))
	{
		return false;
	}
	TArray<AcOriginalViewScenePrivate::FOriginalViewPlacement> Placements;
	// Retail instantiates landscape statics and buildings only on full-detail blocks.
	// Legacy archives draw the entire camera-centered window at full detail.
	const bool bHasCoarseTiles = Terrain.HasCoarseTiles();
	const int32 PlacementRadius = bHasCoarseTiles ? AcOriginalView::LandscapeFullDetailRadius : AcOriginalView::LandscapeBlockRadius;
	const int32 PlacementX = bHasCoarseTiles ? LoadX : CenterX;
	const int32 PlacementY = bHasCoarseTiles ? LoadY : CenterY;
	for (int32 X = FMath::Min(254, PlacementX + PlacementRadius); X >= FMath::Max(0, PlacementX - PlacementRadius); --X)
	{
		for (int32 Y = FMath::Min(254, PlacementY + PlacementRadius); Y >= FMath::Max(0, PlacementY - PlacementRadius); --Y)
		{
			const uint32 Block = static_cast<uint32>((X << 8) | Y);
			const bool bDatPlacement = Streamer.UsesDatOutdoors(Block);
			Streamer.VisitOriginalViewPlacements(Block, [&](const FAcScenePlacement& Placement, bool bScenery)
			{
				const FTransform Transform = AcUtil::PlacementWorldTransform(Block, Placement, WorldOrigin);
				const FVector Offset = Transform.GetLocation() - Camera;
				// ACPL v2 uses source kind zero for buildings. Zero itself is a legacy missing ID.
				constexpr uint32 PlacementSourceShift = 30;
				const bool bBuilding = !bScenery && Placement.PlacementId != 0 &&
					(Placement.PlacementId >> PlacementSourceShift) == 0;
				Placements.Add({Placement.ModelId, Transform, FVector::DotProduct(Forward, Offset),
					bScenery, bBuilding, 0, bDatPlacement});
			});
		}
	}
	if (Mirror)
	{
		AppendOriginalViewServerFixtures(Presentation, *Mirror, Cache, FIntPoint(CenterX, CenterY),
			WorldOrigin, Camera, Forward, Placements);
	}
	Placements.StableSort([](const AcOriginalViewScenePrivate::FOriginalViewPlacement& Left, const AcOriginalViewScenePrivate::FOriginalViewPlacement& Right)
	{
		return Left.ForwardDistance > Right.ForwardDistance;
	});
	const int32 TerrainDraws = Frame.Draws.Num();
	AcOriginalView::FSceneryDraws SceneryDraws;
	const AcOriginalViewScenePrivate::FOriginalViewObjectTextures ObjectTextures{Scenery, OutPending, OutTexturePins};
	// Retail's mesh batcher (0x59E5B0) picks the deferred clip-map pass from the surface alone, so a landblock
	// static takes it as scenery and a room's statics do, with the authored image (#9237).
	const AcOriginalViewScenePrivate::FOriginalViewPlacedTextures PlacedTextures{OutTexturePins, bPreferStandardDetail};
	for (const AcOriginalViewScenePrivate::FOriginalViewPlacement& Placement : Placements)
	{
		if ((Placement.bScenery || Placement.bBuilding) &&
			Scenery.Resolve(Placement.Model, Placement.Transform, Camera, WorldOrigin, Placement.bBuilding, SceneryDraws))
		{
			for (const AcOriginalView::FSceneryDraw& Draw : SceneryDraws)
			{
				AcOriginalViewScenePrivate::FOriginalViewPlacement Resolved = Placement;
				Resolved.Model = Draw.Model;
				Resolved.Transform = Draw.Transform;
				AcOriginalViewScenePrivate::AppendOriginalViewMesh(Scenery.MeshCache(), Resolved, Camera, Frame,
					OutPending, OutMissing, nullptr, nullptr, &VisibleFrustum, true, &ObjectTextures, nullptr, &Streamer);
			}
		}
		else
		{
			AcOriginalViewScenePrivate::AppendOriginalViewMesh(Cache, Placement, Camera, Frame, OutPending, OutMissing, nullptr, nullptr,
				&VisibleFrustum, false, &ObjectTextures, &PlacedTextures, &Streamer);
		}
	}
	OutStaticDraws += static_cast<uint32>(Frame.Draws.Num() - TerrainDraws);
	return true;
}

static FTransform SkyRowTransform(const AcCore::FRegionSkyRow& Row, const FVector& BlockOrigin, const FVector& Camera)
{
	FVector Position = (Row.Properties & 4u) != 0 ? Camera : BlockOrigin;
	if ((Row.Properties & 12u) == 4u)
	{
		Position.Z = BlockOrigin.Z - 120.0 * AcUtil::AcToUe;
	}
	return FTransform(FRotator(-Row.Arc, Row.Heading, 0.0), Position);
}

void AcOriginalView::SelectSkyParticleRoots(const std::vector<AcCore::FRegionSkyRow>& Rows,
	const FAcParticleProgramLibrary& Programs, const FVector& BlockOrigin, const FVector& Camera,
	bool bWeatherEnabled, TArray<FAcSkyParticleRoot>& OutRoots)
{
	OutRoots.Reset();
	for (int32 Slot = 0; Slot < static_cast<int32>(Rows.size()); ++Slot)
	{
		// An out-of-window row samples a null GfxId (re/wire/native-region-sky.md "Sky particles").
		const AcCore::FRegionSkyRow& Row = Rows[Slot];
		const FAcParticleSetupProgram* Setup = Programs.Setups.Find(Row.GfxId);
		if (Row.GfxId >> 24 != 2u || ((Row.Properties & 4u) != 0 && !bWeatherEnabled) || !Setup || !Setup->DefaultScript)
		{
			continue;
		}
		const float Opacity = Row.Transparency >= 0.0f ? FMath::Clamp(1.0f - Row.Transparency * 0.01f, 0.0f, 1.0f) : 1.0f;
		OutRoots.Add({static_cast<uint32>(Slot), Row.GfxId, SkyRowTransform(Row, BlockOrigin, Camera),
			(Row.Properties & 1u) != 0, Opacity});
	}
}

void AcOriginalView::FScene::UpdateNativeSkyRoots(UWorld& World, const FVector& BlockOrigin,
	const FVector& Camera, bool bWeatherEnabled)
{
	UAcEffectsDomain* Effects = Owner.GetDomain<UAcEffectsDomain>();
	const UAcAssetLibrary* Assets = Owner.GetDomain<UAcAssetLibrary>();
	if (!Effects)
	{
		return;
	}
	TArray<FAcSkyParticleRoot> Roots;
	if (const TSharedPtr<const FAcParticleProgramLibrary> Programs = Assets ? Assets->GetParticlePrograms() : nullptr)
	{
		SelectSkyParticleRoots(NativeSkyRows, *Programs, BlockOrigin, Camera, bWeatherEnabled, Roots);
	}
	Effects->SetOriginalViewSkyRoots(World, Roots);
}

void AcOriginalView::FScene::ClearNativeSkyRoots()
{
	NativeWeatherScroll.Reset();
	if (UAcEffectsDomain* Effects = Owner.GetDomain<UAcEffectsDomain>())
	{
		Effects->ClearSkyParticleRoots();
	}
}

void AcOriginalView::FScene::UpdateNativeSkyBackdrop(const AcBridgeFrame& Source)
{
	// The native sky's particles are cards of the shared static programs (UpdateNativeSkyRoots), not this frame.
	SkyParticles = {};
	SkyBackground = {};
	const double GameTime = Source.header.lighting.game_time;
	const double Elapsed = GameTime - NativeSkyGameTime;
	NativeSkyGameTime = GameTime;
	if (!Dat->SkySchedule.SampleRows(Source, /*bNative=*/true, NativeSkyRows))
	{
		NativeCloudScroll.Reset();
		NativeWeatherScroll.Reset();
		return;
	}
	const AcCore::FSkyBackdropRows Backdrop = AcCore::SelectSkyBackdrop(NativeSkyRows);
	const bool bWeatherEnabled = (Source.weather.flags & AC_WEATHER_ENABLED) != 0;
	if (!bWeatherEnabled)
	{
		NativeWeatherScroll.Reset();
	}
	for (TPair<uint32, AcCore::FSkyTextureScroll>& Scroll : NativeWeatherScroll)
	{
		if (Scroll.Key >= static_cast<uint32>(NativeSkyRows.size()) || NativeSkyRows[Scroll.Key].GfxId >> 24 != 1u)
		{
			Scroll.Value.Reset();
		}
	}
	if (bWeatherEnabled)
	{
		for (uint32 Slot = 0; Slot < NativeSkyRows.size(); ++Slot)
		{
			const AcCore::FRegionSkyRow& Row = NativeSkyRows[Slot];
			if ((Row.Properties & 4u) != 0 && Row.GfxId >> 24 == 1u)
			{
				NativeWeatherScroll.FindOrAdd(Slot).Advance(Row.GfxId, Row.VelocityX, Row.VelocityY,
					Elapsed <= 1.0 ? Elapsed : 0.0);
			}
		}
	}
	SkyBackground.frame_index = Source.header.frame_index;
	SkyBackground.dome_gfx_id = Backdrop.DomeGfxId;
	if (!Backdrop.DomeGfxId || !Backdrop.CloudRow)
	{
		NativeCloudScroll.Reset();
		return;
	}
	const AcCore::FRegionSkyRow& Cloud = NativeSkyRows[*Backdrop.CloudRow];
	// The scroll advances with elapsed clock seconds. A clock jump (relog, a long stall)
	// restarts nothing; it just skips the step.
	constexpr double MaximumStepSeconds = 1.0;
	NativeCloudScroll.Advance(Cloud.GfxId, Cloud.VelocityX, Cloud.VelocityY,
		Elapsed <= MaximumStepSeconds ? Elapsed : 0.0);
	SkyBackground.cloud_gfx_id = Cloud.GfxId;
	SkyBackground.cloud_u = NativeCloudScroll.GetU();
	SkyBackground.cloud_v = NativeCloudScroll.GetV();
#if !UE_BUILD_SHIPPING
	if (NativeCaptureCloudOffset.IsSet())
	{
		SkyBackground.cloud_u = NativeCaptureCloudOffset->X;
		SkyBackground.cloud_v = NativeCaptureCloudOffset->Y;
	}
#endif
}

void AcOriginalView::FScene::AppendSky(const FAcFrameContextV2& Context, const FVector& Camera,
	const FVector& BlockOrigin, FFrame& OutFrame, FFrameTexturePins& OutTexturePins, bool bAfterLandscape)
{
	const AcBridgeFrame& Source = *Context.Frame;
	const AcSky& Sky = Source.sky;
	const FAcBridgeReader* Reader = Owner.GetReader();
	if ((Sky.flags & AC_SKY_VALID) == 0 || !Reader || !Reader->IsConnected())
	{
		SkyBackground = {};
		SkyParticles = {};
		NativeCloudScroll.Reset();
		ClearNativeSkyRoots();
		return;
	}
	const bool bNative = Reader->IsNative();
	const bool bWeatherEnabled = (Source.weather.flags & AC_WEATHER_ENABLED) != 0;
	const uint32 PlayerCell = Context.PresentationFrame().PlayerCellId & 0xffffu;
	if (bAfterLandscape && (!bNative || !bWeatherEnabled || PlayerCell == 0 || PlayerCell >= 0x100u))
	{
		return;
	}
	if (bNative && !bAfterLandscape)
	{
		UpdateNativeSkyBackdrop(Source);
		UpdateNativeSkyRoots(*Context.World, BlockOrigin, Camera, bWeatherEnabled);
	}
	else if (!bNative)
	{
		ClearNativeSkyRoots();
		if (SkyBackground.frame_index > Source.header.frame_index)
		{
			SkyBackground = {};
			SkyParticles = {};
		}
		// A fast publisher can reuse both buffers after the frame copy. Keep the
		// last paired background through a missed read, as for the nameplate roster.
		Reader->ReadOriginalViewSky(Source.header.frame_index, SkyBackground, SkyParticles);
	}
	if (!SkyBackground.dome_gfx_id)
	{
		return;
	}
	if (!bTriedSkyArchive)
	{
		bTriedSkyArchive = true;
		// The installed sky meshes and textures, exported from the player's DATs (#5668).
		const FString Path = AcUtil::AcLooseArtifactPath(TEXT("runtime-original-view-sky.accontent"));
		if (Path.IsEmpty() || !FPaths::FileExists(Path))
		{
			UE_LOG(LogAcBridge, Warning, TEXT("Original View sky archive unavailable: runtime-original-view-sky.accontent is not in the installed content."));
		}
		else
		{
			SkyCache.Reset(NewObject<UAcRuntimeContentCacheDomain>());
			SkyCache->InitializeStandalone();
			FString Error;
			if (!SkyCache->ConfigureArchive(Path, 128ull * 1024ull * 1024ull, Error, /*bInUseFullPrecisionMeshUVs=*/true))
			{
				SkyCache->Deinitialize();
				SkyCache.Reset();
			}
		}
	}
	if (!SkyCache.IsValid())
	{
		return;
	}
	SkyCache->Pump();
#if !UE_BUILD_SHIPPING
	const bool bTrace = bTraceOriginalViewSky;
	bTraceOriginalViewSky = false;
	if (bTrace)
	{
		UE_LOG(LogAcBridge, Display, TEXT("OV sky trace: backend=%s frame=%llu group=%u dayFraction=%.6f gameTime=%.3f weather=%u sky=%u bodies=%u block=(%.1f,%.1f,%.1f) camera=(%.1f,%.1f,%.1f) dome=0x%08X cloud=0x%08X uv=(%.6f,%.6f)"),
			bNative ? TEXT("native") : TEXT("retail"), Source.header.frame_index, Source.weather.day_group_index,
			Source.sky.day_fraction, Source.header.lighting.game_time, Source.weather.flags, Sky.flags, Sky.body_count,
			BlockOrigin.X, BlockOrigin.Y, BlockOrigin.Z, Camera.X, Camera.Y, Camera.Z, SkyBackground.dome_gfx_id,
			SkyBackground.cloud_gfx_id, SkyBackground.cloud_u, SkyBackground.cloud_v);
	}
#endif
	constexpr uint32 StarLayerGfxId = 0x010015EF;
	for (uint32 Index = 0; !bAfterLandscape && Index < FMath::Min(Sky.body_count, static_cast<uint32>(AC_BRIDGE_MAX_CELESTIAL_BODIES)); ++Index)
	{
		const AcCelestialBody& Body = Sky.bodies[Index];
		if (OutFrame.bFogsSky && std::any_of(NativeSkyRows.begin(), NativeSkyRows.end(),
			[&Body](const AcCore::FRegionSkyRow& Row) { return Row.GfxId == Body.gfx_id && AcCore::IsSkyRowHiddenByFog(Row); }))
		{
			continue;
		}
		const bool bDome = Body.gfx_id == SkyBackground.dome_gfx_id;
		const bool bCloud = Body.gfx_id == SkyBackground.cloud_gfx_id;
		const bool bStars = Body.gfx_id == StarLayerGfxId;
		const bool bDrawn = (bDome || bCloud || bStars) && Body.transparent < 100.0f &&
			SkyCache->ContainsBoundStaticMesh(Body.gfx_id, 0);
#if !UE_BUILD_SHIPPING
		if (bTrace)
		{
			UE_LOG(LogAcBridge, Display, TEXT("OV sky trace: body %u gfx=0x%08X heading=%.6f arc=%.6f transparent=%.4f role=%s drawn=%d"),
				Index, Body.gfx_id, Body.heading, Body.arc_angle, Body.transparent,
				bDome ? TEXT("dome") : bCloud ? TEXT("cloud") : bStars ? TEXT("stars") : TEXT("other"), bDrawn ? 1 : 0);
		}
#endif
		if (!bDrawn)
		{
			continue;
		}
		const TOptional<FCloudLighting> CloudLighting = bCloud
			? Dat->SkySchedule.SampleCloud(Source, bNative, Body.gfx_id) : TOptional<FCloudLighting>();
		const ESkyLayer TranslucentLayer = bStars || CloudLighting.IsSet()
			? ESkyLayer::LitTranslucent : ESkyLayer::Translucent;
		const TOptional<float> ScheduledOpacity = Body.transparent >= 0.0f
			? TOptional<float>(FMath::Clamp(1.0f - Body.transparent * 0.01f, 0.0f, 1.0f))
			: TOptional<float>();
		const AcOriginalViewScenePrivate::FSkyDraw Parameters{
			bCloud ? FVector2f(SkyBackground.cloud_u, SkyBackground.cloud_v) : FVector2f::ZeroVector,
			ScheduledOpacity,
			bDome ? ESkyLayer::Dome : TranslucentLayer, CloudLighting, bCloud
		};
#if !UE_BUILD_SHIPPING
		if (bTrace && CloudLighting.IsSet())
		{
			UE_LOG(LogAcBridge, Display, TEXT("OV sky trace: body %u cloud lighting emissive=%.6f diffuse=%.6f"),
				Index, CloudLighting->Emissive, CloudLighting->Diffuse);
		}
#endif
		const FTransform Transform(FRotator(-Body.arc_angle, Body.heading, 0.0), BlockOrigin);
		uint32 MissingSkyDraws = 0;
		AcOriginalViewScenePrivate::AppendOriginalViewMesh(*SkyCache, {Body.gfx_id, Transform}, Camera, OutFrame,
			PendingPlacements, MissingSkyDraws, nullptr, &Parameters);
	}
	const UAcEffectsDomain* Effects = Owner.GetDomain<UAcEffectsDomain>();
	const UAcAssetLibrary* Assets = Owner.GetDomain<UAcAssetLibrary>();
	if (!Effects || !Assets)
	{
		return;
	}
	const FIntVector Origin = Context.World->OriginLocation;
	const FAcParticleViewSettings& ViewSettings = Effects->GetParticleViewSettings();
	TArray<AcOriginalViewScenePrivate::FOriginalViewParticlePlacement, TInlineAllocator<16>> Particles;
	TMap<uint32, TArray<AcOriginalViewScenePrivate::FOriginalViewParticlePlacement>> NativeParticlesBySlot;
	for (uint32 Index = 0; Index < SkyParticles.count; ++Index)
	{
		const AcOriginalViewSkyParticle& Row = SkyParticles.parts[Index];
		const AcParticleVisualState& State = Row.part;
		const FAcParticleDrawPolicy* Policy = Assets->FindParticleDrawPolicy(State.base_gfx_id);
		if (!Policy || !FAcNativeParticleState::IsDrawnRow(State))
		{
			continue;
		}
		AcParticleVisualRange ChildPosition{};
		ChildPosition.child_cell_id = Row.child_cell_id;
		ChildPosition.child_origin = Row.child_origin;
		const FVector ChildOrigin = FAcNativeParticleState::ChildOrigin(ChildPosition, Origin);
		const FVector SortCenter(State.root_sort_center.x, State.root_sort_center.y, State.root_sort_center.z);
#if !UE_BUILD_SHIPPING
		if (bTrace)
		{
			const FTransform Unfaced = FAcNativeParticleState::WorldTransform(State, Origin);
			const FVector Part = Unfaced.GetLocation() - Camera;
			const FVector Emitter = ChildOrigin - Camera;
			const FRotator Input = Unfaced.Rotator();
			UE_LOG(LogAcBridge, Display, TEXT("OV sky trace: retail input model=0x%08X part=(%.1f,%.1f,%.1f) emitter=(%.1f,%.1f,%.1f) sortCenter=(%.3f,%.3f,%.3f) rotation=(%.4f,%.4f,%.4f) facing=%d"),
				State.base_gfx_id, Part.X, Part.Y, Part.Z, Emitter.X, Emitter.Y, Emitter.Z, SortCenter.X, SortCenter.Y,
				SortCenter.Z, Input.Pitch, Input.Yaw, Input.Roll, static_cast<int32>(Policy->FacingMode));
		}
#endif
		AcOriginalViewScenePrivate::FOriginalViewParticlePlacement Placement = AcOriginalViewScenePrivate::MakeOriginalViewParticlePlacement(*Policy, State.base_gfx_id,
			FAcNativeParticleState::WorldTransform(State, Origin), SortCenter, ChildOrigin, Camera,
			ViewSettings, State.scale.z, State.material_alpha);
		if (Placement.Model)
		{
			// The sky archive indexes each selected degrade mesh by its own DID.
			if (Placement.Variant)
			{
				Placement.Model = Placement.Variant;
				Placement.Variant = 0;
			}
			Particles.Add(Placement);
		}
	}
	if (bNative)
	{
		Effects->VisitOriginalViewSkyParticles(Camera, bAfterLandscape, [&](uint32 Slot, const FAcParticleCard& Card)
		{
			const FAcParticleDrawPolicy* Policy = Assets->FindParticleDrawPolicy(Card.GfxId);
			if (!Policy)
			{
				return;
			}
#if !UE_BUILD_SHIPPING
			if (bTrace)
			{
				const FVector Part = Card.Transform.GetLocation() - Camera;
				const FVector Emitter = Card.EmitterOrigin - Camera;
				const FRotator Input = Card.Transform.Rotator();
				UE_LOG(LogAcBridge, Display, TEXT("OV sky trace: native input model=0x%08X part=(%.1f,%.1f,%.1f) emitter=(%.1f,%.1f,%.1f) sortCenter=(%.3f,%.3f,%.3f) rotation=(%.4f,%.4f,%.4f) facing=%d"),
					Card.GfxId, Part.X, Part.Y, Part.Z, Emitter.X, Emitter.Y, Emitter.Z, Policy->AcSortCenter.X,
					Policy->AcSortCenter.Y, Policy->AcSortCenter.Z, Input.Pitch, Input.Yaw, Input.Roll,
					static_cast<int32>(Policy->FacingMode));
			}
#endif
			AcOriginalViewScenePrivate::FOriginalViewParticlePlacement Placement =
				AcOriginalViewScenePrivate::MakeOriginalViewParticlePlacement(*Policy, Card.GfxId, Card.Transform,
					Policy->AcSortCenter, Card.EmitterOrigin, Camera, ViewSettings,
					static_cast<float>(Card.Transform.GetScale3D().Z), Card.Opacity);
			if (Placement.Model)
			{
				if (Placement.Variant)
				{
					Placement.Model = Placement.Variant;
					Placement.Variant = 0;
				}
				NativeParticlesBySlot.FindOrAdd(Slot).Add(Placement);
			}
		});
	}
	const int32 BeforeParticles = OutFrame.Draws.Num();
	if (bNative)
	{
		// Keep the sampled row order within each pass: weather meshes and scripted roots interleave.
		for (uint32 Slot = 0; Slot < NativeSkyRows.size(); ++Slot)
		{
			const AcCore::FRegionSkyRow& Row = NativeSkyRows[Slot];
			if (((Row.Properties & 1u) != 0) != bAfterLandscape || (OutFrame.bFogsSky && AcCore::IsSkyRowHiddenByFog(Row)))
			{
				continue;
			}
			if ((Row.Properties & 4u) != 0 && bWeatherEnabled && Row.GfxId >> 24 == 1u)
			{
				const AcCore::FSkyTextureScroll* Scroll = NativeWeatherScroll.Find(Slot);
				const TOptional<float> Opacity = Row.Transparency >= 0.0f
					? TOptional<float>(FMath::Clamp(1.0f - Row.Transparency * 0.01f, 0.0f, 1.0f)) : TOptional<float>();
				const AcOriginalViewScenePrivate::FSkyDraw Parameters{
					Scroll ? FVector2f(Scroll->GetU(), Scroll->GetV()) : FVector2f::ZeroVector,
					Opacity, ESkyLayer::Translucent, {}, false};
				uint32 MissingWeatherDraws = 0;
				AcOriginalViewScenePrivate::AppendOriginalViewMesh(*SkyCache,
					{Row.GfxId, SkyRowTransform(Row, BlockOrigin, Camera)}, Camera, OutFrame,
					PendingPlacements, MissingWeatherDraws, nullptr, &Parameters);
			}
			if (const TArray<AcOriginalViewScenePrivate::FOriginalViewParticlePlacement>* SlotParticles = NativeParticlesBySlot.Find(Slot))
			{
				AcOriginalViewScenePrivate::AppendOriginalViewParticles(*SkyCache, *SlotParticles, {}, Camera, OutFrame, OutTexturePins,
					PendingPlacements, MissingDraws, true);
			}
		}
	}
	else
	{
		AcOriginalViewScenePrivate::AppendOriginalViewParticles(*SkyCache, Particles, {}, Camera, OutFrame, OutTexturePins,
			PendingPlacements, MissingDraws, true);
	}
	SkyParticleDraws += static_cast<uint32>(OutFrame.Draws.Num() - BeforeParticles);
#if !UE_BUILD_SHIPPING
	if (bTrace)
	{
		UE_LOG(LogAcBridge, Display, TEXT("OV sky trace: %d particle placements (%u retail rows), %u particle draws, view settings valid=%d sharedDistanceSquared=%.1f"),
			Particles.Num(), SkyParticles.count, SkyParticleDraws, ViewSettings.bValid ? 1 : 0,
			static_cast<double>(ViewSettings.SharedDistanceSquaredM2));
		for (const AcOriginalViewScenePrivate::FOriginalViewParticlePlacement& Placement : Particles)
		{
			const FVector Location = Placement.Transform.GetLocation() - BlockOrigin;
			const FRotator Rotation = Placement.Transform.Rotator();
			const FVector Scale = Placement.Transform.GetScale3D();
			UE_LOG(LogAcBridge, Display, TEXT("OV sky trace: particle model=0x%08X offset=(%.2f,%.2f,%.2f) rotation=(%.4f,%.4f,%.4f) scale=(%.4f,%.4f,%.4f) opacity=%.4f depth=%.1f glow=%d"),
				Placement.Model, Location.X, Location.Y, Location.Z, Rotation.Pitch, Rotation.Yaw, Rotation.Roll,
					Scale.X, Scale.Y, Scale.Z, Placement.Opacity, Placement.ViewDepth, Placement.bStaticParticle ? 1 : 0);
		}
	}
#endif
}

bool AcOriginalView::FScene::AppendLandscape(UAcWorldStreamer& Streamer, UAcRuntimeContentCacheDomain& Cache,
	const FAcFrameContextV2& Context, const FRoomViews& Views, const FVector& Camera, const FVector& Forward,
	FFrame& Frame, FFrameTexturePins& OutTexturePins, AcOriginalViewScenePrivate::FObjectDrawReport* Report)
{
	if (Views.ViewerCell)
	{
		Frame.ClearColor = FVector3f::ZeroVector;
		if (Views.Landscape.IsEmpty())
		{
			return true;
		}
		FDraw& Backdrop = Frame.Draws.AddDefaulted_GetRef();
		Backdrop.Color = Frame.FogColor;
		Backdrop.bBackdrop = true;
		Backdrop.bWriteDepth = false;
		Backdrop.TriangleCount = 1;
	}
	const FIntVector Origin = Context.World->OriginLocation;
	const FVector Absolute = Camera + FVector(Origin);
	constexpr double BlockSize = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	const FVector BlockOrigin(FMath::FloorToDouble(Absolute.X / BlockSize) * BlockSize,
		-FMath::FloorToDouble(-Absolute.Y / BlockSize) * BlockSize, 0.0);
	AppendSky(Context, Camera, BlockOrigin - FVector(Origin), Frame, OutTexturePins);
	const FAcBridgeReader* Reader = Owner.GetReader();
	const uint32 LiveRadius = Reader && !Reader->IsNative() ? Reader->ReadOriginalViewLandscapeRadius() : 0;
	int32 RequestedRadius = 0;
	if (LiveRadius > 0 && LiveRadius <= AcCore::MaxLandscapeDrawRadius)
	{
		RequestedRadius = static_cast<int32>(LiveRadius);
	}
	else
	{
		// Hide clears the radius, so a new entry reads the file again.
		if (LandscapePreferences.Poll(&Owner) || LandscapeDrawRadius == 0)
		{
			LandscapeDrawRadius = AcCore::FindLandscapeDrawRadius(
				TCHAR_TO_UTF8(*LandscapePreferences.Read(TEXT("Render.LandscapeDrawDistance"))));
			LandscapeDrawRadius = LandscapeDrawRadius ? LandscapeDrawRadius : AcCore::DefaultLandscapeDrawRadius;
		}
		RequestedRadius = LandscapeDrawRadius;
	}
	if (!AppendOriginalViewLandscape(Dat->Terrain, Scenery, Streamer, Cache,
		Owner.GetDomain<UAcObjectMirror>(), Context.PresentationFrame(), Origin, Camera, Forward,
		Frame, RequestedRadius, LandscapeCoverage, TerrainDraws, PendingPlacements, MissingDraws, StaticDraws,
		OutTexturePins, PrefersStandardObjectTextures(Context)))
	{
		return false;
	}
	TSet<const AcOriginalViewEntityPart*> AdmittedParts;
	AcOriginalViewScenePrivate::AppendOriginalViewEntities(Entities, Cache, 0, Camera, OutTexturePins, Frame,
		AdmittedParts, EntityPending, EntityMissing, EntityDraws, Dat->Picking, nullptr, Report);
	const UAcEffectsDomain* Effects = Owner.GetDomain<UAcEffectsDomain>();
	const UAcAssetLibrary* Assets = Owner.GetDomain<UAcAssetLibrary>();
	UAcRuntimeContentCacheDomain* ParticleCache = Owner.GetRuntimeParticleCache();
	if (Effects && Assets && ParticleCache)
	{
		const int32 CenterX = FMath::FloorToInt(Absolute.X / BlockSize);
		const int32 CenterY = FMath::FloorToInt(-Absolute.Y / BlockSize);
		TMap<uint32, TArray<AcOriginalViewScenePrivate::FOriginalViewParticlePlacement>> ParticlesByCell = AcOriginalViewScenePrivate::CollectOriginalViewCellParticles(
			*Effects, *Assets, Context, Camera, Forward, [CenterX, CenterY](uint32 CellId)
			{
				const uint32 Cell = CellId & 0xffffu;
				const int32 BlockX = static_cast<int32>(CellId >> 24);
				const int32 BlockY = static_cast<int32>((CellId >> 16) & 255u);
				return Cell >= 1 && Cell <= 64 && BlockX < 255 && BlockY < 255
					&& FMath::Abs(BlockX - CenterX) <= LandscapeBlockRadius
					&& FMath::Abs(BlockY - CenterY) <= LandscapeBlockRadius;
			}, Report, false);
		// Follow the terrain walk: descending landblocks, then ascending cells within each block.
		ParticlesByCell.KeySort([](uint32 Left, uint32 Right)
		{
			const uint32 LeftBlock = Left >> 16;
			const uint32 RightBlock = Right >> 16;
			return LeftBlock == RightBlock ? Left < Right : LeftBlock > RightBlock;
		});
		const int32 BeforeParticles = Frame.Draws.Num();
		uint32 StaticParticleDraws = 0;
		for (const TPair<uint32, TArray<AcOriginalViewScenePrivate::FOriginalViewParticlePlacement>>& Cell : ParticlesByCell)
		{
			StaticParticleDraws += AcOriginalViewScenePrivate::AppendOriginalViewParticles(*ParticleCache, Cell.Value, {}, Camera, Frame, OutTexturePins,
				PendingPlacements, MissingDraws, false, SkyCache.Get(), Report);
		}
		LandscapeGlowDraws = StaticParticleDraws;
		OutdoorParticleDraws = static_cast<uint32>(Frame.Draws.Num() - BeforeParticles) - StaticParticleDraws;
	}
	AppendSky(Context, Camera, BlockOrigin - FVector(Origin), Frame, OutTexturePins, true);
	if (!Views.Landscape.IsEmpty())
	{
		const FPortalWindowRange Apertures = AddPortalWindows(Frame, Views.Landscape);
		for (FDraw& Draw : Frame.Draws)
		{
			Draw.Windows = Apertures;
		}
		AcOriginalViewScenePrivate::SortOriginalViewDraws(Frame.Draws);
	}
	return true;
}
