// retail_camera_policy.h -- the rules of the v142 retail camera override (#2892 P3), kept free of
// client memory so bridge/tests can run them. bridge/src/retail_camera.cpp applies them.
#pragma once

#include <math.h>
#include <stdint.h>

#include "ac_bridge_protocol.h"

// The landblock-local extent and the 24 m landcells an outdoor cell id indexes (column-major,
// 8 per side, 1-based): re/offsets/camera.md "Viewer pose override".
#define AC_RETAIL_CAMERA_LANDBLOCK_METRES 192.0f
#define AC_RETAIL_CAMERA_LANDCELL_METRES 24.0f
// Far above any terrain or flight a shot would ask for; it only rejects garbage.
#define AC_RETAIL_CAMERA_MAX_HEIGHT_METRES 10000.0f

static inline bool AcRetailCamera_IsFinite(float Value) {
    return isfinite(Value) != 0;
}

static inline bool AcRetailCamera_IsOutdoorCell(uint32_t CellId) {
    const uint32_t Index = CellId & 0xFFFFu;
    return Index >= 1u && Index <= 64u;
}

static inline uint32_t AcRetailCamera_LandcellIndex(float X, float Y) {
    return static_cast<uint32_t>(floorf(X / AC_RETAIL_CAMERA_LANDCELL_METRES)) * 8u +
        static_cast<uint32_t>(floorf(Y / AC_RETAIL_CAMERA_LANDCELL_METRES)) + 1u;
}

// An outdoor landcell whose index agrees with its origin, a finite height, a quaternion that is a
// rotation give or take rounding, and either no FOV (keep the client's) or one the retail
// projection takes (Render::SetFOVRad accepts 0 < fov < pi).
static inline bool AcRetailCamera_IsValidPose(const AcRetailCameraRequest& Request) {
    const float X = Request.origin[0];
    const float Y = Request.origin[1];
    const float Z = Request.origin[2];
    if (!AcRetailCamera_IsOutdoorCell(Request.objcell_id) || !AcRetailCamera_IsFinite(X) ||
        !AcRetailCamera_IsFinite(Y) || !AcRetailCamera_IsFinite(Z)) {
        return false;
    }
    if (X < 0.0f || X >= AC_RETAIL_CAMERA_LANDBLOCK_METRES || Y < 0.0f ||
        Y >= AC_RETAIL_CAMERA_LANDBLOCK_METRES || fabsf(Z) > AC_RETAIL_CAMERA_MAX_HEIGHT_METRES) {
        return false;
    }
    if (AcRetailCamera_LandcellIndex(X, Y) != (Request.objcell_id & 0xFFFFu)) {
        return false;
    }
    float NormSquared = 0.0f;
    for (int Index = 0; Index < 4; ++Index) {
        if (!AcRetailCamera_IsFinite(Request.rotation[Index])) {
            return false;
        }
        NormSquared += Request.rotation[Index] * Request.rotation[Index];
    }
    if (NormSquared < 0.81f || NormSquared > 1.21f) {
        return false;
    }
    const float Fov = Request.vertical_fov;
    return Fov == 0.0f || (AcRetailCamera_IsFinite(Fov) && Fov > 0.0f && Fov < 3.1415926f);
}

// The request stops counting once its seq has not moved for AC_RETAIL_CAMERA_STALE_MS (UE
// republishes every tick while it wants the override). Wraps with GetTickCount.
static inline bool AcRetailCamera_IsStale(uint32_t NowMs, uint32_t LastChangeMs) {
    return static_cast<uint32_t>(NowMs - LastChangeMs) > AC_RETAIL_CAMERA_STALE_MS;
}

static inline void AcRetailCamera_Normalize(const float In[4], float Out[4]) {
    const float Norm = sqrtf(In[0] * In[0] + In[1] * In[1] + In[2] * In[2] + In[3] * In[3]);
    for (int Index = 0; Index < 4; ++Index) {
        Out[Index] = In[Index] / Norm;
    }
}

// Frame::cache (0x535B30), verbatim: the local-to-global matrix a Frame carries beside its
// quaternion (w, x, y, z). set_viewer copies both, so they must agree.
static inline void AcRetailCamera_FrameMatrix(const float Q[4], float Out[9]) {
    const float W = Q[0], X = Q[1], Y = Q[2], Z = Q[3];
    const float X2 = X + X, Y2 = Y + Y, Z2 = Z + Z;
    const float WX = W * X2, WY = W * Y2, WZ = W * Z2;
    const float XY = X * Y2, XZ = X * Z2, YY = Y * Y2, YZ = Y * Z2, ZZ = Z * Z2;
    const float XX = 1.0f - X * X2;
    Out[0] = 1.0f - YY - ZZ;
    Out[1] = XY + WZ;
    Out[2] = XZ - WY;
    Out[3] = XY - WZ;
    Out[4] = XX - ZZ;
    Out[5] = YZ + WX;
    Out[6] = XZ + WY;
    Out[7] = YZ - WX;
    Out[8] = XX - YY;
}

// SmartBox::RenderNormalMode sets the scene projection's vertical FOV to
// m_fGameFOV / (RenderDevice.m_ViewportAspectRatio - 0.1) every frame, so a vertical FOV is
// that times (aspect - 0.1). False for an aspect the client could not have.
static inline bool AcRetailCamera_GameFov(float VerticalFov, float Aspect, float* OutGameFov) {
    if (!AcRetailCamera_IsFinite(Aspect) || Aspect < 0.5f || Aspect > 8.0f) {
        return false;
    }
    *OutGameFov = VerticalFov * (Aspect - 0.1f);
    return true;
}

// An origin local to FromCell's landblock, re-expressed local to ToCell's (a dungeon's cells can sit
// outside 0-192 m of their own landblock, so the target need not be inside 0-192 m).
static inline void AcRetailCamera_ShiftToLandblock(uint32_t FromCell, uint32_t ToCell, float Origin[3]) {
    const int DeltaX = static_cast<int>(FromCell >> 24) - static_cast<int>(ToCell >> 24);
    const int DeltaY = static_cast<int>((FromCell >> 16) & 0xFFu) - static_cast<int>((ToCell >> 16) & 0xFFu);
    Origin[0] += static_cast<float>(DeltaX) * AC_RETAIL_CAMERA_LANDBLOCK_METRES;
    Origin[1] += static_cast<float>(DeltaY) * AC_RETAIL_CAMERA_LANDBLOCK_METRES;
}

// The state for this frame: no live request is IDLE whatever else holds; a live one is refused
// for the first reason that applies (indoors only when the bridge lacks its update_viewer hook).
static inline uint32_t AcRetailCamera_Decide(bool bHookInstalled, bool bInWorld, bool bEnabled,
                                             bool bStale, bool bIndoorUnsupported, bool bPoseValid) {
    if (!bInWorld || !bEnabled || bStale) {
        return AC_RETAIL_CAMERA_STATE_IDLE;
    }
    if (!bHookInstalled) {
        return AC_RETAIL_CAMERA_STATE_UNAVAILABLE;
    }
    if (bIndoorUnsupported) {
        return AC_RETAIL_CAMERA_STATE_REFUSED_INDOOR;
    }
    if (!bPoseValid) {
        return AC_RETAIL_CAMERA_STATE_REFUSED_POSE;
    }
    return AC_RETAIL_CAMERA_STATE_HOLDING;
}
