// preworld_capture_roster.cpp -- the character-list roster snapshot (gather, publish, identity lookup).
// Split from preworld_capture.cpp; the client layout, shared operation state and
// cross-unit entry points it uses are in preworld_capture_internal.h.

#include <windows.h>
#include <string.h>
#include "preworld_publication_policy.h"
#include "preworld_capture_internal.h"

namespace PreWorldCapturePrivate {
    bool CopyName(const char* source, char* destination) {
        if (!source || !destination) return false;
        for (uint32_t i = 0; i < AC_PREWORLD_NAME_MAX; ++i) {
            const char value = source[i];
            destination[i] = value;
            if (value == '\0') return i != 0u;
        }
        destination[AC_PREWORLD_NAME_MAX - 1u] = '\0';
        return false;
    }

    const char* IdentityName(uintptr_t native_identity) {
        const uintptr_t buffer =
            *reinterpret_cast<uintptr_t*>(native_identity + 8u);
        if (!buffer) return nullptr;
        const uint32_t length =
            *reinterpret_cast<uint32_t*>(buffer + 8u);
        if (length == 0u || length > AC_PREWORLD_NAME_MAX) {
            return nullptr;
        }
        const char* text = reinterpret_cast<const char*>(
            buffer + 0x14u);
        return text[length - 1u] == '\0' ? text : nullptr;
    }

    uint32_t ModeFromNative(uint32_t native_mode, bool in_world) {
        if (in_world || native_mode == UI_MODE_GAMEPLAY) {
            return AC_PREWORLD_MODE_IN_WORLD;
        }
        if (native_mode == UI_MODE_CHARACTER_LIST) {
            return AC_PREWORLD_MODE_CHARACTER_LIST;
        }
        if (native_mode == UI_MODE_CHARACTER_GENERATION) {
            return AC_PREWORLD_MODE_CREATING;
        }
        return AC_PREWORLD_MODE_UNAVAILABLE;
    }

    bool GatherArray(
            void* character_set, uintptr_t array_address, uint32_t count,
            bool deleted_set, AcPreWorldSnapshot& out) {
        if (count > AC_PREWORLD_MAX_IDENTITIES ||
            out.header.identity_count + count > AC_PREWORLD_MAX_IDENTITIES) {
            out.header.invalid_reason = AC_PREWORLD_INVALID_OVERFLOW;
            out.header.flags |= AC_PREWORLD_SNAPSHOT_OVERFLOW;
            return false;
        }
        uintptr_t data = *reinterpret_cast<uintptr_t*>(array_address);
        if (count != 0u && data == 0u) {
            out.header.invalid_reason = AC_PREWORLD_INVALID_ARRAY;
            return false;
        }
        GetNameFn get_name = reinterpret_cast<GetNameFn>(
            g_base + CHARACTER_GET_NAME_RVA);
        GetGidFn get_gid = reinterpret_cast<GetGidFn>(
            g_base + CHARACTER_GET_GID_RVA);
        GetSlotFn get_slot = reinterpret_cast<GetSlotFn>(
            g_base + CHARACTER_GET_SLOT_RVA);
        for (uint32_t index = 0; index < count; ++index) {
            AcPreWorldIdentity& identity =
                out.identities[out.header.identity_count];
            const uintptr_t native_identity = data + index * 0x10u;
            const uint32_t raw_gid =
                *reinterpret_cast<uint32_t*>(native_identity + 4u);
            const uint32_t accessor_gid = deleted_set
                ? raw_gid : get_gid(character_set, static_cast<int>(index));
            if (raw_gid == 0u || accessor_gid != raw_gid) {
                out.header.invalid_reason = AC_PREWORLD_INVALID_ACCESSOR;
                return false;
            }
            for (uint32_t prior = 0; prior < out.header.identity_count; ++prior) {
                if (out.identities[prior].gid == raw_gid) {
                    out.header.invalid_reason =
                        AC_PREWORLD_INVALID_DUPLICATE_GID;
                    return false;
                }
            }
            const char* raw_name = IdentityName(native_identity);
            if (!CopyName(raw_name, identity.raw_name)) {
                out.header.invalid_reason = AC_PREWORLD_INVALID_NAME;
                return false;
            }
            identity.gid = raw_gid;
            identity.flags = AC_PREWORLD_IDENTITY_VALID;
            if (!deleted_set) {
                const char* display_name =
                    get_name(character_set, static_cast<int>(index));
                if (!CopyName(display_name, identity.display_name) ||
                    strcmp(identity.raw_name, identity.display_name) != 0) {
                    out.header.invalid_reason =
                        AC_PREWORLD_INVALID_ACCESSOR;
                    return false;
                }
                identity.flags |=
                    AC_PREWORLD_IDENTITY_DISPLAY_NAME_VALID;
            }
            identity.roster_order = out.header.identity_count;
            identity.native_slot = deleted_set
                ? UINT32_MAX
                : static_cast<uint32_t>(get_slot(character_set, raw_gid));
            identity.greyed_seconds =
                *reinterpret_cast<uint32_t*>(native_identity + 0x0Cu);
            if (deleted_set) {
                identity.flags |= AC_PREWORLD_IDENTITY_DELETED_SET;
            }
            if (identity.greyed_seconds != 0u || deleted_set) {
                identity.flags |= AC_PREWORLD_IDENTITY_SOFT_DELETED;
            } else {
                identity.flags |= AC_PREWORLD_IDENTITY_ENTER_ELIGIBLE |
                    AC_PREWORLD_IDENTITY_DELETE_ELIGIBLE;
            }
            if (!deleted_set && identity.native_slot != index) {
                out.header.invalid_reason = AC_PREWORLD_INVALID_ACCESSOR;
                return false;
            }
            ++out.header.identity_count;
        }
        return true;
    }

    bool GatherSnapshot() {
        memset(&g_candidate, 0, sizeof(g_candidate));
        g_candidate.header.schema = AC_PREWORLD_SNAPSHOT_SCHEMA;
        g_candidate.header.bridge_epoch =
            g_shared->preworld_extension.header.bridge_epoch;
        if (g_base == 0u) {
            g_candidate.header.invalid_reason =
                AC_PREWORLD_INVALID_SOURCE_UNAVAILABLE;
            return false;
        }
        const uint32_t active_index =
            g_shared->control.active_index & 1u;
        const AcBridgeFrame& frame = g_shared->buffers[active_index];
        const bool in_world =
            (frame.header.flags & AC_FRAME_IN_WORLD) != 0u;
        __try {
            void* flow = *reinterpret_cast<void**>(
                g_base + UI_FLOW_GLOBAL_RVA);
            if (!flow) {
                g_candidate.header.invalid_reason =
                    AC_PREWORLD_INVALID_SOURCE_UNAVAILABLE;
                return false;
            }
            const uint32_t native_mode =
                *reinterpret_cast<uint32_t*>(
                    reinterpret_cast<uintptr_t>(flow) + 0x8Cu);
            g_candidate.header.mode =
                ModeFromNative(native_mode, in_world);
            if (!in_world && g_active.occupied &&
                g_active.dispatched &&
                g_active.request.operation ==
                    AC_PREWORLD_OPERATION_ENTER) {
                g_candidate.header.mode =
                    AC_PREWORLD_MODE_ENTERING;
            }
            if (g_candidate.header.mode == AC_PREWORLD_MODE_IN_WORLD) {
                const bool needs_creation_correlation =
                    g_active.occupied &&
                    (g_active.request.operation ==
                         AC_PREWORLD_OPERATION_SUBMIT_CREATE ||
                     g_active.request.operation ==
                         AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES);
                void* persistent = needs_creation_correlation
                    ? *reinterpret_cast<void**>(
                        reinterpret_cast<uintptr_t>(flow) + 0x98u)
                    : nullptr;
                if (persistent) {
                    uintptr_t set =
                        reinterpret_cast<uintptr_t>(persistent) + 4u;
                    const uint32_t active_count =
                        *reinterpret_cast<uint32_t*>(set + 0x14u);
                    const uint32_t deleted_count =
                        *reinterpret_cast<uint32_t*>(set + 0x20u);
                    g_candidate.header.active_count = active_count;
                    g_candidate.header.deleted_count = deleted_count;
                    g_candidate.header.native_set_status =
                        *reinterpret_cast<uint32_t*>(set + 0x24u);
                    g_candidate.header.allowed_characters =
                        *reinterpret_cast<uint32_t*>(set + 0x28u);
                    g_candidate.header.selected_gid =
                        *reinterpret_cast<uint32_t*>(
                            reinterpret_cast<uintptr_t>(persistent) +
                            0x4Cu);
                    if (GatherArray(
                            reinterpret_cast<void*>(set),
                            set + 0x0Cu, active_count, false,
                            g_candidate) &&
                        GatherArray(
                            reinterpret_cast<void*>(set),
                            set + 0x18u, deleted_count, true,
                            g_candidate) &&
                        g_candidate.header.identity_count != 0u) {
                        g_last_roster = g_candidate;
                        g_have_last_roster = true;
                    }
                }
                const uint32_t bridge_epoch =
                    g_candidate.header.bridge_epoch;
                memset(&g_candidate, 0, sizeof(g_candidate));
                g_candidate.header.schema =
                    AC_PREWORLD_SNAPSHOT_SCHEMA;
                g_candidate.header.bridge_epoch = bridge_epoch;
                g_candidate.header.mode = AC_PREWORLD_MODE_IN_WORLD;
                g_candidate.header.flags =
                    AC_PREWORLD_SNAPSHOT_VALID |
                    AC_PREWORLD_SNAPSHOT_COMPLETE;
                return true;
            }
            const bool character_list =
                g_candidate.header.mode ==
                    AC_PREWORLD_MODE_CHARACTER_LIST;
            const bool entering =
                g_candidate.header.mode ==
                    AC_PREWORLD_MODE_ENTERING;
            const bool creating =
                g_candidate.header.mode ==
                    AC_PREWORLD_MODE_CREATING;
            if (!character_list && !entering && !creating) {
                g_candidate.header.invalid_reason =
                    AC_PREWORLD_INVALID_MODE;
                return false;
            }
            void* persistent = *reinterpret_cast<void**>(
                reinterpret_cast<uintptr_t>(flow) + 0x98u);
            if (!persistent) {
                g_candidate.header.invalid_reason =
                    AC_PREWORLD_INVALID_SOURCE_UNAVAILABLE;
                return false;
            }
            uintptr_t set = reinterpret_cast<uintptr_t>(persistent) + 4u;
            const uint32_t active_count =
                *reinterpret_cast<uint32_t*>(set + 0x14u);
            const uint32_t deleted_count =
                *reinterpret_cast<uint32_t*>(set + 0x20u);
            g_candidate.header.active_count = active_count;
            g_candidate.header.deleted_count = deleted_count;
            g_candidate.header.native_set_status =
                *reinterpret_cast<uint32_t*>(set + 0x24u);
            g_candidate.header.allowed_characters =
                *reinterpret_cast<uint32_t*>(set + 0x28u);
            g_candidate.header.selected_gid =
                *reinterpret_cast<uint32_t*>(
                    reinterpret_cast<uintptr_t>(persistent) + 0x4Cu);
            if (!GatherArray(
                    reinterpret_cast<void*>(set), set + 0x0Cu,
                    active_count, false, g_candidate) ||
                !GatherArray(
                    reinterpret_cast<void*>(set), set + 0x18u,
                    deleted_count, true, g_candidate)) {
                return false;
            }
              if (character_list) {
                  g_candidate.header.availability =
                      AC_PREWORLD_AVAILABLE_SELECT |
                      AC_PREWORLD_AVAILABLE_ENTER |
                      AC_PREWORLD_AVAILABLE_SHUTDOWN;
                  if (active_count <
                          g_candidate.header.allowed_characters) {
                      g_candidate.header.availability |=
                          AC_PREWORLD_AVAILABLE_CREATE;
                  }
                  for (uint32_t index = 0u;
                       index <
                           g_candidate.header.identity_count;
                       ++index) {
                      if ((g_candidate.identities[index].flags &
                              AC_PREWORLD_IDENTITY_DELETE_ELIGIBLE) !=
                              0u) {
                          g_candidate.header.availability |=
                              AC_PREWORLD_AVAILABLE_DELETE;
                          break;
                      }
                  }
              } else if (creating) {
                  g_candidate.header.availability =
                      AC_PREWORLD_AVAILABLE_CREATE |
                      AC_PREWORLD_AVAILABLE_SHUTDOWN;
              }
            g_candidate.header.flags =
                AC_PREWORLD_SNAPSHOT_VALID |
                AC_PREWORLD_SNAPSHOT_COMPLETE;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            g_candidate.header.invalid_reason = AC_PREWORLD_INVALID_FAULT;
            return false;
        }
    }

    void PublishStaleSnapshot(
            AcPreWorldSnapshot& published, uint32_t stale_reason) {
        AcBridge_PreWorldSnapshotBegin(&published);
        if (g_have_last_good) {
            memcpy(
                reinterpret_cast<uint8_t*>(&published) +
                    sizeof(uint32_t),
                reinterpret_cast<const uint8_t*>(&g_last_good) +
                    sizeof(uint32_t),
                sizeof(published) - sizeof(uint32_t));
            published.header.flags |= AC_PREWORLD_SNAPSHOT_STALE;
            published.header.stale_ticks =
                g_publication_policy.unstable_ticks;
            published.header.invalid_reason = stale_reason;
        } else {
            memcpy(
                reinterpret_cast<uint8_t*>(&published) +
                    sizeof(uint32_t),
                reinterpret_cast<const uint8_t*>(&g_candidate) +
                    sizeof(uint32_t),
                sizeof(published) - sizeof(uint32_t));
            published.header.flags = AC_PREWORLD_SNAPSHOT_STALE;
            published.header.stale_ticks =
                g_publication_policy.unstable_ticks;
        }
        AcBridge_PreWorldSnapshotEnd(&published);
    }

    void PublishCandidate(bool valid) {
        AcPreWorldSnapshot& published =
            g_shared->preworld_extension.snapshot;
        if (!valid) {
            const uint32_t stale_reason =
                g_candidate.header.invalid_reason != 0u
                    ? g_candidate.header.invalid_reason
                    : AC_PREWORLD_INVALID_UNSTABLE;
            if (AcPreWorldPublicationStep(
                    g_publication_policy, false, 0u, false,
                    stale_reason) ==
                AC_PREWORLD_PUBLICATION_STALE) {
                PublishStaleSnapshot(published, stale_reason);
            }
            return;
        }
        AcPreWorldSnapshot hashed = g_candidate;
        hashed.header.seq = 0u;
        hashed.header.generation_lo = 0u;
        hashed.header.generation_hi = 0u;
        hashed.header.content_hash_lo = 0u;
        hashed.header.content_hash_hi = 0u;
        const uint64_t hash = HashBytes(&hashed, sizeof(hashed));
        const bool content_changed =
            !g_have_last_good ||
            Join64(g_last_good.header.content_hash_lo,
                   g_last_good.header.content_hash_hi) != hash;
        const AcPreWorldPublicationAction action =
            AcPreWorldPublicationStep(
                g_publication_policy, true, hash,
                content_changed, AC_PREWORLD_INVALID_UNSTABLE);
        if (action == AC_PREWORLD_PUBLICATION_STALE) {
            PublishStaleSnapshot(
                published, AC_PREWORLD_INVALID_UNSTABLE);
            return;
        }
        if (action != AC_PREWORLD_PUBLICATION_FRESH) {
            return;
        }
        if (content_changed) {
            ++g_generation;
            if (g_generation == 0u) ++g_generation;
        }
        Split64(g_generation, &g_candidate.header.generation_lo,
                &g_candidate.header.generation_hi);
        Split64(hash, &g_candidate.header.content_hash_lo,
                &g_candidate.header.content_hash_hi);
        AcBridge_PreWorldSnapshotBegin(&published);
        memcpy(
            reinterpret_cast<uint8_t*>(&published) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(&g_candidate) +
                sizeof(uint32_t),
            sizeof(published) - sizeof(uint32_t));
        AcBridge_PreWorldSnapshotEnd(&published);
        g_last_good = g_candidate;
        g_have_last_good = true;
        if (g_candidate.header.identity_count != 0u) {
            g_last_roster = g_candidate;
            g_have_last_roster = true;
        }
    }

    const AcPreWorldIdentity* FindIdentity(uint32_t gid) {
        if (!g_have_last_good) return nullptr;
        for (uint32_t i = 0; i < g_last_good.header.identity_count; ++i) {
            if (g_last_good.identities[i].gid == gid) {
                return &g_last_good.identities[i];
            }
        }
        return nullptr;
    }
}
