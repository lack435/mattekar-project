// v134 (#2345 S2): the play-script-type ring -- the QUEUED filter, the store-then-bump publish and
// the bounded capture.
#include <cassert>
#include <cstring>

#include "script_type_ring.h"

using namespace AcScriptTypeRing;

static AcScriptTypeEvent Script(uint32_t objectId, uint32_t type, float speed, uint32_t ms) {
    AcScriptTypeEvent event{};
    event.object_id = objectId;
    event.script_type = type;
    event.speed = speed;
    event.client_ms = ms;
    return event;
}

static Capture g_capture;
static AcScriptTypeEvents g_ring;

int main() {
    // A QUEUED return (the object not yet known) is replayed later and recorded then; a processed one
    // is recorded; a script on no object never is.
    assert(!ShouldRecord(NETBLOB_QUEUED, 0x80000206u));
    assert(ShouldRecord(1u, 0x80000206u));
    assert(ShouldRecord(0u, 0x80000206u));
    assert(!ShouldRecord(1u, 0u));

    // Fire Vulnerability Other I then VI on one drudge: published oldest first, each slot stored before
    // the seq that publishes it moves (the barrier runs between them).
    std::memset(&g_ring, 0, sizeof(g_ring));
    g_capture.Add(Script(0x80000206u, 44u, 0.05f, 1000u));
    g_capture.Add(Script(0x80000206u, 44u, 1.0f, 1004u));
    uint32_t barriers = 0;
    g_capture.PublishInto(g_ring, [&barriers]() {
        // The slot this bump will publish is already in place.
        assert(g_ring.events[g_ring.seq % AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS].client_ms != 0u);
        ++barriers;
    });
    assert(barriers == 2u && g_ring.seq == 2u && g_capture.Count() == 0u);
    assert(g_ring.events[0].script_type == 44u && g_ring.events[0].speed == 0.05f);
    assert(g_ring.events[1].speed == 1.0f && g_ring.events[1].client_ms == 1004u);

    // The shared ring wraps by seq: event i lives at i % MAX.
    for (uint32_t index = 0; index < AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS; ++index) {
        g_capture.Add(Script(0x80000300u + index, 56u, 0.2f, 2000u + index));
    }
    g_capture.PublishInto(g_ring, []() {});
    assert(g_ring.seq == 2u + AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS);
    assert(g_ring.events[1].object_id == 0x80000300u + AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS - 1u);
    assert(g_ring.events[2].object_id == 0x80000300u);

    // A burst past the capture's capacity keeps the newest and counts the loss.
    for (uint32_t index = 0; index < Capture::CAPACITY + 3u; ++index) {
        g_capture.Add(Script(0x80000400u + index, 146u, 1.0f, 3000u + index));
    }
    assert(g_capture.Count() == Capture::CAPACITY && g_capture.Dropped() == 3u);
    const uint32_t before = g_ring.seq;
    g_capture.PublishInto(g_ring, []() {});
    assert(g_ring.events[before % AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS].object_id == 0x80000403u);

    // Clear forgets what was not published.
    g_capture.Add(Script(0x80000500u, 6u, 1.0f, 4000u));
    g_capture.Clear();
    const uint32_t after = g_ring.seq;
    g_capture.PublishInto(g_ring, []() {});
    assert(g_ring.seq == after);
    return 0;
}
