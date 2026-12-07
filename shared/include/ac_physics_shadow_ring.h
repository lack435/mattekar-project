#pragma once

#include "ac_message_ring.h"

// The diagnostic ring reuses the record transport, with its own name and payload
// version. The raw message mapping and its readers keep their own stream.
#define AC_PHYSICS_SHADOW_SHMEM_NAME       "Global\\AC1Bridge.PhysicsShadow.v4"
#define AC_PHYSICS_SHADOW_SHMEM_NAME_LOCAL "Local\\AC1Bridge.PhysicsShadow.v4"
#define AC_PHYSICS_SHADOW_READER_MUTEX_SUFFIX ".Reader"
#define AC_PHYSICS_SHADOW_LEASE_MS 5000u
#define AC_PHYSICS_SHADOW_LEASE_WORD 0u // index in this ring header's reserved array
#define AC_PHYSICS_SHADOW_STARTUP_REQUEST_WORD 1u // unique nonzero request for the reader lease
#define AC_PHYSICS_SHADOW_FRAME_RECORD 3u
#define AC_PHYSICS_SHADOW_INPUT_RECORD 4u
#define AC_PHYSICS_SHADOW_WORLD_TICK_RECORD 5u
#define AC_PHYSICS_SHADOW_OBJECT_TICK_RECORD 6u
#define AC_PHYSICS_SHADOW_ACTIVATION_RECORD 7u
#define AC_PHYSICS_SHADOW_STARTUP_RECORD 8u
#define AC_PHYSICS_SHADOW_CAPTURE_VERSION 4u

enum AcPhysicsShadowTickFlags {
    AC_PHYSICS_SHADOW_TICK_STATIC = 1u << 0
};

enum AcPhysicsShadowActivationFlags {
    AC_PHYSICS_SHADOW_ENTERED_WORLD = 1u << 0
};

typedef struct AcPhysicsShadowTimingStamp {
    uint64_t world_tick;
    uint32_t message_epoch;
    uint32_t message_sequence;
} AcPhysicsShadowTimingStamp;

typedef struct AcPhysicsShadowObjectTick {
    AcPhysicsShadowTimingStamp stamp;
    double previous_update_time;
    uint32_t object_id;
    uint32_t flags;
} AcPhysicsShadowObjectTick;

typedef struct AcPhysicsShadowActivation {
    AcPhysicsShadowTimingStamp stamp;
    double update_time;
    double playback_frame;
    uint32_t object_id;
    uint32_t playback_animation_id;
    float playback_framerate;
    int32_t playback_low_frame;
    int32_t playback_high_frame;
    uint32_t playback_flags;
    uint32_t activation_flags;
    uint32_t reserved;
} AcPhysicsShadowActivation;

enum AcPhysicsShadowInputKind {
    AC_PHYSICS_SHADOW_SET_MOTION = 1,
    AC_PHYSICS_SHADOW_SET_HEADING = 2,
    AC_PHYSICS_SHADOW_HOLD_RUN = 3,
    AC_PHYSICS_SHADOW_JUMP = 4
};

enum AcPhysicsShadowObjectFlags {
    AC_PHYSICS_SHADOW_CONTACT = 1u << 0,
    AC_PHYSICS_SHADOW_WALKABLE = 1u << 1,
    AC_PHYSICS_SHADOW_PARENTED = 1u << 2,
    AC_PHYSICS_SHADOW_RESOLVED_CELL = 1u << 3,
    AC_PHYSICS_SHADOW_WATER_CONTACT = 1u << 4
};

typedef struct AcPhysicsShadowInput {
    uint32_t player_id;
    uint32_t kind;
    uint32_t command;
    uint32_t down;
    float heading;
    uint32_t message_epoch;
    uint32_t message_sequence;
} AcPhysicsShadowInput;

typedef struct AcPhysicsShadowFrameStamp {
    double client_time;
    uint32_t message_epoch;
    uint32_t message_sequence;
    uint32_t message_drops;
    uint32_t startup_request;
    uint64_t world_tick;
} AcPhysicsShadowFrameStamp;

typedef struct AcPhysicsShadowFrameBatch {
    uint64_t frame_index;
    uint32_t player_id;
    uint32_t frame_flags;
    uint32_t message_epoch;
    uint32_t message_sequence;
    uint32_t message_drops;
    uint32_t object_count;
    uint32_t first_row;
    uint32_t row_count;
} AcPhysicsShadowFrameBatch;

typedef struct AcPhysicsShadowObject {
    double playback_frame;
    uint32_t object_id;
    uint32_t cell_id;
    float x, y, z;
    uint32_t object_flags;
    uint32_t description_flags;
    uint32_t state_flags;
    uint32_t contact_cell_id;
    float contact_x, contact_y, contact_z, contact_distance;
    uint32_t motion_state;
    uint32_t motion_auxiliary;
    uint32_t playback_animation_id;
    uint32_t playback_flags;
    uint32_t reserved;
} AcPhysicsShadowObject;

// The first complete in-world publication for a capture supplies initial runtime state.
// Subsequent publications retain the ordinary object layout.
typedef struct AcPhysicsShadowStartupBatch {
    AcPhysicsShadowFrameBatch frame;
    uint64_t world_tick;
} AcPhysicsShadowStartupBatch;

typedef struct AcPhysicsShadowStartupObject {
    AcPhysicsShadowObject object;
    double update_time;
    float playback_framerate;
    int32_t playback_low_frame;
    int32_t playback_high_frame;
    uint32_t reserved;
} AcPhysicsShadowStartupObject;

enum AcPhysicsShadowTargetClockFlags {
    AC_PHYSICS_SHADOW_TARGET_CLOCK_PRESENT = 1u << 0
};

typedef struct AcPhysicsShadowStartupObjectV4 {
    AcPhysicsShadowStartupObject v3;
    double target_last_check_time;
    uint32_t target_clock_flags;
    uint32_t reserved;
} AcPhysicsShadowStartupObjectV4;

#ifdef __cplusplus
static_assert(sizeof(AcPhysicsShadowInput) == 28, "shadow input ABI");
static_assert(sizeof(AcPhysicsShadowFrameBatch) == 40, "shadow batch ABI");
static_assert(sizeof(AcPhysicsShadowObject) == 80, "shadow object ABI");
static_assert(sizeof(AcPhysicsShadowTimingStamp) == 16, "shadow timing stamp ABI");
static_assert(sizeof(AcPhysicsShadowObjectTick) == 32, "shadow object tick ABI");
static_assert(sizeof(AcPhysicsShadowActivation) == 64, "shadow activation ABI");
static_assert(sizeof(AcPhysicsShadowStartupBatch) == 48, "shadow startup batch ABI");
static_assert(sizeof(AcPhysicsShadowStartupObject) == 104, "shadow startup object ABI");
static_assert(offsetof(AcPhysicsShadowStartupObjectV4, target_last_check_time) == 104, "shadow v4 preserves v3 row prefix");
static_assert(sizeof(AcPhysicsShadowStartupObjectV4) == 120, "shadow v4 startup object ABI");
#endif
