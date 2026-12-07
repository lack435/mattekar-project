// player_options.cpp -- ADR 0021 P4 authoritative option transport.

#include <windows.h>
#include "client_module.h"
#include <intrin.h>
#include <stdint.h>
#include <string.h>

#include "player_options.h"
#include "player_option_channel.h"
#include "diag_log.h"

namespace {
    const uintptr_t PLAYER_SYSTEM_RVA = 0x47119Cu;
    const uintptr_t CLIENT_PLAYER_MODULE_OFFSET = 0x30u;
    const uintptr_t PLAYER_MODULE_OFFSET = 0x34u;
    const uintptr_t GET_OPTION_RVA = 0x1D4AF0u;
    const uintptr_t SET_OPTION_RVA = 0x1D4F20u;
    const uintptr_t GET_DEFAULT_OPTION_RVA = 0x1D3A30u;
    // CPlayerModule::SaveToServer: sends the dirty module as CharacterOptionsEvent (0x01A1).
    const uintptr_t SAVE_PLAYER_OPTIONS_RVA = 0x19B670u;

    typedef bool (__thiscall *GetOptionFn)(void*, uint32_t);
    typedef void (__thiscall *SetOptionFn)(void*, uint32_t, bool);
    typedef bool (__stdcall *GetDefaultOptionFn)(uint32_t);
    using SavePlayerOptionsFn = void (__thiscall *)(void*, bool);

    struct PendingOperation {
        bool active;
        AcPlayerOptionMailbox request;
        uint32_t request_seq;
        uint32_t before_value;
        uint32_t native_result;
        uint64_t started_ms;
    };

    AcBridgeShared* g_shared = nullptr;
    HANDLE g_input_mutex = nullptr;
    AcPlayerOptionSnapshot g_scratch{};
    AcPlayerOptionSnapshot g_last{};
    bool g_ever_published = false;
    uint64_t g_generation = 0u;
    bool g_defaults_initialized = false;
    uint32_t g_defaults_lo = 0u;
    uint32_t g_defaults_hi = 0u;
    PendingOperation g_pending{};

    void Split64(uint64_t value, uint32_t* low, uint32_t* high) {
        *low = static_cast<uint32_t>(value);
        *high = static_cast<uint32_t>(value >> 32);
    }

    bool IsReadableRange(uintptr_t address, size_t bytes) {
        if (!address || !bytes || address + bytes < address) return false;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(
                reinterpret_cast<const void*>(address), &mbi, sizeof(mbi))) {
            return false;
        }
        if (mbi.State != MEM_COMMIT ||
            (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
            return false;
        }
        const uintptr_t end =
            reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        return address + bytes <= end;
    }

    bool LockInput() {
        if (!g_input_mutex) return false;
        const DWORD wait = WaitForSingleObject(g_input_mutex, 0u);
        return wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
    }

    void UnlockInput() {
        if (g_input_mutex) ReleaseMutex(g_input_mutex);
    }

    void SetBit(uint32_t option_id, bool value,
                uint32_t* low, uint32_t* high) {
        uint32_t* word = option_id < 32u ? low : high;
        const uint32_t bit = 1u << (option_id & 31u);
        if (value) *word |= bit;
        else *word &= ~bit;
    }

    int Gather(AcBridgeShared* shared, uint32_t player_iid,
               AcPlayerOptionSnapshot* out) {
        out->schema = AC_PLAYER_OPTION_SCHEMA;
        out->byte_size = sizeof(AcPlayerOptionSnapshot);
        out->bridge_epoch = shared->inventory_extension.header.bridge_epoch;
        out->player_epoch =
            shared->inventory_extension.inventory.header.player_epoch;
        out->player_iid = player_iid;
        out->supported_lo = AcBridge_PlayerOptionSupportedLow();
        out->supported_hi = AcBridge_PlayerOptionSupportedHigh();
        if (!player_iid) return 0;

        HMODULE module = AcClientModule();
        if (!module) return -1;
        const uintptr_t base = reinterpret_cast<uintptr_t>(module);
        __try {
            const uintptr_t player_system =
                *reinterpret_cast<uintptr_t*>(base + PLAYER_SYSTEM_RVA);
            if (!player_system || !IsReadableRange(
                    player_system, PLAYER_MODULE_OFFSET + sizeof(uintptr_t))) {
                return -1;
            }
            void* player_module =
                reinterpret_cast<void*>(player_system + PLAYER_MODULE_OFFSET);
            GetOptionFn get_option =
                reinterpret_cast<GetOptionFn>(base + GET_OPTION_RVA);
            GetDefaultOptionFn get_default =
                reinterpret_cast<GetDefaultOptionFn>(
                    base + GET_DEFAULT_OPTION_RVA);
            if (!g_defaults_initialized) {
                uint32_t defaults_lo = 0u;
                uint32_t defaults_hi = 0u;
                for (uint32_t option = 0u;
                     option < AC_PLAYER_OPTION_COUNT; ++option) {
                    SetBit(option, get_default(option),
                        &defaults_lo, &defaults_hi);
                }
                g_defaults_lo = defaults_lo;
                g_defaults_hi = defaults_hi;
                g_defaults_initialized = true;
            }
            out->defaults_lo = g_defaults_lo;
            out->defaults_hi = g_defaults_hi;
            for (uint32_t option = 0u;
                 option < AC_PLAYER_OPTION_COUNT; ++option) {
                SetBit(option, get_option(player_module, option),
                    &out->values_lo, &out->values_hi);
            }
            out->flags = AC_PLAYER_OPTION_SNAPSHOT_VALID |
                AC_PLAYER_OPTION_SNAPSHOT_COMPLETE;
            return 1;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return -1;
        }
    }

    void Publish(AcBridgeShared* shared, AcPlayerOptionSnapshot* value) {
        value->generation_lo = 0u;
        value->generation_hi = 0u;
        value->observed_frame_lo = 0u;
        value->observed_frame_hi = 0u;
        if (g_ever_published &&
            !AcBridge_PlayerOptionIdentityChanged(*value, g_last)) {
            return;
        }
        ++g_generation;
        if (!g_generation) ++g_generation;
        Split64(g_generation,
            &value->generation_lo, &value->generation_hi);
        const uint32_t active = shared->control.active_index & 1u;
        Split64(shared->buffers[active].header.frame_index,
            &value->observed_frame_lo, &value->observed_frame_hi);

        AcPlayerOptionSnapshot& destination =
            shared->player_option_extension.snapshot;
        const uint32_t sequence = destination.seq;
        AcBridge_PlayerOptionSnapshotBegin(&destination);
        memcpy(
            reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
            sizeof(*value) - sizeof(uint32_t));
        destination.seq = sequence + 1u;
        AcBridge_PlayerOptionSnapshotEnd(&destination);

        value->generation_lo = 0u;
        value->generation_hi = 0u;
        value->observed_frame_lo = 0u;
        value->observed_frame_hi = 0u;
        g_last = *value;
        g_ever_published = true;
    }

    void ClearMailbox(
            AcPlayerOptionMailbox* mailbox, uint32_t bridge_epoch) {
        const uint32_t accepted = mailbox->accepted_seq;
        const uint32_t ack = mailbox->terminal_ack_seq;
        memset(mailbox, 0, sizeof(*mailbox));
        mailbox->publish_seq = accepted;
        mailbox->accepted_seq = accepted;
        mailbox->terminal_ack_seq = ack;
        mailbox->schema = AC_PLAYER_OPTION_MAILBOX_SCHEMA;
        mailbox->bridge_epoch = bridge_epoch;
    }

    bool ResultSlotAvailable(const AcPlayerOptionExtension& extension) {
        return extension.result_control.result_publish_seq == 0u ||
            extension.mailbox.terminal_ack_seq ==
                extension.result_control.result_publish_seq;
    }

    void PublishResult(
            AcPlayerOptionExtension* extension,
            const AcPlayerOptionMailbox& request,
            uint32_t request_seq, uint32_t before_value,
            uint32_t after_value, uint32_t native_result,
            uint32_t terminal_state, uint32_t error_code,
            uint32_t flags) {
        AcPlayerOptionResultControl& control = extension->result_control;
        const uint32_t result_seq =
            AcBridge_InventorySeqNext(control.result_publish_seq);
        const uint64_t request_id =
            static_cast<uint64_t>(request.request_id_lo) |
            (static_cast<uint64_t>(request.request_id_hi) << 32);
        const uint64_t submitted_generation =
            static_cast<uint64_t>(request.expected_generation_lo) |
            (static_cast<uint64_t>(request.expected_generation_hi) << 32);
        const uint64_t observed_generation =
            AcBridge_PlayerOptionGeneration(extension->snapshot);
        const uint64_t normalized_request_id =
            AcBridge_PlayerOptionNonzero64(request_id, 1u);
        const uint64_t normalized_generation =
            AcBridge_PlayerOptionNonzero64(
                submitted_generation, observed_generation);
        AcPlayerOptionResult next{};
        next.request_seq = request_seq;
        Split64(normalized_request_id,
            &next.request_id_lo, &next.request_id_hi);
        next.submitted_bridge_epoch = AcBridge_PlayerOptionNonzero(
            request.bridge_epoch, extension->snapshot.bridge_epoch);
        next.submitted_player_epoch = AcBridge_PlayerOptionNonzero(
            request.player_epoch, extension->snapshot.player_epoch);
        next.submitted_player_iid = AcBridge_PlayerOptionNonzero(
            request.player_iid, extension->snapshot.player_iid);
        Split64(normalized_generation,
            &next.submitted_generation_lo,
            &next.submitted_generation_hi);
        next.option_id = AcBridge_PlayerOptionResultOptionId(
            request.option_id);
        next.desired_value = AcBridge_PlayerOptionResultDesiredValue(
            request.desired_value);
        next.terminal_state = terminal_state;
        next.error_code = error_code;
        next.native_result = native_result;
        next.flags = AC_PLAYER_OPTION_RESULT_TERMINAL | flags;
        next.before_value = before_value;
        next.after_value = after_value;
        next.observed_bridge_epoch = extension->snapshot.bridge_epoch;
        next.observed_player_epoch = extension->snapshot.player_epoch;
        next.observed_player_iid = extension->snapshot.player_iid;
        next.observed_generation_lo = extension->snapshot.generation_lo;
        next.observed_generation_hi = extension->snapshot.generation_hi;

        AcBridge_PlayerOptionResultBegin(&control);
        control.schema = AC_PLAYER_OPTION_RESULT_SCHEMA;
        control.byte_size = sizeof(AcPlayerOptionResult);
        control.bridge_epoch = extension->snapshot.bridge_epoch;
        control.flags = next.flags;
        extension->result = next;
        _ReadWriteBarrier();
        _InterlockedExchange(
            reinterpret_cast<long volatile*>(
                &extension->result.published_seq),
            static_cast<long>(result_seq));
        _ReadWriteBarrier();
        _InterlockedExchange(
            reinterpret_cast<long volatile*>(
                &control.result_publish_seq),
            static_cast<long>(result_seq));
        AcBridge_PlayerOptionResultEnd(&control);

        extension->mailbox.terminal_request_seq = request_seq;
        extension->mailbox.terminal_result_seq = result_seq;
        extension->mailbox.terminal_state = terminal_state;
        extension->mailbox.error_code = error_code;
        extension->mailbox.schema = AC_PLAYER_OPTION_MAILBOX_SCHEMA;
        extension->mailbox.request_id_lo = next.request_id_lo;
        extension->mailbox.request_id_hi = next.request_id_hi;
        extension->mailbox.bridge_epoch = next.submitted_bridge_epoch;
        extension->mailbox.player_epoch = next.submitted_player_epoch;
        extension->mailbox.player_iid = next.submitted_player_iid;
        extension->mailbox.expected_generation_lo =
            next.submitted_generation_lo;
        extension->mailbox.expected_generation_hi =
            next.submitted_generation_hi;
        extension->mailbox.option_id = next.option_id;
        extension->mailbox.desired_value = next.desired_value;
        extension->mailbox._reserved[0] = 0u;
        extension->mailbox._reserved[1] = 0u;
        extension->mailbox.dispatch_state =
            AC_PLAYER_OPTION_DISPATCH_TERMINAL;
    }

    void FinishPending(
            AcPlayerOptionExtension* extension,
            uint32_t terminal_state, uint32_t error_code,
            uint32_t flags) {
        const bool after = AcBridge_PlayerOptionBit(
            extension->snapshot.values_lo,
            extension->snapshot.values_hi,
            g_pending.request.option_id);
        PublishResult(extension, g_pending.request,
            g_pending.request_seq, g_pending.before_value,
            after ? 1u : 0u, g_pending.native_result,
            terminal_state, error_code, flags);
        g_pending = PendingOperation{};
    }
}

void AcBridge_PlayerOptionsInitialize(
        AcBridgeShared* shared, HANDLE input_mutex) {
    g_shared = nullptr;
    g_input_mutex = input_mutex;
    g_scratch = AcPlayerOptionSnapshot{};
    g_last = AcPlayerOptionSnapshot{};
    g_ever_published = false;
    g_generation = 0u;
    g_defaults_initialized = false;
    g_defaults_lo = 0u;
    g_defaults_hi = 0u;
    g_pending = PendingOperation{};
    if (!shared || !input_mutex) return;

    const DWORD wait = WaitForSingleObject(input_mutex, 2000u);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        AcBridge_DiagLog(
                         "player options disabled: input mutex unavailable");
        g_input_mutex = nullptr;
        return;
    }

    AcPlayerOptionExtension& extension =
        shared->player_option_extension;
    const bool current =
        extension.snapshot.schema == AC_PLAYER_OPTION_SCHEMA &&
        extension.snapshot.byte_size == sizeof(AcPlayerOptionSnapshot) &&
        extension.mailbox.schema == AC_PLAYER_OPTION_MAILBOX_SCHEMA &&
        extension.result_control.schema == AC_PLAYER_OPTION_RESULT_SCHEMA;
    const bool retained_terminal = current &&
        extension.mailbox.dispatch_state ==
            AC_PLAYER_OPTION_DISPATCH_TERMINAL &&
        extension.mailbox.terminal_result_seq != 0u &&
        extension.mailbox.terminal_result_seq ==
            extension.result_control.result_publish_seq &&
        extension.result.published_seq ==
            extension.result_control.result_publish_seq &&
        extension.mailbox.terminal_ack_seq !=
            extension.result_control.result_publish_seq;
    const bool abandoned = current && !retained_terminal &&
        (extension.mailbox.dispatch_state ==
            AC_PLAYER_OPTION_DISPATCH_ACCEPTED ||
         extension.mailbox.dispatch_state ==
            AC_PLAYER_OPTION_DISPATCH_NATIVE) &&
        extension.mailbox.publish_seq != 0u;

    const AcPlayerOptionSnapshot old_snapshot = extension.snapshot;
    const AcPlayerOptionMailbox old_mailbox = extension.mailbox;
    const AcPlayerOptionResultControl old_control =
        extension.result_control;
    const AcPlayerOptionResult old_result = extension.result;
    const uint32_t bridge_epoch =
        shared->inventory_extension.header.bridge_epoch != 0u
            ? shared->inventory_extension.header.bridge_epoch : 1u;
    memset(&extension, 0, sizeof(extension));
    extension.snapshot.schema = AC_PLAYER_OPTION_SCHEMA;
    extension.snapshot.byte_size = sizeof(AcPlayerOptionSnapshot);
    extension.snapshot.bridge_epoch = bridge_epoch;
    if (current) {
        extension.snapshot.seq =
            AcBridge_PlayerOptionEvenSequence(old_snapshot.seq);
    }
    extension.mailbox.schema = AC_PLAYER_OPTION_MAILBOX_SCHEMA;
    extension.mailbox.bridge_epoch = bridge_epoch;
    extension.result_control.schema = AC_PLAYER_OPTION_RESULT_SCHEMA;
    extension.result_control.byte_size = sizeof(AcPlayerOptionResult);
    extension.result_control.bridge_epoch = bridge_epoch;
    if (retained_terminal) {
        extension.mailbox = old_mailbox;
        extension.result_control = old_control;
        extension.result = old_result;
    } else if (abandoned) {
        extension.mailbox = old_mailbox;
        extension.result_control.result_publish_seq =
            old_control.result_publish_seq;
        PublishResult(&extension, old_mailbox,
            old_mailbox.publish_seq, 0u, 0u, 0u,
            AC_PLAYER_OPTION_TERMINAL_INDETERMINATE,
            AC_PLAYER_OPTION_ERROR_STALE_EPOCH,
            AC_PLAYER_OPTION_RESULT_NONE);
    } else if (current) {
        extension.mailbox.publish_seq = old_mailbox.accepted_seq;
        extension.mailbox.accepted_seq = old_mailbox.accepted_seq;
        extension.mailbox.terminal_ack_seq =
            old_control.result_publish_seq;
        extension.result_control.result_publish_seq =
            old_control.result_publish_seq;
    }
    g_shared = shared;
    ReleaseMutex(input_mutex);
}

void AcBridge_PlayerOptionsShutdown() {
    g_pending = PendingOperation{};
    g_shared = nullptr;
    g_input_mutex = nullptr;
}

void AcBridge_UpdatePlayerOptions(
        AcBridgeShared* shared, uint32_t player_iid) {
    if (!shared || shared != g_shared) return;
    memset(&g_scratch, 0, sizeof(g_scratch));
    Gather(shared, player_iid, &g_scratch);
    Publish(shared, &g_scratch);
}

void AcBridge_TickPlayerOptionOperations(
        AcBridgeShared* shared, uint32_t player_iid) {
    if (!shared || shared != g_shared) return;
    AcPlayerOptionExtension& extension =
        shared->player_option_extension;
    if (!LockInput()) return;

    if (extension.mailbox.terminal_result_seq != 0u &&
        extension.mailbox.terminal_ack_seq ==
            extension.mailbox.terminal_result_seq) {
        ClearMailbox(
            &extension.mailbox, extension.snapshot.bridge_epoch);
    }

    if (g_pending.active) {
        if (extension.snapshot.bridge_epoch !=
                g_pending.request.bridge_epoch) {
            FinishPending(&extension,
                AC_PLAYER_OPTION_TERMINAL_INDETERMINATE,
                AC_PLAYER_OPTION_ERROR_STALE_EPOCH,
                AC_PLAYER_OPTION_RESULT_NONE);
        } else if (!player_iid ||
            extension.snapshot.player_epoch !=
                g_pending.request.player_epoch ||
            extension.snapshot.player_iid !=
                g_pending.request.player_iid) {
            FinishPending(&extension,
                AC_PLAYER_OPTION_TERMINAL_INDETERMINATE,
                AC_PLAYER_OPTION_ERROR_STALE_PLAYER,
                AC_PLAYER_OPTION_RESULT_NONE);
        } else if (!AcBridge_PlayerOptionSnapshotReady(
                extension.snapshot)) {
            FinishPending(&extension,
                AC_PLAYER_OPTION_TERMINAL_INDETERMINATE,
                AC_PLAYER_OPTION_ERROR_NATIVE_NOT_READY,
                AC_PLAYER_OPTION_RESULT_NONE);
        } else if (AcBridge_PlayerOptionBit(
                extension.snapshot.values_lo,
                extension.snapshot.values_hi,
                g_pending.request.option_id) ==
                (g_pending.request.desired_value != 0u) &&
            AcBridge_PlayerOptionGeneration(extension.snapshot) !=
                (static_cast<uint64_t>(
                    g_pending.request.expected_generation_lo) |
                 (static_cast<uint64_t>(
                    g_pending.request.expected_generation_hi) << 32))) {
            FinishPending(&extension,
                AC_PLAYER_OPTION_TERMINAL_SUCCEEDED,
                AC_PLAYER_OPTION_ERROR_NONE,
                AC_PLAYER_OPTION_RESULT_RECONCILED);
        } else if (AcBridge_PlayerOptionDeadlineExpired(
                GetTickCount64(), g_pending.started_ms)) {
            FinishPending(&extension,
                AC_PLAYER_OPTION_TERMINAL_INDETERMINATE,
                AC_PLAYER_OPTION_ERROR_TIMEOUT,
                AC_PLAYER_OPTION_RESULT_NONE);
        }
        UnlockInput();
        return;
    }

    if (!ResultSlotAvailable(extension) ||
        extension.mailbox.dispatch_state !=
            AC_PLAYER_OPTION_DISPATCH_NONE ||
        extension.mailbox.publish_seq !=
            AcBridge_InventorySeqNext(
                extension.mailbox.accepted_seq)) {
        UnlockInput();
        return;
    }

    const AcPlayerOptionMailbox request = extension.mailbox;
    const uint32_t request_seq = request.publish_seq;
    extension.mailbox.accepted_seq = request_seq;
    extension.mailbox.dispatch_state =
        AC_PLAYER_OPTION_DISPATCH_ACCEPTED;
    const uint32_t request_error =
        AcBridge_PlayerOptionRequestError(
            extension.snapshot, request);
    const bool before = request.option_id < AC_PLAYER_OPTION_COUNT &&
        AcBridge_PlayerOptionBit(
            extension.snapshot.values_lo,
            extension.snapshot.values_hi,
            request.option_id);
    if (request_error != AC_PLAYER_OPTION_ERROR_NONE) {
        PublishResult(&extension, request, request_seq,
            before ? 1u : 0u, before ? 1u : 0u, 0u,
            request_error == AC_PLAYER_OPTION_ERROR_NATIVE_NOT_READY
                ? AC_PLAYER_OPTION_TERMINAL_UNAVAILABLE
                : AC_PLAYER_OPTION_TERMINAL_REJECTED,
            request_error, AC_PLAYER_OPTION_RESULT_NONE);
        UnlockInput();
        return;
    }
    if (before == (request.desired_value != 0u)) {
        PublishResult(&extension, request, request_seq,
            before ? 1u : 0u, before ? 1u : 0u, 1u,
            AC_PLAYER_OPTION_TERMINAL_SUCCEEDED,
            AC_PLAYER_OPTION_ERROR_NONE,
            AC_PLAYER_OPTION_RESULT_RECONCILED);
        UnlockInput();
        return;
    }

    uint32_t terminal_state = AC_PLAYER_OPTION_TERMINAL_NONE;
    uint32_t error_code = AC_PLAYER_OPTION_ERROR_NONE;
    uint32_t native_result = 0u;
    HMODULE module = AcClientModule();
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    if (!module) {
        terminal_state = AC_PLAYER_OPTION_TERMINAL_UNAVAILABLE;
        error_code = AC_PLAYER_OPTION_ERROR_NATIVE_NOT_READY;
    } else {
        __try {
            const uintptr_t player_system =
                *reinterpret_cast<uintptr_t*>(base + PLAYER_SYSTEM_RVA);
            if (!player_system || !IsReadableRange(
                    player_system, PLAYER_MODULE_OFFSET + sizeof(uintptr_t))) {
                terminal_state = AC_PLAYER_OPTION_TERMINAL_UNAVAILABLE;
                error_code = AC_PLAYER_OPTION_ERROR_NATIVE_NOT_READY;
            } else {
                void* player_module = reinterpret_cast<void*>(
                    player_system + PLAYER_MODULE_OFFSET);
                SetOptionFn set_option =
                    reinterpret_cast<SetOptionFn>(base + SET_OPTION_RVA);
                GetOptionFn get_option =
                    reinterpret_cast<GetOptionFn>(base + GET_OPTION_RVA);
                // Retail's checkbox Apply calls this setter and nothing more per option: its
                // change callback runs the option's client side effects (the weather, the day,
                // the vitals layout, the chat talk focuses, hold-run, the 2/18 coupling).
                set_option(player_module, request.option_id,
                    request.desired_value != 0u);
                if (get_option(player_module, request.option_id) !=
                        (request.desired_value != 0u)) {
                    terminal_state = AC_PLAYER_OPTION_TERMINAL_REJECTED;
                    error_code =
                        AC_PLAYER_OPTION_ERROR_NATIVE_SET_REJECTED;
                } else if (AcBridge_PlayerOptionSetterSends(request.option_id)) {
                    // The same callback already sent PlayerOptionChangedEvent.
                    native_result = 1u;
                } else {
                    // The setter only marked the player module dirty: send it as retail's
                    // Options page Apply does (CPlayerModule::SaveToServer, CharacterOptionsEvent).
                    const SavePlayerOptionsFn save_options =
                        reinterpret_cast<SavePlayerOptionsFn>(base + SAVE_PLAYER_OPTIONS_RVA);
                    save_options(reinterpret_cast<void*>(player_system + CLIENT_PLAYER_MODULE_OFFSET),
                        false);
                    native_result = 1u;
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            terminal_state = AC_PLAYER_OPTION_TERMINAL_INDETERMINATE;
            error_code = AC_PLAYER_OPTION_ERROR_NATIVE_EXCEPTION;
        }
    }

    if (terminal_state != AC_PLAYER_OPTION_TERMINAL_NONE) {
        const bool after = request.option_id < AC_PLAYER_OPTION_COUNT &&
            AcBridge_PlayerOptionBit(
                extension.snapshot.values_lo,
                extension.snapshot.values_hi,
                request.option_id);
        PublishResult(&extension, request, request_seq,
            before ? 1u : 0u, after ? 1u : 0u, native_result,
            terminal_state, error_code,
            AC_PLAYER_OPTION_RESULT_NONE);
    } else {
        extension.mailbox.dispatch_state =
            AC_PLAYER_OPTION_DISPATCH_NATIVE;
        g_pending.active = true;
        g_pending.request = request;
        g_pending.request_seq = request_seq;
        g_pending.before_value = before ? 1u : 0u;
        g_pending.native_result = native_result;
        g_pending.started_ms = GetTickCount64();
    }
    UnlockInput();
}
