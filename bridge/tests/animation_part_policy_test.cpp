#include "../../shared/include/ac_animation_part_policy.h"
#include <cassert>
#include <limits>
#include <memory>

static void TestLooseOriginalViewItem() {
    AcObject arrow{};
    arrow.cell_id = 0xDA55001D;
    arrow.flags = AC_OBJ_IS_ITEM | AC_OBJ_VISIBLE | AC_OBJ_STATIC_PLACEMENT;
    assert(AcAnimationParts::IsPlacedOriginalViewItem(arrow));

    AcObject missile = arrow;
    missile.flags |= AC_OBJ_IS_MISSILE;
    assert(!AcAnimationParts::IsPlacedOriginalViewItem(missile));
    AcObject inPack = arrow;
    inPack.cell_id = 0;
    assert(!AcAnimationParts::IsPlacedOriginalViewItem(inPack));
    AcObject scenery = arrow;
    scenery.flags = AC_OBJ_VISIBLE | AC_OBJ_STATIC_PLACEMENT | AC_OBJ_SOLID;
    assert(!AcAnimationParts::IsPlacedOriginalViewItem(scenery));
}

int main() {
    TestLooseOriginalViewItem();
    auto frame = std::make_unique<AcAnimationPartFrame>();
    AcAnimationPartPose poses[AC_ANIMATION_MAX_PARTS]{};
    for (auto& pose : poses) {
        pose.cell_id = 0xA9B40001;
        pose.rotation.w = 1.0f;
        pose.origin = {1, 2, 3};
    }
    AcAnimationPartRange range{};
    range.object_id = 42;
    range.setup_id = 0x0200004E;
    range.live_parts = 34;
    range.first_part = 26;
    AcAnimationParts::Append(*frame, 0, range, poses, true);
    assert(frame->pose_count == 8 && frame->ranges[0].flags == AC_ANIMATION_PART_COMPLETE);
    assert(frame->ranges[0].first_part == 26 && frame->poses[7].origin.z == 3);

    // A full node clears the suffix explicitly; it costs no pose storage.
    range.first_part = 34;
    AcAnimationParts::Append(*frame, 1, range, nullptr, true);
    assert(frame->pose_count == 8 && frame->ranges[1].flags == AC_ANIMATION_PART_COMPLETE);
    assert(frame->ranges[1].first_part == frame->ranges[1].live_parts);

    // Held/invalid nodes can preserve the actual final pose of every part.
    range.flags = AC_ANIMATION_PART_HELD;
    range.first_part = 0;
    AcAnimationParts::Append(*frame, 2, range, poses, true);
    assert(frame->pose_count == 42 && frame->ranges[2].flags == 3);
    const uint32_t before = frame->pose_count;
    poses[33].origin.x = std::numeric_limits<float>::quiet_NaN();
    AcAnimationParts::Append(*frame, 3, range, poses, true);
    assert(frame->pose_count == before && frame->ranges[3].flags == AC_ANIMATION_PART_FAULT);
    poses[33].origin.x = 1;
    AcAnimationParts::Append(*frame, 3, range, poses, false);
    assert(frame->pose_count == before && frame->fault_count == 2);
    range.first_part = 35;
    AcAnimationParts::Append(*frame, 3, range, poses, true);
    assert(frame->pose_count == before && frame->fault_count == 3);
    range.first_part = 0;
    range.live_parts = AC_ANIMATION_MAX_PARTS + 1;
    AcAnimationParts::Append(*frame, 3, range, poses, true);
    assert(frame->pose_count == before && frame->fault_count == 4);

    range.live_parts = 34;
    frame->pose_count = AC_ANIMATION_MAX_POSES - 33;
    AcAnimationParts::Append(*frame, 3, range, poses, true);
    assert(frame->pose_count == AC_ANIMATION_MAX_POSES - 33);
    assert(frame->ranges[3].flags == AC_ANIMATION_PART_OVERFLOW && frame->overflow_count == 1);
    frame->pose_count = AC_ANIMATION_MAX_POSES - 34;
    AcAnimationParts::Append(*frame, 3, range, poses, true);
    assert(frame->pose_count == AC_ANIMATION_MAX_POSES && frame->ranges[3].flags == 3);
    return 0;
}
