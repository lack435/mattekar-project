#include "../../shared/include/ac_solid_fixture.h"
#include <assert.h>

int main()
{
    // What stands still and is not passed through stops the camera: a Lifestone (0x410) and a
    // BSP wall (0x10008), as read from the live client.
    assert(AcIsSolidFixture(0x410u));
    assert(AcIsSolidFixture(0x10008u));

    // Movers never do: the player (0x400408) and a creature (0x600418) carry EDGE_SLIDE, an
    // NPC placed statically in its landblock too.
    assert(!AcIsSolidFixture(0x400408u));
    assert(!AcIsSolidFixture(0x600418u));

    // Nor does what is passed through: a portal or an open door is ETHEREAL.
    assert(!AcIsSolidFixture(0x410u | 0x4u));

    // Nor a missile (#4742). A spell's projectile in flight is REPORT_COLLISIONS | MISSILE |
    // ALIGN_PATH | PATH_CLIPPED | LIGHTING_ON | SCRIPTED_COLLISION | INELASTIC: no EDGE_SLIDE and
    // not ETHEREAL, so only the MISSILE bit tells it from a fixture.
    assert(!AcIsSolidFixture(0x8u | 0x40u | 0x100u | 0x200u | 0x800u | 0x8000u | 0x20000u));
    // An arrow falls as it flies (GRAVITY): a missile all the same.
    assert(!AcIsSolidFixture(0x8u | 0x40u | 0x100u | 0x200u | 0x400u));

    // And a missile says it is one (v169), so a reader can keep it out of what lies loose to pick up now that
    // SOLID no longer does. The two flags never go together; a mover and an ethereal object are neither.
    assert(AcFixtureFlags(0x8u | 0x40u | 0x100u | 0x200u | 0x400u, false) == AC_OBJ_IS_MISSILE);
    assert(AcFixtureFlags(0x410u, false) == AC_OBJ_SOLID);
    assert(AcFixtureFlags(0x400408u, false) == 0u);
    assert(AcFixtureFlags(0x410u | 0x4u, false) == 0u);

    // An item (v170, #4883) is what could be picked up: it has an item type, is not a creature and is not
    // stuck. A sword (TYPE_MELEE_WEAPON 0x1), a pack (TYPE_CONTAINER 0x200), coins (TYPE_MONEY 0x40).
    assert(AcIsItem(0x1u, 0u));
    assert(AcIsItem(0x200u, 0u));
    assert(AcIsItem(0x40u, 0x10u));
    // Not a creature (TYPE_CREATURE 0x10), whatever else its type says, nor what is stuck (BF_STUCK 0x4): a
    // chest (a stuck container), a portal (TYPE_PORTAL 0x10000, stuck), a sign. Nor a weenie with no item type.
    assert(!AcIsItem(0x10u, 0u));
    assert(!AcIsItem(0x10u | 0x1u, 0u));
    assert(!AcIsItem(0x200u, 0x4u));
    assert(!AcIsItem(0x10000u, 0x4u));
    assert(!AcIsItem(0x80u, 0x4u | 0x10u));
    assert(!AcIsItem(0u, 0u));
    // Nor a corpse (BF_CORPSE 0x2000, a container by its type), stuck or not.
    assert(!AcIsItem(0x200u, 0x2000u));
    assert(!AcIsItem(0x200u, 0x2000u | 0x4u));
    // An item is never a fixture: a non-ethereal one on the ground (no EDGE_SLIDE, no ETHEREAL) would read as one
    // by its physics state alone, and the camera met it as a wall and the mirror kept it out of what lies loose.
    assert(AcFixtureFlags(0x410u, true) == 0u);
    // An arrow in flight is an item and a missile; still never solid.
    assert(AcFixtureFlags(0x8u | 0x40u | 0x100u | 0x200u | 0x400u, true) == AC_OBJ_IS_MISSILE);
    return 0;
}
