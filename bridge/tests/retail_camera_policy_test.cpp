#include <cassert>
#include <cmath>
#include <cstdint>

#include "ac_bridge_protocol.h"
#include "retail_camera_policy.h"

static AcRetailCameraRequest Pose(uint32_t CellId, float X, float Y, float Z) {
    AcRetailCameraRequest Request{};
    Request.flags = AC_RETAIL_CAMERA_ENABLED;
    Request.objcell_id = CellId;
    Request.origin[0] = X;
    Request.origin[1] = Y;
    Request.origin[2] = Z;
    Request.rotation[0] = 0.6914f;  // the chase camera the spike read live
    Request.rotation[1] = -0.1015f;
    Request.rotation[2] = 0.1039f;
    Request.rotation[3] = -0.7078f;
    Request.vertical_fov = 0.92f;
    return Request;
}

static bool Near(float A, float B) {
    return std::fabs(A - B) < 1e-4f;
}

int main() {
    // The spike's two live poses: the start cell and 30 m back in the next landblock.
    assert(AcRetailCamera_LandcellIndex(1.21f, 123.29f) == 6u);
    assert(AcRetailCamera_LandcellIndex(163.21f, 123.29f) == 0x36u);
    assert(AcRetailCamera_IsValidPose(Pose(0xAAB40006u, 1.21f, 123.29f, 70.67f)));
    assert(AcRetailCamera_IsValidPose(Pose(0xA9B40036u, 163.21f, 123.29f, 73.67f)));

    // An EnvCell, a cell that disagrees with its origin, an origin off the landblock, garbage.
    assert(!AcRetailCamera_IsValidPose(Pose(0xAAB40106u, 1.21f, 123.29f, 70.0f)));
    assert(!AcRetailCamera_IsValidPose(Pose(0xAAB40007u, 1.21f, 123.29f, 70.0f)));
    assert(!AcRetailCamera_IsValidPose(Pose(0xAAB40006u, 192.0f, 123.29f, 70.0f)));
    assert(!AcRetailCamera_IsValidPose(Pose(0xAAB40006u, -0.5f, 123.29f, 70.0f)));
    assert(!AcRetailCamera_IsValidPose(Pose(0xAAB40006u, 1.21f, 123.29f, NAN)));
    AcRetailCameraRequest Request = Pose(0xAAB40006u, 1.21f, 123.29f, 70.0f);
    Request.rotation[0] = 3.0f;  // not a rotation
    assert(!AcRetailCamera_IsValidPose(Request));
    Request = Pose(0xAAB40006u, 1.21f, 123.29f, 70.0f);
    Request.vertical_fov = 0.0f;  // keep the client's FOV
    assert(AcRetailCamera_IsValidPose(Request));
    Request.vertical_fov = 3.2f;  // past what Render::SetFOVRad takes
    assert(!AcRetailCamera_IsValidPose(Request));

    // UE's heartbeat: fresh up to the limit, stale past it, across GetTickCount's wrap.
    assert(!AcRetailCamera_IsStale(1000u, 1000u - AC_RETAIL_CAMERA_STALE_MS));
    assert(AcRetailCamera_IsStale(1000u, 1000u - AC_RETAIL_CAMERA_STALE_MS - 1u));
    assert(!AcRetailCamera_IsStale(100u, 0xFFFFFF00u));

    // Frame::cache: the identity, and a 90 degree turn about +Z (w = x... = sqrt(1/2) pattern).
    float Matrix[9];
    const float Identity[4] = {1.0f, 0.0f, 0.0f, 0.0f};
    AcRetailCamera_FrameMatrix(Identity, Matrix);
    assert(Near(Matrix[0], 1.0f) && Near(Matrix[4], 1.0f) && Near(Matrix[8], 1.0f));
    assert(Near(Matrix[1], 0.0f) && Near(Matrix[3], 0.0f) && Near(Matrix[6], 0.0f));
    const float Half = std::sqrt(0.5f);
    const float Yaw90[4] = {Half, 0.0f, 0.0f, Half};
    AcRetailCamera_FrameMatrix(Yaw90, Matrix);
    // Local +X goes to world +Y and local +Y to world -X (rows are the local axes in world).
    assert(Near(Matrix[0], 0.0f) && Near(Matrix[1], 1.0f) && Near(Matrix[2], 0.0f));
    assert(Near(Matrix[3], -1.0f) && Near(Matrix[4], 0.0f) && Near(Matrix[5], 0.0f));

    float Normalized[4];
    const float Long[4] = {2.0f, 0.0f, 0.0f, 0.0f};
    AcRetailCamera_Normalize(Long, Normalized);
    assert(Near(Normalized[0], 1.0f));

    // The live measurement: pi/2 at aspect 1.806 projected 52.749 deg; the inverse returns it.
    float GameFov = 0.0f;
    assert(AcRetailCamera_GameFov(52.749f * 3.14159265f / 180.0f, 1.806208849f, &GameFov));
    assert(std::fabs(GameFov - 1.5707964f) < 1e-4f);
    assert(!AcRetailCamera_GameFov(0.9f, 0.0f, &GameFov));

    // The decision: no live request is idle; a live one is refused for the first reason.
    assert(AcRetailCamera_Decide(true, true, true, false, false, true) == AC_RETAIL_CAMERA_STATE_HOLDING);
    assert(AcRetailCamera_Decide(true, true, false, false, false, true) == AC_RETAIL_CAMERA_STATE_IDLE);
    assert(AcRetailCamera_Decide(true, true, true, true, false, true) == AC_RETAIL_CAMERA_STATE_IDLE);
    assert(AcRetailCamera_Decide(false, true, true, false, false, true) == AC_RETAIL_CAMERA_STATE_UNAVAILABLE);
    assert(AcRetailCamera_Decide(true, false, true, false, false, true) == AC_RETAIL_CAMERA_STATE_IDLE);
    assert(AcRetailCamera_Decide(true, true, true, false, true, true) == AC_RETAIL_CAMERA_STATE_REFUSED_INDOOR);
    assert(AcRetailCamera_Decide(true, true, true, false, false, false) == AC_RETAIL_CAMERA_STATE_REFUSED_POSE);

    // A pose UE placed in the landblock south of a dungeon's own (its cells sit at negative y) is
    // the same point in the dungeon landblock's terms: 0x7F03 y 163.5 is 0x7F04 y -28.5.
    float Origin[3] = {12.3f, 163.5f, 1.5f};
    AcRetailCamera_ShiftToLandblock(0x7F030038u, 0x7F0401ADu, Origin);
    assert(Near(Origin[0], 12.3f) && Near(Origin[1], -28.5f) && Near(Origin[2], 1.5f));
    float Across[3] = {5.0f, 5.0f, 0.0f};
    AcRetailCamera_ShiftToLandblock(0xA9B40001u, 0xA8B40100u, Across);
    assert(Near(Across[0], 197.0f) && Near(Across[1], 5.0f));
    return 0;
}
