#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>
#include "ac_bridge_protocol.h"

// Validation for one CHILDLIST record before it enters the published AcAttachmentFrame
// (protocol v95, issue #1504). The walk reads live client memory: a child mid-construction
// or a stale list slot can carry an unfinished Frame, so a record that fails these checks is
// dropped for the frame rather than published. Readers then keep the client-derived world
// transform for that child (normal mirroring), which is the safe presentation.
//
//   * object and parent ids are nonzero and distinct
//   * every scalar is finite
//   * the quaternion is normalized within a generous tolerance (the client stores unit
//     quaternions; Frame_operator copies them verbatim)
//   * the origin is a plausible bone-relative offset (meters); a wielded item sits within a
//     few meters of its part, so 100 m rejects garbage without touching any real placement
// CHILDLIST::add_child grows all four SArrays before it bumps num_objects, so a coherent list
// has every capacity >= num_objects. A list read mid-update (or a stale count) can fail this and
// must not be walked: reading past one array yields plausible garbage rather than a fault.
static inline bool AcChildListCapacityCovers(uint32_t numObjects, uint32_t objectsCap,
    uint32_t framesCap, uint32_t partsCap, uint32_t locationsCap)
{
    return objectsCap >= numObjects && framesCap >= numObjects &&
        partsCap >= numObjects && locationsCap >= numObjects;
}

// Append one validated record to the frame being gathered (issue #4184). The walk visits objects in
// hash order, so past AC_ATTACHMENT_MAX_RECORDS an arbitrary record is lost; the writer keeps the local
// player's own children (priority) instead, since the player's wielded items are the ones in view. They
// sit at the front: a priority record shifts the others back one (keeping their order, which readers
// that take a wielder's first child see), and at the cap the last other record is dropped for it.
// *priorityCount counts the front records; zero it with count.
static inline void AcAttachmentFramePush(AcAttachmentFrame* frame, const AcObjectAttachment* rec,
    bool priority, uint32_t* priorityCount)
{
    if (priority && *priorityCount < AC_ATTACHMENT_MAX_RECORDS) {
        uint32_t kept = frame->count;
        if (kept == AC_ATTACHMENT_MAX_RECORDS) {
            kept = AC_ATTACHMENT_MAX_RECORDS - 1u;
            frame->flags |= AC_ATTACHMENT_TRUNCATED;
        }
        memmove(&frame->records[*priorityCount + 1u], &frame->records[*priorityCount],
            (kept - *priorityCount) * sizeof(AcObjectAttachment));
        frame->records[(*priorityCount)++] = *rec;
        frame->count = kept + 1u;
        return;
    }
    if (frame->count < AC_ATTACHMENT_MAX_RECORDS) {
        frame->records[frame->count++] = *rec;
    } else {
        frame->flags |= AC_ATTACHMENT_TRUNCATED;
    }
}

static inline bool AcAttachmentRecordValid(const AcObjectAttachment* rec)
{
    if (rec == 0 || rec->object_id == 0u || rec->parent_id == 0u ||
        rec->object_id == rec->parent_id) return false;
    const float q[4] = { rec->rotation.w, rec->rotation.x, rec->rotation.y, rec->rotation.z };
    const float o[3] = { rec->origin.x, rec->origin.y, rec->origin.z };
    float norm = 0.0f;
    for (int i = 0; i < 4; ++i) {
        if (!(fabsf(q[i]) <= 2.0f)) return false; // NaN, inf, or nonsense
        norm += q[i] * q[i];
    }
    if (norm < 0.9f || norm > 1.1f) return false;
    for (int i = 0; i < 3; ++i) {
        if (!(fabsf(o[i]) <= 100.0f)) return false;
    }
    return true;
}
