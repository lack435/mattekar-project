#include "AcOriginalViewScene.h"

#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcDatMesh.h"
#include "AcEffectsDomain.h"
#include "AcFrameContext.h"
#include "AcOriginalViewIndoorLighting.h"
#include "AcOriginalViewRaster.h"
#include "AcOriginalViewSceneDraws.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcWorldStreamer.h"
#include "Util/AcFrameMath.h"

#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"

static bool FindOriginalViewRoomSurface(UAcAssetLibrary& Assets, const FAcRuntimeContentArchive& Archive,
	TMap<uint32, FAcRuntimeMaterialBindingData>& Bindings, uint32 SurfaceId, bool bPreferStandardDetail,
	FAcRuntimeMaterialBindingData& OutBinding, UTexture2D*& OutTexture, bool& bOutUsesNativeBc1)
{
	const FAcRuntimeMaterialBindingData* Cached = Bindings.Find(SurfaceId);
	if (!Cached)
	{
		TArray<uint8> Payload;
		FString Error;
		FAcRuntimeMaterialBindingData Binding{};
		if (!Archive.Read(EAcRuntimeContentKind::MaterialBinding, SurfaceId, 0, Payload, Error) ||
			!FAcRuntimeMaterialBinding::Decode(Payload, Binding, Error) || Binding.SurfaceId != SurfaceId)
		{
			return false;
		}
		Cached = &Bindings.Add(SurfaceId, Binding);
	}
	OutBinding = *Cached;
	if (OutBinding.TextureSourceId == 0)
	{
		return true;
	}
	UTexture* Texture = nullptr;
	const UMaterialInterface* Authored = Assets.ResolveSurfaceMIC(SurfaceId, bPreferStandardDetail, true);
	const UMaterialInterface* Material = Authored ? Authored : Assets.ResolveSurfaceMIC(SurfaceId, bPreferStandardDetail);
	if (Material && Material->GetTextureParameterValue(FMaterialParameterInfo(TEXT("BaseColor")), Texture))
	{
		OutTexture = Cast<UTexture2D>(Texture);
		bOutUsesNativeBc1 = Authored && OutTexture && OutTexture->GetPixelFormat() == PF_DXT1;
	}
	return OutTexture != nullptr;
}

bool AcOriginalView::FScene::PrefersStandardObjectTextures(const FAcFrameContextV2& Context) const
{
	return TexturePreferences.EnvironmentDetail != 0 ||
		(Context.Frame->header.flags & AC_FRAME_STANDARD_OBJECT_TEXTURES) != 0;
}

bool AcOriginalView::FScene::AppendRooms(const FRoomViews& Views, const FAcFrameContextV2& Context,
	const FVector& Camera, const FVector& Forward, FFrame& OutFrame, FFrameTexturePins& OutTexturePins,
	AcOriginalViewScenePrivate::FObjectDrawReport* Report)
{
	if (Views.Rooms.IsEmpty())
	{
		return Views.ViewerCell == 0;
	}
	UAcWorldStreamer* Streamer = Owner.GetDomain<UAcWorldStreamer>();
	UAcRuntimeContentCacheDomain* Cache = Owner.GetDomain<UAcRuntimeContentCacheDomain>();
	UAcAssetLibrary* Assets = Owner.GetDomain<UAcAssetLibrary>();
	const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive = Assets
		? Assets->GetRuntimeEnvCellArchive() : nullptr;
	if (!Streamer || !Cache || !Assets)
	{
		++MissingDraws;
		return Views.ViewerCell == 0;
	}
	if (RoomArchive.Pin() != Archive)
	{
		RoomSurfaces.Reset();
		RoomArchive = Archive;
	}
	TArray<FLocalLight> StaticLights;
	const FIntVector Origin = Context.World->OriginLocation;
	const TArray<uint32> LightCells = OriginalViewLightCells(*Streamer, Views);
	GatherOriginalViewStaticLights(*Streamer, *Assets, LightCells, Origin, Camera, StaticLights);
	const TArray<FLocalLight> DeviceLights = CollectOriginalViewDeviceLights(*Assets,
		Context.PresentationFrame(), LightCells, Origin, Camera);
#if WITH_EDITOR
	LocalLights = StaticLights.Num() + DeviceLights.Num() - 1; // Exclude the synthetic viewer light.
#endif
	const TConstArrayView<FLocalLight> ShellDeviceLights = MakeArrayView(DeviceLights).Left(MaxIndoorDeviceLights);
	const FVector3f Ambient = (Context.Frame->header.lighting.flags & AC_LIGHTING_STATE_VALID) != 0
		? OutFrame.ObjectAmbient : FVector3f(0.2f);
	const bool bPreferStandardDetail = PrefersStandardObjectTextures(Context);
	struct FRoomGeometry
	{
		const FAcEnvCell* Cell = nullptr;
		uint32 CellId = 0;
		uint32 Block = 0;
		FPortalWindowRange Windows;
		bool bFromLandscape = false;
	};
	const int32 FirstRoomDraw = OutFrame.Draws.Num();
	TArray<FRoomGeometry> Geometry;
	bool bViewerReady = Views.ViewerCell == 0;
	for (int32 Index = Views.Rooms.Num() - 1; Index >= 0; --Index)
	{
		const FVisibleRoom& Room = Views.Rooms[Index];
		const FAcEnvCell* Data = Streamer->FindEnvCellData(Room.CellId);
		if (!Data)
		{
			++PendingPlacements;
			continue;
		}
		bool bPending = false;
		const FAcDatMesh* DatRoom = Streamer->ResolveDatRoom(Room.CellId, *Data);
		const UStaticMesh* Mesh = DatRoom ? DatRoom->GetMesh() : Assets->ResolveEnvCellMesh(Data->ShapeKey, &bPending);
		const TMap<FName, int32>* Slots = DatRoom ? nullptr : Assets->EnvCellShapeSlots.Find(Data->ShapeKey);
		if (!Mesh || (!DatRoom && (!Slots || !Archive)))
		{
			bPending ? ++PendingPlacements : ++MissingDraws;
			continue;
		}
		const uint32 Block = Room.CellId >> 16;
		const FTransform Transform = AcUtil::PlacementWorldTransform(Block,
			FAcScenePlacement{0, 0, Data->AcPos, Data->AcRot, 1.0f}, Origin);
		const FPortalWindowRange Windows = Room.CellId == Views.ViewerCell
			? FPortalWindowRange{} : AddPortalWindows(OutFrame, Room.Windows);
		// Retail's DrawEnvCell submits a visible cell's whole built mesh: the portal walk only chose the cell, and
		// the depth buffer sorts its shell against the others. A shell can reach past its own portals (a staircase
		// whose foot stands in the next room), so clipping it to its window cut the steps off behind the nearer
		// floor. Building rooms seen through an outdoor entrance (from outside or through an outdoor window,
		// matching retail PView::DrawPortal) keep their clipped entrance window.
		const FPortalWindowRange ShellWindows = Room.bFromLandscape ? Windows : FPortalWindowRange{};
		const AcOriginalViewScenePrivate::FOriginalViewRoomLighting Lighting{ShellWindows, Ambient, ShellDeviceLights, StaticLights};
		const int32 Before = OutFrame.Draws.Num();
		AcOriginalViewScenePrivate::AppendOriginalViewGeometry(*Mesh, Transform, Camera, OutFrame, MissingDraws,
			[&](int32 Slot, FAcRuntimeMaterialBindingData& OutBinding, UTexture2D*& OutTexture, FDraw& OutDraw)
			{
				const TArray<FStaticMaterial>& Materials = Mesh->GetStaticMaterials();
				const int32* SurfaceIndex = Slots && Materials.IsValidIndex(Slot) ? Slots->Find(Materials[Slot].MaterialSlotName) : nullptr;
				const bool bResolved = DatRoom ? DatRoom->FindSurface(Slot, OutBinding, OutTexture) :
					SurfaceIndex && Data->Surfaces.IsValidIndex(*SurfaceIndex) && FindOriginalViewRoomSurface(
						*Assets, *Archive, RoomSurfaces, Data->Surfaces[*SurfaceIndex], bPreferStandardDetail,
						OutBinding, OutTexture, OutDraw.bRetailObjectMipLimit);
				if (!bResolved)
				{
					return false;
				}
				OutDraw.bClampTexture = DatRoom ? OutBinding.BlendMode == EAcRuntimeMaterialBlendMode::Masked :
					!Assets->ShouldWrapEnvCellTexture(Data->ShapeKey, *SurfaceIndex);
				if (OutFrame.bActorFogValid && Entities.HasFreshSnapshot())
				{
					OutDraw.Fog = EFogSource::Actor;
				}
				if (OutTexture)
				{
					OutTexturePins.Pin(*OutTexture);
				}
				return true;
			}, &Lighting, nullptr, false, nullptr, nullptr, nullptr, &OutFrame.EnvironmentDetail);
#if WITH_DEV_AUTOMATION_TESTS
		if (!DatRoom)
		{
			AcOriginalViewScenePrivate::AuditDrawnMeshArchive(Archive.Get(), Data->ShapeKey, 0, Before, OutFrame);
		}
#endif
		const uint32 ShellDraws = static_cast<uint32>(OutFrame.Draws.Num() - Before);
		RoomDraws += ShellDraws;
		if (ShellDraws > 0)
		{
			DrawnRoomCells.Add(Room.CellId);
		}
		bViewerReady |= Room.CellId == Views.ViewerCell && ShellDraws > 0;
		Geometry.Add({Data, Room.CellId, Block, Windows, Room.bFromLandscape});
	}
	const UAcEffectsDomain* Effects = Owner.GetDomain<UAcEffectsDomain>();
	UAcRuntimeContentCacheDomain* ParticleCache = Owner.GetRuntimeParticleCache();
	const auto IsVisibleCell = [&Views](uint32 CellId)
	{
		return Views.Rooms.ContainsByPredicate([CellId](const FVisibleRoom& Room)
		{
			return Room.CellId == CellId;
		});
	};
	const TMap<uint32, TArray<AcOriginalViewScenePrivate::FOriginalViewParticlePlacement>> PortalParticles = Effects && ParticleCache
		? AcOriginalViewScenePrivate::CollectOriginalViewCellParticles(*Effects, *Assets, Context, Camera, Forward, IsVisibleCell, Report, true)
		: TMap<uint32, TArray<AcOriginalViewScenePrivate::FOriginalViewParticlePlacement>>{};
	const AcOriginalViewScenePrivate::FOriginalViewPlacedTextures PlacedTextures{OutTexturePins, bPreferStandardDetail};
	const AcOriginalViewScenePrivate::FOriginalViewObjectTextures ObjectTextures{Scenery, PendingPlacements, OutTexturePins};
	TSet<const AcOriginalViewEntityPart*> AdmittedParts;
	for (const FRoomGeometry& Room : Geometry)
	{
		// Retail admits a cell's static by its drawing sphere against the cell's views and draws it whole, as the
		// shell above; it can stand across a portal just as a staircase does. Rooms seen through an outdoor
		// building entrance clip to their entrance window.
		const AcOriginalViewScenePrivate::FOriginalViewRoomLighting Lighting{Room.Windows, Ambient, DeviceLights,
			StaticLights, !Room.bFromLandscape};
		const int32 Before = OutFrame.Draws.Num();
		for (const FAcScenePlacement& Static : Room.Cell->Statics)
		{
			const FTransform Transform = AcUtil::PlacementWorldTransform(Room.Block, Static, Origin);
			AcOriginalViewScenePrivate::AppendOriginalViewMesh(*Cache, {Static.ModelId, Transform}, Camera, OutFrame,
				PendingPlacements, MissingDraws, &Lighting, nullptr, nullptr, false,
				bPreferStandardDetail ? &ObjectTextures : nullptr, &PlacedTextures, Streamer);
		}
		StaticDraws += static_cast<uint32>(OutFrame.Draws.Num() - Before);
		AcOriginalViewScenePrivate::AppendOriginalViewEntities(Entities, *Cache, Room.CellId, Camera, OutTexturePins,
			OutFrame, AdmittedParts, EntityPending, EntityMissing, EntityDraws, Dat->Picking, &Lighting, Report);
		if (const TArray<AcOriginalViewScenePrivate::FOriginalViewParticlePlacement>* Particles = PortalParticles.Find(Room.CellId))
		{
			const int32 BeforeParticles = OutFrame.Draws.Num();
			const uint32 StaticParticleDraws = AcOriginalViewScenePrivate::AppendOriginalViewParticles(*ParticleCache, *Particles, Room.Windows, Camera,
				OutFrame, OutTexturePins, PendingPlacements, MissingDraws, false, nullptr, Report);
			RoomGlowDraws += StaticParticleDraws;
			PortalParticleDraws += static_cast<uint32>(OutFrame.Draws.Num() - BeforeParticles) - StaticParticleDraws;
		}
	}
	if (Views.ViewerCell)
	{
		AcOriginalViewScenePrivate::SortOriginalViewDraws(MakeArrayView(OutFrame.Draws).RightChop(FirstRoomDraw));
	}
	return bViewerReady;
}
