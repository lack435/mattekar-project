// journal_capture.cpp -- ADR 0037 retained Contracts snapshot.

#include <windows.h>
#include "client_module.h"
#include <float.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "journal_capture.h"
#include "ac_journal_policy.h"

namespace {
    const uint32_t PLAYER_SYSTEM_RVA = 0x47119Cu;
    const uint32_t CLIENT_TIME_RVA = 0x4379A8u;
    const uint32_t PLAYER_SYSTEM_IID = 0x1E8u;
    const uint32_t PLAYER_CONTRACT_TABLE = 0x2E8u;
    const uint32_t CONTRACT_TRACKER_HASH = 0x04u;

    const uint32_t HASH_BUCKETS = 0x08u;
    const uint32_t HASH_TABLE_SIZE = 0x0Cu;
    const uint32_t HASH_COUNT = 0x10u;
    const uint32_t TRACKER_NODE_DATA = 0x08u;
    const uint32_t TRACKER_NODE_NEXT = 0x30u;
    const uint32_t TRACKER_ID = 0x08u;
    const uint32_t TRACKER_STAGE = 0x0Cu;
    const uint32_t TRACKER_TIME_DONE = 0x10u;
    const uint32_t TRACKER_TIME_REPEATS = 0x18u;
    const uint32_t TRACKER_SERVER_UPDATE = 0x20u;

    const uint32_t CONTRACT_TABLE_HASH = 0x38u;
    const uint32_t CONTRACT_NODE_DATA = 0x04u;
    const uint32_t CONTRACT_NODE_NEXT = 0x114u;
    const uint32_t CONTRACT_ID = 0x08u;
    const uint32_t CONTRACT_NAME = 0x0Cu;
    const uint32_t CONTRACT_DESCRIPTION = 0x10u;
    const uint32_t CONTRACT_DESCRIPTION_PROGRESS = 0x14u;
    const uint32_t CONTRACT_CONTACT_START = 0x18u;
    const uint32_t CONTRACT_CONTACT_END = 0x1Cu;
    const uint32_t CONTRACT_TIMER_FLAG = 0x30u;
    const uint32_t CONTRACT_REPEAT_FLAG = 0x34u;
    const uint32_t CONTRACT_CONTACT_START_CELL = 0x3Cu;
    const uint32_t CONTRACT_CONTACT_END_CELL = 0x84u;
    const uint32_t CONTRACT_QUEST_CELL = 0xCCu;

    const uint32_t REF_BUFFER_LENGTH = 0x08u;
    const uint32_t REF_BUFFER_DATA = 0x14u;
    const uint32_t DB_GET_BY_ENUM_RVA = 0x015730u;
    const uint32_t DB_RELEASE_RVA = 0x015400u;
    const uint32_t ABANDON_CONTRACT_RVA = 0x2A6450u;
    const uint32_t MAX_HASH_BUCKETS = 65536u;
    const uint32_t MAX_SOURCE_CONTRACTS = 4096u;
    const uint32_t MAX_BUCKET_CHAIN = 4096u;
    const DWORD CAPTURE_INTERVAL_MS = 500u;
    const uint64_t OPERATION_TIMEOUT_MS = 10000u;

    typedef void* (__cdecl* DbGetByEnumFn)(int type, int group, uint32_t did);
    typedef uint32_t (__thiscall* DbReleaseFn)(void* self);
    typedef int (__cdecl* AbandonContractFn)(uint32_t contract_id);

    struct PendingOperation {
        bool active;
        uint32_t request_seq;
        uint32_t contract_id;
        uint32_t player_iid;
        uint32_t player_epoch;
        uint64_t expected_generation;
        uint64_t deadline_ms;
    };

    AcBridgeShared* g_shared = nullptr;
    HANDLE g_input_mutex = nullptr;
    AcJournalSnapshot g_scratch{};
    AcJournalSnapshot g_last{};
    uint64_t g_generation = 0u;
    DWORD g_last_capture_tick = 0u;
    bool g_ever_published = false;
    uint32_t g_action_bridge_epoch = 0u;
    uint32_t g_action_player_epoch = 0u;
    uint32_t g_action_player_iid = 0u;
    PendingOperation g_pending{};

    uint32_t NextNonzero(uint32_t value) {
        ++value;
        return value != 0u ? value : 1u;
    }

    uint64_t Join64(uint32_t low, uint32_t high) {
        return static_cast<uint64_t>(low) |
            (static_cast<uint64_t>(high) << 32u);
    }

    bool IsReadableRange(uintptr_t address, size_t bytes) {
        if (!address || !bytes || address + bytes < address) return false;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(address), &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        const uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        return address + bytes <= end;
    }

    bool IsPlayerIid(uint32_t iid) {
        return iid >= 0x50000000u && iid < 0x60000000u;
    }

    uintptr_t FindPlayerSystem(uintptr_t base, uint32_t player_iid) {
        uintptr_t system = base + PLAYER_SYSTEM_RVA;
        if (IsReadableRange(system, PLAYER_SYSTEM_IID + sizeof(uint32_t)) &&
            *reinterpret_cast<uint32_t*>(system + PLAYER_SYSTEM_IID) == player_iid)
            return system;
        if (!IsReadableRange(system, sizeof(uintptr_t))) return 0u;
        system = *reinterpret_cast<uintptr_t*>(system);
        if (!IsReadableRange(system, PLAYER_SYSTEM_IID + sizeof(uint32_t)) ||
            *reinterpret_cast<uint32_t*>(system + PLAYER_SYSTEM_IID) != player_iid)
            return 0u;
        return system;
    }

    bool CopyClientString(uintptr_t field, char* out, uint32_t capacity, bool* truncated) {
        if (!out || !capacity || !truncated || !IsReadableRange(field, sizeof(uintptr_t)))
            return false;
        out[0] = 0;
        *truncated = false;
        const uintptr_t buffer = *reinterpret_cast<uintptr_t*>(field);
        if (!buffer) return true;
        if (!IsReadableRange(buffer, REF_BUFFER_DATA)) return false;
        const uint32_t length = *reinterpret_cast<uint32_t*>(buffer + REF_BUFFER_LENGTH);
        if (length > 16384u || (length && !IsReadableRange(buffer + REF_BUFFER_DATA, length)))
            return false;
        int wasTruncated = 0;
        AcJournal_CopyCatalogAscii(
            reinterpret_cast<const uint8_t*>(buffer + REF_BUFFER_DATA),
            length, out, capacity, &wasTruncated);
        *truncated = wasTruncated != 0;
        return true;
    }

    bool ClientStringHasText(uintptr_t field, bool* has_text) {
        if (!has_text || !IsReadableRange(field, sizeof(uintptr_t))) return false;
        const uintptr_t buffer = *reinterpret_cast<uintptr_t*>(field);
        if (!buffer) {
            *has_text = false;
            return true;
        }
        if (!IsReadableRange(buffer, REF_BUFFER_DATA)) return false;
        const uint32_t length = *reinterpret_cast<uint32_t*>(buffer + REF_BUFFER_LENGTH);
        if (length > 16384u) return false;
        *has_text = length > 1u;
        return true;
    }

    uintptr_t FindContract(uintptr_t table, uint32_t contract_id) {
        const uintptr_t hash = table + CONTRACT_TABLE_HASH;
        if (!IsReadableRange(hash, HASH_COUNT + sizeof(uint32_t))) return 0u;
        const uintptr_t buckets = *reinterpret_cast<uintptr_t*>(hash + HASH_BUCKETS);
        const uint32_t table_size = *reinterpret_cast<uint32_t*>(hash + HASH_TABLE_SIZE);
        if (!buckets || !table_size || table_size > MAX_HASH_BUCKETS ||
            !IsReadableRange(buckets, static_cast<size_t>(table_size) * sizeof(uintptr_t)))
            return 0u;
        uintptr_t node = *reinterpret_cast<uintptr_t*>(
            buckets + (contract_id % table_size) * sizeof(uintptr_t));
        for (uint32_t guard = 0u; node && guard < MAX_BUCKET_CHAIN; ++guard) {
            if (!IsReadableRange(node, CONTRACT_NODE_NEXT + sizeof(uintptr_t))) return 0u;
            if (*reinterpret_cast<uint32_t*>(node) == contract_id)
                return node + CONTRACT_NODE_DATA;
            node = *reinterpret_cast<uintptr_t*>(node + CONTRACT_NODE_NEXT);
        }
        return 0u;
    }

    bool FillMetadata(uintptr_t contract, AcJournalContract* out) {
        if (!contract || !out ||
            !IsReadableRange(contract, CONTRACT_QUEST_CELL + sizeof(uint32_t)) ||
            *reinterpret_cast<uint32_t*>(contract + CONTRACT_ID) != out->contract_id)
            return false;
        bool name_truncated = false;
        bool description_truncated = false;
        bool progress_truncated = false;
        bool start_truncated = false;
        bool end_truncated = false;
        bool timer_defined = false;
        bool repeatable = false;
        if (!CopyClientString(contract + CONTRACT_NAME, out->name,
                AC_JOURNAL_CONTRACT_NAME_MAX, &name_truncated) ||
            !CopyClientString(contract + CONTRACT_DESCRIPTION, out->description,
                AC_JOURNAL_CONTRACT_DESC_MAX, &description_truncated) ||
            !CopyClientString(contract + CONTRACT_DESCRIPTION_PROGRESS,
                out->description_progress, AC_JOURNAL_CONTRACT_DESC_MAX,
                &progress_truncated) ||
            !CopyClientString(contract + CONTRACT_CONTACT_START,
                out->contact_start_name, AC_JOURNAL_CONTACT_NAME_MAX, &start_truncated) ||
            !CopyClientString(contract + CONTRACT_CONTACT_END,
                out->contact_end_name, AC_JOURNAL_CONTACT_NAME_MAX, &end_truncated) ||
            !ClientStringHasText(contract + CONTRACT_TIMER_FLAG, &timer_defined) ||
            !ClientStringHasText(contract + CONTRACT_REPEAT_FLAG, &repeatable))
            return false;
        out->contact_start_cell_id =
            *reinterpret_cast<uint32_t*>(contract + CONTRACT_CONTACT_START_CELL);
        out->contact_end_cell_id =
            *reinterpret_cast<uint32_t*>(contract + CONTRACT_CONTACT_END_CELL);
        out->quest_cell_id = *reinterpret_cast<uint32_t*>(contract + CONTRACT_QUEST_CELL);
        out->flags |= AC_JOURNAL_CONTRACT_METADATA_VALID;
        if (name_truncated) out->flags |= AC_JOURNAL_CONTRACT_NAME_TRUNCATED;
        if (description_truncated) out->flags |= AC_JOURNAL_CONTRACT_DESCRIPTION_TRUNCATED;
        if (progress_truncated) out->flags |= AC_JOURNAL_CONTRACT_PROGRESS_TRUNCATED;
        if (start_truncated) out->flags |= AC_JOURNAL_CONTACT_START_TRUNCATED;
        if (end_truncated) out->flags |= AC_JOURNAL_CONTACT_END_TRUNCATED;
        if (timer_defined) out->flags |= AC_JOURNAL_CONTRACT_TIMER_DEFINED;
        // v194: retail's Contracts tab reads a stage-3 row past its repeat timer as
        // "Done" when this flag is empty, else "Available".
        if (repeatable) out->flags |= AC_JOURNAL_CONTRACT_REPEATABLE;
        return true;
    }

    int CompareContractId(const void* left, const void* right) {
        const AcJournalContract& a = *reinterpret_cast<const AcJournalContract*>(left);
        const AcJournalContract& b = *reinterpret_cast<const AcJournalContract*>(right);
        return a.contract_id < b.contract_id ? -1 : a.contract_id > b.contract_id ? 1 : 0;
    }

    bool Gather(uintptr_t base, uint32_t player_iid, AcJournalSnapshot* out) {
        void* contract_table = nullptr;
        bool succeeded = false;
        __try {
            const uintptr_t player_system = FindPlayerSystem(base, player_iid);
            if (!player_system) __leave;
            const uintptr_t hash = player_system + PLAYER_CONTRACT_TABLE + CONTRACT_TRACKER_HASH;
            if (!IsReadableRange(hash, HASH_COUNT + sizeof(uint32_t))) __leave;
            const uintptr_t buckets = *reinterpret_cast<uintptr_t*>(hash + HASH_BUCKETS);
            const uint32_t table_size = *reinterpret_cast<uint32_t*>(hash + HASH_TABLE_SIZE);
            const uint32_t declared = *reinterpret_cast<uint32_t*>(hash + HASH_COUNT);
            if (!table_size || table_size > MAX_HASH_BUCKETS || declared > MAX_SOURCE_CONTRACTS ||
                !buckets || !IsReadableRange(
                    buckets, static_cast<size_t>(table_size) * sizeof(uintptr_t))) __leave;

            if (declared != 0u) {
                contract_table = reinterpret_cast<DbGetByEnumFn>(base + DB_GET_BY_ENUM_RVA)(
                    0x17, 2, 0x10000010u);
            }
            uint32_t observed = 0u;
            uint32_t seen_ids[MAX_SOURCE_CONTRACTS]{};
            uint32_t seen_count = 0u;
            for (uint32_t bucket = 0u; bucket < table_size; ++bucket) {
                uintptr_t node = *reinterpret_cast<uintptr_t*>(
                    buckets + bucket * sizeof(uintptr_t));
                uint32_t guard = 0u;
                while (node && guard++ < MAX_BUCKET_CHAIN) {
                    if (observed >= declared || seen_count >= MAX_SOURCE_CONTRACTS) __leave;
                    if (!IsReadableRange(node, TRACKER_NODE_NEXT + sizeof(uintptr_t))) __leave;
                    const uintptr_t tracker = node + TRACKER_NODE_DATA;
                    const uint32_t contract_id =
                        *reinterpret_cast<uint32_t*>(tracker + TRACKER_ID);
                    if (!contract_id) __leave;
                    for (uint32_t index = 0u; index < seen_count; ++index)
                        if (seen_ids[index] == contract_id) __leave;
                    seen_ids[seen_count++] = contract_id;
                    if (observed < AC_JOURNAL_MAX_CONTRACTS) {
                        AcJournalContract& row = out->contracts[observed];
                        row.contract_id = contract_id;
                        row.stage = *reinterpret_cast<uint32_t*>(tracker + TRACKER_STAGE);
                        row.time_when_done =
                            *reinterpret_cast<double*>(tracker + TRACKER_TIME_DONE);
                        row.time_when_repeats =
                            *reinterpret_cast<double*>(tracker + TRACKER_TIME_REPEATS);
                        row.time_of_server_update =
                            *reinterpret_cast<double*>(tracker + TRACKER_SERVER_UPDATE);
                        if (!_finite(row.time_when_done) || !_finite(row.time_when_repeats) ||
                            !_finite(row.time_of_server_update)) __leave;
                        if (contract_table) {
                            const uintptr_t definition = FindContract(
                                reinterpret_cast<uintptr_t>(contract_table), contract_id);
                            if (definition && !FillMetadata(definition, &row)) __leave;
                        }
                    }
                    ++observed;
                    node = *reinterpret_cast<uintptr_t*>(node + TRACKER_NODE_NEXT);
                }
                if (node) __leave;
            }
            if (observed != declared) __leave;
            out->source_count = declared;
            out->contract_count = declared < AC_JOURNAL_MAX_CONTRACTS
                ? declared : AC_JOURNAL_MAX_CONTRACTS;
            out->overflow_count = declared - out->contract_count;
            if (out->overflow_count) out->flags |= AC_JOURNAL_OVERFLOW;
            qsort(out->contracts, out->contract_count,
                sizeof(AcJournalContract), CompareContractId);
            out->client_time = *reinterpret_cast<double*>(base + CLIENT_TIME_RVA);
            if (!_finite(out->client_time)) __leave;
            out->player_iid = player_iid;
            out->flags |= AC_JOURNAL_VALID | AC_JOURNAL_COMPLETE;
            succeeded = true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            succeeded = false;
        }
        if (contract_table) {
            __try {
                reinterpret_cast<DbReleaseFn>(base + DB_RELEASE_RVA)(contract_table);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                succeeded = false;
            }
        }
        return succeeded;
    }

    bool Equivalent(const AcJournalSnapshot& left, const AcJournalSnapshot& right) {
        if (left.schema != right.schema || left.byte_size != right.byte_size ||
            left.flags != right.flags || left.player_iid != right.player_iid ||
            left.source_count != right.source_count ||
            left.contract_count != right.contract_count ||
            left.overflow_count != right.overflow_count) return false;
        return memcmp(left.contracts, right.contracts,
            left.contract_count * sizeof(AcJournalContract)) == 0;
    }

    void Split64(uint64_t value, uint32_t* low, uint32_t* high) {
        *low = static_cast<uint32_t>(value);
        *high = static_cast<uint32_t>(value >> 32);
    }

    bool LockInput() {
        if (!g_input_mutex) return false;
        const DWORD wait = WaitForSingleObject(g_input_mutex, 0u);
        return wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
    }

    void UnlockInput() {
        if (g_input_mutex) ReleaseMutex(g_input_mutex);
    }

    bool ContractExists(const AcJournalSnapshot& snapshot, uint32_t contract_id) {
        const uint32_t count = snapshot.contract_count < AC_JOURNAL_MAX_CONTRACTS
            ? snapshot.contract_count : AC_JOURNAL_MAX_CONTRACTS;
        for (uint32_t i = 0u; i < count; ++i) {
            if (snapshot.contracts[i].contract_id == contract_id) return true;
        }
        return false;
    }

    void PublishActionState(AcBridgeShared* shared, uint32_t player_iid) {
        AcContractActionState next{};
        next.schema = AC_CONTRACT_ACTION_STATE_SCHEMA;
        next.byte_size = sizeof(next);
        next.bridge_epoch = g_action_bridge_epoch;
        next.player_epoch = g_action_player_epoch;
        next.player_iid = player_iid;
        AcContractActionState& destination = shared->contract_action_extension.state;
        const uint32_t sequence = destination.seq;
        AcBridge_ContractActionStateBegin(&destination);
        memcpy(reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(&next) + sizeof(uint32_t),
            sizeof(next) - sizeof(uint32_t));
        destination.seq = sequence + 1u;
        AcBridge_ContractActionStateEnd(&destination);
    }

    void Finish(AcContractActionMailbox& mailbox, uint32_t terminal,
            uint32_t error, uint64_t generation) {
        mailbox.dispatch_state = AC_CONTRACT_ACTION_DISPATCH_TERMINAL;
        mailbox.terminal_request_seq = g_pending.request_seq;
        mailbox.terminal_state = terminal;
        mailbox.error_code = error;
        Split64(generation,
            &mailbox.observed_generation_lo,
            &mailbox.observed_generation_hi);
        g_pending = PendingOperation{};
    }

    void Publish(AcBridgeShared* shared, AcJournalSnapshot* value, uint64_t observed_frame) {
        if (g_ever_published && Equivalent(*value, g_last)) return;
        ++g_generation;
        if (!g_generation) ++g_generation;
        Split64(g_generation, &value->generation_lo, &value->generation_hi);
        Split64(observed_frame, &value->observed_frame_lo, &value->observed_frame_hi);
        AcJournalSnapshot& destination = shared->journal_extension.snapshot;
        const uint32_t sequence = destination.seq;
        AcBridge_JournalSnapshotBegin(&destination);
        memcpy(reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
            sizeof(*value) - sizeof(uint32_t));
        destination.seq = sequence + 1u;
        AcBridge_JournalSnapshotEnd(&destination);
        g_last = *value;
        g_ever_published = true;
    }
}

void AcBridge_JournalInitialize(AcBridgeShared* shared, HANDLE input_mutex) {
    g_shared = shared;
    g_input_mutex = input_mutex;
    g_scratch = AcJournalSnapshot{};
    g_last = AcJournalSnapshot{};
    g_generation = 0u;
    g_last_capture_tick = 0u;
    g_ever_published = false;
    g_action_player_epoch = 0u;
    g_action_player_iid = 0u;
    g_pending = PendingOperation{};
    if (!shared || !input_mutex) return;
    const DWORD wait = WaitForSingleObject(input_mutex, 2000u);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        g_input_mutex = nullptr;
        return;
    }
    AcContractActionExtension& extension = shared->contract_action_extension;
    const bool current = extension.state.schema == AC_CONTRACT_ACTION_STATE_SCHEMA &&
        extension.state.byte_size == sizeof(AcContractActionState) &&
        extension.mailbox.schema == AC_CONTRACT_ACTION_MAILBOX_SCHEMA;
    g_action_bridge_epoch = NextNonzero(current
        ? extension.state.bridge_epoch : 0u);
    const bool retained_terminal = current &&
        extension.mailbox.dispatch_state == AC_CONTRACT_ACTION_DISPATCH_TERMINAL &&
        extension.mailbox.terminal_request_seq != 0u &&
        extension.mailbox.terminal_ack_seq != extension.mailbox.terminal_request_seq;
    const AcContractActionMailbox retained = extension.mailbox;
    const bool published_unaccepted = current &&
        extension.mailbox.publish_seq != extension.mailbox.accepted_seq;
    const bool abandoned = current && !retained_terminal &&
        (published_unaccepted ||
            extension.mailbox.dispatch_state != AC_CONTRACT_ACTION_DISPATCH_NONE);
    memset(&extension, 0, sizeof(extension));
    AcBridge_ContractActionStateBegin(&extension.state);
    extension.state.schema = AC_CONTRACT_ACTION_STATE_SCHEMA;
    extension.state.byte_size = sizeof(AcContractActionState);
    extension.state.bridge_epoch = g_action_bridge_epoch;
    AcBridge_ContractActionStateEnd(&extension.state);
    extension.mailbox.schema = AC_CONTRACT_ACTION_MAILBOX_SCHEMA;
    extension.mailbox.bridge_epoch = g_action_bridge_epoch;
    if (retained_terminal) {
        extension.mailbox = retained;
    } else if (abandoned) {
        extension.mailbox = retained;
        const uint32_t request_seq = published_unaccepted
            ? retained.publish_seq : retained.accepted_seq;
        extension.mailbox.bridge_epoch = g_action_bridge_epoch;
        extension.mailbox.accepted_seq = request_seq;
        extension.mailbox.dispatch_state = AC_CONTRACT_ACTION_DISPATCH_TERMINAL;
        extension.mailbox.terminal_request_seq = request_seq;
        extension.mailbox.terminal_state = AC_CONTRACT_ACTION_TERMINAL_INDETERMINATE;
        extension.mailbox.error_code = AC_CONTRACT_ACTION_ERROR_NATIVE_NOT_READY;
    }
    ReleaseMutex(input_mutex);
}

void AcBridge_JournalShutdown() {
    g_pending = PendingOperation{};
    g_shared = nullptr;
    g_input_mutex = nullptr;
}

void AcBridge_UpdateJournal(
        AcBridgeShared* shared, uint32_t player_iid, uint64_t observed_frame) {
    if (!shared || shared != g_shared) return;
    if (player_iid != g_action_player_iid) {
        g_action_player_iid = player_iid;
        g_action_player_epoch = NextNonzero(g_action_player_epoch);
        PublishActionState(shared, player_iid);
    }
    const DWORD now = GetTickCount();
    if (player_iid && g_last_capture_tick && now - g_last_capture_tick < CAPTURE_INTERVAL_MS)
        return;
    g_last_capture_tick = now;
    memset(&g_scratch, 0, sizeof(g_scratch));
    g_scratch.schema = AC_JOURNAL_SCHEMA;
    g_scratch.byte_size = sizeof(AcJournalSnapshot);
    if (player_iid) {
        const HMODULE module = AcClientModule();
        if (!module || !Gather(reinterpret_cast<uintptr_t>(module), player_iid, &g_scratch)) {
            memset(&g_scratch, 0, sizeof(g_scratch));
            g_scratch.schema = AC_JOURNAL_SCHEMA;
            g_scratch.byte_size = sizeof(AcJournalSnapshot);
        }
    }
    Publish(shared, &g_scratch, observed_frame);
}

void AcBridge_TickJournalOperations(AcBridgeShared* shared, uint32_t player_iid) {
    if (!shared || shared != g_shared || !LockInput()) return;
    AcContractActionExtension& action = shared->contract_action_extension;
    AcContractActionMailbox& mailbox = action.mailbox;
    if (mailbox.dispatch_state == AC_CONTRACT_ACTION_DISPATCH_TERMINAL &&
        mailbox.terminal_request_seq != 0u &&
        mailbox.terminal_ack_seq == mailbox.terminal_request_seq) {
        const uint32_t publish_seq = mailbox.publish_seq;
        memset(&mailbox, 0, sizeof(mailbox));
        mailbox.publish_seq = publish_seq;
        mailbox.accepted_seq = publish_seq;
        mailbox.schema = AC_CONTRACT_ACTION_MAILBOX_SCHEMA;
        mailbox.bridge_epoch = g_action_bridge_epoch;
    }
    const bool new_request = mailbox.publish_seq != 0u &&
        mailbox.publish_seq == AcBridge_InventorySeqNext(mailbox.accepted_seq) &&
        mailbox.dispatch_state == AC_CONTRACT_ACTION_DISPATCH_NONE;
    if (!g_pending.active && !new_request) {
        UnlockInput();
        return;
    }
    const AcJournalSnapshot& snapshot = shared->journal_extension.snapshot;
    const uint64_t generation =
        Join64(snapshot.generation_lo, snapshot.generation_hi);
    if (g_pending.active) {
        if (player_iid != g_pending.player_iid ||
            g_action_player_epoch != g_pending.player_epoch) {
            Finish(mailbox, AC_CONTRACT_ACTION_TERMINAL_INDETERMINATE,
                AC_CONTRACT_ACTION_ERROR_STALE_PLAYER, generation);
        } else if ((snapshot.flags & (AC_JOURNAL_VALID | AC_JOURNAL_COMPLETE)) ==
                (AC_JOURNAL_VALID | AC_JOURNAL_COMPLETE) &&
            snapshot.player_iid == g_pending.player_iid &&
            generation > g_pending.expected_generation &&
            !ContractExists(snapshot, g_pending.contract_id)) {
            Finish(mailbox, AC_CONTRACT_ACTION_TERMINAL_SUCCEEDED,
                AC_CONTRACT_ACTION_ERROR_NONE, generation);
        } else if (GetTickCount64() >= g_pending.deadline_ms) {
            Finish(mailbox, AC_CONTRACT_ACTION_TERMINAL_INDETERMINATE,
                AC_CONTRACT_ACTION_ERROR_TIMEOUT, generation);
        }
        UnlockInput();
        return;
    }
    if (!new_request) {
        UnlockInput();
        return;
    }
    const uint32_t request_seq = mailbox.publish_seq;
    mailbox.accepted_seq = request_seq;
    mailbox.dispatch_state = AC_CONTRACT_ACTION_DISPATCH_ACCEPTED;
    uint32_t error = AC_CONTRACT_ACTION_ERROR_NONE;
    const AcContractActionState state = action.state;
    if (mailbox.schema != AC_CONTRACT_ACTION_MAILBOX_SCHEMA ||
        mailbox.contract_id == 0u) {
        error = AC_CONTRACT_ACTION_ERROR_INVALID_REQUEST;
    } else if (mailbox.bridge_epoch != state.bridge_epoch) {
        error = AC_CONTRACT_ACTION_ERROR_STALE_EPOCH;
    } else if (mailbox.player_iid != player_iid ||
        mailbox.player_iid != state.player_iid ||
        mailbox.player_epoch != state.player_epoch) {
        error = AC_CONTRACT_ACTION_ERROR_STALE_PLAYER;
    } else if (Join64(mailbox.expected_generation_lo,
            mailbox.expected_generation_hi) != generation) {
        error = AC_CONTRACT_ACTION_ERROR_STALE_GENERATION;
    } else if ((snapshot.flags & (AC_JOURNAL_VALID | AC_JOURNAL_COMPLETE)) !=
            (AC_JOURNAL_VALID | AC_JOURNAL_COMPLETE) ||
        snapshot.player_iid != player_iid) {
        error = AC_CONTRACT_ACTION_ERROR_NATIVE_NOT_READY;
    } else if (!ContractExists(snapshot, mailbox.contract_id)) {
        error = AC_CONTRACT_ACTION_ERROR_NOT_FOUND;
    }
    if (error != AC_CONTRACT_ACTION_ERROR_NONE) {
        g_pending.active = true;
        g_pending.request_seq = request_seq;
        Finish(mailbox, AC_CONTRACT_ACTION_TERMINAL_REJECTED, error, generation);
        UnlockInput();
        return;
    }
    g_pending.active = true;
    g_pending.request_seq = request_seq;
    g_pending.contract_id = mailbox.contract_id;
    g_pending.player_iid = player_iid;
    g_pending.player_epoch = state.player_epoch;
    g_pending.expected_generation = generation;
    g_pending.deadline_ms = GetTickCount64() + OPERATION_TIMEOUT_MS;
    mailbox.dispatch_state = AC_CONTRACT_ACTION_DISPATCH_NATIVE;
    const uint32_t contract_id = mailbox.contract_id;
    UnlockInput();

    HMODULE module = AcClientModule();
    int returned = 0;
    uint32_t native_error = AC_CONTRACT_ACTION_ERROR_NONE;
    if (!module) {
        native_error = AC_CONTRACT_ACTION_ERROR_NATIVE_NOT_READY;
    } else {
        AbandonContractFn invoke = reinterpret_cast<AbandonContractFn>(
            reinterpret_cast<uintptr_t>(module) + ABANDON_CONTRACT_RVA);
        __try {
            returned = invoke(contract_id);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            native_error = AC_CONTRACT_ACTION_ERROR_NATIVE_EXCEPTION;
        }
        if (native_error == AC_CONTRACT_ACTION_ERROR_NONE && returned == 0) {
            native_error = AC_CONTRACT_ACTION_ERROR_NATIVE_REJECTED;
        }
    }
    if (native_error != AC_CONTRACT_ACTION_ERROR_NONE && LockInput()) {
        if (g_pending.active && g_pending.request_seq == request_seq) {
            Finish(mailbox, AC_CONTRACT_ACTION_TERMINAL_REJECTED,
                native_error, generation);
        }
        UnlockInput();
    }
}
