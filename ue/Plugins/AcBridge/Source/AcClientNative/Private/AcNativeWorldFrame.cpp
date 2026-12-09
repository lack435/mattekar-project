#include "AcNativeWorldFrame.h"

#include "AcNativeCreatureDeath.h"
#include "AcNativeRadar.h"
#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcDerivedQualities.h"
#include "AcCore/AcObjectUpdate.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcRemoteMovement.h"
#include "AcCore/AcShadowState.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/UnrealMathUtility.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
#include "ac_solid_fixture.h"
#include "ac_animation_part_policy.h"
THIRD_PARTY_INCLUDES_END

#include <algorithm>

static constexpr uint32 CreatureItemType = 0x10;
static constexpr uint32 PortalItemType = 0x10000;
static constexpr uint32 VendorDescription = 0x200;
static constexpr uint32 DoorDescription = 0x1000;
static constexpr uint32 LifestoneDescription = 0x4000;
static constexpr uint32 NoDrawPhysics = 0x20;
static constexpr uint32 HiddenPhysics = 0x4000;

EAcNativeFrameGate AcGetNativePlacementGate(const AcCore::FPhysicsDesc& Physics)
{
	if (!(Physics.Flags & AcCore::PhysicsDescFlags::HasPosition))
	{
		return EAcNativeFrameGate::MissingPosition;
	}
	const AcCore::FObjectPosition& Position = Physics.Position;
	if (!Position.CellId)
	{
		return EAcNativeFrameGate::MissingCell;
	}
	if (!Physics.SetupId)
	{
		return EAcNativeFrameGate::MissingSetup;
	}
	if (!FMath::IsFinite(Physics.Scale) || Physics.Scale <= 0.0f)
	{
		return EAcNativeFrameGate::InvalidScale;
	}
	const AcCore::FVector3& Origin = Position.Origin;
	const AcCore::FQuaternion& Rotation = Position.Rotation;
	const bool bValidPose = FMath::IsFinite(Origin.X) && FMath::IsFinite(Origin.Y) && FMath::IsFinite(Origin.Z) &&
		FMath::IsFinite(Rotation.W) && FMath::IsFinite(Rotation.X) &&
		FMath::IsFinite(Rotation.Y) && FMath::IsFinite(Rotation.Z);
	return bValidPose ? EAcNativeFrameGate::Ready : EAcNativeFrameGate::InvalidPose;
}

// The retail object walk's kind bits (bridge/src/object_walk.cpp KindFlags) over the decoded weenie: a door,
// portal or lifestone by their own fields; else a switch, which has no flag and so is a rule (a stuck object
// used from a distance that is none of the player, a house hook, a creature, a container or a book); else an
// item, what could be picked up (ac_solid_fixture.h AcIsItem). A vendor is marked beside any of them (#5674).
static uint32 KindFlags(const AcCore::FPublicWeenieDesc& Weenie, bool bIsPlayer)
{
	constexpr uint32 KindStuckDescription = 0x4;
	constexpr uint32 KindBookDescription = 0x100;
	constexpr uint32 KindContainerItemType = 0x200;
	constexpr uint32 KindUseableRemote = 0x20;
	const uint32 Description = Weenie.DescriptionFlags;
	const uint32 ItemType = Weenie.ItemType;
	uint32 Kind = ((Description & DoorDescription) ? AC_OBJ_IS_DOOR : 0u) |
		((ItemType & PortalItemType) ? AC_OBJ_IS_PORTAL : 0u) |
		((Description & LifestoneDescription) ? AC_OBJ_IS_LIFESTONE : 0u);
	// ACCWeenieObject::IsHook: both retained hook fields are set.
	const bool bHook = Weenie.HookType != 0 && Weenie.HookItemTypes != 0;
	if (!Kind && !bIsPlayer && !bHook && (Description & KindStuckDescription) && !(Description & KindBookDescription) &&
		!(ItemType & (CreatureItemType | KindContainerItemType)) && (Weenie.Useability & KindUseableRemote))
	{
		Kind |= AC_OBJ_IS_SWITCH;
	}
	if (!Kind && !bIsPlayer && !bHook && AcIsItem(ItemType, Description))
	{
		Kind |= AC_OBJ_IS_ITEM;
	}
	return Kind | ((Description & VendorDescription) ? AC_OBJ_IS_VENDOR : 0u);
}

static uint32 ObjectFlags(const AcCore::FCreateObject& Object, bool bIsPlayer)
{
	constexpr uint32 UiHiddenDescription = 0x80u;
	const uint32 ItemType = Object.Weenie.ItemType;
	const uint32 PhysicsState = Object.Physics.State;
	const uint32 Kind = KindFlags(Object.Weenie, bIsPlayer);
	// SOLID and MISSILE from the live physics state, as the object walk sets them (#5670): a fixture the
	// follow camera meets (no edge-slide mover, not ethereal, not in flight, never an item); SetState keeps
	// it current, so an opened (ethereal) door stops being solid.
	return AC_OBJ_VISIBLE |
		(bIsPlayer ? AC_OBJ_IS_PLAYER : 0u) |
		((bIsPlayer || (ItemType & CreatureItemType)) ? AC_OBJ_IS_CREATURE : 0u) |
		Kind |
		((Object.Weenie.DescriptionFlags & UiHiddenDescription) ? AC_OBJ_WORLD_PICK_REJECTED : 0u) |
		((PhysicsState & (NoDrawPhysics | HiddenPhysics)) ? AC_OBJ_NODRAW : 0u) |
		AcFixtureFlags(PhysicsState, (Kind & AC_OBJ_IS_ITEM) != 0u);
}

static void AppendTextureOverrides(const AcCore::FCreateObject& Object, AcBridgeFrame& Out)
{
	TMap<uint32, uint32, TInlineSetAllocator<8>> Textures;
	for (const AcCore::FTextureMapChange& Change : Object.Appearance.TextureChanges)
	{
		uint32& Replacement = Textures.FindOrAdd(Change.OldTextureId, Change.NewTextureId);
		if (Replacement != Change.NewTextureId)
		{
			Replacement = 0;
		}
	}
	for (const TPair<uint32, uint32>& Texture : Textures)
	{
		if (!Texture.Value)
		{
			continue;
		}
		if (Out.header.override_count == AC_BRIDGE_MAX_OVERRIDES)
		{
			Out.header.flags |= AC_FRAME_OVERRIDES_TRUNCATED;
			break;
		}
		Out.overrides[Out.header.override_count++] = {Object.ObjectId, Texture.Key, Texture.Value};
	}
}

static AcObject ProjectObject(const AcCore::FCreateObject& Object, bool bIsPlayer)
{
	const AcCore::FPhysicsDesc& Physics = Object.Physics;
	const AcCore::FVector3& Origin = Physics.Position.Origin;
	const AcCore::FQuaternion& Rotation = Physics.Position.Rotation;
	AcObject Row{};
	Row.object_id = Object.ObjectId;
	Row.flags = ObjectFlags(Object, bIsPlayer);
	Row.setup_id = Physics.SetupId;
	Row.cell_id = Physics.Position.CellId;
	Row.origin = {Origin.X, Origin.Y, Origin.Z};
	Row.rotation = {Rotation.W, Rotation.X, Rotation.Y, Rotation.Z};
	Row.scale = Physics.Scale;
	Row.placement_id = Physics.AnimationFrameId;
	Row.weenie_class_id = Object.Weenie.WeenieClassId;
	if (Object.Weenie.MaterialType > 0 && Object.Weenie.MaterialType <= 0x4D)
	{
		Row.item_material_type = Object.Weenie.MaterialType;
		Row.material_flags = AC_MATERIAL_VALID;
	}
	return Row;
}

static void AppendObject(const AcCore::FCreateObject& Object, bool bIsPlayer, AcBridgeFrame& Out)
{
	Out.objects[Out.header.object_count++] = ProjectObject(Object, bIsPlayer);
	AppendTextureOverrides(Object, Out);
}

static void ApplyNativeMovement(const AcCore::FObjectPosition& Position, const AcCore::FVector3& Velocity,
	const AcCore::FMotionMovement* Movement, const std::optional<AcCore::FMotionCursor>& Playback,
	uint32 PlaybackGeneration, AcObject& Row)
{
	const AcCore::FQuaternion& Rotation = Position.Rotation;
	Row.cell_id = Position.CellId;
	Row.origin = {Position.Origin.X, Position.Origin.Y, Position.Origin.Z};
	Row.rotation = {Rotation.W, Rotation.X, Rotation.Y, Rotation.Z};
	Row.velocity = {Velocity.X, Velocity.Y, Velocity.Z};
	if (Movement)
	{
		Row.anim_state = ((Movement->Style & 0xFFFFu) << 16) | (Movement->Forward.Command & 0xFFFFu);
		Row.anim_speed = Movement->Forward.Rate;
		Row.aux_cmds = ((Movement->Sidestep.Command & 0xFFFFu) << 16) | (Movement->Turn.Command & 0xFFFFu);
		Row.side_speed = Movement->Sidestep.Command ? Movement->Sidestep.Rate : 0.0f;
		Row.turn_speed = Movement->Turn.Command ? Movement->Turn.Rate : 0.0f;
	}
	if (Playback)
	{
		const AcCore::FMotionCursor& Cursor = *Playback;
		Row.playback_anim_id = Cursor.Clip.AnimationId;
		Row.playback_frame = static_cast<float>(Cursor.Frame);
		Row.playback_framerate = Cursor.Clip.FrameRate;
		Row.playback_low_frame = Cursor.Clip.LowFrame;
		Row.playback_high_frame = Cursor.Clip.HighFrame;
		Row.playback_seq = PlaybackGeneration;
		Row.playback_flags = AC_PLAYBACK_VALID | (Cursor.bCyclic ? AC_PLAYBACK_CYCLIC : 0u);
	}
}

AcObject AcProjectNativeDyingCreature(const AcCore::FCreateObject& Object,
	const AcCore::FRemoteMovementSnapshot& Motion)
{
	AcObject Row = ProjectObject(Object, false);
	Row.flags &= ~AC_OBJ_SOLID;
	ApplyNativeMovement(Motion.Position, {}, Motion.Movement ? &*Motion.Movement : nullptr,
		Motion.Cursor, Motion.PlaybackGeneration, Row);
	return Row;
}

static void AppendPartRange(AcAnimationPartFrame& Out, uint32 Index, const AcObject& Row,
	const AcCore::FRetainedParts* Parts);

static void AppendAttachments(const AcCore::FShadowState& State,
	const std::vector<AcCore::FRemoteObjectAttachment>& Attachments, AcBridgeFrame& Out, AcAttachmentFrame* OutAttachments,
	AcAnimationPartFrame* OutParts)
{
	TMap<uint32, uint32> Published;
	for (uint32 Index = 0; Index < Out.header.object_count; ++Index)
	{
		Published.Add(Out.objects[Index].object_id, Index);
	}
	for (const AcCore::FRemoteObjectAttachment& Attachment : Attachments)
	{
		const uint32* ParentIndex = Published.Find(Attachment.ParentId);
		const auto Child = State.GetObjects().find(Attachment.ObjectId);
		if (!ParentIndex || Published.Contains(Attachment.ObjectId) || Child == State.GetObjects().end())
		{
			continue;
		}
		const auto Parent = State.GetObjects().find(Attachment.ParentId);
		if (Parent == State.GetObjects().end() || Parent->second.Description.Physics.Timestamps[8] != Attachment.ParentInstance)
		{
			continue;
		}
		AcCore::FCreateObject Object = Child->second.Description;
		if (Object.Physics.Timestamps[8] != Attachment.Instance || Object.Physics.Parent.ObjectId != Attachment.ParentId ||
			Object.Physics.Parent.LocationId != Attachment.LocationId || Object.Physics.Timestamps[0] != Attachment.PositionTimestamp)
		{
			continue;
		}
		Object.Physics.Position = Attachment.Position;
		Object.Physics.AnimationFrameId = Attachment.PlacementId;
		Object.Physics.Flags |= AcCore::PhysicsDescFlags::HasPosition;
		if (AcGetNativePlacementGate(Object.Physics) != EAcNativeFrameGate::Ready)
		{
			continue;
		}
		if (Out.header.object_count == AC_BRIDGE_MAX_OBJECTS)
		{
			Out.header.flags |= AC_FRAME_TRUNCATED;
			if (OutAttachments)
			{
				OutAttachments->flags |= AC_ATTACHMENT_TRUNCATED;
			}
			break;
		}
		const uint32 ParentFlags = Out.objects[*ParentIndex].flags;
		AppendObject(Object, false, Out);
		const uint32 Index = Out.header.object_count - 1;
		AcObject& Row = Out.objects[Index];
		Row.flags |= ParentFlags & AC_OBJ_NODRAW;
		Published.Add(Attachment.ObjectId, Index);
		if (OutParts)
		{
			AppendPartRange(*OutParts, Index, Row, &Attachment.ParticleMountParts);
		}
		if (!OutAttachments)
		{
			continue;
		}
		if (OutAttachments->count == AC_ATTACHMENT_MAX_RECORDS)
		{
			OutAttachments->flags |= AC_ATTACHMENT_TRUNCATED;
			continue;
		}
		const AcCore::FDatFrame& Relative = Attachment.PartRelative;
		OutAttachments->records[OutAttachments->count++] = {Attachment.ObjectId, Attachment.ParentId,
			Attachment.ParentPart, Attachment.LocationId, {Relative.W, Relative.X, Relative.Y, Relative.Z},
			{Relative.Origin.X, Relative.Origin.Y, Relative.Origin.Z}};
	}
}

const AcCore::FRemoteMovementSnapshot* AcFindNativeRemotePrediction(
	const std::vector<AcCore::FRemoteMovementSnapshot>* RemotePredictions, uint32 Id, uint16 Instance)
{
	if (!RemotePredictions)
	{
		return nullptr;
	}
	const auto Match = std::lower_bound(RemotePredictions->begin(), RemotePredictions->end(), Id,
		[](const AcCore::FRemoteMovementSnapshot& Snapshot, uint32 ObjectId) { return Snapshot.ObjectId < ObjectId; });
	return Match != RemotePredictions->end() && Match->ObjectId == Id && Match->Instance == Instance ? &*Match : nullptr;
}

// An object's own translucency, which retail sets on every part: what it shows with no prediction sample.
static AcCore::FPartTranslucencySample DescriptionTranslucency(const AcCore::FPhysicsDesc& Physics)
{
	if (!FMath::IsFinite(Physics.Translucency) || !(Physics.Translucency > 0.0f))
	{
		return {};
	}
	const float Value = FMath::Min(Physics.Translucency, 1.0f);
	return {1u, 1u, Value, Value};
}

static void AppendTranslucency(uint32 ObjectId, const AcCore::FPartTranslucencySample& Sample, AcTranslucencyFrame* Out)
{
	if (!Out || !Sample.TranslucentParts || !(Sample.MaxTranslucency > 0.0f))
	{
		return;
	}
	if (Out->count == AC_TRANSLUCENCY_MAX_OBJECTS)
	{
		Out->flags |= AC_TRANSLUCENCY_TRUNCATED;
		return;
	}
	Out->objects[Out->count++] = {ObjectId, Sample.LiveParts, Sample.TranslucentParts, Sample.MinTranslucency,
		Sample.MaxTranslucency};
}

// One row's retained part poses (#5715, #5728): a prediction's parts the current animation frame does not author,
// or all of them while its playback is held. Scripted attachments supply their resolved child placement here too.
// A row without a pose source is left not captured, which never clears a pose the reader holds.
static void AppendPartRange(AcAnimationPartFrame& Out, uint32 Index, const AcObject& Row,
	const AcCore::FRetainedParts* Parts)
{
	AcAnimationPartRange Range{};
	Range.object_id = Row.object_id;
	Range.setup_id = Row.setup_id;
	Range.animation_id = Row.playback_anim_id;
	Range.playback_seq = Row.playback_seq;
	if (!Parts || !Parts->PartCount)
	{
		Out.ranges[Index] = Range;
		return;
	}
	Range.live_parts = Parts->PartCount;
	Range.first_part = Parts->FirstRetainedPart;
	Range.flags = Parts->bHeld ? AC_ANIMATION_PART_HELD : 0u;
	AcAnimationPartPose Poses[AC_ANIMATION_MAX_PARTS];
	const bool bFits = Parts->Poses.size() <= AC_ANIMATION_MAX_PARTS;
	for (size_t Part = 0; bFits && Part < Parts->Poses.size(); ++Part)
	{
		const AcCore::FPartPose& Pose = Parts->Poses[Part];
		Poses[Part] = {Pose.CellId, {Pose.Frame.W, Pose.Frame.X, Pose.Frame.Y, Pose.Frame.Z},
			{Pose.Frame.Origin.X, Pose.Frame.Origin.Y, Pose.Frame.Origin.Z}};
	}
	AcAnimationParts::Append(Out, Index, Range, Poses, bFits);
}

// A wielded item rides its wielder's cell, so the bridge records it too (a Hollow weapon's steady
// translucency): every object parented to one in the frame, by its prediction's sample when it has one,
// else by its own translucency.
static void AppendWieldedTranslucency(const std::map<uint32_t, AcCore::FShadowObject>& Objects,
	const AcBridgeFrame& Frame, const std::vector<AcCore::FRemoteMovementSnapshot>* RemotePredictions,
	AcTranslucencyFrame& Out)
{
	TSet<uint32, DefaultKeyFuncs<uint32>, TInlineSetAllocator<64>> Placed;
	for (uint32 Index = 0; Index < Frame.header.object_count; ++Index)
	{
		Placed.Add(Frame.objects[Index].object_id);
	}
	for (const auto& [Id, Object] : Objects)
	{
		const AcCore::FPhysicsDesc& Physics = Object.Description.Physics;
		if (!Id || !Physics.Parent.ObjectId || !Placed.Contains(Physics.Parent.ObjectId))
		{
			continue;
		}
		const AcCore::FRemoteMovementSnapshot* Remote = AcFindNativeRemotePrediction(RemotePredictions, Id, Physics.Timestamps[8]);
		AppendTranslucency(Id, Remote ? Remote->Translucency : DescriptionTranslucency(Physics), &Out);
	}
}

bool AcBuildNativeWorldFrame(const AcCore::FShadowState& State, uint32 PlayerId,
	AcBridgeFrame& Out, uint16& OutTeleportStamp, const AcCore::FPlayerMovementSnapshot* Prediction,
	const std::vector<AcCore::FRemoteMovementSnapshot>* RemotePredictions, FAcNativeRadarOptions RadarOptions,
	EAcNativeFrameGate* OutGate, AcTranslucencyFrame* OutTranslucency,
	const std::vector<AcCore::FRemoteObjectAttachment>* Attachments, AcAttachmentFrame* OutAttachments,
	AcAnimationPartFrame* OutParts)
{
	if (OutTranslucency)
	{
		OutTranslucency->count = 0;
		OutTranslucency->flags = 0;
	}
	if (OutParts)
	{
		OutParts->object_count = 0;
		OutParts->pose_count = 0;
		OutParts->fault_count = 0;
		OutParts->overflow_count = 0;
	}
	Out.header = {};
	if (OutAttachments)
	{
		*OutAttachments = {};
	}
	Out.weather = {};
	Out.sky = {};
	Out.radar.flags = AC_RADAR_NONE;
	Out.radar.contact_count = 0;
	Out.radar.source_count = 0;
	OutTeleportStamp = 0;
	const std::map<uint32_t, AcCore::FShadowObject>& Objects = State.GetObjects();
	const auto Player = Objects.find(PlayerId);
	EAcNativeFrameGate Gate = EAcNativeFrameGate::PlayerIdentity;
	if (PlayerId && State.GetPlayerId() == PlayerId)
	{
		Gate = Player == Objects.end() ? EAcNativeFrameGate::MissingObject :
			AcGetNativePlacementGate(Player->second.Description.Physics);
	}
	if (OutGate)
	{
		*OutGate = Gate;
	}
	if (Gate != EAcNativeFrameGate::Ready)
	{
		return false;
	}

	Out.header.player_object_id = PlayerId;
	Out.header.flags = AC_FRAME_IN_WORLD;
	AppendObject(Player->second.Description, true, Out);
	// PhysicsDesc timestamps are ordered as documented in re/wire/create-object.md.
	OutTeleportStamp = Player->second.Description.Physics.Timestamps[4];
	if (Prediction && Prediction->ObjectId == PlayerId)
	{
		ApplyNativeMovement(Prediction->Position, Prediction->Velocity, &Prediction->Movement,
			Prediction->Cursor, Prediction->PlaybackGeneration, Out.objects[0]);
		OutTeleportStamp = Prediction->TeleportStamp;
	}
	// The player has no remote prediction; the bridge holds its rig at this steady value too.
	AppendTranslucency(PlayerId, DescriptionTranslucency(Player->second.Description.Physics), OutTranslucency);
	if (OutParts)
	{
		AppendPartRange(*OutParts, 0, Out.objects[0],
			Prediction && Prediction->ObjectId == PlayerId ? &Prediction->Parts : nullptr);
	}
	const FAcNativeRadarProjection Radar(Out.objects[0], Player->second.Description.Weenie,
		State.GetFellowship(), RadarOptions, Out.radar);
	if ((Out.radar.flags & AC_RADAR_VALID) && State.IsRadarBlankedByEnvironment())
	{
		Out.radar.flags |= AC_RADAR_BLANK_BLIPS;
	}
	const std::map<uint32_t, AcCore::FShadowItem>& Items = State.GetItems();
	for (const auto& [Id, Object] : Objects)
	{
		const AcCore::FPhysicsDesc& Physics = Object.Description.Physics;
		if (!Id || Id == PlayerId || Object.VisibilityExpiry ||
			AcGetNativePlacementGate(Physics) != EAcNativeFrameGate::Ready || Physics.Parent.ObjectId)
		{
			continue;
		}
		const auto Item = Items.find(Id);
		if (Item != Items.end() && Item->second.ParentId)
		{
			continue;
		}
		const AcCore::FRemoteMovementSnapshot* Remote = AcFindNativeRemotePrediction(RemotePredictions, Id, Physics.Timestamps[8]);
		if (Remote && Remote->bPlacementParked)
		{
			continue;
		}
		if (Out.header.object_count == AC_BRIDGE_MAX_OBJECTS)
		{
			Out.header.flags |= AC_FRAME_TRUNCATED;
			Out.radar.flags |= AC_RADAR_TRUNCATED;
			break;
		}
		AppendObject(Object.Description, false, Out);
		if (Remote)
		{
			AcObject& Placed = Out.objects[Out.header.object_count - 1];
			ApplyNativeMovement(Remote->Position, Remote->Velocity, Remote->Movement ? &*Remote->Movement : nullptr,
				Remote->Cursor, Remote->PlaybackGeneration, Placed);
			// An explicit NoDraw hook or a fully undrawn part list can suppress the object.
			Placed.flags |= Remote->bHookNoDraw ? AC_OBJ_NODRAW : 0u;
			if (Remote->HookEthereal)
			{
				// A door GDLE opened or closed by motion alone: the camera meets it as the walker does.
				constexpr uint32 Ethereal = AcCore::ObjectPhysics::Ethereal;
				const uint32 HookState = *Remote->HookEthereal ? Physics.State | Ethereal : Physics.State & ~Ethereal;
				Placed.flags = (Placed.flags & ~(AC_OBJ_SOLID | AC_OBJ_IS_MISSILE)) |
					AcFixtureFlags(HookState, (Placed.flags & AC_OBJ_IS_ITEM) != 0u);
			}
			if (Remote->bLightsActive)
			{
				Placed.flags |= AC_OBJ_LIGHTS_ACTIVE;
			}
		}
		AppendTranslucency(Id, Remote ? Remote->Translucency : DescriptionTranslucency(Physics), OutTranslucency);
		if (OutParts)
		{
			AppendPartRange(*OutParts, Out.header.object_count - 1, Out.objects[Out.header.object_count - 1],
				Remote ? &Remote->Parts : nullptr);
		}
		Radar.AddContact(Out.objects[Out.header.object_count - 1], Object.Description.Weenie);
	}
	if (Attachments)
	{
		AppendAttachments(State, *Attachments, Out, OutAttachments, OutParts);
	}
	if (OutTranslucency)
	{
		AppendWieldedTranslucency(Objects, Out, RemotePredictions, *OutTranslucency);
	}
	if (OutParts)
	{
		OutParts->object_count = Out.header.object_count;
	}
	return true;
}

void FAcNativePlacementSamples::Project(const AcCore::FShadowState& State, AcBridgeFrame& Frame, uint64 NowMs)
{
	const auto& Objects = State.GetObjects();
	++Generation;
	for (uint32 Index = 0; Index < Frame.header.object_count; ++Index)
	{
		AcObject& Row = Frame.objects[Index];
		Row.flags &= ~AC_OBJ_STATIC_PLACEMENT;
		const auto Object = Objects.find(Row.object_id);
		if (Object == Objects.end() || !AcIsStaticPlacementCandidate(Object->second.Description.Physics.State, Row.flags))
		{
			continue;
		}
		const uint16 Instance = Object->second.Description.Physics.Timestamps[8];
		FEntry& Entry = Entries.FindOrAdd(Row.object_id);
		if (Entry.Instance != Instance)
		{
			Entry.Sample = {};
			Entry.Instance = Instance;
		}
		Entry.SeenGeneration = Generation;
		if (Entry.Sample.Observe(Row, NowMs))
		{
			Row.flags |= AC_OBJ_STATIC_PLACEMENT;
		}
	}
	for (auto It = Entries.CreateIterator(); It; ++It)
	{
		if (It.Value().SeenGeneration != Generation)
		{
			It.RemoveCurrent();
		}
	}
}

// A complete UTF-8 prefix of at most Limit bytes: never ends inside a multibyte character.
static size_t NameplateNameBytes(const std::string& Name, size_t Limit)
{
	size_t Length = FMath::Min(Name.size(), Limit);
	if (Length < Name.size())
	{
		while (Length > 0 && (static_cast<uint8>(Name[Length]) & 0xC0u) == 0x80u)
		{
			--Length;
		}
	}
	return Length;
}

void AcBuildNativeNameplates(const AcCore::FShadowState& State, const AcBridgeFrame& Frame, AcNameplateFrame& Out)
{
	constexpr uint32 NameplatePlayerFlag = 0x8;
	constexpr uint32 NameplateHiddenFlag = 0x80;
	constexpr float NameplateLandblockMeters = 192.0f;
	const uint64 FrameIndex = Out.frame_index;
	Out = {};
	Out.frame_index = FrameIndex;
	Out.max_range = AC_NAMEPLATE_MAX_RANGE_METERS;
	if (!(Frame.header.flags & AC_FRAME_IN_WORLD) || !Frame.header.object_count)
	{
		return;
	}
	const std::map<uint32_t, AcCore::FShadowObject>& Objects = State.GetObjects();
	const AcObject& Player = Frame.objects[0];
	const auto PlayerObject = Objects.find(Player.object_id);
	if (PlayerObject == Objects.end())
	{
		return;
	}
	struct FCandidate
	{
		const AcObject* Object = nullptr;
		const AcCore::FPublicWeenieDesc* Description = nullptr;
		float Distance = 0.0f;
	};
	std::vector<FCandidate> Candidates;
	for (uint32 Index = 1; Index < Frame.header.object_count; ++Index)
	{
		const AcObject& Object = Frame.objects[Index];
		const auto Found = Objects.find(Object.object_id);
		if (Found == Objects.end())
		{
			continue;
		}
		// What retail's world walk keeps: creatures it would show on the radar (InqShowableOnRadar).
		const AcCore::FPublicWeenieDesc& Description = Found->second.Description.Weenie;
		if (!(Description.ItemType & CreatureItemType) || (Description.DescriptionFlags & NameplateHiddenFlag) ||
			Description.RadarBehavior < 2 || Description.RadarBehavior > 4)
		{
			continue;
		}
		const int32 BlocksEast = static_cast<int32>(Object.cell_id >> 24) - static_cast<int32>(Player.cell_id >> 24);
		const int32 BlocksNorth = static_cast<int32>((Object.cell_id >> 16) & 0xFFu) -
			static_cast<int32>((Player.cell_id >> 16) & 0xFFu);
		const FVector3f Offset(Object.origin.x - Player.origin.x + BlocksEast * NameplateLandblockMeters,
			Object.origin.y - Player.origin.y + BlocksNorth * NameplateLandblockMeters, Object.origin.z - Player.origin.z);
		const float Distance = Offset.Size();
		if (FMath::IsFinite(Distance) && Distance <= AC_NAMEPLATE_MAX_RANGE_METERS)
		{
			Candidates.push_back({&Object, &Description, Distance});
		}
	}
	std::sort(Candidates.begin(), Candidates.end(), [](const FCandidate& A, const FCandidate& B)
	{
		return A.Distance != B.Distance ? A.Distance < B.Distance : A.Object->object_id < B.Object->object_id;
	});
	Out.flags = AC_NAMEPLATE_FRAME_VALID;
	Out.candidate_count = static_cast<uint32>(Candidates.size());
	if (Candidates.size() > AC_NAMEPLATE_MAX_ENTRIES)
	{
		Out.flags |= AC_NAMEPLATE_FRAME_TRUNCATED;
		Candidates.resize(AC_NAMEPLATE_MAX_ENTRIES);
	}
	for (const FCandidate& Candidate : Candidates)
	{
		AcNameplateEntry& Entry = Out.entries[Out.count++];
		Entry.object_id = Candidate.Object->object_id;
		Entry.distance = Candidate.Distance;
		Entry.flags = AC_NAMEPLATE_RELATION_VALID;
		// Retail's ObjectIsAttackable, as native combat applies it (re/wire/native-combat-actions.md):
		// free PK on either side, matching PK kinds between players, else Attackable and no pet owner.
		if (AcCore::ResolveCombatTarget(State, Candidate.Object->object_id) == Candidate.Object->object_id)
		{
			Entry.flags |= AC_NAMEPLATE_ATTACKABLE;
		}
		if (Candidate.Description->DescriptionFlags & NameplatePlayerFlag)
		{
			Entry.flags |= AC_NAMEPLATE_PLAYER;
		}
		const std::string& Name = Candidate.Description->Name.Text;
		if (!Name.empty())
		{
			FMemory::Memcpy(Entry.name, Name.data(), NameplateNameBytes(Name, AC_NAMEPLATE_NAME_MAX - 1));
			Entry.flags |= AC_NAMEPLATE_NAME_VALID;
		}
	}
}

AcVitals AcProjectNativeVitals(const AcCore::FShadowState& State, const AcCore::FQualityTables& Tables)
{
	if (!State.GetPlayerId() || !State.GetQualities())
	{
		return {};
	}
	const AcCore::FDerivedQualities Qualities(*State.GetQualities(), State.GetEnchantmentRegistry(), Tables);
	const std::optional<uint32> HealthMax = Qualities.GetVital(1);
	const std::optional<uint32> Health = Qualities.GetVital(2);
	const std::optional<uint32> StaminaMax = Qualities.GetVital(3);
	const std::optional<uint32> Stamina = Qualities.GetVital(4);
	const std::optional<uint32> ManaMax = Qualities.GetVital(5);
	const std::optional<uint32> Mana = Qualities.GetVital(6);
	if (!HealthMax || !Health || !StaminaMax || !Stamina || !ManaMax || !Mana)
	{
		return {};
	}
	return {0, AC_VITALS_VALID, State.GetPlayerId(), 0,
		{*Health, *HealthMax}, {*Stamina, *StaminaMax}, {*Mana, *ManaMax}};
}
