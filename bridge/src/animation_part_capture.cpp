#include <windows.h>
#include "animation_part_capture.h"
#include "ac_animation_part_policy.h"
#include "object_walk_internal.h"
#include "part_identity.h"
#include <algorithm>
#include <array>

namespace AcAnimationPartCapture {
static uint32_t U32(uintptr_t address) { return *reinterpret_cast<const uint32_t*>(address); }

static void ReadFinalPose(uintptr_t part, AcAnimationPartPose& out) {
    out.cell_id = U32(part + 0x34);
    std::memcpy(&out.rotation, reinterpret_cast<const void*>(part + 0x38), sizeof(AcQuat));
    std::memcpy(&out.origin, reinterpret_cast<const void*>(part + 0x6c), sizeof(AcVec3));
}

// Verified against CPartArray::UpdateParts (0x519C20) and a live 34/26/34-part
// BowNoAmmo transition. The untouched suffix retains FINAL pos frames, not draw_pos
// or the previous authored local frame. No hooks, writes, or animation execution here.
bool Capture(uintptr_t owner, const AcObject& object, AcAnimationPartRange* range,
    AcAnimationPartPose* poses) {
    __try {
        if (!owner || U32(owner + 8) != object.object_id) return false;
        const uintptr_t partArray = U32(owner + 0x10);
        if (!partArray) return object.setup_id == 0;
        const uintptr_t setup = U32(partArray + 0x54);
        if (!setup || U32(setup + 0x28) != object.setup_id) return false;
        const uint32_t live = U32(partArray + 0x58);
        if (live == 0 || live > AC_ANIMATION_MAX_PARTS || U32(setup + 0x38) != live)
            return false;
        range->live_parts = live;
        const bool held = !(object.playback_flags & AC_PLAYBACK_VALID)
            || object.playback_framerate == 0.0f;
        if (held) {
            range->flags = AC_ANIMATION_PART_HELD;
            range->first_part = 0;
        } else {
            const uintptr_t node = U32(partArray + 8 + 0x38);
            const uintptr_t animation = node ? U32(node + 0x0c) : 0;
            if (!animation || U32(animation + 0x28) != object.playback_anim_id) return false;
            const uint32_t numFrames = U32(animation + 0x48);
            const double cursor = *reinterpret_cast<const double*>(partArray + 8 + 0x30);
            if (!std::isfinite(cursor) || cursor < 0 || cursor >= numFrames) return false;
            const uintptr_t frames = U32(animation + 0x3c);
            if (!frames) return false;
            const uintptr_t frame = frames + static_cast<uint32_t>(cursor) * 16u;
            const uint32_t authored = U32(frame + 12);
            if (authored != U32(animation + 0x44) || (authored != 0 && !U32(frame))) return false;
            range->first_part = authored < live ? authored : live;
        }
        if (range->first_part == live) return true;
        const uintptr_t parts = U32(partArray + 0x5c);
        if (!parts) return false;
        for (uint32_t i = range->first_part; i < live; ++i) {
            const uintptr_t part = U32(parts + i * 4u);
            if (!part) return false;
            ReadFinalPose(part, poses[i - range->first_part]);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

enum class CaptureResult { Complete, Capacity, Fault };

static CaptureResult CaptureEntity(uintptr_t owner, const AcObject& object,
    AcOriginalViewEntityFrame& out) {
    using namespace ObjectWalkPrivate;
    constexpr uint32_t PartScaleOffset = 36;
    constexpr uint32_t PartDiffuseOffset = 208;
    constexpr uint32_t PartLuminosityOffset = 212;
    __try {
        if (!owner || U32(owner + N_ID) != object.object_id) return CaptureResult::Fault;
        const uintptr_t array = U32(owner + P_PARTARRAY);
        if (!array) return CaptureResult::Fault;
        const uint32_t count = U32(array + PA_NUM_PARTS);
        const uintptr_t parts = U32(array + PA_PARTS);
        if (!parts || count > MAX_PARTS_PER_OBJ) return CaptureResult::Fault;
        for (uint32_t index = 0; index < count; ++index) {
            const uintptr_t part = U32(parts + index * sizeof(uint32_t));
            if (!part || (U32(part + PART_DRAW_STATE) & PART_NODRAW_DS) != 0) continue;
            const uintptr_t applied = AcPartIdentity::AppliedGfxObj(static_cast<uint32_t>(part), U32);
            const uintptr_t surfaceGfx = AcPartIdentity::SurfaceGfxObj(static_cast<uint32_t>(part), U32);
            if (!applied) continue;
            if (out.part_count == AC_ORIGINAL_VIEW_MAX_ENTITY_PARTS) return CaptureResult::Capacity;

            AcOriginalViewEntityPart& record = out.parts[out.part_count];
            record = {};
            record.object_id = object.object_id;
            record.part_index = index;
            record.applied_gfx_id = U32(applied + GFXOBJ_DID);
            record.surface_gfx_id = surfaceGfx ? U32(surfaceGfx + GFXOBJ_DID) : 0u;
            ReadFinalPose(part, record.pose);
            std::memcpy(&record.scale, reinterpret_cast<const void*>(part + PartScaleOffset), sizeof(AcVec3));
            std::memcpy(&record.translucency, reinterpret_cast<const void*>(part + PART_CUR_TRANSLUCENCY), sizeof(float));
            std::memcpy(&record.diffuse, reinterpret_cast<const void*>(part + PartDiffuseOffset), sizeof(float));
            std::memcpy(&record.luminosity, reinterpret_cast<const void*>(part + PartLuminosityOffset), sizeof(float));
            if (record.applied_gfx_id >> 24 != 1 || record.pose.cell_id == 0) return CaptureResult::Fault;

            record.first_texture = static_cast<uint16_t>(out.texture_count);
            if (surfaceGfx) {
                const uintptr_t defaults = U32(surfaceGfx + GFXOBJ_SURFACES);
                const uintptr_t surfaces = U32(part + PART_SURFACES);
                const uint32_t surfaceCount = U32(surfaceGfx + GFXOBJ_NUM_SURFACES);
                if (surfaceCount > MAX_SURFACES_PER_PART) return CaptureResult::Fault;
                if (defaults && surfaces && surfaces != defaults) {
                    for (uint32_t slot = 0; slot < surfaceCount; ++slot) {
                        const uintptr_t original = U32(defaults + slot * sizeof(uint32_t));
                        const uintptr_t current = U32(surfaces + slot * sizeof(uint32_t));
                        if (!original || !current || original == current) continue;
                        const uint32_t newTexture = U32(current + SURFACE_TEX_DID);
                        if (newTexture >> 24 != 5 || newTexture == U32(original + SURFACE_TEX_DID)) continue;
                        if (out.texture_count == AC_ORIGINAL_VIEW_MAX_ENTITY_TEXTURES) return CaptureResult::Capacity;
                        out.textures[out.texture_count++] = {slot, newTexture};
                    }
                }
            }
            record.texture_count = static_cast<uint16_t>(out.texture_count - record.first_texture);
            ++out.part_count;
        }
        return CaptureResult::Complete;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return CaptureResult::Fault; }
}

static bool IsIndoorRoom(uint32_t cellId) {
    const uint32_t local = cellId & 0xffffu;
    return local >= 0x100u && local < 0xfffeu;
}

template<typename RoomType, size_t Capacity>
static void CaptureRegisteredRooms(uintptr_t owner, uint32_t objectId,
    RoomType (&rooms)[Capacity], uint32_t& roomCount) {
    constexpr uintptr_t ShadowCountOffset = 148;
    constexpr uintptr_t ShadowsOffset = 152;
    constexpr uintptr_t ShadowStride = 24;
    constexpr uintptr_t ShadowCellOffset = 20;
    constexpr uintptr_t CellIdOffset = 40;
    const uint32_t first = roomCount;
    __try {
        const uint32_t count = U32(owner + ShadowCountOffset);
        const uintptr_t shadows = U32(owner + ShadowsOffset);
        if (!shadows || count > Capacity) return;
        for (uint32_t index = 0; index < count; ++index) {
            const uintptr_t cell = U32(shadows + index * ShadowStride + ShadowCellOffset);
            if (!cell) continue;
            const uint32_t id = U32(cell + CellIdOffset);
            if (!IsIndoorRoom(id)) continue;
            if (roomCount == Capacity) {
                roomCount = first;
                return;
            }
            rooms[roomCount++] = {objectId, id};
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        roomCount = first;
    }
}

static void CaptureActorRooms(uintptr_t owner, const AcObject& object, AcOriginalViewActorRoomFrame& out) {
    const uint32_t first = out.count;
    CaptureRegisteredRooms(owner, object.object_id, out.rooms, out.count);
    for (uint32_t index = first; index < out.count; ++index) {
        if (out.rooms[index].cell_id != object.cell_id) return;
    }
    out.count = first;
}
}

void AcBridge_GatherAnimationParts(const uintptr_t* owners, const AcObject* objects,
    uint32_t count, uint64_t frameIndex, AcAnimationPartFrame* out) {
    out->frame_index = frameIndex;
    out->object_count = count <= AC_BRIDGE_MAX_OBJECTS ? count : AC_BRIDGE_MAX_OBJECTS;
    out->pose_count = out->fault_count = out->overflow_count = 0;
    out->_reserved[0] = out->_reserved[1] = 0;
    AcAnimationPartPose poses[AC_ANIMATION_MAX_PARTS];
    for (uint32_t i = 0; i < out->object_count; ++i) {
        const AcObject& object = objects[i];
        AcAnimationPartRange range{};
        range.object_id = object.object_id;
        range.setup_id = object.setup_id;
        range.animation_id = object.playback_anim_id;
        range.playback_seq = object.playback_seq;
        // Inventory/parented objects without a world cell have local placement poses,
        // not world animation parts. Leave them unavailable without spending the budget.
        if (!(object.flags & AC_OBJ_VISIBLE)) {
            out->ranges[i] = range;
            continue;
        }
        const bool ok = AcAnimationPartCapture::Capture(owners[i], object, &range, poses);
        AcAnimationParts::Append(*out, i, range, poses, ok);
    }
}

void AcBridge_GatherOriginalViewEntities(const uintptr_t* owners, const AcObject* objects,
    uint32_t count, uint64_t frameIndex, uint32_t localPlayer, const AcAttachmentFrame& attachments,
    AcOriginalViewEntityFrame& out, AcOriginalViewActorRoomFrame& outActorRooms) {
    using namespace AcAnimationPartCapture;
    out.frame_index = frameIndex;
    out.part_count = out.texture_count = out.skipped_objects = out.faulted_objects = 0;
    out.door_room_count = out._reserved = 0;
    outActorRooms.count = outActorRooms._reserved = 0;
    constexpr uint32_t actors = AC_OBJ_IS_CREATURE | AC_OBJ_IS_PLAYER;
    const auto gather = [&](auto includesObject) {
        for (uint32_t index = 0; index < count; ++index) {
            const AcObject& object = objects[index];
            if (!(object.flags & AC_OBJ_VISIBLE) || (object.flags & AC_OBJ_NODRAW) ||
                !object.setup_id || !includesObject(object)) continue;
            const uint32_t firstPart = out.part_count;
            const uint32_t firstTexture = out.texture_count;
            const CaptureResult result = CaptureEntity(owners[index], object, out);
            if (result != CaptureResult::Complete) {
                out.part_count = firstPart;
                out.texture_count = firstTexture;
                if (result == CaptureResult::Fault) ++out.faulted_objects;
                else ++out.skipped_objects;
            } else if (out.part_count > firstPart) {
                if (object.flags & AC_OBJ_IS_DOOR) {
                    CaptureRegisteredRooms(owners[index], object.object_id, out.door_rooms, out.door_room_count);
                } else if ((object.flags & actors) && object.object_id != localPlayer && IsIndoorRoom(object.cell_id)) {
                    CaptureActorRooms(owners[index], object, outActorRooms);
                }
            }
        }
    };
    // Preserve actor and door capacity before adding held items and fixtures with live playback.
    // The landscape's merged Setup path already handles fixtures without playback.
    gather([=](const AcObject& object) { return (object.flags & actors) != 0; });
    gather([=](const AcObject& object) {
        return (object.flags & AC_OBJ_IS_DOOR) && !(object.flags & actors);
    });
    std::array<uint32_t, AC_ATTACHMENT_MAX_RECORDS> attachedIds{};
    const auto attachedEnd = std::transform(attachments.records, attachments.records + attachments.count,
        attachedIds.begin(), [](const AcObjectAttachment& attachment) { return attachment.object_id; });
    std::sort(attachedIds.begin(), attachedEnd);
    const auto isAttached = [&](uint32_t objectId) {
        return std::binary_search(attachedIds.begin(), attachedEnd, objectId);
    };
    gather([&](const AcObject& object) {
        if (object.flags & (actors | AC_OBJ_IS_DOOR)) {
            return false;
        }
        constexpr uint32_t fixture = AC_OBJ_SOLID | AC_OBJ_STATIC_PLACEMENT;
        return ((object.flags & fixture) == fixture && object.playback_anim_id != 0) ||
            isAttached(object.object_id);
    });
    // Loose items have no merged scenery placement. Their live parts supply both drawing and picking.
    gather([&](const AcObject& object) {
        return AcAnimationParts::IsPlacedOriginalViewItem(object) && !isAttached(object.object_id);
    });
}
