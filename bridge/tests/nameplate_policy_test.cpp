#include "../src/nameplate_policy.h"
#include <assert.h>
#include <limits>
#include <string.h>

static AcNameplateCandidate Candidate(uint32_t id, float distance)
{
    AcNameplateCandidate c;
    c.object_id = id;
    c.distance = distance;
    c.physics = 0x1000u + id;
    c.weenie = 0x2000u + id;
    return c;
}

int main()
{
    // Relation: the client's two bits map to the three reader classes; no read is Unknown.
    assert(AcNameplateClassify(AcNameplateRelationFlags(true, false)) == AcNameplateRelation::Hostile);
    assert(AcNameplateClassify(AcNameplateRelationFlags(true, true)) == AcNameplateRelation::Hostile);  // a PK player
    assert(AcNameplateClassify(AcNameplateRelationFlags(false, true)) == AcNameplateRelation::Player);
    assert(AcNameplateClassify(AcNameplateRelationFlags(false, false)) == AcNameplateRelation::Npc);
    assert(AcNameplateClassify(0u) == AcNameplateRelation::Unknown);
    assert(AcNameplateClassify(AC_NAMEPLATE_ATTACKABLE | AC_NAMEPLATE_NAME_VALID) == AcNameplateRelation::Unknown);
    assert(AcNameplateRelationFlags(false, false) == AC_NAMEPLATE_RELATION_VALID);

    // Radar eligibility: InqShowableOnRadar's 2..4; forges and markers (0) and ShowNever (1) drop.
    assert(!AcNameplateRadarShowable(0) && !AcNameplateRadarShowable(1) && !AcNameplateRadarShowable(5));
    assert(AcNameplateRadarShowable(2) && AcNameplateRadarShowable(3) && AcNameplateRadarShowable(4));

    // Selection: out-of-range and non-finite distances drop; the nearest come first, ties by id.
    {
        AcNameplateCandidate c[] = {
            Candidate(7, 40.0f), Candidate(3, 151.0f), Candidate(9, 5.0f),
            Candidate(4, std::numeric_limits<float>::quiet_NaN()), Candidate(2, 40.0f),
            Candidate(8, -1.0f), Candidate(6, 150.0f), Candidate(5, std::numeric_limits<float>::infinity()),
        };
        uint32_t inRange = 99;
        const uint32_t kept = AcNameplateSelectNearest(c, 8, 150.0f, 64, &inRange);
        assert(inRange == 4 && kept == 4);
        assert(c[0].object_id == 9 && c[1].object_id == 2 && c[2].object_id == 7 && c[3].object_id == 6);
        assert(c[0].weenie == 0x2000u + 9); // the pointers travel with their candidate
    }

    // The cap keeps the nearest `cap` of a crowd and reports the whole in-range count.
    {
        AcNameplateCandidate c[200];
        for (uint32_t i = 0; i < 200; ++i) {
            c[i] = Candidate(1000u + i, static_cast<float>((i * 37u) % 200u)); // a permutation of 0..199
        }
        uint32_t inRange = 0;
        const uint32_t kept = AcNameplateSelectNearest(c, 200, 150.0f, AC_NAMEPLATE_MAX_ENTRIES, &inRange);
        assert(inRange == 151 && kept == AC_NAMEPLATE_MAX_ENTRIES);
        for (uint32_t i = 0; i < kept; ++i) {
            assert(c[i].distance == static_cast<float>(i));
        }
    }

    // Degenerate input.
    {
        uint32_t inRange = 99;
        assert(AcNameplateSelectNearest(nullptr, 0, 150.0f, 64, &inRange) == 0 && inRange == 0);
        AcNameplateCandidate c[] = { Candidate(1, 10.0f) };
        assert(AcNameplateSelectNearest(c, 1, 150.0f, 0, &inRange) == 0 && inRange == 1);
    }

    // Names: bounded, always terminated, empty for a null source.
    {
        char out[AC_NAMEPLATE_NAME_MAX];
        memset(out, 'x', sizeof(out));
        AcNameplateCopyName("Drudge Skulker", out, sizeof(out));
        assert(strcmp(out, "Drudge Skulker") == 0);
        char longName[200];
        memset(longName, 'a', sizeof(longName) - 1);
        longName[sizeof(longName) - 1] = 0;
        AcNameplateCopyName(longName, out, sizeof(out));
        assert(strlen(out) == AC_NAMEPLATE_NAME_MAX - 1);
        AcNameplateCopyName(nullptr, out, sizeof(out));
        assert(out[0] == 0);
    }
    return 0;
}
