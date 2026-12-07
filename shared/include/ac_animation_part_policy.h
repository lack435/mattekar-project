#pragma once
#include "ac_bridge_protocol.h"
#include <cmath>
#include <cstring>

namespace AcAnimationParts {
inline bool IsPlacedOriginalViewItem(const AcObject& object) {
    constexpr uint32_t placedItem = AC_OBJ_IS_ITEM | AC_OBJ_STATIC_PLACEMENT;
    return object.cell_id != 0 &&
        (object.flags & (placedItem | AC_OBJ_IS_MISSILE)) == placedItem;
}

inline bool ValidPose(const AcAnimationPartPose& pose) {
    const AcQuat& q = pose.rotation;
    const float norm = q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z;
    return pose.cell_id != 0 && std::isfinite(norm) && norm > 0.5f && norm < 1.5f
        && std::isfinite(pose.origin.x) && std::isfinite(pose.origin.y)
        && std::isfinite(pose.origin.z);
}

// Commit an object's complete suffix atomically into the bounded scratch frame. Failed
// reads or capacity exhaustion publish no poses for that object and never clear a hold.
inline void Append(AcAnimationPartFrame& frame, uint32_t index,
    AcAnimationPartRange range, const AcAnimationPartPose* poses, bool readOk) {
    if (index >= AC_BRIDGE_MAX_OBJECTS) return;
    range.pose_offset = frame.pose_count;
    const uint32_t mode = range.flags & AC_ANIMATION_PART_HELD;
    range.flags = AC_ANIMATION_PART_FAULT;
    const bool boundsOk = range.live_parts <= AC_ANIMATION_MAX_PARTS
        && range.first_part <= range.live_parts && (!mode || range.first_part == 0);
    const uint32_t count = boundsOk ? range.live_parts - range.first_part : 0;
    bool valid = readOk && boundsOk && (count == 0 || poses != nullptr);
    for (uint32_t i = 0; valid && i < count; ++i) valid = ValidPose(poses[i]);
    if (!valid) {
        ++frame.fault_count;
    } else if (frame.pose_count > AC_ANIMATION_MAX_POSES
        || count > AC_ANIMATION_MAX_POSES - frame.pose_count) {
        range.flags = AC_ANIMATION_PART_OVERFLOW;
        ++frame.overflow_count;
    } else {
        if (count != 0) std::memcpy(frame.poses + frame.pose_count, poses, count * sizeof(*poses));
        frame.pose_count += count;
        range.flags = AC_ANIMATION_PART_COMPLETE | mode;
    }
    frame.ranges[index] = range;
}
}
