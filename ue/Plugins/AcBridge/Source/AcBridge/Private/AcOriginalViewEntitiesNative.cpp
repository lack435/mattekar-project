#include "AcOriginalViewEntitiesNative.h"

#include "AcBridgeLog.h"
#include "AcCore/AcObjectPalette.h"
#include "AcOriginalViewUiLayout.h"
#include "Math/Quat.h"
#include "Misc/Paths.h"

#include <algorithm>

bool AcOriginalView::FNativeEntityParts::EnsurePortal()
{
	if (!bTriedOpen)
	{
		bTriedOpen = true;
		// The player's DAT folder, resolved as every other Original View source resolves it: a packaged
		// install has no dat/ beside the project (#7368).
		const FString Directory = FindOriginalViewDatDirectory(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
		const FString Dat = Directory.IsEmpty() ? FString{} : Directory / TEXT("client_portal.dat");
		bOpened = !Dat.IsEmpty() && Portal.Open(*Dat);
		if (!bOpened)
		{
			// Without the portal no object's Setup decodes, so Original View draws no server object.
			UE_LOG(LogAcRuntimeContent, Error, TEXT("Original View entities unavailable: client_portal.dat did not open (%s)"),
				Dat.IsEmpty() ? TEXT("no DAT folder configured") : *Dat);
		}
	}
	return bOpened;
}

void AcOriginalView::FNativeEntityParts::Build(const AcBridgeFrame& Frame, const FAcNativeOriginalViewFrame& Source,
	AcOriginalViewEntityFrame& Out, AcOriginalViewActorRoomFrame& OutActorRooms, uint32 ExamineObjectId)
{
	const bool bExamine = ExamineObjectId != 0;
	Out.frame_index = Source.FrameIndex;
	Out.part_count = Out.texture_count = Out.skipped_objects = Out.faulted_objects = Out.door_room_count = 0;
	Out.fog = Source.Fog;
	OutActorRooms.count = 0;
	for (uint32 Index = 0; Index < Frame.header.object_count; ++Index)
	{
		const AcObject& Object = Frame.objects[Index];
		if (bExamine && Object.object_id != ExamineObjectId)
		{
			continue;
		}
		if (!bExamine && Source.HiddenCorpses.Contains(Object.object_id))
		{
			continue;
		}
		// The doll and an examine draw their own copy of the figure, so the world's draw state does not
		// hide it there: a player whose physics state is NoDraw or Hidden still fills its paper doll (#7398).
		if (!bExamine && (Object.flags & (AC_OBJ_VISIBLE | AC_OBJ_NODRAW)) != AC_OBJ_VISIBLE)
		{
			continue;
		}
		const uint32 FirstPart = Out.part_count;
		Append(Object, Source.Appearance.Find(Object.object_id), Out, bExamine);
		const TArray<uint32, TInlineAllocator<2>>* Rooms = Source.ShadowRooms.Find(Object.object_id);
		if (Out.part_count == FirstPart || !Rooms)
		{
			continue;
		}
		const bool bDoor = (Object.flags & AC_OBJ_IS_DOOR) != 0;
		const uint32 Available = bDoor ? AC_ORIGINAL_VIEW_MAX_DOOR_ROOMS - Out.door_room_count :
			AC_ORIGINAL_VIEW_MAX_ACTOR_ROOMS - OutActorRooms.count;
		if (static_cast<uint32>(Rooms->Num()) > Available)
		{
			continue;
		}
		for (uint32 Room : *Rooms)
		{
			if (bDoor)
			{
				if (Room)
				{
					Out.door_rooms[Out.door_room_count++] = {Object.object_id, Room};
				}
			}
			else
			{
				OutActorRooms.rooms[OutActorRooms.count++] = {Object.object_id, Room};
			}
		}
	}
	if (!bExamine)
	{
		for (const TPair<uint32, AcObject>& Body : Source.DyingCreatures)
		{
			Append(Body.Value, Source.Appearance.Find(Body.Key), Out);
		}
	}
}

const AcCore::FDatSetup* AcOriginalView::FNativeEntityParts::FindSetup(uint32 Id)
{
	if (!EnsurePortal())
	{
		return nullptr;
	}
	const auto [Entry, bNew] = Setups.try_emplace(Id);
	if (bNew)
	{
		std::vector<uint8> Bytes;
		if (Portal.ReadBytes(Id, Bytes))
		{
			AcCore::DecodeDatSetup(Bytes.data(), Bytes.size(), Entry->second);
		}
	}
	return Entry->second.Id == Id ? &Entry->second : nullptr;
}

const std::vector<AcCore::FDatFrame>* AcOriginalView::FNativeEntityParts::FindAnimationFrame(uint32 Id, float Frame)
{
	if (!Id || !FMath::IsFinite(Frame) || Frame < 0.0f || !EnsurePortal())
	{
		return nullptr;
	}
	const auto [Entry, bNew] = Animations.try_emplace(Id);
	if (bNew)
	{
		std::vector<uint8> Bytes;
		if (Portal.ReadBytes(Id, Bytes))
		{
			AcCore::DecodeDatAnimation(Bytes.data(), Bytes.size(), Entry->second);
		}
	}
	const std::vector<AcCore::FDatAnimationFrame>& Frames = Entry->second.Frames;
	return Frame < static_cast<double>(Frames.size()) ? &Frames[static_cast<size_t>(Frame)].Parts : nullptr;
}

void AcOriginalView::FNativeEntityParts::Append(const AcObject& Object, const FAcNativeOriginalViewAppearance* Appearance,
	AcOriginalViewEntityFrame& Out, bool bExamine)
{
	const uint32 Model = Object.setup_id;
	const bool bSingleMesh = (Model >> 24) == 0x01;
	const AcCore::FDatSetup* Setup = bSingleMesh ? nullptr : FindSetup(Model);
	if (!bSingleMesh && !Setup)
	{
		++Out.faulted_objects;
		return;
	}
	const size_t PartCount = Setup ? Setup->Parts.size() : 1;
	if (PartCount > AC_ORIGINAL_VIEW_MAX_ENTITY_PARTS - Out.part_count)
	{
		++Out.skipped_objects;
		return;
	}
	const std::vector<AcCore::FDatFrame>* Animation = nullptr;
	const std::vector<AcCore::FDatFrame>* Placement = nullptr;
	if (Setup)
	{
		// The examination clone has its setup's default placement and an empty animation sequence.
		const bool bPlaying = !bExamine && (Object.playback_flags & AC_PLAYBACK_VALID) != 0;
		if (bPlaying)
		{
			Animation = FindAnimationFrame(Object.playback_anim_id, Object.playback_frame);
		}
		constexpr uint32 Placed = 0x65;
		const uint32 PlacementId = bExamine ? 0u : (bPlaying && !Object.placement_id ? Placed : Object.placement_id);
		auto Found = Setup->Placements.find(PlacementId);
		if (Found == Setup->Placements.end())
		{
			Found = Setup->Placements.find(0);
		}
		if (Found != Setup->Placements.end())
		{
			Placement = &Found->second;
		}
		else if (!bExamine && !Animation)
		{
			Animation = FindAnimationFrame(Setup->DefaultAnimationId, 0.0f);
		}
	}
	const FVector3f Root(Object.origin.x, Object.origin.y, Object.origin.z);
	const FQuat4f Rotation = FQuat4f(Object.rotation.x, Object.rotation.y, Object.rotation.z, Object.rotation.w)
		.GetNormalized();
	for (size_t Index = 0; Index < PartCount; ++Index)
	{
		uint32 Mesh = Setup ? Setup->Parts[Index] : Model;
		if (Appearance)
		{
			for (const AcCore::FAnimationPartChange& Change : Appearance->Parts)
			{
				if (Change.PartIndex == Index)
				{
					Mesh = Change.PartId;
					break;
				}
			}
		}
		if (!Mesh)
		{
			continue;
		}
		float Translucency = Appearance ? Appearance->Translucency : 0.0f;
		if (!bExamine && Appearance && !Appearance->PartTranslucency.empty())
		{
			const std::vector<AcCore::FPartTranslucencyDrawOverride>& Overrides = Appearance->PartTranslucency;
			const auto PartOverride = std::lower_bound(Overrides.begin(), Overrides.end(), Index,
				[](const AcCore::FPartTranslucencyDrawOverride& Entry, size_t PartIndex)
				{
					return Entry.PartIndex < PartIndex;
				});
			if (PartOverride != Overrides.end() && PartOverride->PartIndex == Index)
			{
				Translucency = PartOverride->Translucency;
				if (Translucency == 1.0f)
				{
					continue;
				}
			}
		}
		const std::vector<AcCore::FDatFrame>* Frames =
			Animation && Index < Animation->size() ? Animation : Placement;
		const AcCore::FDatFrame Local = Frames && Index < Frames->size() ? (*Frames)[Index] :
			AcCore::FDatFrame{{}, 1.0f, 0.0f, 0.0f, 0.0f};
		const FVector3f Origin = Root +
			Rotation.RotateVector(FVector3f(Local.Origin.X, Local.Origin.Y, Local.Origin.Z) * Object.scale);
		const FQuat4f Orientation = Rotation * FQuat4f(Local.X, Local.Y, Local.Z, Local.W).GetNormalized();
		const AcCore::FDatVector Scale = Setup && Index < Setup->PartScales.size() ?
			Setup->PartScales[Index] : AcCore::FDatVector{1.0f, 1.0f, 1.0f};
		AcOriginalViewEntityPart& Part = Out.parts[Out.part_count++];
		Part = {};
		Part.object_id = Object.object_id;
		Part.part_index = static_cast<uint32>(Index);
		Part.applied_gfx_id = Part.surface_gfx_id = Mesh;
		Part.pose.cell_id = Object.cell_id;
		Part.pose.origin = {Origin.X, Origin.Y, Origin.Z};
		Part.pose.rotation = {Orientation.W, Orientation.X, Orientation.Y, Orientation.Z};
		Part.scale = {Scale.X * Object.scale, Scale.Y * Object.scale, Scale.Z * Object.scale};
		Part.translucency = Translucency;
		Part.diffuse = 1.0f;
	}
}

const AcOriginalView::FNativeEntityParts::FPalette* AcOriginalView::FNativeEntityParts::FindPalette(uint32 ObjectId,
	const FAcNativeOriginalViewAppearance& Appearance)
{
	if (!EnsurePortal())
	{
		return nullptr;
	}
	const auto SameRange = [](const AcCore::FSubpalette& Left, const AcCore::FSubpalette& Right)
	{
		return Left.PaletteId == Right.PaletteId && Left.Offset == Right.Offset && Left.ColorCount == Right.ColorCount;
	};
	if (const FCachedPalette* Cached = Palettes.Find(ObjectId);
		Cached && Cached->Base == Appearance.Palette &&
		std::equal(Cached->Subpalettes.begin(), Cached->Subpalettes.end(),
			Appearance.Subpalettes.begin(), Appearance.Subpalettes.end(), SameRange))
	{
		return Cached->Palette.Value.num_colors ? &Cached->Palette : nullptr;
	}
	if (Palettes.Num() >= 512)
	{
		Palettes.Reset();
	}
	FCachedPalette& Cached = Palettes.FindOrAdd(ObjectId);
	Cached.Base = Appearance.Palette;
	Cached.Subpalettes = Appearance.Subpalettes;
	Cached.Palette = {};
	const std::vector<uint32> Colors = AcCore::ComposeObjectPalette(Portal, Appearance.Palette, Appearance.Subpalettes);
	if (Colors.empty() || Colors.size() > AC_PALETTE_MAX_COLORS)
	{
		return nullptr;
	}
	AcPalette& Value = Cached.Palette.Value;
	Value.base_did = Appearance.Palette;
	Value.num_colors = static_cast<uint32>(Colors.size());
	FMemory::Memcpy(Value.colors, Colors.data(), Colors.size() * sizeof(uint32));
	FSHA1::HashBuffer(Value.colors, Colors.size() * sizeof(uint32), Cached.Palette.Digest.Hash);
	return &Cached.Palette;
}
