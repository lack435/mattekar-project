// barber_capture.cpp -- v139 (#2903): retail's barber page (gmBarberUI), the character creator again
// (re/offsets/barber.md). A detour on its StartBarber notice learns the page; between frames the
// bridge publishes the session (open, heritage and gender, the body options retail shows) and
// applies UE's request through the page's own calls: SetSelection / SetColor / SetShade for edits,
// and a synthetic click through its ListenToElementMessage for a body option, Apply (retail's
// FinishBarber) and Cancel. The creation capture publishes the page's choices and preview through
// the creation channels while it is open (AcBridge_BarberOpenView).

#include <windows.h>
#include "client_module.h"
#include <intrin.h>
#include <stdint.h>
#include <string.h>

#include "MinHook.h"
#include "barber_capture.h"
#include "barber_policy.h"

// gmBarberUI::RecvNotice_StartBarberNotice: thiscall on the page's gmNoticeHandler subobject
// (page + 0x5F8), 16 stack args (the StartBarber payload), `ret 0x40`.
static const uint32_t RECV_NOTICE_RVA = 0x0E1B50u;
static const uint8_t RECV_NOTICE_PROLOGUE[] = { 0x8B, 0x44, 0x24, 0x40, 0x8B, 0x54, 0x24, 0x38 };
static const uint32_t NOTICE_SUBOBJECT_OFFSET = 0x5F8u;
// gmBarberUI calls, all thiscall on the page (disassembled; re/offsets/barber.md).
static const uint32_t LISTEN_RVA = 0x0DFEF0u;          // (msg*), ret 4
static const uint8_t LISTEN_PROLOGUE[] = { 0x81, 0xEC, 0x48, 0x02, 0x00, 0x00, 0x53 };
static const uint32_t SET_SELECTION_RVA = 0x0DFA80u;   // (part), ret 4
static const uint8_t SET_SELECTION_PROLOGUE[] = { 0x81, 0xEC, 0xE8, 0x01, 0x00, 0x00, 0x53, 0x55 };
static const uint32_t SET_COLOR_RVA = 0x0DF7D0u;       // (index), ret 4
static const uint8_t SET_COLOR_PROLOGUE[] = { 0x56, 0x8B, 0xF1, 0x8B, 0x86, 0x50, 0x06, 0x00, 0x00 };
static const uint32_t SET_SHADE_RVA = 0x0DF060u;       // (double), ret 8
static const uint8_t SET_SHADE_PROLOGUE[] = { 0xDD, 0x44, 0x24, 0x04, 0x56, 0x51, 0x8B, 0xF1 };
static const uint32_t IS_VISIBLE_RVA = 0x0603A0u;      // UIElement::IsVisible() -> bool
static const uint8_t IS_VISIBLE_PROLOGUE[] = { 0xA1, 0x3C, 0xE0, 0x83, 0x00, 0x85, 0xC0, 0x56 };
static const uint32_t PLAYER_SYSTEM_GLOBAL_RVA = 0x47119Cu;
// The page.
static const uint32_t PAGE_APPLY = 0x61Cu;
static const uint32_t PAGE_CANCEL = 0x620u;
static const uint32_t PAGE_OPTIONS = 0x624u;           // three check boxes, 4 bytes apart
static const uint32_t PAGE_VIEW = 0x64Cu;              // gmCG3DView*
static const uint32_t PAGE_CHOICES = 0x690u;           // m_tChoices[9], 24 bytes each
static const uint32_t CHOICE_STRIDE = 24u;
static const uint32_t CHOICE_COUNT = 0u;
static const uint32_t CHOICE_CURRENT = 4u;
static const uint32_t CHOICE_COLOR_COUNT = 8u;
// A check box's UI state (+0x400): 6 checked; the option's case reads it so (0x4E06F2).
static const uint32_t ELEMENT_STATE = 0x400u;
static const uint32_t CHECKED_STATE = 6u;
static const uint32_t UNCHECKED_STATE = 5u;
static const uint32_t ELEMENT_SET_STATE_SLOT = 0x9Cu;  // UIElement vtable: SetState(int)
// Element ids the page's handler dispatches on.
static const uint32_t APPLY_ELEMENT_ID = 0x100005A6u;
static const uint32_t CANCEL_ELEMENT_ID = 0x100005A7u;
static const uint32_t OPTION_ELEMENT_ID = 0x100005C9u;
// CharGenState: heritage, gender.
static const uint32_t STATE_HERITAGE = 0xD4u;
static const uint32_t STATE_GENDER = 0xD8u;

using RecvNoticeFn = uint32_t (__thiscall*)(void* notice, uint32_t, uint32_t, uint32_t, uint32_t,
    uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
    uint32_t, uint32_t);
using ListenFn = void (__thiscall*)(void* page, void* message);
using PartFn = void (__thiscall*)(void* page, int32_t value);
using ShadeFn = void (__thiscall*)(void* page, double shade);
using IsVisibleFn = bool (__thiscall*)(void* element);
using SetStateFn = void (__thiscall*)(void* element, uint32_t state);

static AcBridgeShared* g_shared = nullptr;
static HANDLE g_input_mutex = nullptr;
static uintptr_t g_base = 0u;
static RecvNoticeFn g_original_recv = nullptr;
static void* g_recv_hook = nullptr;
static volatile uintptr_t g_page = 0u;
static volatile LONG g_generation = 0;
static bool g_calls_ok = false;
static AcBarberSession g_last{};
static bool g_published = false;
static uintptr_t g_open_view = 0u;

static bool PrologueMatches(uintptr_t at, const uint8_t* signature, size_t length) {
    __try {
        return memcmp(reinterpret_cast<const void*>(at), signature, length) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static uintptr_t Pointer(uintptr_t at) { return *reinterpret_cast<const uintptr_t*>(at); }
static uint32_t U32(uintptr_t at) { return *reinterpret_cast<const uint32_t*>(at); }

static uint32_t BridgeEpoch() {
    return g_shared ? g_shared->inventory_extension.header.bridge_epoch : 0u;
}

static uint32_t __fastcall HookedRecvNotice(void* notice, void*, uint32_t a0, uint32_t a1, uint32_t a2,
        uint32_t a3, uint32_t a4, uint32_t a5, uint32_t a6, uint32_t a7, uint32_t a8, uint32_t a9,
        uint32_t a10, uint32_t a11, uint32_t a12, uint32_t a13, uint32_t a14, uint32_t a15) {
    RecvNoticeFn original = g_original_recv;
    const uint32_t result = original
        ? original(notice, a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15) : 0u;
    // The page opened (InitializePage seeded CharGenState from the payload): a new session.
    g_page = reinterpret_cast<uintptr_t>(notice) - NOTICE_SUBOBJECT_OFFSET;
    LONG next = InterlockedIncrement(&g_generation);
    if (next == 0) InterlockedIncrement(&g_generation);
    return result;
}

static bool IsVisible(uintptr_t element) {
    if (!element) return false;
    return reinterpret_cast<IsVisibleFn>(g_base + IS_VISIBLE_RVA)(reinterpret_cast<void*>(element));
}

// Press an element of the page the way a click does: {id, element, 1} through its own handler.
static void Click(uintptr_t page, uint32_t elementId, uintptr_t element) {
    uint32_t message[16] = {};
    message[0] = elementId;
    message[1] = static_cast<uint32_t>(element);
    message[2] = 1u;
    reinterpret_cast<ListenFn>(g_base + LISTEN_RVA)(reinterpret_cast<void*>(page), message);
}

static uint32_t ApplyRequest(uintptr_t page, uintptr_t state, const AcBarberRequest& request) {
    void* const pageObject = reinterpret_cast<void*>(page);
    switch (request.operation) {
    case AC_BARBER_OP_CHOOSE: {
        AcBarberChoiceTarget target{};
        if (!AcBarber_ChoiceTarget(request.target, &target)) return AC_BARBER_RESULT_REFUSED;
        const uintptr_t choice = page + PAGE_CHOICES + target.ChoiceIndex * CHOICE_STRIDE;
        const int32_t count = static_cast<int32_t>(U32(choice + (target.bColor ? CHOICE_COLOR_COUNT : CHOICE_COUNT)));
        if (!AcBarber_ChoiceInRange(target, request.value, count)) return AC_BARBER_RESULT_REFUSED;
        if (target.bColor) {
            // SetSelection makes it the current part (SetColor reads the part), then the colour.
            reinterpret_cast<PartFn>(g_base + SET_SELECTION_RVA)(pageObject, static_cast<int32_t>(target.Part));
            reinterpret_cast<PartFn>(g_base + SET_COLOR_RVA)(pageObject, request.value);
        } else {
            // What the part's spin button does: the state's index and the page's, then SetSelection.
            *reinterpret_cast<int32_t*>(state + target.StateOffset) = request.value;
            *reinterpret_cast<int32_t*>(choice + CHOICE_CURRENT) = request.value;
            reinterpret_cast<PartFn>(g_base + SET_SELECTION_RVA)(pageObject, static_cast<int32_t>(target.Part));
        }
        return AC_BARBER_RESULT_APPLIED;
    }
    case AC_BARBER_OP_SHADE: {
        const uint32_t part = AcBarber_ShadePart(request.target);
        if (part == 0u || !AcBarber_ShadeInRange(request.shade)) return AC_BARBER_RESULT_REFUSED;
        reinterpret_cast<PartFn>(g_base + SET_SELECTION_RVA)(pageObject, static_cast<int32_t>(part));
        reinterpret_cast<ShadeFn>(g_base + SET_SHADE_RVA)(pageObject, static_cast<double>(request.shade));
        return AC_BARBER_RESULT_APPLIED;
    }
    case AC_BARBER_OP_OPTION: {
        if (request.target >= AC_BARBER_OPTION_MAX) return AC_BARBER_RESULT_REFUSED;
        const uintptr_t box = Pointer(page + PAGE_OPTIONS + request.target * 4u);
        if (!box || !IsVisible(box)) return AC_BARBER_RESULT_REFUSED;
        const uintptr_t vtable = Pointer(box);
        reinterpret_cast<SetStateFn>(Pointer(vtable + ELEMENT_SET_STATE_SLOT))(
            reinterpret_cast<void*>(box), request.value != 0 ? CHECKED_STATE : UNCHECKED_STATE);
        // The page re-reads its options on the option's message (the alternate setup on the preview);
        // Apply reads every box's state again when it sends.
        Click(page, OPTION_ELEMENT_ID, box);
        return AC_BARBER_RESULT_APPLIED;
    }
    case AC_BARBER_OP_APPLY:
        Click(page, APPLY_ELEMENT_ID, Pointer(page + PAGE_APPLY));
        return AC_BARBER_RESULT_APPLIED;
    case AC_BARBER_OP_CANCEL:
        Click(page, CANCEL_ELEMENT_ID, Pointer(page + PAGE_CANCEL));
        return AC_BARBER_RESULT_APPLIED;
    default:
        return AC_BARBER_RESULT_REFUSED;
    }
}

static void Publish(const AcBarberSession& value) {
    AcBarberSession& session = g_shared->barber.session;
    if (g_published && memcmp(reinterpret_cast<const uint8_t*>(&value) + 4,
                              reinterpret_cast<const uint8_t*>(&g_last) + 4, sizeof(value) - 4) == 0) {
        return;
    }
    _InterlockedIncrement(reinterpret_cast<volatile long*>(&session.seq));
    _ReadWriteBarrier();
    memcpy(reinterpret_cast<uint8_t*>(&session) + 4, reinterpret_cast<const uint8_t*>(&value) + 4,
           sizeof(session) - 4);
    _ReadWriteBarrier();
    _InterlockedIncrement(reinterpret_cast<volatile long*>(&session.seq));
    g_last = value;
    g_published = true;
}

void AcBridge_BarberInitialize(AcBridgeShared* shared, HANDLE input_mutex) {
    g_shared = shared;
    g_input_mutex = input_mutex;
    g_base = reinterpret_cast<uintptr_t>(AcClientModule());
    g_page = 0u;
    g_open_view = 0u;
    g_published = false;
    g_last = AcBarberSession{};
    if (!shared) return;
    // A request written for an earlier bridge is never applied by this one.
    const DWORD locked = input_mutex ? WaitForSingleObject(input_mutex, 1000u) : WAIT_FAILED;
    if (locked == WAIT_OBJECT_0 || locked == WAIT_ABANDONED) {
        AcBarberRequest& request = shared->barber.request;
        request.schema = AC_BARBER_SCHEMA;
        request.accepted_seq = request.publish_seq;
        ReleaseMutex(input_mutex);
    }
}

void AcBridge_BarberShutdown() {
    g_shared = nullptr;
    g_input_mutex = nullptr;
    g_page = 0u;
    g_open_view = 0u;
}

uintptr_t AcBridge_BarberOpenView() {
    return g_open_view;
}

void AcBridge_TickBarber(AcBridgeShared* shared) {
    if (!shared || shared != g_shared || !g_base) return;
    AcBarberSession value{};
    value.schema = AC_BARBER_SCHEMA;
    value.bridge_epoch = BridgeEpoch();
    value.flags = (g_recv_hook && g_calls_ok) ? AC_BARBER_SESSION_VALID : AC_BARBER_SESSION_NONE;
    value.session_generation = static_cast<uint32_t>(InterlockedCompareExchange(&g_generation, 0, 0));
    value.last_request_seq = g_last.last_request_seq;
    value.last_result = g_last.last_result;
    g_open_view = 0u;
    const uintptr_t page = g_page;
    __try {
        const uintptr_t playerSystem = Pointer(g_base + PLAYER_SYSTEM_GLOBAL_RVA);
        const uintptr_t state = playerSystem ? Pointer(playerSystem + 0x2Cu) : 0u;
        const bool open = page && state && g_calls_ok && IsVisible(page);
        if (open) {
            value.flags |= AC_BARBER_SESSION_OPEN;
            value.heritage_key = U32(state + STATE_HERITAGE);
            value.gender_key = U32(state + STATE_GENDER);
            for (uint32_t index = 0u; index < AC_BARBER_OPTION_MAX; ++index) {
                const uintptr_t box = Pointer(page + PAGE_OPTIONS + index * 4u);
                if (box && IsVisible(box)) {
                    value.option_mask |= 1u << index;
                    if (U32(box + ELEMENT_STATE) == CHECKED_STATE) value.option_state |= 1u << index;
                }
            }
            g_open_view = Pointer(page + PAGE_VIEW);
        }
        // UE's request: acked whatever it is; applied only for this open session.
        const DWORD locked = g_input_mutex ? WaitForSingleObject(g_input_mutex, 0) : WAIT_FAILED;
        if (locked == WAIT_OBJECT_0 || locked == WAIT_ABANDONED) {
            AcBarberRequest& channel = shared->barber.request;
            const bool pending = channel.publish_seq != channel.accepted_seq;
            const AcBarberRequest request = channel;
            if (pending) channel.accepted_seq = channel.publish_seq;
            ReleaseMutex(g_input_mutex);
            if (pending) {
                uint32_t result = AC_BARBER_RESULT_REFUSED;
                if (open && AcBarber_RequestIsCurrent(request, value.bridge_epoch, value.session_generation)) {
                    result = ApplyRequest(page, state, request);
                }
                value.last_request_seq = request.publish_seq;
                value.last_result = result;
                // An edit's effect (an option's check, Apply's or Cancel's hide) shows next tick.
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        value.flags &= ~static_cast<uint32_t>(AC_BARBER_SESSION_OPEN);
        g_open_view = 0u;
    }
    Publish(value);
}

bool AcBridge_InstallBarberHooks() {
    if (!g_base || !g_shared) return false;
    g_calls_ok =
        PrologueMatches(g_base + LISTEN_RVA, LISTEN_PROLOGUE, sizeof(LISTEN_PROLOGUE)) &&
        PrologueMatches(g_base + SET_SELECTION_RVA, SET_SELECTION_PROLOGUE, sizeof(SET_SELECTION_PROLOGUE)) &&
        PrologueMatches(g_base + SET_COLOR_RVA, SET_COLOR_PROLOGUE, sizeof(SET_COLOR_PROLOGUE)) &&
        PrologueMatches(g_base + SET_SHADE_RVA, SET_SHADE_PROLOGUE, sizeof(SET_SHADE_PROLOGUE)) &&
        PrologueMatches(g_base + IS_VISIBLE_RVA, IS_VISIBLE_PROLOGUE, sizeof(IS_VISIBLE_PROLOGUE));
    if (!g_calls_ok) {
        OutputDebugStringA("acbridge: barber call prologue mismatch; the barber stays in the client\n");
        return false;
    }
    if (g_recv_hook) return true;
    void* target = reinterpret_cast<void*>(g_base + RECV_NOTICE_RVA);
    if (!PrologueMatches(g_base + RECV_NOTICE_RVA, RECV_NOTICE_PROLOGUE, sizeof(RECV_NOTICE_PROLOGUE))) {
        OutputDebugStringA("acbridge: RecvNotice_StartBarberNotice prologue mismatch; not hooked\n");
        return false;
    }
    if (MH_CreateHook(target, reinterpret_cast<void*>(&HookedRecvNotice),
                      reinterpret_cast<void**>(&g_original_recv)) != MH_OK ||
        MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        g_original_recv = nullptr;
        return false;
    }
    g_recv_hook = target;
    return true;
}

bool AcBridge_RemoveBarberHooks() {
    if (g_recv_hook) {
        const MH_STATUS removed = MH_RemoveHook(g_recv_hook);
        if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) return false;
        g_recv_hook = nullptr;
        g_original_recv = nullptr;
    }
    g_page = 0u;
    g_open_view = 0u;
    return true;
}
