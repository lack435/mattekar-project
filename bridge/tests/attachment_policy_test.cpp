#include "../src/attachment_policy.h"
#include <assert.h>
#include <limits>

static AcObjectAttachment Wielded()
{
    AcObjectAttachment rec;
    rec.object_id = 0x80001B95u;
    rec.parent_id = 0x80001B94u;
    rec.parent_part = 7u;
    rec.location_id = 1u;
    rec.rotation.w = 0.7071068f; rec.rotation.x = 0.0f; rec.rotation.y = 0.7071068f; rec.rotation.z = 0.0f;
    rec.origin.x = 0.05f; rec.origin.y = -0.02f; rec.origin.z = 0.1f;
    return rec;
}

int main()
{
    // A live wielded weapon: unit quaternion, small offset from the hand part.
    const AcObjectAttachment wielded = Wielded();
    assert(AcAttachmentRecordValid(&wielded));

    // Identity frames (the object-frame fallback for part >= num_parts) are valid too.
    AcObjectAttachment identity = Wielded();
    identity.rotation.w = 1.0f; identity.rotation.y = 0.0f;
    identity.origin.x = identity.origin.y = identity.origin.z = 0.0f;
    identity.parent_part = 0xFFFFFFFFu;
    assert(AcAttachmentRecordValid(&identity));

    // Ownership must be a real, distinct pair.
    AcObjectAttachment noChild = Wielded(); noChild.object_id = 0u;
    assert(!AcAttachmentRecordValid(&noChild));
    AcObjectAttachment noParent = Wielded(); noParent.parent_id = 0u;
    assert(!AcAttachmentRecordValid(&noParent));
    AcObjectAttachment self = Wielded(); self.parent_id = self.object_id;
    assert(!AcAttachmentRecordValid(&self));

    // An unfinished or garbage Frame never reaches readers.
    AcObjectAttachment zeroQuat = Wielded();
    zeroQuat.rotation.w = zeroQuat.rotation.y = 0.0f;
    assert(!AcAttachmentRecordValid(&zeroQuat));
    AcObjectAttachment nanQuat = Wielded();
    nanQuat.rotation.x = std::numeric_limits<float>::quiet_NaN();
    assert(!AcAttachmentRecordValid(&nanQuat));
    AcObjectAttachment farOrigin = Wielded(); farOrigin.origin.z = 1000.0f;
    assert(!AcAttachmentRecordValid(&farOrigin));
    AcObjectAttachment infOrigin = Wielded();
    infOrigin.origin.x = std::numeric_limits<float>::infinity();
    assert(!AcAttachmentRecordValid(&infOrigin));
    assert(!AcAttachmentRecordValid(0));

    // Every CHILDLIST SArray must have grown to cover num_objects before the walk trusts it.
    assert(AcChildListCapacityCovers(2u, 4u, 4u, 4u, 4u));
    assert(AcChildListCapacityCovers(0u, 0u, 0u, 0u, 0u));
    assert(!AcChildListCapacityCovers(3u, 4u, 2u, 4u, 4u)); // frames still at the old capacity
    assert(!AcChildListCapacityCovers(5u, 4u, 4u, 4u, 4u));

    // Past the cap the local player's own children survive, whenever the walk reaches them (#4184).
    static AcAttachmentFrame frame;
    frame.count = 0;
    frame.flags = 0;
    uint32_t priority = 0;
    AcObjectAttachment other = Wielded();
    for (uint32_t i = 0; i < AC_ATTACHMENT_MAX_RECORDS; ++i) {
        other.object_id = 0x80010000u + i;
        AcAttachmentFramePush(&frame, &other, false, &priority);
    }
    assert(frame.count == AC_ATTACHMENT_MAX_RECORDS && frame.flags == 0u);
    AcObjectAttachment lance = Wielded();
    lance.object_id = 0x80000001u;
    lance.parent_id = 0x50000001u;
    AcAttachmentFramePush(&frame, &lance, true, &priority);
    AcObjectAttachment shield = lance;
    shield.object_id = 0x80000002u;
    AcAttachmentFramePush(&frame, &shield, true, &priority);
    other.object_id = 0x8001FFFFu;
    AcAttachmentFramePush(&frame, &other, false, &priority);
    assert(frame.count == AC_ATTACHMENT_MAX_RECORDS && (frame.flags & AC_ATTACHMENT_TRUNCATED) != 0u);
    assert(priority == 2u);
    assert(frame.records[0].object_id == 0x80000001u && frame.records[1].object_id == 0x80000002u);
    // The others keep their order; the last ones the walk reached gave way.
    for (uint32_t i = 2; i < frame.count; ++i) {
        assert(frame.records[i].object_id == 0x80010000u + (i - 2u));
    }

    // Below the cap a priority record shifts the others back, in order; nothing is lost.
    frame.count = 0;
    frame.flags = 0;
    priority = 0;
    other.object_id = 0x80020000u;
    AcAttachmentFramePush(&frame, &other, false, &priority);
    other.object_id = 0x80020001u;
    AcAttachmentFramePush(&frame, &other, false, &priority);
    AcAttachmentFramePush(&frame, &lance, true, &priority);
    assert(frame.count == 3u && frame.flags == 0u && priority == 1u);
    assert(frame.records[0].object_id == 0x80000001u && frame.records[1].object_id == 0x80020000u &&
        frame.records[2].object_id == 0x80020001u);
    // Only priority records: each lands at the front in order.
    frame.count = 0;
    priority = 0;
    AcAttachmentFramePush(&frame, &lance, true, &priority);
    AcAttachmentFramePush(&frame, &shield, true, &priority);
    assert(frame.count == 2u && frame.records[0].object_id == 0x80000001u && frame.records[1].object_id == 0x80000002u);
    return 0;
}
