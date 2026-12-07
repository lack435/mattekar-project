#include "spellbook.h"

#include "client_module.h"

// Verified against the 2015 client. See re/wire/player-state-actions.md and ui-spellbook.md.
static constexpr uintptr_t PlayerSystemRva = 0x47119Cu;
static constexpr uintptr_t PlayerModuleOffset = 0x34u;
static constexpr uintptr_t FilterOffset = 0x94u;
static constexpr uintptr_t ComponentsOffset = 0x88u;
static constexpr uintptr_t SendFiltersRva = 0x2A2850u;
static constexpr uintptr_t SendRemoveSpellRva = 0x2A4040u;
static constexpr uintptr_t SendComponentLevelRva = 0x2A3170u;
static constexpr uintptr_t ReadComponentLevelRva = 0x1D5850u;
static constexpr uintptr_t StoreComponentLevelRva = 0x1D5A90u;
static constexpr uintptr_t ElementManagerRva = 0x43E03Cu;
static constexpr uintptr_t ManagerRootOffset = 0x9Cu;
static constexpr uintptr_t FindChildRva = 0x63C00u;
static constexpr uintptr_t RebuildSpellbookRva = 0x8BDD0u;
static constexpr uintptr_t RefreshComponentRva = 0x8A310u;
static constexpr uintptr_t ScrollToRowRva = 0x6ED00u;
static constexpr uintptr_t SpellListOffset = 0x5FCu;
static constexpr uint32_t SpellbookPageId = 0x100002ACu;
static constexpr uint32_t ComponentsPageId = 0x100002ADu;

using SendWord = bool (__cdecl *)(uint32_t);
using SendComponentLevel = bool (__cdecl *)(uint32_t, int32_t);
using ReadComponentLevel = int32_t (__thiscall *)(const void*, uint32_t);
using StoreComponentLevel = bool (__thiscall *)(void*, uint32_t, int32_t);
using FindChild = void* (__thiscall *)(void*, uint32_t);
using RebuildSpellbook = void (__thiscall *)(void*);
using ChangeRow = void (__thiscall *)(void*, uint32_t);

static AcBridgeShared* Shared = nullptr;
static HANDLE InputMutex = nullptr;
static AcSpellbookSnapshot Last{};
static uint64_t Generation = 0;
static uint32_t CompletedSequence = 0;
static uint32_t DispatchResult = AC_SPELLBOOK_DISPATCH_NONE;

static bool TryInputLock() {
    const DWORD result = WaitForSingleObject(InputMutex, 0u);
    return result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
}

static uintptr_t FindPlayerModule(uintptr_t base) {
    const uintptr_t player_system = *reinterpret_cast<const uintptr_t*>(base + PlayerSystemRva);
    return player_system ? player_system + PlayerModuleOffset : 0u;
}

static bool GatherComponents(uintptr_t player_module, AcSpellbookSnapshot& out) {
    __try {
        const uintptr_t table = *reinterpret_cast<const uintptr_t*>(player_module + ComponentsOffset);
        if (!table) {
            return true;
        }
        const uintptr_t* buckets = *reinterpret_cast<const uintptr_t* const*>(table + 8u);
        const uint32_t bucket_count = *reinterpret_cast<const uint32_t*>(table + 12u);
        if (!buckets || bucket_count > 4096u) {
            return false;
        }
        for (uint32_t bucket = 0; bucket < bucket_count; ++bucket) {
            uintptr_t entry = buckets[bucket];
            while (entry) {
                if (out.component_count == AC_SPELLBOOK_COMPONENT_CAPACITY) {
                    return false;
                }
                out.components[out.component_count++] = {
                    *reinterpret_cast<const uint32_t*>(entry),
                    *reinterpret_cast<const int32_t*>(entry + 4u),
                };
                entry = *reinterpret_cast<const uintptr_t*>(entry + 8u);
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void Gather(uintptr_t base, AcSpellbookSnapshot& out) {
    if (!base || !out.player_iid || !out.bridge_epoch || !out.player_epoch) {
        return;
    }
    __try {
        if (const uintptr_t player_module = FindPlayerModule(base)) {
            out.filters = *reinterpret_cast<const uint32_t*>(player_module + FilterOffset);
            out.flags = AC_SPELLBOOK_FILTER_VALID;
            if (GatherComponents(player_module, out)) {
                out.flags |= AC_SPELLBOOK_COMPONENTS_VALID;
            } else {
                out.component_count = 0;
                memset(out.components, 0, sizeof(out.components));
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out.flags = 0;
    }
}

static void Publish(const AcSpellbookSnapshot& next, bool force = false) {
    if (!force && memcmp(&Last, &next, sizeof(next)) == 0) {
        return;
    }
    AcSpellbookSnapshot& dest = Shared->spellbook.snapshot;
    volatile uint32_t* seq = &dest.seq;
    const uint32_t start = *seq & ~1u;
    *seq = start + 1u;
    MemoryBarrier();
    constexpr size_t body_offset = offsetof(AcSpellbookSnapshot, flags);
    memcpy(reinterpret_cast<uint8_t*>(&dest) + body_offset,
        reinterpret_cast<const uint8_t*>(&next) + body_offset, sizeof(next) - body_offset);
    dest.generation = ++Generation;
    MemoryBarrier();
    *seq = start + 2u;
    Last = next;
}

static bool Matches(uintptr_t address, const char* signature) {
    return memcmp(reinterpret_cast<const void*>(address), signature, 8u) == 0;
}

static void* FindPage(uintptr_t base, uint32_t id) {
    if (!Matches(base + FindChildRva, "\x83\xec\x08\x53\x8b\x5c\x24\x10")) {
        return nullptr;
    }
    const uintptr_t manager = *reinterpret_cast<const uintptr_t*>(base + ElementManagerRva);
    void* root = manager ? *reinterpret_cast<void* const*>(manager + ManagerRootOffset) : nullptr;
    return root ? reinterpret_cast<FindChild>(base + FindChildRva)(root, id) : nullptr;
}

static uint32_t ApplyFilter(uintptr_t base, uintptr_t player_module, const AcSpellbookRequest& request) {
    uint32_t& filters = *reinterpret_cast<uint32_t*>(player_module + FilterOffset);
    const uint32_t next = AcSpellbook_ApplyFilter(filters, request.id, request.value);
    if (next == filters) {
        return AC_SPELLBOOK_DISPATCH_APPLIED;
    }
    if (!Matches(base + SendFiltersRva, "\x83\xec\x0c\x53\x56\x57\xe8\x45")) {
        return AC_SPELLBOOK_DISPATCH_FAILED;
    }
    filters = next;
    const bool sent = reinterpret_cast<SendWord>(base + SendFiltersRva)(next);
    if (void* page = FindPage(base, SpellbookPageId);
        page && Matches(base + RebuildSpellbookRva, "\x83\xec\x24\x53\x55\x56\x8b\xe9")) {
        reinterpret_cast<RebuildSpellbook>(base + RebuildSpellbookRva)(page);
        void* list = *reinterpret_cast<void**>(static_cast<uint8_t*>(page) + SpellListOffset);
        if (list && Matches(base + ScrollToRowRva, "\x53\x8b\x5c\x24\x08\x85\xdb\x56")) {
            reinterpret_cast<ChangeRow>(base + ScrollToRowRva)(list, 0u);
        }
    }
    return sent ? AC_SPELLBOOK_DISPATCH_APPLIED : AC_SPELLBOOK_DISPATCH_FAILED;
}

static uint32_t ApplyComponentLevel(uintptr_t base, uintptr_t player_module, uint32_t weenie_class, int32_t level) {
    if (!Matches(base + SendComponentLevelRva, "\x83\xec\x0c\x53\x56\x57\xe8\x25") ||
        !Matches(base + StoreComponentLevelRva, "\x56\x57\x8b\x7c\x24\x10\x85\xff")) {
        return AC_SPELLBOOK_DISPATCH_FAILED;
    }
    const bool sent = reinterpret_cast<SendComponentLevel>(base + SendComponentLevelRva)(weenie_class, level);
    const bool stored = reinterpret_cast<StoreComponentLevel>(base + StoreComponentLevelRva)(
        reinterpret_cast<void*>(player_module), weenie_class, level);
    if (void* page = stored ? FindPage(base, ComponentsPageId) : nullptr;
        page && Matches(base + RefreshComponentRva, "\x51\x53\x8b\xd9\xe8\xb7\x3e\x0d")) {
        reinterpret_cast<ChangeRow>(base + RefreshComponentRva)(page, weenie_class);
    }
    return sent && stored ? AC_SPELLBOOK_DISPATCH_APPLIED : AC_SPELLBOOK_DISPATCH_FAILED;
}

static uint32_t RepairComponentLevel(uintptr_t base, uintptr_t player_module, const AcSpellbookRequest& request) {
    if (!Matches(base + ReadComponentLevelRva, "\x8b\x89\x88\x00\x00\x00\x85\xc9")) {
        return AC_SPELLBOOK_DISPATCH_FAILED;
    }
    const int32_t current = reinterpret_cast<ReadComponentLevel>(base + ReadComponentLevelRva)(
        reinterpret_cast<const void*>(player_module), request.id);
    // A stock edit may have updated the same class since the host saw the invalid level.
    return current == request.value ? ApplyComponentLevel(base, player_module, request.id, 0)
        : AC_SPELLBOOK_DISPATCH_APPLIED;
}

static uint32_t Dispatch(uintptr_t base, const AcSpellbookSnapshot& identity, const AcSpellbookRequest& request) {
    if (!identity.player_iid || !identity.player_epoch || !identity.bridge_epoch ||
        request.player_iid != identity.player_iid || request.player_epoch != identity.player_epoch ||
        request.bridge_epoch != identity.bridge_epoch) {
        return AC_SPELLBOOK_DISPATCH_STALE_PLAYER;
    }
    if (!AcSpellbook_ValidRequest(&request)) {
        return AC_SPELLBOOK_DISPATCH_BAD_REQUEST;
    }
    if (!base) {
        return AC_SPELLBOOK_DISPATCH_FAILED;
    }
    __try {
        const uintptr_t player_module = FindPlayerModule(base);
        if (!player_module) {
            return AC_SPELLBOOK_DISPATCH_FAILED;
        }
        if (request.operation == AC_SPELLBOOK_SET_FILTER) {
            return ApplyFilter(base, player_module, request);
        }
        if (request.operation == AC_SPELLBOOK_SET_COMPONENT_LEVEL) {
            return ApplyComponentLevel(base, player_module, request.id, request.value);
        }
        if (request.operation == AC_SPELLBOOK_REPAIR_COMPONENT_LEVEL) {
            return RepairComponentLevel(base, player_module, request);
        }
        if (Matches(base + SendRemoveSpellRva, "\x83\xec\x0c\x53\x56\x57\xe8\x55") &&
            reinterpret_cast<SendWord>(base + SendRemoveSpellRva)(request.id)) {
            return AC_SPELLBOOK_DISPATCH_APPLIED;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return AC_SPELLBOOK_DISPATCH_FAILED;
    }
    return AC_SPELLBOOK_DISPATCH_FAILED;
}

void AcBridge_SpellbookInitialize(AcBridgeShared* shared, HANDLE input_mutex) {
    Shared = shared;
    InputMutex = input_mutex;
    Generation = 0;
    CompletedSequence = 0;
    if (!Shared) {
        return;
    }
    Publish({}, true);
    if (TryInputLock()) {
        AcSpellbookRequest& request = Shared->spellbook.request;
        request.result = AC_SPELLBOOK_DISPATCH_STALE_PLAYER;
        request.ack_seq = request.publish_seq;
        ReleaseMutex(InputMutex);
    }
}

void AcBridge_SpellbookShutdown() {
    if (Shared) {
        Publish({}, true);
    }
    Shared = nullptr;
    InputMutex = nullptr;
}

void AcBridge_TickSpellbook(AcBridgeShared* shared, uint32_t player_iid) {
    if (!Shared || shared != Shared) {
        return;
    }
    AcSpellbookSnapshot next{};
    next.player_iid = player_iid;
    next.bridge_epoch = shared->inventory_extension.header.bridge_epoch;
    next.player_epoch = shared->inventory_extension.inventory.header.player_epoch;
    const uintptr_t base = reinterpret_cast<uintptr_t>(AcClientModule());
    AcSpellbookRequest request{};
    if (TryInputLock()) {
        request = shared->spellbook.request;
        ReleaseMutex(InputMutex);
    }
    const bool pending = request.publish_seq != request.ack_seq;
    if (pending && CompletedSequence != request.publish_seq) {
        DispatchResult = Dispatch(base, next, request);
        CompletedSequence = request.publish_seq;
    }
    Gather(base, next);
    Publish(next);
    if (pending && TryInputLock()) {
        AcSpellbookRequest& mailbox = shared->spellbook.request;
        mailbox.result = DispatchResult;
        mailbox.ack_seq = CompletedSequence;
        ReleaseMutex(InputMutex);
    }
}
