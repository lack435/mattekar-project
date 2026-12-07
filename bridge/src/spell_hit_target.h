// spell_hit_target.h -- which creature one of your spell hits landed on (v129, #2409).
//
// ACE tells you about a spell hit only in words: "You burn Mud Golem for 24 points with Flame
// Volley III." (ChatMessageType Magic) or, on the killing blow, the killer's prose. Neither names
// the creature's object, so three Mud Golems under one volley were three numbers for "Mud Golem".
// What does name an object is the projectile: SpellProjectile.OnCollideObject broadcasts the
// projectile's Explode script (PlayScript 5, SmartBox::HandlePlayScriptType) and sends the line, and
// the client handles the line first and that projectile's Explode right after it, in the same
// network batch (seen live with re/tools/frida probes: volley, ring and bolt, hit and kill lines,
// 3-6 ms apart, in order). The creature the line names that stands nearest the exploding projectile
// is the one it hit (measured from the explosion led on along your line of fire, LeadPoint). An
// explosion goes to the waiting line whose creature stands nearest it, so scenery
// hits pass by, and only your own projectiles (launched beside you) are offered at all.
//
// This header is the pure part (the pending queue and the nearest pick), so bridge/tests can run it;
// spell_hit_target.cpp is the hook and the glue.
#pragma once

#include <stdint.h>
#include <math.h>
#include <string.h>

#include "ac_bridge_protocol.h"

namespace AcSpellHitTarget {
    // ACE PlayScript.Launch: a spell projectile just made, at its caster. Explode: one that struck
    // something (a creature or the scenery).
    constexpr int32_t PLAY_SCRIPT_LAUNCH = 4;
    constexpr int32_t PLAY_SCRIPT_EXPLODE = 5;
    // A projectile is yours when it launches this close to you, and nearer you than anyone else (ACE
    // makes it at its caster: seen 1.1-1.6 m out for a volley); only yours resolve your lines, so another
    // caster's spell bursting by a namesake cannot take one. Its explosion is expected within MAX_FLIGHT_MS.
    constexpr float MAX_LAUNCH_METERS = 3.0f;
    constexpr float LAUNCH_OWNER_MARGIN_METERS = 0.5f;
    constexpr uint32_t MAX_FLIGHT_MS = 10000u;
    // A line waits this long for its projectile, then publishes without an object (the reader falls
    // back to the name). The pair arrives in one batch, so this is only a bound, never the usual wait;
    // it is short so a line with no projectile (a melee kill) cannot take a later spell's.
    constexpr uint32_t MAX_WAIT_MS = 150u;
    constexpr uint32_t MAX_PENDING = 16u;
    // The projectile explodes on the creature's collision sphere, about a metre from its origin for
    // a man-sized creature; a big one's sphere reaches further. Past these it is not the one hit.
    constexpr float MAX_HORIZONTAL_METERS = 4.0f;
    constexpr float MAX_VERTICAL_METERS = 4.0f;
    // A landblock is 192 m on a side; its id is the cell id's top two bytes (x, y).
    constexpr float LANDBLOCK_METERS = 192.0f;

    struct Point {
        float X = 0.0f;
        float Y = 0.0f;
        float Z = 0.0f;
    };

    // A cell-local origin (AcObject.origin, cell_id) in one frame for the whole world, so two objects
    // either side of a landblock edge still measure their real distance.
    inline Point WorldPoint(uint32_t cellId, const AcVec3& origin) {
        Point point;
        point.X = origin.x + static_cast<float>((cellId >> 24) & 0xFFu) * LANDBLOCK_METERS;
        point.Y = origin.y + static_cast<float>((cellId >> 16) & 0xFFu) * LANDBLOCK_METERS;
        point.Z = origin.z;
        return point;
    }

    // The projectile bursts on the struck creature's collision sphere, short of its middle (read live at
    // its Explode: 0.6-0.9 m short in a volley), so in a packed group that point can stand as near the
    // creature in front. Your projectiles fly out from you, so the point pushed this far on along the
    // line from you is where the struck creature's middle lies. Known limit: in a group packed about a
    // metre apart the client's projectile can burst well short of the creature the server struck (seen
    // live: 2 m short, beside two nearer namesakes), and the number then lands on a neighbour of the
    // same name; groups spread a stride or more resolved right every time seen.
    constexpr float PROJECTILE_LEAD_METERS = 1.0f;

    // The explosion led on along the horizontal line from the caster; unchanged when the caster stands
    // on it (under half a metre).
    inline Point LeadPoint(const Point& explosion, const Point& caster) {
        const float deltaX = explosion.X - caster.X;
        const float deltaY = explosion.Y - caster.Y;
        const float squared = deltaX * deltaX + deltaY * deltaY;
        if (squared < 0.25f) {
            return explosion;
        }
        const float scale = PROJECTILE_LEAD_METERS / sqrtf(squared);
        Point led = explosion;
        led.X += deltaX * scale;
        led.Y += deltaY * scale;
        return led;
    }

    struct Candidate {
        uint32_t Iid = 0;
        Point At;
        // The creature's own name (the weenie's singular name), copied when the candidate is built.
        char Name[AC_UI_NAME_MAX] = {};
        // Scratch for Nearest: this candidate is one the waiting record could mean.
        bool bMatches = false;
    };

    // Whether a waiting record could mean a creature of this name: a hit line names it exactly; the
    // killer's prose (AC_UI_COMBAT_TEXT) has no name field but always says the victim's name.
    inline bool NameMatches(const AcUiEvent& record, const char* creatureName) {
        if (!creatureName || !creatureName[0]) {
            return false;
        }
        if (record.flags & AC_UI_COMBAT_TEXT) {
            return strstr(record.u.combat.text, creatureName) != nullptr;
        }
        return strcmp(record.u.combat.name, creatureName) == 0;
    }

    // The matching candidate nearest the explosion (horizontally) within the bounds; 0 when none is.
    // OutSquared (may be null) gets its squared horizontal distance.
    inline uint32_t Nearest(const Point& explosion, const Candidate* candidates, uint32_t count,
                            float* OutSquared = nullptr) {
        uint32_t best = 0;
        float bestSquared = MAX_HORIZONTAL_METERS * MAX_HORIZONTAL_METERS;
        for (uint32_t index = 0; index < count; ++index) {
            const Candidate& each = candidates[index];
            if (!each.bMatches || each.Iid == 0) {
                continue;
            }
            const float deltaX = each.At.X - explosion.X;
            const float deltaY = each.At.Y - explosion.Y;
            const float deltaZ = each.At.Z - explosion.Z;
            if (deltaZ > MAX_VERTICAL_METERS || deltaZ < -MAX_VERTICAL_METERS) {
                continue;
            }
            const float squared = deltaX * deltaX + deltaY * deltaY;
            if (squared <= bestSquared) {
                best = each.Iid;
                bestSquared = squared;
            }
        }
        if (OutSquared) {
            *OutSquared = bestSquared;
        }
        return best;
    }

    // Whether a point is close enough to the explosion to be a candidate at all (the same bounds).
    inline bool IsWithinReach(const Point& explosion, const Point& at) {
        const float deltaX = at.X - explosion.X;
        const float deltaY = at.Y - explosion.Y;
        const float deltaZ = at.Z - explosion.Z;
        return deltaZ <= MAX_VERTICAL_METERS && deltaZ >= -MAX_VERTICAL_METERS &&
            deltaX * deltaX + deltaY * deltaY <= MAX_HORIZONTAL_METERS * MAX_HORIZONTAL_METERS;
    }

    // Your spell lines waiting for their projectiles, oldest first. Not thread-safe: the owner locks.
    class PendingQueue {
    public:
        // False when full: the caller publishes the record at once instead.
        bool Add(const AcUiEvent& event, uint32_t nowMs) {
            if (count == MAX_PENDING) {
                return false;
            }
            entries[count].Event = event;
            entries[count].QueuedMs = nowMs;
            ++count;
            return true;
        }

        uint32_t Count() const { return count; }
        AcUiEvent& At(uint32_t index) { return entries[index].Event; }

        // True when the record at index has waited MAX_WAIT_MS: its projectile is not coming.
        bool IsDue(uint32_t index, uint32_t nowMs) const {
            return nowMs - entries[index].QueuedMs >= MAX_WAIT_MS;
        }

        // Keeps the rest in order.
        void RemoveAt(uint32_t index) {
            if (index >= count) {
                return;
            }
            for (uint32_t next = index + 1; next < count; ++next) {
                entries[next - 1] = entries[next];
            }
            --count;
        }

    private:
        struct Entry {
            AcUiEvent Event;
            uint32_t QueuedMs = 0;
        };
        Entry entries[MAX_PENDING] = {};
        uint32_t count = 0;
    };

    // The creature of the record's name nearest the explosion (0 when none is in reach); OutSquared (may
    // be null) gets its squared horizontal distance. Marks the candidates' bMatches for this record. The
    // killer's prose can hold a shorter name inside the victim's ("Drudge Prowler" in "Drudge Prowler
    // Chief"), so it means only the longest candidate name it holds.
    inline uint32_t NearestFor(const AcUiEvent& record, const Point& explosion, Candidate* candidates,
                               uint32_t candidateCount, float* OutSquared = nullptr) {
        size_t longest = 0;
        for (uint32_t each = 0; each < candidateCount; ++each) {
            candidates[each].bMatches = NameMatches(record, candidates[each].Name);
            if (candidates[each].bMatches) {
                const size_t length = strlen(candidates[each].Name);
                longest = length > longest ? length : longest;
            }
        }
        if (record.flags & AC_UI_COMBAT_TEXT) {
            for (uint32_t each = 0; each < candidateCount; ++each) {
                candidates[each].bMatches = candidates[each].bMatches && strlen(candidates[each].Name) == longest;
            }
        }
        return Nearest(explosion, candidates, candidateCount, OutSquared);
    }

    inline float HorizontalSquared(const Point& from, const Point& to) {
        const float deltaX = to.X - from.X;
        const float deltaY = to.Y - from.Y;
        return deltaX * deltaX + deltaY * deltaY;
    }

    // Whether a projectile is yours: made within reach of you, and no other creature (a player or a
    // monster casting beside you) clearly nearer it. The client keeps no owner on the projectile; when the
    // launch point does not tell, it is not yours and your line falls back to its name.
    // NearestOtherSquared: the squared horizontal distance from the launch to the nearest other creature
    // (a large value when there is none).
    // A creature you are fighting can stand about as near your launch point as you (seen live: a golem
    // 1.5 m from it, you 1.6 m), so another creature takes the projectile only when it is clearly nearer.
    inline bool IsOwnLaunch(const Point& launch, const Point& caster, float nearestOtherSquared) {
        const float mine = sqrtf(HorizontalSquared(launch, caster));
        return mine <= MAX_LAUNCH_METERS && sqrtf(nearestOtherSquared) + LAUNCH_OWNER_MARGIN_METERS > mine;
    }

    // Your projectiles in flight, by id: noted at Launch, taken at their Explode.
    class LaunchedProjectiles {
    public:
        static constexpr uint32_t CAPACITY = 32u;

        // A projectile launched again (the client replays a script queued before its object) is noted once.
        void Add(uint32_t iid, uint32_t nowMs) {
            for (Entry& entry : entries) {
                if (entry.Iid == iid) {
                    entry.Ms = nowMs;
                    return;
                }
            }
            entries[next].Iid = iid;
            entries[next].Ms = nowMs;
            next = (next + 1) % CAPACITY;
        }

        // True (and forgotten) when iid is yours and still in flight.
        bool Take(uint32_t iid, uint32_t nowMs) {
            for (Entry& entry : entries) {
                if (entry.Iid == iid && iid != 0) {
                    entry.Iid = 0;
                    return nowMs - entry.Ms < MAX_FLIGHT_MS;
                }
            }
            return false;
        }

    private:
        struct Entry {
            uint32_t Iid = 0;
            uint32_t Ms = 0;
        };
        Entry entries[CAPACITY] = {};
        uint32_t next = 0;
    };

    // Explosions no waiting line took, kept MAX_WAIT_MS for a line that lands after its projectile's
    // Explode (seen once live in a volley: the line arrived second). Newest replaces oldest when full.
    class RecentExplosions {
    public:
        static constexpr uint32_t CAPACITY = 8u;

        void Add(const Point& at, uint32_t nowMs) {
            Entry& entry = entries[next];
            entry.At = at;
            entry.Ms = nowMs;
            entry.bLive = true;
            next = (next + 1) % CAPACITY;
        }

        // Whether slot index holds an explosion still young enough to offer a line.
        bool IsLive(uint32_t index, uint32_t nowMs) const {
            return entries[index].bLive && nowMs - entries[index].Ms < MAX_WAIT_MS;
        }
        const Point& At(uint32_t index) const { return entries[index].At; }
        void Take(uint32_t index) { entries[index].bLive = false; }

    private:
        struct Entry {
            Point At;
            uint32_t Ms = 0;
            bool bLive = false;
        };
        Entry entries[CAPACITY] = {};
        uint32_t next = 0;
    };

    // One explosion against the waiting records: the record with a creature of its name nearest the
    // explosion (the oldest on a tie) takes that creature's iid (other_iid) and is removed into
    // OutResolved. Nearest, not oldest: a projectile bursts on its own target's sphere, about a metre
    // out, while another waiting line's creature may merely stand within reach. False when none
    // matched (scenery, someone else's spell, or a record whose creature is gone).
    inline bool ResolveExplosion(PendingQueue& pending, const Point& explosion, Candidate* candidates,
                                 uint32_t candidateCount, AcUiEvent* OutResolved) {
        uint32_t bestRecord = 0;
        uint32_t bestIid = 0;
        float bestSquared = 0.0f;
        for (uint32_t index = 0; index < pending.Count(); ++index) {
            float squared = 0.0f;
            const uint32_t iid = NearestFor(pending.At(index), explosion, candidates, candidateCount, &squared);
            if (iid != 0 && (bestIid == 0 || squared < bestSquared)) {
                bestRecord = index;
                bestIid = iid;
                bestSquared = squared;
            }
        }
        if (bestIid == 0) {
            return false;
        }
        AcUiEvent& record = pending.At(bestRecord);
        record.u.combat.other_iid = bestIid;
        *OutResolved = record;
        pending.RemoveAt(bestRecord);
        return true;
    }
}

// The hook (spell_hit_target.cpp). Install/Remove sit inside AcBridge_InstallUiEventHooks /
// AcBridge_RemoveUiEventHooks (MinHook already initialized). Client main thread throughout.
bool AcBridge_InstallSpellHitTargetHook();
// Removed under the render-thread park (AcBridge_RemoveSystemTextHook): false while a call is in the
// detour or when a thread other than the render thread was ever seen in it.
bool AcBridge_RemoveSpellHitTargetHook(uint32_t renderThreadId);
bool AcBridge_IsSpellHitTargetHookInstalled();
// Hold one outgoing spell record (a hit line's, or the killer's line) for its projectile; published
// at once when the hook is not installed or the queue is full.
void AcBridge_QueueSpellHit(const AcUiEvent& record);
// Publish the records whose projectile never came (all of them with bAll); before the UI ring drains.
void AcBridge_FlushSpellHits(bool bAll);
// v134 (#2345 S2): drain the play-script types handled since the last call into the shared ring
// (store-then-bump). The publish tick (client main thread).
void AcBridge_PublishScriptTypeEvents(AcScriptTypeEvents* ring);
