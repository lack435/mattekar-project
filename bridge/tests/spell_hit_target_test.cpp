// v129 (#2409): which creature a spell line landed on, from the exploding projectile.
#include <cassert>
#include <cstring>

#include "spell_hit_target.h"

using namespace AcSpellHitTarget;

static AcUiEvent HitLine(const char* name, int32_t amount) {
    AcUiEvent record{};
    record.type = AC_UI_EVENT_COMBAT;
    record.flags = AC_UI_COMBAT_OUTGOING;
    record.u.combat.amount = amount;
    record.u.combat.hit_part = -1;
    strncpy_s(record.u.combat.name, name, _TRUNCATE);
    return record;
}

static AcUiEvent KillLine(const char* text) {
    AcUiEvent record{};
    record.type = AC_UI_EVENT_COMBAT;
    record.flags = AC_UI_COMBAT_OUTGOING | AC_UI_COMBAT_TEXT;
    record.u.combat.hit_part = -1;
    strncpy_s(record.u.combat.text, text, _TRUNCATE);
    return record;
}

static Candidate Creature(uint32_t iid, const char* name, float x, float y, float z = 94.0f) {
    Candidate candidate;
    candidate.Iid = iid;
    candidate.At.X = x;
    candidate.At.Y = y;
    candidate.At.Z = z;
    strncpy_s(candidate.Name, name, _TRUNCATE);
    return candidate;
}

static Point At(float x, float y, float z = 95.4f) {
    Point point;
    point.X = x;
    point.Y = y;
    point.Z = z;
    return point;
}

static PendingQueue g_pending;

int main() {
    // A landblock's cells share its frame; the next landblock east starts 192 m on.
    AcVec3 origin{ 10.0f, 20.0f, 94.0f };
    const Point west = WorldPoint(0xA9B40019u, origin);
    assert(west.X == 10.0f + 0xA9 * 192.0f && west.Y == 20.0f + 0xB4 * 192.0f && west.Z == 94.0f);
    AcVec3 edge{ 191.0f, 20.0f, 94.0f };
    AcVec3 over{ 1.0f, 20.0f, 94.0f };
    const Point a = WorldPoint(0xA9B40001u, edge);
    const Point b = WorldPoint(0xAAB40001u, over);
    assert(b.X - a.X == 2.0f);

    // Seen live: a Flame Volley III on three Mud Golems a stride apart; each projectile exploded about a
    // metre short of the golem it hit, after that golem's line.
    Candidate golems[] = {
        Creature(0x80003D1Cu, "Mud Golem", 86.8f, 9.9f),
        Creature(0x80003D1Au, "Mud Golem", 86.8f, 11.6f),
        Creature(0x8000224Du, "Mud Golem", 86.8f, 13.3f),
        Creature(0x8000345Eu, "Town Crier", 83.3f, 14.0f),
    };
    const uint32_t golemCount = sizeof(golems) / sizeof(golems[0]);
    AcUiEvent resolved{};

    assert(g_pending.Add(HitLine("Mud Golem", 28), 1000u));
    assert(ResolveExplosion(g_pending, At(86.65f, 9.02f), golems, golemCount, &resolved));
    assert(resolved.u.combat.other_iid == 0x80003D1Cu && resolved.u.combat.amount == 28);
    assert(g_pending.Count() == 0);
    assert(g_pending.Add(HitLine("Mud Golem", 32), 1100u));
    assert(ResolveExplosion(g_pending, At(86.35f, 10.83f), golems, golemCount, &resolved));
    assert(resolved.u.combat.other_iid == 0x80003D1Au);
    assert(g_pending.Add(HitLine("Mud Golem", 30), 1200u));
    assert(ResolveExplosion(g_pending, At(86.13f, 12.76f), golems, golemCount, &resolved));
    assert(resolved.u.combat.other_iid == 0x8000224Du);

    // A projectile that struck the scenery resolves nothing and the line keeps waiting for its own.
    assert(g_pending.Add(HitLine("Mud Golem", 12), 2000u));
    assert(!ResolveExplosion(g_pending, At(60.0f, 60.0f), golems, golemCount, &resolved));
    assert(g_pending.Count() == 1);
    assert(ResolveExplosion(g_pending, At(86.6f, 9.5f), golems, golemCount, &resolved));
    assert(resolved.u.combat.other_iid == 0x80003D1Cu && resolved.u.combat.amount == 12);

    // Two lines before either explosion: each explosion goes to the line whose creature is nearest it,
    // though the older line's creature also stands within reach.
    assert(g_pending.Add(HitLine("Town Crier", 7), 3000u));
    assert(g_pending.Add(HitLine("Mud Golem", 9), 3001u));
    assert(ResolveExplosion(g_pending, At(86.5f, 13.0f), golems, golemCount, &resolved));
    assert(resolved.u.combat.other_iid == 0x8000224Du && resolved.u.combat.amount == 9);
    assert(g_pending.Count() == 1 && std::strcmp(g_pending.At(0).u.combat.name, "Town Crier") == 0);
    assert(ResolveExplosion(g_pending, At(83.0f, 13.5f), golems, golemCount, &resolved));
    assert(resolved.u.combat.other_iid == 0x8000345Eu);

    // The killer's line names its victim only in prose.
    assert(g_pending.Add(KillLine("Your assault sends Mud Golem to an icy death!"), 4000u));
    assert(ResolveExplosion(g_pending, At(86.7f, 11.4f), golems, golemCount, &resolved));
    assert(resolved.u.combat.other_iid == 0x80003D1Au && (resolved.flags & AC_UI_COMBAT_TEXT));
    assert(NameMatches(KillLine("Drudge Skulker's seared corpse smolders before you!"), "Drudge Skulker"));
    assert(!NameMatches(KillLine("You obliterate Drudge Skulker!"), "Mud Golem"));
    assert(!NameMatches(HitLine("Mud Golem", 1), ""));

    // Out of reach: too far across, or a floor apart.
    Candidate far[] = { Creature(1u, "Mud Golem", 86.8f, 9.9f + MAX_HORIZONTAL_METERS + 1.0f) };
    Candidate below[] = { Creature(2u, "Mud Golem", 86.8f, 9.9f, 94.0f - MAX_VERTICAL_METERS - 2.0f) };
    assert(g_pending.Add(HitLine("Mud Golem", 3), 5000u));
    assert(!ResolveExplosion(g_pending, At(86.8f, 9.9f), far, 1u, &resolved));
    assert(!ResolveExplosion(g_pending, At(86.8f, 9.9f), below, 1u, &resolved));
    assert(IsWithinReach(At(86.8f, 9.9f), golems[0].At));
    assert(!IsWithinReach(At(86.8f, 9.9f), far[0].At));

    // A line whose projectile never comes is due after MAX_WAIT_MS (the flush publishes it by name).
    assert(!g_pending.IsDue(0, 5000u + MAX_WAIT_MS - 1u));
    assert(g_pending.IsDue(0, 5000u + MAX_WAIT_MS));
    g_pending.RemoveAt(0);
    assert(g_pending.Count() == 0);

    // Seen live once: a volley line landed after its projectile's Explode. The explosion no line took
    // waits MAX_WAIT_MS for one; a line takes the nearest young one whose reach holds its creature.
    static RecentExplosions recent;
    recent.Add(At(87.49f, 10.39f), 7000u);
    assert(recent.IsLive(0, 7000u + MAX_WAIT_MS - 1u) && !recent.IsLive(0, 7000u + MAX_WAIT_MS));
    assert(!recent.IsLive(1, 7000u));
    Candidate volley[] = {
        Creature(0x80003D4Du, "Mud Golem", 88.3f, 10.8f),
        Creature(0x80003D4Cu, "Mud Golem", 86.8f, 11.6f),
        Creature(0x80003D47u, "Mud Golem", 86.8f, 13.3f),
    };
    float squared = 0.0f;
    assert(NearestFor(HitLine("Mud Golem", 28), recent.At(0), volley, 3u, &squared) == 0x80003D4Du);
    assert(squared < 1.0f);
    assert(NearestFor(HitLine("Drudge Skulker", 28), recent.At(0), volley, 3u) == 0u);
    recent.Take(0);
    assert(!recent.IsLive(0, 7000u));
    for (uint32_t index = 0; index < RecentExplosions::CAPACITY + 2u; ++index) {
        recent.Add(At(static_cast<float>(index), 0.0f), 8000u);
    }
    assert(recent.At(0).X == static_cast<float>(RecentExplosions::CAPACITY - 1u) && recent.IsLive(1, 8000u));

    // Seen live in a packed group: the explosion stood 0.8 m past the golem in front and 0.9 m short of
    // the one it struck; led on 1 m from the caster it lands on the struck one.
    const Point caster = At(84.2f, 7.4f, 94.0f);
    Candidate packed[] = {
        Creature(0x80001FA7u, "Mud Golem", 85.3f, 10.8f),
        Creature(0x80001FA2u, "Mud Golem", 85.3f, 12.5f),
    };
    const Point burst = At(85.25f, 11.6f);
    assert(NearestFor(HitLine("Mud Golem", 20), burst, packed, 2u) == 0x80001FA7u);
    const Point led = LeadPoint(burst, caster);
    assert(led.Z == burst.Z && led.Y > burst.Y + 0.9f);
    assert(NearestFor(HitLine("Mud Golem", 20), led, packed, 2u) == 0x80001FA2u);
    // The frida volley: each led burst lands nearest the golem it struck.
    assert(NearestFor(HitLine("Mud Golem", 28), LeadPoint(At(87.49f, 10.39f), caster), volley, 3u) == 0x80003D4Du);
    assert(NearestFor(HitLine("Mud Golem", 20), LeadPoint(At(86.37f, 10.87f), caster), volley, 3u) == 0x80003D4Cu);
    assert(NearestFor(HitLine("Mud Golem", 25), LeadPoint(At(86.16f, 12.81f), caster), volley, 3u) == 0x80003D47u);
    // A caster on the burst leaves it be.
    assert(LeadPoint(burst, At(85.3f, 11.7f)).Y == burst.Y);

    // The killer's prose means the longest name it holds: "Drudge Prowler" stands inside "Drudge Prowler
    // Chief", and the nearer Prowler must not take the Chief's skull.
    Candidate nested[] = {
        Creature(0x80000010u, "Drudge Prowler", 86.8f, 10.0f),
        Creature(0x80000011u, "Drudge Prowler Chief", 86.8f, 12.0f),
    };
    const AcUiEvent chiefDies = KillLine("Drudge Prowler Chief is incinerated by your assault!");
    assert(NearestFor(chiefDies, At(86.8f, 10.2f), nested, 2u) == 0x80000011u);
    assert(NearestFor(KillLine("Drudge Prowler is incinerated by your assault!"), At(86.8f, 11.8f), nested, 2u)
        == 0x80000010u);
    // A hit line names exactly; the longest-name rule is the prose's only.
    assert(NearestFor(HitLine("Drudge Prowler", 5), At(86.8f, 11.9f), nested, 2u) == 0x80000010u);

    // Only your projectiles: launched beside you, taken once at their explosion, within their flight.
    // Seen live: a volley's three launches 1.1-1.6 m from you.
    const float nobody = 1.0e12f;
    assert(IsOwnLaunch(At(84.34f, 8.51f), caster, nobody));
    assert(IsOwnLaunch(At(83.14f, 8.64f), caster, HorizontalSquared(At(83.14f, 8.64f), At(83.3f, 12.8f))));
    assert(!IsOwnLaunch(At(84.2f, 7.4f + MAX_LAUNCH_METERS + 1.0f), caster, nobody));
    // The golem in front about as near your launch as you (1.5 m vs 1.6 m): still yours.
    assert(IsOwnLaunch(At(85.53f, 8.39f), caster, HorizontalSquared(At(85.53f, 8.39f), At(85.5f, 9.9f))));
    // Someone casting beside you, clearly nearer the launch than you: not yours (it falls back to the name).
    assert(!IsOwnLaunch(At(85.5f, 8.0f), caster, HorizontalSquared(At(85.5f, 8.0f), At(85.9f, 8.2f))));
    static LaunchedProjectiles launched;
    launched.Add(0x80003D54u, 9000u);
    launched.Add(0x80003D54u, 9001u); // the client replays a Launch queued before its object
    launched.Add(0x80003D55u, 9000u);
    assert(!launched.Take(0x80009999u, 9100u));
    assert(launched.Take(0x80003D54u, 9100u));
    assert(!launched.Take(0x80003D54u, 9100u));
    assert(!launched.Take(0x80003D55u, 9000u + MAX_FLIGHT_MS));
    for (uint32_t index = 0; index < LaunchedProjectiles::CAPACITY + 1u; ++index) {
        launched.Add(0x80004000u + index, 9500u);
    }
    assert(!launched.Take(0x80004000u, 9600u) && launched.Take(0x80004001u, 9600u));

    // Full: the caller publishes at once.
    for (uint32_t index = 0; index < MAX_PENDING; ++index) {
        assert(g_pending.Add(HitLine("Mud Golem", static_cast<int32_t>(index)), 6000u));
    }
    assert(!g_pending.Add(HitLine("Mud Golem", 99), 6000u));
    g_pending.RemoveAt(3);
    assert(g_pending.Count() == MAX_PENDING - 1 && g_pending.At(3).u.combat.amount == 4);
    return 0;
}
