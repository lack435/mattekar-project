#include "AcOriginalViewEntities.h"

#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcFrameContext.h"
#include "AcOriginalViewCamera.h"
#include "AcOriginalViewEntitiesNative.h"
#include "AcOriginalViewIndoor.h"
#include "AcOriginalViewScenery.h"
#include "AcRuntimeContentArchive.h"
#include "AcRuntimeContentCacheDomain.h"
#include "AcRuntimeMaterialBinding.h"
#include "AcRuntimeSkeletalAssembly.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Math/Vector4.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"
#include "Util/AcParticleDegradeMath.h"
#include "Util/AcParticleFacingMath.h"

static constexpr uint32 EntityClampSurfaceVariant = 1u << 31;

static FTransform OriginalViewEntityTransform(uint32 Cell, const AcVec3& Position,
	const AcQuat& Rotation, const FIntVector& Origin)
{
	return AcUtil::PlacementWorldTransform(Cell >> 16, {0, 0,
		FVector(Position.x, Position.y, Position.z),
		FQuat(Rotation.x, Rotation.y, Rotation.z, Rotation.w).GetNormalized(), 1.0f}, Origin);
}

static uint64 OriginalViewPartKey(uint32 Object, uint32 Part)
{
	return (static_cast<uint64>(Object) << 32) | Part;
}

AcOriginalView::FEntities::FEntities() = default;

AcOriginalView::FEntities::~FEntities()
{
	if (Cache.IsValid())
	{
		Cache->Deinitialize();
	}
}

void AcOriginalView::FEntities::Load()
{
	bTriedArchive = true;
	// The installed entity archive carries only what the shared corpora lack; it comes first so its
	// records win over the corpora's (#5680).
	const TArray<FString> Paths{
		AcUtil::AcLooseArtifactPath(TEXT("runtime-original-view-entities.accontent")),
		AcUtil::AcLooseArtifactPath(TEXT("runtime-bound-mesh-corpus.accontent")),
		AcUtil::AcLooseArtifactPath(TEXT("runtime-particle-meshes.accontent")),
	};
	for (const FString& Path : Paths)
	{
		if (Path.IsEmpty() || !FPaths::FileExists(Path))
		{
			UE_LOG(LogAcRuntimeContent, Warning, TEXT("Original View entity archive unavailable: %s is not in the installed content."),
				*FPaths::GetCleanFilename(Path));
			return;
		}
	}
	Cache.Reset(NewObject<UAcRuntimeContentCacheDomain>());
	Cache->InitializeStandalone();
	FString Error;
	if (!Cache->ConfigureLayeredArchive(Paths, 128ull * 1024ull * 1024ull, Error, /*bInUseFullPrecisionMeshUVs=*/true))
	{
		UE_LOG(LogAcRuntimeContent, Warning, TEXT("Original View entity archive rejected: %s"), *Error);
		Cache->Deinitialize();
		Cache.Reset();
	}
}

void AcOriginalView::FEntities::RefreshNativeDatSource(const FDatSource& Source)
{
	if (DatSourceTracker.Refresh(Source))
	{
		NativeParts = MakeUnique<FNativeEntityParts>(Source);
		PaletteTextures.Reset();
	}
}

const FAcParticleDrawPolicy* AcOriginalView::FEntities::FindPolicy(uint32 Mesh)
{
	if (const FAcParticleDrawPolicy* Policy = Policies.Find(Mesh))
	{
		return Policy->DegradeLevels.IsEmpty() ? nullptr : Policy;
	}
	TArray<uint8> Bytes;
	FString Error;
	FAcParticleDrawPolicy Policy{};
	const bool bValid = Cache->GetArchive()->Read(EAcRuntimeContentKind::OriginalViewDegrade, Mesh, 0, Bytes, Error)
		&& DecodeDegradePolicy(Bytes, Policy);
	FAcParticleDrawPolicy& Stored = Policies.Add(Mesh, bValid ? MoveTemp(Policy) : FAcParticleDrawPolicy{});
	return bValid ? &Stored : nullptr;
}

void AcOriginalView::FEntities::CollectSnapshotInputs(const FAcCoherentPresentationFrameV1& World,
	const AcBridgeFrame& Frame, bool bLowerEnvironmentDetail)
{
	Settings = OrdinaryDegradeSettings(Frame.particles.render_policy);
	bPreferStandardDetail = bLowerEnvironmentDetail || (Frame.header.flags & AC_FRAME_STANDARD_OBJECT_TEXTURES) != 0;
	Roots.Reset();
	for (uint32 Index = 0; Index < Snapshot->part_count; ++Index)
	{
		const uint32 Id = Snapshot->parts[Index].object_id;
		if (!Roots.Contains(Id))
		{
			const FAcAnimatedObjectPresentationFrameV1* Owner = World.FindObject(Id);
			if (!Owner)
			{
				Owner = World.DyingCreatures.Find(Id);
			}
			if (Owner)
			{
				Roots.Add(Id, {Owner->ObjectEpoch, Owner->Object.cell_id, Owner->Object.origin, Owner->Object.rotation});
			}
		}
	}

	PaletteByPart.Reset();
	Palettes.Reset();
	PaletteHashes.Reset();
	const uint32 Count = FMath::Min(Frame.header.pal_shift_count, AC_BRIDGE_MAX_PAL_SHIFTS);
	const uint32 PaletteCount = FMath::Min(Frame.header.palette_count, AC_BRIDGE_MAX_PALETTES);
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const AcPalShift& Shift = Frame.pal_shifts[Index];
		if (Shift.palette_index < PaletteCount && Roots.Contains(Shift.object_id))
		{
			PaletteByPart.Add(OriginalViewPartKey(Shift.object_id, Shift.part_index), Shift.palette_index);
			if (!Palettes.Contains(Shift.palette_index))
			{
				Palettes.Add(Shift.palette_index, Frame.palettes[Shift.palette_index]);
			}
		}
	}
}

void AcOriginalView::FEntities::Prepare(const FAcFrameContextV2& Context,
	const FVector& Camera, const FVector& Forward, const FRoomViews& Views, uint32 ExamineObjectId,
	bool bLowerEnvironmentDetail, bool bHoldPlayerRigOpacity)
{
	Draws.Reset();
	PlayerDraws = 0;
#if WITH_EDITOR
	DrawnObjects.Reset();
#endif
	if (!bTriedArchive)
	{
		Load();
	}
	if (!Cache.IsValid())
	{
		return;
	}
	const FAcCoherentPresentationFrameV1& World = Context.PresentationFrame();
	if (PlayerId != World.PlayerGuid || SnapshotEpoch.BridgeEpoch != World.SourceEpoch.BridgeEpoch)
	{
		PlayerRigOpacity = 1.0f;
	}
	PlayerId = World.PlayerGuid;
	if (!(SnapshotEpoch == World.SourceEpoch))
	{
		Snapshot.Reset();
		ActorRooms.Reset();
		IndoorDoorRooms.Reset();
	}
	if (!Scratch)
	{
		Scratch = MakeUnique<AcOriginalViewEntityFrame>();
	}
	AcOriginalViewActorRoomFrame RoomFrame{};
	NativeFrame = nullptr;
	bSnapshotFresh = false;
	if (Context.Reader && Context.Frame && World.bCoherent && World.SourceFrameIndex == Context.Frame->header.frame_index)
	{
		if (Context.Reader->IsNative())
		{
			NativeFrame = Context.Reader->ReadNativeOriginalView(World.SourceFrameIndex);
			if (NativeFrame)
			{
				RefreshNativeDatSource(FDatSource::Resolve(Context.Reader));
				NativeParts->Build(*Context.Frame, *NativeFrame, *Scratch, RoomFrame, ExamineObjectId);
				bSnapshotFresh = true;
			}
			else
			{
				Snapshot.Reset();
			}
		}
		else
		{
			bSnapshotFresh = Context.Reader->ReadOriginalViewEntities(World.SourceFrameIndex, *Scratch, RoomFrame);
		}
	}
	if (bSnapshotFresh)
	{
		Swap(Snapshot, Scratch);
		SnapshotEpoch = World.SourceEpoch;
		TMap<uint32, TArray<uint32, TInlineAllocator<2>>> DyingRooms;
		for (const TPair<uint32, FAcAnimatedObjectPresentationFrameV1>& Body : World.DyingCreatures)
		{
			const FEntityRoot* LastRoot = Roots.Find(Body.Key);
			if (LastRoot && LastRoot->Cell == Body.Value.Object.cell_id)
			{
				if (const TArray<uint32, TInlineAllocator<2>>* Rooms = ActorRooms.Find(Body.Key))
				{
					DyingRooms.Add(Body.Key, *Rooms);
				}
			}
		}
		ActorRooms = MoveTemp(DyingRooms);
		for (uint32 Index = 0; Index < RoomFrame.count; ++Index)
		{
			const AcOriginalViewActorRoom& Room = RoomFrame.rooms[Index];
			ActorRooms.FindOrAdd(Room.object_id).AddUnique(Room.cell_id);
		}
		IndoorDoorRooms.Reset();
		for (uint32 Index = 0; Index < Snapshot->door_room_count; ++Index)
		{
			const AcOriginalViewDoorRoom& Room = Snapshot->door_rooms[Index];
			IndoorDoorRooms.FindOrAdd(Room.object_id).AddUnique(Room.cell_id);
		}
	CollectSnapshotInputs(World, *Context.Frame, bLowerEnvironmentDetail);
	}
	Cache->TickDomain(Context, 0.0f);
	if (!Snapshot)
	{
		return;
	}
	// A fast publisher can reuse both slots after the frame copy. Keep the
	// previous pose, root, and palette together through that missed observation.
	const FIntVector Origin = Context.World->OriginLocation;
	TMap<uint32, uint32> DoorRooms;
	if (!Views.ViewerCell && Snapshot->door_room_count > 0)
	{
		const TConstArrayView<AcOriginalViewDoorRoom> Registrations(Snapshot->door_rooms, Snapshot->door_room_count);
		// The outdoor entrance draws the room list in reverse. A part is submitted once.
		for (int32 Index = Views.Rooms.Num() - 1; Index >= 0; --Index)
		{
			const uint32 Cell = Views.Rooms[Index].CellId;
			for (const AcOriginalViewDoorRoom& Registration : Registrations)
			{
				if (Registration.cell_id == Cell)
				{
					DoorRooms.FindOrAdd(Registration.object_id, Cell);
				}
			}
		}
	}
	const bool bHasLocalRig = !ExamineObjectId && NativeFrame && PlayerId && World.bHavePlayerPose;
	// Retail holds the last whole-rig translucency while mouse-look suspends the CameraSet update.
	if (bHasLocalRig && !bHoldPlayerRigOpacity)
	{
		PlayerRigOpacity = LocalRigCameraOpacity(World.PlayerUeLocation, Camera);
	}
	const float LocalRigOpacity = bHasLocalRig ? PlayerRigOpacity : 1.0f;
	TArray<uint32, TInlineAllocator<8>> FadedRigObjects;
	if (LocalRigOpacity < 1.0f)
	{
		FadedRigObjects.Add(PlayerId);
		for (const FAcObjectAttachmentV1& Attachment : World.Attachments)
		{
			if (Attachment.ParentId == PlayerId)
			{
				FadedRigObjects.Add(Attachment.ObjectId);
			}
		}
	}
	for (uint32 Index = 0; Index < Snapshot->part_count; ++Index)
	{
		AcOriginalViewEntityPart& Part = Snapshot->parts[Index];
		if (ExamineObjectId && Part.object_id != ExamineObjectId)
		{
			continue;
		}
		const float CameraOpacity = FadedRigObjects.Contains(Part.object_id) ? LocalRigOpacity : 1.0f;
		if (CameraOpacity <= 0.0f)
		{
			continue;
		}
		const FAcAnimatedObjectPresentationFrameV1* Owner = World.FindObject(Part.object_id);
		if (!Owner)
		{
			Owner = World.DyingCreatures.Find(Part.object_id);
		}
		const FEntityRoot* Root = Roots.Find(Part.object_id);
		if (!Root || !Owner || Owner->ObjectEpoch != Root->ObjectEpoch || Part.pose.cell_id == 0 ||
			Part.first_texture > Snapshot->texture_count ||
			Part.texture_count > Snapshot->texture_count - Part.first_texture)
		{
			continue;
		}
		FTransform Transform = OriginalViewEntityTransform(Part.pose.cell_id, Part.pose.origin, Part.pose.rotation, Origin);
		const FVector Scale(Part.scale.x, Part.scale.y, Part.scale.z);
		Transform.SetScale3D(Scale);
		if (Transform.ContainsNaN())
		{
			continue;
		}
		uint32 Mesh = Part.applied_gfx_id;
		if (const FAcParticleDrawPolicy* Policy = FindPolicy(Mesh))
		{
			if (NativeFrame)
			{
				Part.surface_gfx_id = Policy->DegradeLevels[0].GfxId;
			}
			const bool bIsLocalPlayer = Part.object_id == World.PlayerGuid;
			const FVector OwnerOrigin = OriginalViewEntityTransform(Root->Cell, Root->Position, {1, 0, 0, 0}, Origin).GetLocation();
			const FVector Center = AcUtil::ParticleViewerCenter(Transform, Policy->AcSortCenter, OwnerOrigin, Camera, Settings);
			const FVector ToViewer = Camera - Center;
			const int32 LevelIndex = bIsLocalPlayer ? 0 : AcUtil::ParticleDegradeLevel(*Policy,
				static_cast<float>(ToViewer.Size() / AcUtil::AcToUe), Part.scale.z, Settings);
			const FAcParticleDegradeLevel& Level = Policy->DegradeLevels[LevelIndex];
			Mesh = Level.GfxId;
			if (!bIsLocalPlayer && Level.FacingMode >= 2 && Level.FacingMode <= 5)
			{
				Transform.SetRotation(AcUtil::ParticleFacingRotation(
					static_cast<EAcParticleFacingMode>(Level.FacingMode), Transform.GetRotation(), ToViewer));
			}
		}
		if (Mesh != 0)
		{
			const uint32 Variant = Cache->ContainsBoundStaticMesh(Mesh, Part.surface_gfx_id) ||
				Cache->IsStaticMeshEmptyByDesign(Mesh, Part.surface_gfx_id) ? Part.surface_gfx_id : 0u;
			uint32 DrawCell = Part.pose.cell_id;
			bool bExteriorDoorInRoom = false;
			if ((DrawCell & 0xffffu) < 0x100u)
			{
				if (const uint32* Room = DoorRooms.Find(Part.object_id))
				{
					DrawCell = *Room;
					bExteriorDoorInRoom = true;
				}
			}
			const bool bActor = (Owner->Object.flags & (AC_OBJ_IS_CREATURE | AC_OBJ_IS_PLAYER)) != 0;
			const TArray<uint32, TInlineAllocator<2>>* Rooms = ActorRooms.Find(Part.object_id);
			const bool bInteriorPose = (Part.pose.cell_id & 0xffffu) >= 0x100u;
			if ((Views.ViewerCell || (NativeFrame && bInteriorPose)) && !Rooms)
			{
				Rooms = IndoorDoorRooms.Find(Part.object_id);
			}
			Draws.Add({&Part, Mesh, Variant, Transform, DrawCell, bActor,
				Rooms ? MakeArrayView(*Rooms) : TConstArrayView<uint32>{}, CameraOpacity, bExteriorDoorInRoom,
				(Owner->Object.flags & AC_OBJ_WORLD_PICK_REJECTED) != 0});
		}
	}
	Draws.StableSort([&](const FEntityDraw& Left, const FEntityDraw& Right)
	{
		return FVector::DotProduct(Forward, Left.Transform.GetLocation() - Camera) >
			FVector::DotProduct(Forward, Right.Transform.GetLocation() - Camera);
	});
}

bool AcOriginalView::FEntities::FindRootTransform(uint32 ObjectId, const FIntVector& Origin, FTransform& Out) const
{
	const FEntityRoot* Root = Roots.Find(ObjectId);
	if (!Root || Root->Cell == 0)
	{
		return false;
	}
	Out = OriginalViewEntityTransform(Root->Cell, Root->Position, Root->Rotation, Origin);
	return !Out.ContainsNaN();
}

const TArray<uint32>& AcOriginalView::FEntities::FindSurfaceIds(uint32 Mesh, uint32 Variant)
{
	const uint64 Key = (static_cast<uint64>(Mesh) << 32) | Variant;
	if (const TArray<uint32>* Cached = Surfaces.Find(Key))
	{
		return *Cached;
	}
	TArray<uint32>& Loaded = Surfaces.Add(Key);
	TArray<uint8> Bytes;
	FString Error;
	constexpr int32 SurfaceIdBytes = sizeof(uint32);
	const int32 MaximumIds = Variant != 0 ? 65536 : 64;
	if (Cache->GetArchive()->Read(EAcRuntimeContentKind::OriginalViewEntitySurfaces, Mesh, Variant, Bytes, Error) &&
		Bytes.Num() % SurfaceIdBytes == 0 && Bytes.Num() <= MaximumIds * SurfaceIdBytes)
	{
		FMemoryReader Reader(Bytes, true);
		Loaded.SetNumZeroed(Bytes.Num() / SurfaceIdBytes);
		for (uint32& Id : Loaded)
		{
			Reader << Id;
		}
	}
	return Loaded;
}

FSphere AcOriginalView::FEntities::WorldDrawingSphere(const FEntityDraw& Draw, const UStaticMesh& Mesh)
{
	const FSphere* Local = DrawingSpheres.Find(Draw.Mesh);
	if (!Local)
	{
		TArray<uint8> Bytes;
		FString Error;
		FSphere Sphere{FVector::ZeroVector, 0.0};
		if (Cache->GetArchive()->Read(EAcRuntimeContentKind::OriginalViewEntitySphere, Draw.Mesh, 0, Bytes, Error) &&
			Bytes.Num() == 4 * sizeof(float))
		{
			FMemoryReader Reader(Bytes, true);
			FVector4f Row{0, 0, 0, 0};
			Reader << Row.X << Row.Y << Row.Z << Row.W;
			if (!Row.ContainsNaN() && Row.W > 0.0f)
			{
				Sphere = FSphere(FVector(Row.X, -Row.Y, Row.Z) * AcUtil::AcToUe, Row.W * AcUtil::AcToUe);
			}
		}
		Local = &DrawingSpheres.Add(Draw.Mesh, Sphere);
	}
	if (Local->W > 0.0)
	{
		const double Scale = Draw.Transform.GetScale3D().GetMax();
		return FSphere(Draw.Transform.TransformPositionNoScale(Local->Center * Scale), Local->W * Scale);
	}
	// Existing local proof archives did not export the drawing-BSP sphere.
	const FBoxSphereBounds Bounds = Mesh.GetBounds().TransformBy(Draw.Transform);
	return FSphere(Bounds.Origin, Bounds.SphereRadius);
}

uint32 AcOriginalView::FEntities::FindOverride(const FEntityDraw& Draw, uint32 SurfaceId)
{
	const AcOriginalViewEntityPart& Part = *Draw.Part;
	if (Part.texture_count == 0)
	{
		return 0;
	}
	const TArray<uint32>& Slots = FindSurfaceIds(Part.surface_gfx_id, 0);
	const uint32 End = static_cast<uint32>(Part.first_texture) + Part.texture_count;
	for (uint32 Index = Part.first_texture; Index < End; ++Index)
	{
		const AcOriginalViewEntityTexture& Entry = Snapshot->textures[Index];
		if (Entry.surface_slot < static_cast<uint32>(Slots.Num()) && Slots[Entry.surface_slot] == SurfaceId)
		{
			return Entry.texture_id;
		}
	}
	return 0;
}

bool AcOriginalView::FEntities::BindSurface(UAcRuntimeContentCacheDomain& WorldCache, const FEntityDraw& Draw,
	int32 Slot, FAcRuntimeMaterialBindingData& OutBinding, UTexture2D*& OutTexture,
	bool& bOutClampTexture, uint32& OutPending)
{
	bOutClampTexture = false;
	if (!Cache->FindBoundStaticMeshSurface(Draw.Mesh, Slot, OutBinding, OutTexture, Draw.Variant))
	{
		return false;
	}
	const FAcNativeOriginalViewAppearance* Appearance =
		NativeFrame ? NativeFrame->Appearance.Find(Draw.Part->object_id) : nullptr;
	uint32 Override = FindOverride(Draw, OutBinding.SurfaceId);
	if (Appearance)
	{
		for (const AcCore::FTextureMapChange& Change : Appearance->Textures)
		{
			if (Change.PartIndex == Draw.Part->part_index && Change.OldTextureId == OutBinding.TextureSourceId)
			{
				Override = Change.NewTextureId;
				break;
			}
		}
	}
	const uint32* PaletteIndex = PaletteByPart.Find(OriginalViewPartKey(Draw.Part->object_id, Draw.Part->part_index));
	if (OutBinding.TextureSourceId == 0)
	{
		return true;
	}
	bOutClampTexture = FindSurfaceIds(Draw.Mesh, Draw.Variant | EntityClampSurfaceVariant).Contains(OutBinding.SurfaceId);
	const uint32 Texture = Override ? Override : OutBinding.TextureSourceId;
	UAcRuntimeContentCacheDomain& TextureCache = Override ? WorldCache : *Cache.Get();
	const uint32 StandardVariant = OutBinding.TextureVariant | FAcRuntimeMaterialBinding::StandardObjectTextureVariant;
	const TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive = TextureCache.GetArchive();
	const bool bUseStandardDetail = !Override && bPreferStandardDetail && Archive &&
		Archive->Contains(EAcRuntimeContentKind::Texture2D, Texture, StandardVariant);
	const bool bNativePalette = Appearance && Appearance->Palette && Appearance->Palette == OutBinding.PaletteId;
	if (!Override && !PaletteIndex && !bNativePalette && !bUseStandardDetail)
	{
		return true;
	}
	const uint32 BoundVariant = bUseStandardDetail ? StandardVariant : OutBinding.TextureVariant;
	const uint32 ResourceVariant = Override ? 0 : BoundVariant;
	const bool bClipmap = (OutBinding.TextureVariant & (1u << 30)) != 0;
	const bool bInverseAlpha = (OutBinding.TextureVariant & (1u << 31)) != 0;
	const FAcRuntimePaletteIndexMap* Map = TextureCache.FindRuntimePaletteIndexMap(Texture, ResourceVariant);
	const FNativeEntityParts::FPalette* NativePalette = Map && bNativePalette
		? NativeParts->FindPalette(Draw.Part->object_id, *Appearance) : nullptr;
	const AcPalette* Palette = NativePalette ? &NativePalette->Value : PaletteIndex ? Palettes.Find(*PaletteIndex) : nullptr;
	const FAcRuntimeDefaultPalette* Default = Map && !Palette && Override && (bClipmap || bInverseAlpha)
		? TextureCache.FindRuntimeDefaultPalette(Map->BasePaletteId) : nullptr;
	if (Map && (Palette || Default))
	{
		const uint32* Colors = Palette ? Palette->colors : Default->Colors.GetData();
		const uint32 Count = FMath::Min<uint32>(Palette ? Palette->num_colors : Default->Colors.Num(), AC_PALETTE_MAX_COLORS);
		FSHAHash Digest{};
		if (NativePalette)
		{
			Digest = NativePalette->Digest;
		}
		else if (Palette)
		{
			FSHAHash* Cached = PaletteHashes.Find(*PaletteIndex);
			if (!Cached)
			{
				FSHA1::HashBuffer(Colors, Count * sizeof(uint32), Digest.Hash);
				Cached = &PaletteHashes.Add(*PaletteIndex, Digest);
			}
			Digest = *Cached;
		}
		// The ordinary Image surface uses the opaque palette upload that retail
		// creates with linear mip generation.
		constexpr uint32 ImageSurface = 0x2u;
		const bool bGenerateLinearMips = Draw.bActor && OutBinding.SurfaceType == ImageSurface &&
			!bClipmap && !bInverseAlpha;
		const FTextureKey Key{Texture, BoundVariant, Digest, bGenerateLinearMips};
		if (const TStrongObjectPtr<UTexture2D>* Cached = PaletteTextures.Find(Key))
		{
			OutTexture = Cached->Get();
			return true;
		}
		if (UTexture2D* Recolored = BuildRuntimeRecolorTexturePixels(
			*Map, Colors, Count, bClipmap, bInverseAlpha, bGenerateLinearMips))
		{
			if (PaletteTextures.Num() >= 512)
			{
				PaletteTextures.Reset();
			}
			PaletteTextures.Emplace(Key, TStrongObjectPtr<UTexture2D>(Recolored));
			OutTexture = Recolored;
			return true;
		}
	}
	if (Override || bUseStandardDetail)
	{
		if (UTexture2D* Alternate = TextureCache.FindRuntimeTexture(Texture, ResourceVariant))
		{
			OutTexture = Alternate;
			if (Override)
			{
				OutBinding.TextureFlags &= ~1u; // The standalone texture still carries the source alpha.
			}
			return true;
		}
		if (TextureCache.RequestRuntimeTexture(Texture, ResourceVariant, false) &&
			TextureCache.IsRequestPending(Texture, ResourceVariant))
		{
			// Keep the authored surface visible while the replacement streams in.
			++OutPending;
			return true;
		}
		return false;
	}
	return true;
}

FString AcOriginalView::FEntities::DescribeSource() const
{
	const TCHAR* Source = TEXT("archive-unavailable");
	if (Cache.IsValid())
	{
		Source = NativeFrame ? TEXT("native-simulation") : bSnapshotFresh ? TEXT("simulation") :
			Snapshot ? TEXT("snapshot-stale") : TEXT("snapshot-unavailable");
	}
	uint32 PlayerParts = 0;
	for (const FEntityDraw& Draw : Draws)
	{
		PlayerParts += Draw.Part->object_id == PlayerId;
	}
	const TCHAR* TextureDetail = !Snapshot ? TEXT("unknown") : bPreferStandardDetail ? TEXT("standard") : TEXT("detail");
	FString SourceDescription = FString::Printf(TEXT("entity_source=%s entity_parts=%u entity_overflow=%u entity_faults=%u "
		"entity_portal_actors=%d entity_door_rooms=%u entity_player_parts=%u entity_player_draws=%u "
		"object_texture_detail=%s"),
		Source, Snapshot ? Snapshot->part_count : 0, Snapshot ? Snapshot->skipped_objects : 0,
		Snapshot ? Snapshot->faulted_objects : 0, ActorRooms.Num(), Snapshot ? Snapshot->door_room_count : 0,
		PlayerParts, PlayerDraws, TextureDetail);
#if WITH_EDITOR
	SourceDescription += FString::Printf(TEXT(" drawn_objects=%d"), DrawnObjects.Num());
#endif
	return SourceDescription;
}

void AcOriginalView::FEntities::RecordDrawSections(uint32 ObjectId, uint32 Sections)
{
#if WITH_EDITOR
	if (Sections > 0)
	{
		DrawnObjects.Add(ObjectId);
	}
#endif
	if (ObjectId == PlayerId)
	{
		PlayerDraws += Sections;
	}
}
