// title_capture.cpp -- retail gmCharacterTitleUI semantic mirror (ADR 0036).

#include <windows.h>
#include "client_module.h"
#include <intrin.h>
#include <stdint.h>
#include <string.h>

#include "title_capture.h"

namespace {
    const uint32_t TITLE_UI_VTABLE_RVA = 0x3A82A0u;
    const uint32_t TITLE_NOTICE_VTABLE_RVA = 0x3A7FF8u;
    const uint32_t TITLE_TABLE_VTABLE_RVA = 0x3A7FE4u;
    const uint32_t SET_DISPLAY_TITLE_RVA = 0x2A6680u;

    const uint32_t TITLE_UI_SIZE = 0x624u;
    const uint32_t NOTICE_VTABLE_OFFSET = 0x5F8u;
    const uint32_t TITLE_TABLE_OFFSET = 0x608u;
    const uint32_t TABLE_DISPLAY_ID = 0x04u;
    const uint32_t TABLE_LIST_HEAD = 0x0Cu;
    const uint32_t TABLE_LIST_TAIL = 0x10u;
    const uint32_t TABLE_LIST_COUNT = 0x14u;
    const uint32_t LIST_NODE_NEXT = 0x04u;
    const uint32_t LIST_NODE_PREV = 0x08u;
    const uint32_t LIST_NODE_SIZE = 0x0Cu;
    const DWORD RESCAN_INTERVAL_MS = 1000u;
    const uint64_t OPERATION_TIMEOUT_MS = 10000u;

    typedef int (__cdecl* SetDisplayTitleFn)(uint32_t title_id);

    struct PendingOperation {
        bool active;
        uint32_t request_seq;
        uint32_t title_id;
        uint64_t expected_generation;
        uint64_t deadline_ms;
    };

    AcBridgeShared* g_shared = nullptr;
    HANDLE g_input_mutex = nullptr;
    uintptr_t g_title_ui = 0u;
    DWORD g_last_scan_tick = 0u;
    AcTitleSnapshot g_last{};
    bool g_ever_published = false;
    uint64_t g_generation = 0u;
    uint32_t g_bridge_epoch = 0u;
    uint32_t g_player_epoch = 0u;
    uint32_t g_last_player_iid = 0u;
    uint32_t g_last_native_player_iid = 0u;
    uint64_t g_last_native_identity = 0u;
    uint64_t g_required_native_identity = 0u;
    bool g_have_native_identity = false;
    bool g_waiting_for_native_refresh = false;
    PendingOperation g_pending{};

    uint32_t NextNonzero(uint32_t value) {
        ++value;
        return value != 0u ? value : 1u;
    }

    uint64_t Join64(uint32_t low, uint32_t high) {
        return static_cast<uint64_t>(low) |
            (static_cast<uint64_t>(high) << 32u);
    }

    void Split64(uint64_t value, uint32_t* low, uint32_t* high) {
        *low = static_cast<uint32_t>(value);
        *high = static_cast<uint32_t>(value >> 32u);
    }

    bool IsReadableRange(uintptr_t address, size_t bytes) {
        if (!address || !bytes || address + bytes < address) return false;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(address), &mbi, sizeof(mbi))) {
            return false;
        }
        if (mbi.State != MEM_COMMIT ||
            (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        const uintptr_t end =
            reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        return address + bytes <= end;
    }

    bool IsWritablePrivate(const MEMORY_BASIC_INFORMATION& mbi) {
        if (mbi.State != MEM_COMMIT || mbi.Type != MEM_PRIVATE) return false;
        if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
        const DWORD protect = mbi.Protect & 0xFFu;
        return protect == PAGE_READWRITE || protect == PAGE_WRITECOPY ||
            protect == PAGE_EXECUTE_READWRITE ||
            protect == PAGE_EXECUTE_WRITECOPY;
    }

    bool ValidateTitleUi(uintptr_t ui, uintptr_t base) {
        __try {
            if (!IsReadableRange(ui, TITLE_UI_SIZE)) return false;
            if (*reinterpret_cast<uintptr_t*>(ui) !=
                base + TITLE_UI_VTABLE_RVA) return false;
            if (*reinterpret_cast<uintptr_t*>(ui + NOTICE_VTABLE_OFFSET) !=
                base + TITLE_NOTICE_VTABLE_RVA) return false;
            const uintptr_t table = ui + TITLE_TABLE_OFFSET;
            if (*reinterpret_cast<uintptr_t*>(table) !=
                base + TITLE_TABLE_VTABLE_RVA) return false;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    uintptr_t FindTitleUi(uintptr_t base) {
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        uintptr_t cursor =
            reinterpret_cast<uintptr_t>(info.lpMinimumApplicationAddress);
        const uintptr_t limit =
            reinterpret_cast<uintptr_t>(info.lpMaximumApplicationAddress);
        const uintptr_t expected = base + TITLE_UI_VTABLE_RVA;
        uintptr_t match = 0u;
        uint32_t matches = 0u;
        while (cursor < limit) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (!VirtualQuery(reinterpret_cast<const void*>(cursor), &mbi, sizeof(mbi))) break;
            const uintptr_t region = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
            const uintptr_t next = region + mbi.RegionSize;
            if (next <= cursor) break;
            if (IsWritablePrivate(mbi) && mbi.RegionSize >= sizeof(uintptr_t)) {
                __try {
                    uintptr_t p = (region + sizeof(uintptr_t) - 1u) &
                        ~(sizeof(uintptr_t) - 1u);
                    const uintptr_t end = next - sizeof(uintptr_t) + 1u;
                    for (; p < end; p += sizeof(uintptr_t)) {
                        if (*reinterpret_cast<uintptr_t*>(p) == expected &&
                            ValidateTitleUi(p, base)) {
                            match = p;
                            if (++matches > 1u) return 0u;
                        }
                    }
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    // A heap region changed protection during the scan.
                }
            }
            cursor = next;
        }
        return matches == 1u ? match : 0u;
    }

    uintptr_t EnsureTitleUi(uintptr_t base) {
        if (g_title_ui && ValidateTitleUi(g_title_ui, base)) return g_title_ui;
        g_title_ui = 0u;
        const DWORD now = GetTickCount();
        if (g_last_scan_tick && now - g_last_scan_tick < RESCAN_INTERVAL_MS) return 0u;
        g_last_scan_tick = now;
        g_title_ui = FindTitleUi(base);
        return g_title_ui;
    }

    uint64_t MixIdentity(uint64_t value, uint64_t word) {
        value ^= word;
        return value * 1099511628211ull;
    }

    bool Gather(uintptr_t base, uint32_t player_iid, AcTitleSnapshot* out,
            uint64_t* native_identity) {
        *native_identity = 0u;
        out->schema = AC_TITLE_SCHEMA;
        out->byte_size = sizeof(*out);
        out->bridge_epoch = g_bridge_epoch;
        out->player_epoch = g_player_epoch;
        out->player_iid = player_iid;
        if (!player_iid) return true;
        const uintptr_t ui = EnsureTitleUi(base);
        if (!ui) return true;
        __try {
            if (!ValidateTitleUi(ui, base)) return false;
            const uintptr_t table = ui + TITLE_TABLE_OFFSET;
            const uint32_t count =
                *reinterpret_cast<uint32_t*>(table + TABLE_LIST_COUNT);
            if (count > AC_TITLE_MAX_ENTRIES) {
                out->flags = AC_TITLE_SNAPSHOT_OVERFLOW;
                return true;
            }
            const uintptr_t head =
                *reinterpret_cast<uintptr_t*>(table + TABLE_LIST_HEAD);
            const uintptr_t tail =
                *reinterpret_cast<uintptr_t*>(table + TABLE_LIST_TAIL);
            uintptr_t node = head;
            uintptr_t previous = 0u;
            for (uint32_t i = 0u; i < count; ++i) {
                if (!IsReadableRange(node, LIST_NODE_SIZE)) return false;
                if (*reinterpret_cast<uintptr_t*>(node + LIST_NODE_PREV) != previous) {
                    return false;
                }
                const uint32_t id = *reinterpret_cast<uint32_t*>(node);
                if (!id) return false;
                for (uint32_t j = 0u; j < i; ++j) {
                    if (out->title_ids[j] == id) return false;
                }
                out->title_ids[i] = id;
                previous = node;
                node = *reinterpret_cast<uintptr_t*>(node + LIST_NODE_NEXT);
            }
            if (node != 0u || (count != 0u && previous != tail) ||
                (count == 0u && (head != 0u || tail != 0u))) return false;
            out->display_title_id =
                *reinterpret_cast<uint32_t*>(table + TABLE_DISPLAY_ID);
            if (out->display_title_id != 0u) {
                bool found = false;
                for (uint32_t i = 0u; i < count; ++i) {
                    if (out->title_ids[i] == out->display_title_id) found = true;
                }
                if (!found) return false;
            }
            out->title_count = count;
            out->flags = AC_TITLE_SNAPSHOT_VALID | AC_TITLE_SNAPSHOT_COMPLETE;
            uint64_t identity = 1469598103934665603ull;
            identity = MixIdentity(identity, static_cast<uint64_t>(ui));
            identity = MixIdentity(identity, static_cast<uint64_t>(head));
            identity = MixIdentity(identity, static_cast<uint64_t>(tail));
            identity = MixIdentity(identity, out->display_title_id);
            identity = MixIdentity(identity, count);
            for (uint32_t i = 0u; i < count; ++i) {
                identity = MixIdentity(identity, out->title_ids[i]);
            }
            *native_identity = identity;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    bool Equivalent(const AcTitleSnapshot& a, const AcTitleSnapshot& b) {
        if (a.flags != b.flags || a.bridge_epoch != b.bridge_epoch ||
            a.player_epoch != b.player_epoch || a.player_iid != b.player_iid ||
            a.display_title_id != b.display_title_id ||
            a.title_count != b.title_count) return false;
        return a.title_count == 0u ||
            memcmp(a.title_ids, b.title_ids,
                static_cast<size_t>(a.title_count) * sizeof(uint32_t)) == 0;
    }

    void Publish(AcBridgeShared* shared, AcTitleSnapshot* value,
            uint64_t observed_frame) {
        if (g_ever_published && Equivalent(*value, g_last)) return;
        ++g_generation;
        if (!g_generation) ++g_generation;
        Split64(g_generation, &value->generation_lo, &value->generation_hi);
        Split64(observed_frame,
            &value->observed_frame_lo, &value->observed_frame_hi);
        AcTitleSnapshot& destination = shared->title_extension.snapshot;
        const uint32_t sequence = destination.seq;
        AcBridge_TitleSnapshotBegin(&destination);
        memcpy(reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
            sizeof(*value) - sizeof(uint32_t));
        destination.seq = sequence + 1u;
        AcBridge_TitleSnapshotEnd(&destination);
        g_last = *value;
        g_ever_published = true;
    }

    bool LockInput() {
        if (!g_input_mutex) return false;
        const DWORD wait = WaitForSingleObject(g_input_mutex, 0u);
        return wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
    }

    void UnlockInput() {
        if (g_input_mutex) ReleaseMutex(g_input_mutex);
    }

    bool IsEarned(const AcTitleSnapshot& snapshot, uint32_t title_id) {
        for (uint32_t i = 0u; i < snapshot.title_count; ++i) {
            if (snapshot.title_ids[i] == title_id) return true;
        }
        return false;
    }

    void Finish(AcTitleMailbox& mailbox, uint32_t terminal,
            uint32_t error, uint64_t generation) {
        mailbox.dispatch_state = AC_TITLE_DISPATCH_TERMINAL;
        mailbox.terminal_request_seq = g_pending.request_seq;
        mailbox.terminal_state = terminal;
        mailbox.error_code = error;
        Split64(generation,
            &mailbox.observed_generation_lo,
            &mailbox.observed_generation_hi);
        g_pending = PendingOperation{};
    }
}

void AcBridge_TitleInitialize(AcBridgeShared* shared, HANDLE input_mutex) {
    g_shared = shared;
    g_input_mutex = input_mutex;
    g_title_ui = 0u;
    g_last_scan_tick = 0u;
    g_last = AcTitleSnapshot{};
    g_ever_published = false;
    g_generation = 0u;
    g_player_epoch = 0u;
    g_last_player_iid = 0u;
    g_last_native_player_iid = 0u;
    g_last_native_identity = 0u;
    g_required_native_identity = 0u;
    g_have_native_identity = false;
    g_waiting_for_native_refresh = false;
    g_pending = PendingOperation{};
    if (!shared || !input_mutex) return;
    const DWORD wait = WaitForSingleObject(input_mutex, 2000u);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        g_input_mutex = nullptr;
        return;
    }
    AcTitleExtension& extension = shared->title_extension;
    g_bridge_epoch = NextNonzero(extension.snapshot.bridge_epoch);
    const bool current = extension.snapshot.schema == AC_TITLE_SCHEMA &&
        extension.snapshot.byte_size == sizeof(AcTitleSnapshot) &&
        extension.mailbox.schema == AC_TITLE_MAILBOX_SCHEMA;
    const bool retained_terminal = current &&
        extension.mailbox.dispatch_state == AC_TITLE_DISPATCH_TERMINAL &&
        extension.mailbox.terminal_request_seq != 0u &&
        extension.mailbox.terminal_ack_seq !=
            extension.mailbox.terminal_request_seq;
    const AcTitleMailbox retained = extension.mailbox;
    const bool abandoned = current && !retained_terminal &&
        extension.mailbox.dispatch_state != AC_TITLE_DISPATCH_NONE;
    memset(&extension, 0, sizeof(extension));
    extension.snapshot.schema = AC_TITLE_SCHEMA;
    extension.snapshot.byte_size = sizeof(AcTitleSnapshot);
    extension.snapshot.bridge_epoch = g_bridge_epoch;
    extension.mailbox.schema = AC_TITLE_MAILBOX_SCHEMA;
    extension.mailbox.bridge_epoch = g_bridge_epoch;
    if (retained_terminal) {
        extension.mailbox = retained;
    } else if (abandoned) {
        extension.mailbox = retained;
        extension.mailbox.bridge_epoch = g_bridge_epoch;
        extension.mailbox.dispatch_state = AC_TITLE_DISPATCH_TERMINAL;
        extension.mailbox.terminal_request_seq = retained.accepted_seq;
        extension.mailbox.terminal_state = AC_TITLE_TERMINAL_INDETERMINATE;
        extension.mailbox.error_code = AC_TITLE_ERROR_NATIVE_NOT_READY;
    }
    ReleaseMutex(input_mutex);
}

void AcBridge_TitleShutdown() {
    g_pending = PendingOperation{};
    g_title_ui = 0u;
    g_waiting_for_native_refresh = false;
    g_shared = nullptr;
    g_input_mutex = nullptr;
}

void AcBridge_UpdateTitles(
        AcBridgeShared* shared, uint32_t player_iid, uint64_t observed_frame) {
    if (!shared || shared != g_shared) return;
    if (player_iid != g_last_player_iid) {
        if (player_iid != 0u) {
            g_waiting_for_native_refresh = g_have_native_identity &&
                g_last_native_player_iid != 0u &&
                g_last_native_player_iid != player_iid;
            g_required_native_identity = g_last_native_identity;
        } else {
            g_waiting_for_native_refresh = false;
        }
        g_last_player_iid = player_iid;
        g_player_epoch = NextNonzero(g_player_epoch);
        g_title_ui = 0u;
        g_last_scan_tick = 0u;
    }
    HMODULE module = AcClientModule();
    AcTitleSnapshot next{};
    uint64_t native_identity = 0u;
    if (!module || !Gather(reinterpret_cast<uintptr_t>(module), player_iid,
            &next, &native_identity)) {
        g_title_ui = 0u;
        next = AcTitleSnapshot{};
        next.schema = AC_TITLE_SCHEMA;
        next.byte_size = sizeof(next);
        next.bridge_epoch = g_bridge_epoch;
        next.player_epoch = g_player_epoch;
        next.player_iid = player_iid;
    }
    if ((next.flags & (AC_TITLE_SNAPSHOT_VALID | AC_TITLE_SNAPSHOT_COMPLETE)) ==
            (AC_TITLE_SNAPSHOT_VALID | AC_TITLE_SNAPSHOT_COMPLETE)) {
        if (g_waiting_for_native_refresh &&
                native_identity == g_required_native_identity) {
            // The UI object still exposes the previous character's exact table.
            // Publish no ids until a native table replacement is observable.
            next = AcTitleSnapshot{};
            next.schema = AC_TITLE_SCHEMA;
            next.byte_size = sizeof(next);
            next.bridge_epoch = g_bridge_epoch;
            next.player_epoch = g_player_epoch;
            next.player_iid = player_iid;
        } else {
            g_waiting_for_native_refresh = false;
            g_last_native_identity = native_identity;
            g_last_native_player_iid = player_iid;
            g_have_native_identity = true;
        }
    }
    Publish(shared, &next, observed_frame);
}

void AcBridge_TickTitleOperations(AcBridgeShared* shared, uint32_t player_iid) {
    if (!shared || shared != g_shared || !LockInput()) return;
    AcTitleExtension& extension = shared->title_extension;
    AcTitleMailbox& mailbox = extension.mailbox;
    if (mailbox.dispatch_state == AC_TITLE_DISPATCH_TERMINAL &&
        mailbox.terminal_request_seq != 0u &&
        mailbox.terminal_ack_seq == mailbox.terminal_request_seq) {
        const uint32_t publish_seq = mailbox.publish_seq;
        memset(&mailbox, 0, sizeof(mailbox));
        mailbox.publish_seq = publish_seq;
        mailbox.accepted_seq = publish_seq;
        mailbox.schema = AC_TITLE_MAILBOX_SCHEMA;
        mailbox.bridge_epoch = g_bridge_epoch;
    }
    if (g_pending.active) {
        const AcTitleSnapshot snapshot = extension.snapshot;
        const uint64_t generation =
            Join64(snapshot.generation_lo, snapshot.generation_hi);
        if ((snapshot.flags & (AC_TITLE_SNAPSHOT_VALID |
                AC_TITLE_SNAPSHOT_COMPLETE)) ==
                (AC_TITLE_SNAPSHOT_VALID | AC_TITLE_SNAPSHOT_COMPLETE) &&
            generation > g_pending.expected_generation &&
            snapshot.display_title_id == g_pending.title_id) {
            Finish(mailbox, AC_TITLE_TERMINAL_SUCCEEDED,
                AC_TITLE_ERROR_NONE, generation);
        } else if (GetTickCount64() >= g_pending.deadline_ms) {
            Finish(mailbox, AC_TITLE_TERMINAL_INDETERMINATE,
                AC_TITLE_ERROR_TIMEOUT, generation);
        }
        UnlockInput();
        return;
    }
    if (mailbox.publish_seq == 0u ||
        mailbox.publish_seq != mailbox.accepted_seq + 1u ||
        mailbox.dispatch_state != AC_TITLE_DISPATCH_NONE) {
        UnlockInput();
        return;
    }
    const uint32_t request_seq = mailbox.publish_seq;
    mailbox.accepted_seq = request_seq;
    mailbox.dispatch_state = AC_TITLE_DISPATCH_ACCEPTED;
    uint32_t error = AC_TITLE_ERROR_NONE;
    const AcTitleSnapshot snapshot = extension.snapshot;
    const uint64_t generation =
        Join64(snapshot.generation_lo, snapshot.generation_hi);
    if (mailbox.schema != AC_TITLE_MAILBOX_SCHEMA || !mailbox.title_id) {
        error = AC_TITLE_ERROR_INVALID_REQUEST;
    } else if (mailbox.bridge_epoch != snapshot.bridge_epoch) {
        error = AC_TITLE_ERROR_STALE_EPOCH;
    } else if (mailbox.player_iid != player_iid ||
        mailbox.player_epoch != snapshot.player_epoch) {
        error = AC_TITLE_ERROR_STALE_PLAYER;
    } else if (Join64(mailbox.expected_generation_lo,
            mailbox.expected_generation_hi) != generation) {
        error = AC_TITLE_ERROR_STALE_GENERATION;
    } else if ((snapshot.flags & (AC_TITLE_SNAPSHOT_VALID |
            AC_TITLE_SNAPSHOT_COMPLETE)) !=
            (AC_TITLE_SNAPSHOT_VALID | AC_TITLE_SNAPSHOT_COMPLETE)) {
        error = AC_TITLE_ERROR_NATIVE_NOT_READY;
    } else if (!IsEarned(snapshot, mailbox.title_id)) {
        error = AC_TITLE_ERROR_NOT_EARNED;
    } else if (mailbox.title_id == snapshot.display_title_id) {
        error = AC_TITLE_ERROR_INVALID_REQUEST;
    }
    if (error != AC_TITLE_ERROR_NONE) {
        g_pending.active = true;
        g_pending.request_seq = request_seq;
        Finish(mailbox, AC_TITLE_TERMINAL_REJECTED, error, generation);
        UnlockInput();
        return;
    }
    g_pending.active = true;
    g_pending.request_seq = request_seq;
    g_pending.title_id = mailbox.title_id;
    g_pending.expected_generation = generation;
    g_pending.deadline_ms = GetTickCount64() + OPERATION_TIMEOUT_MS;
    mailbox.dispatch_state = AC_TITLE_DISPATCH_NATIVE;
    const uint32_t title_id = mailbox.title_id;
    UnlockInput();

    HMODULE module = AcClientModule();
    int returned = 0;
    uint32_t native_error = AC_TITLE_ERROR_NONE;
    if (!module) {
        native_error = AC_TITLE_ERROR_NATIVE_NOT_READY;
    } else {
        SetDisplayTitleFn invoke = reinterpret_cast<SetDisplayTitleFn>(
            reinterpret_cast<uintptr_t>(module) + SET_DISPLAY_TITLE_RVA);
        __try {
            returned = invoke(title_id);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            native_error = AC_TITLE_ERROR_NATIVE_EXCEPTION;
        }
        if (native_error == AC_TITLE_ERROR_NONE && returned == 0) {
            native_error = AC_TITLE_ERROR_NATIVE_REJECTED;
        }
    }
    if (native_error != AC_TITLE_ERROR_NONE && LockInput()) {
        if (g_pending.active && g_pending.request_seq == request_seq) {
            Finish(mailbox, AC_TITLE_TERMINAL_REJECTED,
                native_error, generation);
        }
        UnlockInput();
    }
}
