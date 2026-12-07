// social_capture_gather.cpp -- SEH-guarded gathers of the client's Social state: friends,
// squelches, the fellowship (with XP shares) and the allegiance tree with titles.
// Split from social_capture.cpp; the client layout, shared Social state and
// cross-unit entry points it uses are in social_capture_internal.h.

#include <windows.h>
#include <float.h>
#include <math.h>
#include <string.h>
#include "legacy_pstring.h"
#include "social_capture_internal.h"

namespace SocialCapturePrivate {
    AllegianceTitleCacheEntry g_allegiance_title_cache[64]{};
    uint32_t g_allegiance_title_cache_count = 0u;

    bool CopyLegacyString(
            uintptr_t field, char (&out)[AC_SOCIAL_NAME_MAX]) {
        memset(out, 0, sizeof(out));
        const uintptr_t buffer = *reinterpret_cast<const uintptr_t*>(field);
        if (!buffer) return false;
        const uint32_t length = *reinterpret_cast<const uint32_t*>(buffer + 8u);
        if (length < 2u || length > AC_SOCIAL_NAME_MAX) return false;
        const char* source = reinterpret_cast<const char*>(buffer + 0x14u);
        if (source[length - 1u] != '\0') return false;
        memcpy(out, source, length);
        return true;
    }

    uintptr_t FindFriendsUi(uintptr_t base) {
        const uintptr_t global_handler =
            *reinterpret_cast<const uintptr_t*>(base + NOTICE_HANDLER_GLOBAL_RVA);
        if (!global_handler) return 0u;
        void* raw_handlers = reinterpret_cast<NoticeGetHandlersFn>(
            base + NOTICE_GET_HANDLERS_RVA)(
                reinterpret_cast<void*>(global_handler), FRIENDS_UPDATE_NOTICE);
        if (!raw_handlers) return 0u;
        const uintptr_t handlers = reinterpret_cast<uintptr_t>(raw_handlers);
        const uint32_t count =
            *reinterpret_cast<const uint32_t*>(handlers + 0x0Cu);
        uintptr_t node = *reinterpret_cast<const uintptr_t*>(handlers + 4u);
        if (!count || count > 64u || !node) return 0u;
        for (uint32_t index = 0u; index < count && node; ++index) {
            const uintptr_t handler =
                *reinterpret_cast<const uintptr_t*>(node);
            if (handler > FRIENDS_NOTICE_HANDLER_OFFSET) {
                const uintptr_t owner = handler - FRIENDS_NOTICE_HANDLER_OFFSET;
                if (*reinterpret_cast<const uintptr_t*>(owner) ==
                        base + FRIENDS_UI_VTABLE_RVA) {
                    return owner;
                }
            }
            node = *reinterpret_cast<const uintptr_t*>(node + 4u);
        }
        return 0u;
    }

    bool GatherFriends(uintptr_t base, AcFriendsSnapshot* out) {
        const uintptr_t owner = FindFriendsUi(base);
        if (!owner) return false;
        const uintptr_t list = owner + FRIENDS_LIST_OFFSET;
        const uint32_t count =
            *reinterpret_cast<const uint32_t*>(list + 0x0Cu);
        uintptr_t node = *reinterpret_cast<const uintptr_t*>(list + 4u);
        if (count > AC_FRIENDS_MAX_ENTRIES || (count != 0u && !node)) {
            return false;
        }
        uintptr_t seen[AC_FRIENDS_MAX_ENTRIES]{};
        for (uint32_t index = 0u; index < count; ++index) {
            if (!node) return false;
            for (uint32_t prior = 0u; prior < index; ++prior) {
                if (seen[prior] == node) return false;
            }
            seen[index] = node;
            AcFriendEntry& entry = out->entries[index];
            entry.object_id = *reinterpret_cast<const uint32_t*>(node + 4u);
            if (!entry.object_id || !CopyLegacyString(node + 8u, entry.name)) {
                return false;
            }
            for (uint32_t prior = 0u; prior < index; ++prior) {
                const AcFriendEntry& previous = out->entries[prior];
                if (previous.object_id == entry.object_id ||
                        AcBridge_SocialNamesEqualFold(previous.name, entry.name)) {
                    return false;
                }
            }
            if (*reinterpret_cast<const uint32_t*>(node + 12u) != 0u) {
                entry.flags |= AC_FRIEND_ONLINE;
            }
            ++out->friend_count;
            node = *reinterpret_cast<const uintptr_t*>(node + 60u);
        }
        return node == 0u;
    }

    bool GatherSquelch(
            uintptr_t base, AcSquelchSnapshot* out, uint32_t* entry_iids) {
        const uintptr_t communication =
            *reinterpret_cast<const uintptr_t*>(
                base + COMMUNICATION_SYSTEM_GLOBAL_RVA);
        if (!communication) return false;
        const uintptr_t table = communication + 0x34u;
        const uintptr_t buckets =
            *reinterpret_cast<const uintptr_t*>(table + 8u);
        const uint32_t table_size =
            *reinterpret_cast<const uint32_t*>(table + 12u);
        const uint32_t element_count =
            *reinterpret_cast<const uint32_t*>(table + 16u);
        if (!buckets || !table_size || table_size > 4096u ||
                element_count > AC_SQUELCH_MAX_ENTRIES) {
            return false;
        }
        uintptr_t seen[AC_SQUELCH_MAX_ENTRIES]{};
        uint32_t traversed = 0u;
        const SquelchInfoIsEmptyFn is_empty =
            reinterpret_cast<SquelchInfoIsEmptyFn>(
                base + SQUELCH_INFO_IS_EMPTY_RVA);
        for (uint32_t bucket = 0u; bucket < table_size; ++bucket) {
            uintptr_t node =
                *reinterpret_cast<const uintptr_t*>(buckets + bucket * 4u);
            while (node) {
                if (traversed >= element_count ||
                        traversed >= AC_SQUELCH_MAX_ENTRIES) {
                    return false;
                }
                for (uint32_t prior = 0u; prior < traversed; ++prior) {
                    if (seen[prior] == node) return false;
                }
                seen[traversed++] = node;
                const uintptr_t info = node + 4u;
                if (is_empty(reinterpret_cast<void*>(info)) == 0) {
                    if (out->entry_count >= AC_SQUELCH_MAX_ENTRIES) {
                        return false;
                    }
                    AcSquelchEntry& entry = out->entries[out->entry_count];
                    const uint32_t entry_iid =
                        *reinterpret_cast<const uint32_t*>(node);
                    if (!entry_iid) return false;
                    if (!CopyLegacyString(info + 20u, entry.name)) return false;
                    for (uint32_t prior = 0u; prior < out->entry_count; ++prior) {
                        if (AcBridge_SocialNamesEqualFold(
                                out->entries[prior].name, entry.name)) {
                            return false;
                        }
                    }
                    if (*reinterpret_cast<const int32_t*>(info + 16u) != 0) {
                        entry.flags |= AC_SQUELCH_ACCOUNT;
                    }
                    entry_iids[out->entry_count] = entry_iid;
                    ++out->entry_count;
                }
                node = *reinterpret_cast<const uintptr_t*>(node + 28u);
            }
        }
        return traversed == element_count;
    }

    uint32_t RoundedPercent(double value) {
        if (!_finite(value) || value <= 0.0) return 0u;
        if (value >= 100.0) return 100u;
        return static_cast<uint32_t>(floor(value + 0.5));
    }

    bool GatherFellowship(
            uintptr_t base, AcSocialSnapshot* out) {
        void* system = reinterpret_cast<GetFellowshipSystemFn>(
            base + GET_FELLOWSHIP_SYSTEM_RVA)();
        if (!system) return false;
        const uintptr_t fellowship = *reinterpret_cast<const uintptr_t*>(
            reinterpret_cast<uintptr_t>(system) + 0x10u);
        if (!fellowship) return true;

        const uintptr_t buckets = *reinterpret_cast<const uintptr_t*>(
            fellowship + 0x0Cu);
        const uint32_t bucket_count = *reinterpret_cast<const uint32_t*>(
            fellowship + 0x10u);
        const uint32_t member_count = *reinterpret_cast<const uint32_t*>(
            fellowship + 0x14u);
        if (member_count == 0u || member_count > AC_FELLOWSHIP_MAX_MEMBERS ||
            bucket_count == 0u || bucket_count > MAX_BUCKETS || !buckets) {
            return false;
        }
        if (!CopyLegacyString(fellowship + 0x18u, out->fellowship_name)) {
            return false;
        }

        out->flags |= AC_SOCIAL_FELLOWSHIP_PRESENT;
        out->leader_iid = *reinterpret_cast<const uint32_t*>(fellowship + 0x1Cu);
        const uint32_t share_xp = *reinterpret_cast<const uint32_t*>(fellowship + 0x20u);
        const uint32_t even_split = *reinterpret_cast<const uint32_t*>(fellowship + 0x24u);
        if (share_xp) out->fellowship_flags |= AC_FELLOWSHIP_SHARE_XP;
        if (even_split) out->fellowship_flags |= AC_FELLOWSHIP_EVEN_XP_SPLIT;
        if (*reinterpret_cast<const uint32_t*>(fellowship + 0x28u)) {
            out->fellowship_flags |= AC_FELLOWSHIP_OPEN;
        }
        if (*reinterpret_cast<const uint32_t*>(fellowship + 0x2Cu)) {
            out->fellowship_flags |= AC_FELLOWSHIP_LOCKED;
        }

        uintptr_t seen[AC_FELLOWSHIP_MAX_MEMBERS]{};
        uint32_t count = 0u;
        uint32_t proportion_sum = 0u;
        for (uint32_t bucket = 0u; bucket < bucket_count; ++bucket) {
            uintptr_t node = *reinterpret_cast<const uintptr_t*>(
                buckets + bucket * sizeof(uintptr_t));
            while (node) {
                if (count >= member_count || count >= AC_FELLOWSHIP_MAX_MEMBERS) {
                    return false;
                }
                for (uint32_t index = 0u; index < count; ++index) {
                    if (seen[index] == node) return false;
                }
                seen[count] = node;
                const uintptr_t fellow = node + 4u;
                AcFellowshipMember& member = out->members[count];
                member.object_id = *reinterpret_cast<const uint32_t*>(node);
                if (!member.object_id ||
                    !CopyLegacyString(fellow + 4u, member.name)) {
                    return false;
                }
                member.level = *reinterpret_cast<const uint32_t*>(fellow + 8u);
                member.cached_cp = *reinterpret_cast<const uint32_t*>(fellow + 0x0Cu);
                member.cached_luminance = *reinterpret_cast<const uint32_t*>(fellow + 0x10u);
                member.share_loot_flags = *reinterpret_cast<const uint32_t*>(fellow + 0x14u);
                member.max_health = *reinterpret_cast<const uint32_t*>(fellow + 0x18u);
                member.max_stamina = *reinterpret_cast<const uint32_t*>(fellow + 0x1Cu);
                member.max_mana = *reinterpret_cast<const uint32_t*>(fellow + 0x20u);
                member.current_health = *reinterpret_cast<const uint32_t*>(fellow + 0x24u);
                member.current_stamina = *reinterpret_cast<const uint32_t*>(fellow + 0x28u);
                member.current_mana = *reinterpret_cast<const uint32_t*>(fellow + 0x2Cu);
                if (share_xp && !even_split) {
                    const uint32_t proportion =
                        reinterpret_cast<ExperienceProportionFn>(
                            base + EXPERIENCE_PROPORTION_RVA)(member.level);
                    member.xp_share_percent = proportion;
                    proportion_sum += proportion;
                }
                ++count;
                node = *reinterpret_cast<const uintptr_t*>(node + 0x34u);
            }
        }
        if (count != member_count) return false;

        out->member_count = count;
        if (share_xp && even_split) {
            const double percent = static_cast<double>(
                reinterpret_cast<EvenSplitPercentFn>(
                    base + EVEN_SPLIT_PERCENT_RVA)(count)) * 100.0;
            const uint32_t rounded = RoundedPercent(percent);
            for (uint32_t index = 0u; index < count; ++index) {
                out->members[index].xp_share_percent = rounded;
            }
        } else if (share_xp && proportion_sum != 0u) {
            for (uint32_t index = 0u; index < count; ++index) {
                const double percent =
                    static_cast<double>(out->members[index].xp_share_percent) *
                    100.0 / static_cast<double>(proportion_sum);
                out->members[index].xp_share_percent = RoundedPercent(percent);
            }
        }
        return true;
    }

    bool CopyAllegianceTitle(
            uintptr_t base, uintptr_t data,
            char (&out)[AC_SOCIAL_NAME_MAX]) {
        const uint32_t rank = *reinterpret_cast<const uint32_t*>(data + 20u);
        const uint32_t heritage = *reinterpret_cast<const uint32_t*>(data + 16u);
        const uint32_t gender = *reinterpret_cast<const uint32_t*>(data + 12u);
        for (uint32_t index = 0u;
             index < g_allegiance_title_cache_count; ++index) {
            const AllegianceTitleCacheEntry& entry =
                g_allegiance_title_cache[index];
            if (entry.rank == rank && entry.heritage == heritage &&
                entry.gender == gender) {
                memcpy(out, entry.title, sizeof(out));
                return true;
            }
        }
        uintptr_t title = 0u;
        bool constructed = false;
        bool valid = false;
        reinterpret_cast<PStringCtorFn>(base + AcBridgeLegacyPString::CTOR_RVA)(
            &title, "");
        constructed = true;
        if (reinterpret_cast<AllegianceGetTitleFn>(
                base + ALLEGIANCE_GET_TITLE_RVA)(
                    reinterpret_cast<void*>(data), &title) != 0) {
            valid = CopyLegacyString(
                reinterpret_cast<uintptr_t>(&title), out);
        }
        if (constructed) {
            reinterpret_cast<PStringDtorFn>(base + AcBridgeLegacyPString::DTOR_RVA)(&title);
        }
        if (valid && g_allegiance_title_cache_count <
                static_cast<uint32_t>(_countof(g_allegiance_title_cache))) {
            AllegianceTitleCacheEntry& entry =
                g_allegiance_title_cache[g_allegiance_title_cache_count++];
            entry.rank = rank;
            entry.heritage = heritage;
            entry.gender = gender;
            memcpy(entry.title, out, sizeof(entry.title));
        }
        return valid;
    }

    bool CopyAllegianceMember(
            uintptr_t base, uintptr_t node, AcAllegianceMember* out) {
        if (!node || !out) return false;
        const uintptr_t data = node + 0x10u;
        out->object_id = *reinterpret_cast<const uint32_t*>(data + 4u);
        out->gender = *reinterpret_cast<const uint32_t*>(data + 12u);
        out->heritage = *reinterpret_cast<const uint32_t*>(data + 16u);
        out->rank = *reinterpret_cast<const uint32_t*>(data + 20u);
        out->level = *reinterpret_cast<const uint32_t*>(data + 24u);
        out->bitfield = *reinterpret_cast<const uint32_t*>(data + 28u);
        out->xp_produced = *reinterpret_cast<const uint32_t*>(data + 32u);
        out->xp_cached = *reinterpret_cast<const uint32_t*>(data + 36u);
        out->loyalty = *reinterpret_cast<const uint32_t*>(data + 40u);
        out->leadership = *reinterpret_cast<const uint32_t*>(data + 44u);
        return out->object_id != 0u &&
            CopyLegacyString(data + 8u, out->name) &&
            CopyAllegianceTitle(base, data, out->title);
    }

    bool GatherAllegiance(
            uintptr_t base, uint32_t player_iid,
            AcAllegianceSnapshot* out) {
        void* raw_system = reinterpret_cast<GetAllegianceSystemFn>(
            base + GET_ALLEGIANCE_SYSTEM_RVA)();
        if (!raw_system) return false;
        const uintptr_t system = reinterpret_cast<uintptr_t>(raw_system);
        const uintptr_t root =
            *reinterpret_cast<const uintptr_t*>(system + 0x1Cu);
        const uint32_t tree_count =
            *reinterpret_cast<const uint32_t*>(system + 0x20u);
        if (!root) return tree_count == 0u;
        if (tree_count == 0u ||
            tree_count > AC_ALLEGIANCE_MAX_VASSALS + 3u) {
            return false;
        }

        uintptr_t nodes[AC_ALLEGIANCE_MAX_VASSALS + 3u]{};
        uintptr_t stack[AC_ALLEGIANCE_MAX_VASSALS + 3u]{};
        uint32_t node_count = 0u;
        uint32_t stack_count = 1u;
        stack[0] = root;
        while (stack_count != 0u) {
            const uintptr_t node = stack[--stack_count];
            if (!node) return false;
            for (uint32_t index = 0u; index < node_count; ++index) {
                if (nodes[index] == node) return false;
            }
            if (node_count >= static_cast<uint32_t>(_countof(nodes))) {
                return false;
            }
            nodes[node_count++] = node;
            uintptr_t child = *reinterpret_cast<const uintptr_t*>(node + 0x0Cu);
            while (child) {
                if (stack_count >= static_cast<uint32_t>(_countof(stack))) {
                    return false;
                }
                stack[stack_count++] = child;
                child = *reinterpret_cast<const uintptr_t*>(child + 8u);
            }
        }
        if (node_count != tree_count) return false;

        uintptr_t self_node = 0u;
        for (uint32_t index = 0u; index < node_count; ++index) {
            if (*reinterpret_cast<const uint32_t*>(nodes[index] + 0x14u) ==
                    player_iid) {
                self_node = nodes[index];
                break;
            }
        }
        if (!self_node ||
            !CopyLegacyString(system + 0x3Cu, out->allegiance_name) ||
            !CopyAllegianceMember(base, self_node, &out->self) ||
            !CopyAllegianceMember(base, root, &out->monarch)) {
            return false;
        }
        out->flags |= AC_ALLEGIANCE_PRESENT;
        out->rank = out->self.rank;
        out->monarch_iid = out->monarch.object_id;
        out->total_members =
            *reinterpret_cast<const uint32_t*>(system + 0x120u);
        out->total_followers =
            *reinterpret_cast<const uint32_t*>(system + 0x124u);
        if (out->total_members < node_count || out->total_followers >
                out->total_members) {
            return false;
        }

        const uintptr_t patron =
            *reinterpret_cast<const uintptr_t*>(self_node + 4u);
        if (patron) {
            if (!CopyAllegianceMember(base, patron, &out->patron)) return false;
            out->patron_iid = out->patron.object_id;
        }
        uintptr_t vassal =
            *reinterpret_cast<const uintptr_t*>(self_node + 0x0Cu);
        while (vassal) {
            if (out->vassal_count >= AC_ALLEGIANCE_MAX_VASSALS ||
                !CopyAllegianceMember(base, vassal,
                    &out->vassals[out->vassal_count])) {
                return false;
            }
            ++out->vassal_count;
            vassal = *reinterpret_cast<const uintptr_t*>(vassal + 8u);
        }
        return true;
    }
}
