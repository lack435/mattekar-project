#include <windows.h>
#include <imm.h>
#include <psapi.h>
#include <stdint.h>
#include <string.h>

#include "MinHook.h"
#include "legacy_input.h"
#include "ac_legacy_input_policy.h"
#include "cursor_cert.h"
#include "diag_log.h"
#include "overlay_capture.h"
#include "window_hide.h"

namespace {
    constexpr uintptr_t kCallKeyHitRva = 0x030EA0u;
    constexpr uintptr_t kFireActionRva = 0x0328C0u;
    constexpr uintptr_t kDeviceWndProcRva = 0x039860u;
    constexpr uintptr_t kInputSingletonRva = 0x437FF4u;
    constexpr uintptr_t kReleasePressedKeysRva = 0x28A620u;
    constexpr uintptr_t kSmartBoxGlobalRva = 0x43DA58u;
    constexpr uintptr_t kCameraMouseLookRva = 0x056260u;
    constexpr uintptr_t kUiManagerGlobalRva = 0x43E03Cu;
    constexpr uintptr_t kUiLastCursorDidOffset = 0x234u;
    constexpr uintptr_t kUiLastCursorHotXOffset = 0x238u;
    constexpr uintptr_t kUiLastCursorHotYOffset = 0x23Cu;
    constexpr uintptr_t kUiSystemGlobalRva = 0x471354u;
    constexpr uintptr_t kUiBusyOffset = 0x14u;
    constexpr uintptr_t kGetCombatSystemRva = 0x16B210u;
    constexpr uintptr_t kCombatModeOffset = 0x1Cu;
    constexpr uintptr_t kSwitchMouseOverRva = 0x05B640u;
    constexpr uintptr_t kSetCursorRva = 0x05A910u;
    constexpr uintptr_t kFindObjectRva = 0x051CA0u;
    constexpr uintptr_t kSetFoundObjectRva = 0x051D30u;
    constexpr uintptr_t kSmartBoxCameraOffset = 160u;
    constexpr uint32_t kUiSmartBoxWrapperType = 0x10000030u;
    constexpr uint32_t kUiItemType = 0x10000032u;
    constexpr size_t kUiDynamicCastVtableIndex = 0x94u / sizeof(void*);
    constexpr DWORD kClientImageSize = 0x56D000u;

    enum EUiCursorHitKind : uint32_t {
        UI_CURSOR_HIT_OTHER = 0u,
        UI_CURSOR_HIT_WORLD = 1u,
        UI_CURSOR_HIT_ITEM = 2u,
    };

    AcBridgeShared* g_shared = nullptr;
    uintptr_t g_base = 0;
    HWND g_hwnd = nullptr;
    uint32_t g_bridgeEpoch = 0;
    uint32_t g_modeGeneration = 0;
    uint32_t g_resultPublication = 0;
    bool g_hooksInstalled = false;
    bool g_reservedToggleHeld = false;
    bool g_imeActive = false;
    // Held keys by virtual key plus the extended bit (index | 256), so the two keys sharing a
    // virtual key (Enter and Num Enter, the left and right Ctrl/Alt) are tracked apart (#3728).
    constexpr uint32_t kHeldKeySlots = 512u;
    bool g_forwardedKeys[kHeldKeySlots] = {};
    uint32_t g_keyLParams[kHeldKeySlots] = {};
    uint32_t g_heldButtons = 0;
    int32_t g_lastX = 0;
    int32_t g_lastY = 0;
    uint32_t g_activeDispatchFence = 0u;
    uint32_t g_activeDispatchDepth = 0u;
    uint32_t g_hitTestFence = 0u;
    uint32_t g_hitTestDepth = 0u;
    uint32_t g_provenInputFence = 0u;
    uint32_t g_cursorCommitSequence = 0u;
    uint32_t g_cursorApplicationGeneration = 0u;
    uint32_t g_pendingCursorFence = 0u;
    bool g_cursorPublishPending = false;
    uint32_t g_objectPickFence = 0u;
    bool g_objectPickPending = false;
    uint32_t g_mouseOverHitKind = UI_CURSOR_HIT_OTHER;
    bool g_suppressedModeTransitionLogged = false;

    struct FRecentMousePoint {
        uint32_t Sequence = 0u;
        uint32_t TickMs = 0u;
        int32_t X = 0;
        int32_t Y = 0;
    };
    FRecentMousePoint g_recentMousePoints[AC_LEGACY_INPUT_CAPACITY] = {};

    struct FDispatchTrace {
        const AcLegacyInputEvent* Event = nullptr;
        bool ClientReached = false;
        bool KeyHit = false;
        bool KeyHitConsumed = false;
        bool ActionSeen = false;
        bool TextMode = false;
        bool Toggle = false;
        bool FailOpen = false;
    };
    FDispatchTrace* g_trace = nullptr;

    typedef bool(__thiscall* CallKeyHitFn)(void*, void*, uint32_t*);
    typedef void(__thiscall* FireActionFn)(void*, void*);
    typedef LRESULT(CALLBACK* DeviceWndProcFn)(HWND, UINT, WPARAM, LPARAM);
    typedef void(__thiscall* SwitchMouseOverFn)(void*, void*);
    typedef void(__thiscall* SetCursorFn)(void*, uint32_t, int32_t, int32_t, bool);
    typedef bool(__cdecl* FindObjectFn)(uint32_t, uint32_t);
    typedef void(__cdecl* SetFoundObjectFn)(uint32_t, uint32_t);
    CallKeyHitFn g_origCallKeyHit = nullptr;
    FireActionFn g_origFireAction = nullptr;
    DeviceWndProcFn g_origDeviceWndProc = nullptr;
    SwitchMouseOverFn g_origSwitchMouseOver = nullptr;
    SetCursorFn g_origSetCursor = nullptr;
    FindObjectFn g_origFindObject = nullptr;
    SetFoundObjectFn g_origSetFoundObject = nullptr;
    void* g_callKeyHitTarget = nullptr;
    void* g_fireActionTarget = nullptr;
    void* g_deviceWndProcTarget = nullptr;
    void* g_switchMouseOverTarget = nullptr;
    void* g_setCursorTarget = nullptr;
    void* g_findObjectTarget = nullptr;
    void* g_setFoundObjectTarget = nullptr;

    bool BytesMatch(const void* address, const uint8_t* expected, size_t count) {
        return address && expected && memcmp(address, expected, count) == 0;
    }

    bool SequenceAfterOrEqual(uint32_t value, uint32_t reference) {
        return static_cast<int32_t>(value - reference) >= 0;
    }

    bool IsKeyDown(uint32_t message) {
        return message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    }
    bool IsKeyUp(uint32_t message) {
        return message == WM_KEYUP || message == WM_SYSKEYUP;
    }
    bool IsMouseDown(uint32_t message) {
        return message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK ||
            message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK ||
            message == WM_MBUTTONDOWN || message == WM_MBUTTONDBLCLK;
    }
    bool IsMouseUp(uint32_t message) {
        return message == WM_LBUTTONUP || message == WM_RBUTTONUP ||
            message == WM_MBUTTONUP;
    }
    uint32_t MouseMask(uint32_t message) {
        if (message == WM_LBUTTONDOWN || message == WM_LBUTTONDBLCLK ||
            message == WM_LBUTTONUP) return MK_LBUTTON;
        if (message == WM_RBUTTONDOWN || message == WM_RBUTTONDBLCLK ||
            message == WM_RBUTTONUP) return MK_RBUTTON;
        if (message == WM_MBUTTONDOWN || message == WM_MBUTTONDBLCLK ||
            message == WM_MBUTTONUP) return MK_MBUTTON;
        return 0u;
    }

    void* FollowRelativeJumps(void* address) {
        uint8_t* current = static_cast<uint8_t*>(address);
        for (int depth = 0; depth < 8 && current && current[0] == 0xE9; ++depth) {
            int32_t displacement = 0;
            memcpy(&displacement, current + 1, sizeof(displacement));
            current += 5 + displacement;
        }
        return current;
    }

      bool InClientImage(void* address) {
        const uintptr_t value = reinterpret_cast<uintptr_t>(address);
          return value >= g_base && value < g_base + kClientImageSize;
      }

      bool IsOwnedClientWindow(HWND window) {
          if (!window || !IsWindow(window)) return false;
          DWORD pid = 0;
          const DWORD tid = GetWindowThreadProcessId(window, &pid);
          return tid != 0u && pid == GetCurrentProcessId();
      }

      bool ResolveClientWindow() {
          HWND after = nullptr;
          while (true) {
              HWND candidate = FindWindowExW(nullptr, after,
                  L"Turbine Device Class", nullptr);
              if (!candidate) break;
              if (IsOwnedClientWindow(candidate)) {
                  g_hwnd = candidate;
                  return true;
              }
              after = candidate;
          }
          g_hwnd = nullptr;
          return false;
      }

      bool ResolveClient() {
        HMODULE client = GetModuleHandleW(nullptr);
        if (!client) return false;
        MODULEINFO info = {};
        typedef BOOL(WINAPI* GetModuleInfoFn)(HANDLE, HMODULE, LPMODULEINFO, DWORD);
        GetModuleInfoFn getModuleInfo = reinterpret_cast<GetModuleInfoFn>(
            GetProcAddress(GetModuleHandleW(L"kernel32.dll"),
                           "K32GetModuleInformation"));
          if (!getModuleInfo || !getModuleInfo(GetCurrentProcess(), client, &info,
                  sizeof(info)) || info.SizeOfImage != kClientImageSize) return false;
          g_base = reinterpret_cast<uintptr_t>(client);
          return ResolveClientWindow();
    }

    void* InputManager() {
        if (!g_base) return nullptr;
        return *reinterpret_cast<void**>(g_base + kInputSingletonRva);
    }

    bool GetTextMode() {
        void* manager = InputManager();
        if (!manager) return false;
        void** vtable = *reinterpret_cast<void***>(manager);
        if (!vtable || !InClientImage(vtable[43])) return false;
        typedef bool(__thiscall* GetTextModeFn)(void*);
        return reinterpret_cast<GetTextModeFn>(vtable[43])(manager);
    }

    uint32_t CurrentCursorDid() {
        if (!g_base) return 0u;
        uint8_t* manager = *reinterpret_cast<uint8_t**>(
            g_base + kUiManagerGlobalRva);
        return manager ? *reinterpret_cast<uint32_t*>(
            manager + kUiLastCursorDidOffset) : 0u;
    }

    void RecordMousePoint(const AcLegacyInputEvent& event) {
        if (event.type != AC_LEGACY_INPUT_WINDOW || event.message != WM_MOUSEMOVE ||
            event.sequence == 0u) return;
        FRecentMousePoint& point = g_recentMousePoints[
            AcLegacyInput_SlotIndex(event.sequence)];
        point.Sequence = event.sequence;
        point.TickMs = GetTickCount();
        point.X = event.client_x;
        point.Y = event.client_y;
    }

    uint32_t FindMousePointFence() {
        void* manager = InputManager();
        if (!manager) return 0u;
        void** vtable = *reinterpret_cast<void***>(manager);
        if (!vtable || !InClientImage(vtable[6]) || !InClientImage(vtable[7])) {
            return 0u;
        }
        typedef int32_t(__thiscall* GetMouseCoordFn)(void*);
        const int32_t x = reinterpret_cast<GetMouseCoordFn>(vtable[6])(manager);
        const int32_t y = reinterpret_cast<GetMouseCoordFn>(vtable[7])(manager);
        const uint32_t now = GetTickCount();
        uint32_t newest = 0u;
        for (FRecentMousePoint& point : g_recentMousePoints) {
            if (point.Sequence != 0u && now - point.TickMs > 250u) {
                point.Sequence = 0u;
                continue;
            }
            if (point.Sequence != 0u && point.X == x && point.Y == y &&
                (newest == 0u || SequenceAfterOrEqual(point.Sequence, newest))) {
                newest = point.Sequence;
            }
        }
        return newest;
    }

    void ConsumeMousePointFence(uint32_t sequence) {
        for (FRecentMousePoint& point : g_recentMousePoints) {
            if (point.Sequence == sequence) point.Sequence = 0u;
        }
    }

    uint32_t CurrentCursorMode(int32_t busyCounter) {
        if (busyCounter != 0) return AC_CURSOR_MODE_BUSY;
        typedef void*(__cdecl* GetCombatSystemFn)();
        void* combat = g_base ? reinterpret_cast<GetCombatSystemFn>(
            g_base + kGetCombatSystemRva)() : nullptr;
        const uint32_t combatMode = combat ? *reinterpret_cast<uint32_t*>(
            static_cast<uint8_t*>(combat) + kCombatModeOffset) : 0u;
        if (combatMode == 8u) return AC_CURSOR_MODE_SPELL;
        if (combatMode != 0u && combatMode != 1u) return AC_CURSOR_MODE_COMBAT;
        return AC_CURSOR_MODE_DEFAULT;
    }

    void ClassifyCursor(uint32_t did, int32_t busyCounter, uint32_t& role,
                        uint32_t& mode, uint32_t& classification) {
        // The global mode is authoritative from the combat-system / m_cBusy
        // counters (CurrentCursorMode). The applied DID lags a stationary mode
        // change, so it must NOT drive the mode -- a stale yellow DID would
        // otherwise pin mode to DEFAULT and let a later stray SetCursor regress a
        // freshly sampled combat/spell mode. The DID supplies only the interaction
        // role and the known/unknown classification.
        role = AC_CURSOR_ROLE_ARROW;
        mode = CurrentCursorMode(busyCounter);
        classification = AC_CURSOR_CLASS_KNOWN;
        switch (did) {
        case 0x06004D68u: break;
        case 0x06004D69u: role = AC_CURSOR_ROLE_ACTION; break;
        case 0x06004D6Au: break;
        case 0x06004D6Bu: role = AC_CURSOR_ROLE_ACTION; break;
        case 0x06004D6Cu: break;
        case 0x06004D6Du: role = AC_CURSOR_ROLE_ACTION; break;
        case 0x06004D74u: break;
        case 0x06004D75u: role = AC_CURSOR_ROLE_ACTION; break;
        case 0x06004D73u: role = AC_CURSOR_ROLE_TARGET_NONE; break;
        case 0x06005E6Bu: role = AC_CURSOR_ROLE_TARGET_COMPATIBLE; break;
        case 0x06005E6Au: role = AC_CURSOR_ROLE_TARGET_UNAVAILABLE; break;
        case 0x06006119u: role = AC_CURSOR_ROLE_DRAG; break;
        case 0x06006126u: role = AC_CURSOR_ROLE_RESIZE_NWSE; break;
        case 0x06006127u: role = AC_CURSOR_ROLE_RESIZE_NESW; break;
        case 0x06006128u: role = AC_CURSOR_ROLE_RESIZE_HORIZONTAL; break;
        case 0x06005E66u: role = AC_CURSOR_ROLE_RESIZE_VERTICAL; break;
        default: classification = AC_CURSOR_CLASS_UNKNOWN; break;
        }
    }

    void PublishCursorCommit(uint32_t inputFence) {
        if (!g_shared || !g_base) return;
        uint8_t* manager = *reinterpret_cast<uint8_t**>(
            g_base + kUiManagerGlobalRva);
        uint8_t* ui = *reinterpret_cast<uint8_t**>(g_base + kUiSystemGlobalRva);
        if (!manager || !ui) return;
        uint32_t did = *reinterpret_cast<uint32_t*>(
            manager + kUiLastCursorDidOffset);
        int32_t hotX = *reinterpret_cast<int32_t*>(
            manager + kUiLastCursorHotXOffset);
        int32_t hotY = *reinterpret_cast<int32_t*>(
            manager + kUiLastCursorHotYOffset);
        const int32_t busyCounter = *reinterpret_cast<int32_t*>(ui + kUiBusyOffset);
        uint32_t role = AC_CURSOR_ROLE_UNKNOWN;
        uint32_t mode = AC_CURSOR_MODE_UNKNOWN;
        uint32_t classification = AC_CURSOR_CLASS_UNKNOWN;
        ClassifyCursor(did, busyCounter, role, mode, classification);
        uint32_t flags = AC_CURSOR_FLAG_HOOK_READY;
        if (did != 0u) flags |= AC_CURSOR_FLAG_VISIBLE | AC_CURSOR_FLAG_VALID;
        if (busyCounter != 0) flags |= AC_CURSOR_FLAG_BUSY;
        if (inputFence != 0u) flags |= AC_CURSOR_FLAG_POST_DISPATCH;

        AcCursorState& state = g_shared->cursor_state;
        const bool changed = state.bridge_epoch != g_bridgeEpoch ||
            state.input_fence != inputFence || state.source_did != did ||
            state.role != role || state.mode != mode || state.flags != flags ||
            state.classification != classification;
        if (changed) ++g_cursorCommitSequence;
        ++g_cursorApplicationGeneration;

        InterlockedIncrement(reinterpret_cast<volatile LONG*>(&state.seq));
        state.bridge_epoch = g_bridgeEpoch;
        state.commit_seq = g_cursorCommitSequence;
        state.client_tick_ms = GetTickCount();
        state.input_fence = inputFence;
        state.source_did = did;
        state.hotspot_x = hotX;
        state.hotspot_y = hotY;
        state.role = role;
        state.mode = mode;
        state.flags = flags;
        state.classification = classification;
        state.application_generation = g_cursorApplicationGeneration;
        state.busy_counter = busyCounter;
        state._reserved[0] = 0u;
        state._reserved[1] = 0u;
        _ReadWriteBarrier();
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(&state.seq));
        // ADR 0024 journal (no-op unless certification is enabled): the client
        // application boundary, then the v59 publication. A real final SetCursor
        // application, so the DID/role are freshly authored -- flags 0.
        AcCursorCert_EmitClient(did, hotX, hotY, role, mode, busyCounter,
            g_cursorApplicationGeneration, inputFence, 0u);
        AcCursorCert_EmitBridge(state, 0u);
    }

    void QueueCursorPublish(uint32_t inputFence) {
        g_cursorPublishPending = true;
        if (inputFence != 0u &&
            (g_pendingCursorFence == 0u ||
             SequenceAfterOrEqual(inputFence, g_pendingCursorFence))) {
            g_pendingCursorFence = inputFence;
        }
    }

    void FlushCursorPublish() {
        // This is a semantic coalescing latch, not a native request counter.
        // Remaining inside one hit class preserves the last stable role; every
        // consumer-visible exit (completion, hit-class change, element-owned
        // cursor, mode generation, or queue reset) releases it. Native render
        // completion is earlier than final UI cursor application and is not a
        // safe publication boundary.
        if (!g_cursorPublishPending || g_objectPickPending) return;
        const uint32_t fence = g_pendingCursorFence;
        g_cursorPublishPending = false;
        g_pendingCursorFence = 0u;
        PublishCursorCommit(fence);
    }

    // Entering or leaving combat/spell mode or a cast/Recall busy interval with a
    // stationary pointer changes no cursor DID and fires no SetCursor, so the last
    // committed cursor would stay stale until the next input reaches the client
    // (issue #453: cursor stuck yellow after entering combat/magic, no hourglass
    // during Recall). ADR 0023 sec.1 requires a commit when the client changes
    // cursor state without new Mattekar input, and sec.6 defines the busy-counter
    // transition sample. This republishes the authoritative global mode/busy read
    // from the client's own combat-system and m_cBusy counters, retaining the
    // committed DID/role/hotspot as provenance. It is a client-authored commit:
    // input fence zero, no POST_DISPATCH, and NO new application generation (no
    // SetCursor application occurred). The Remastered resolver derives the family
    // artwork from the mode, so red/blue/hourglass appears immediately with a
    // stopped pointer; Original View keeps mirroring the client's own DID, and the
    // next real SetCursor reconciles the committed DID. Runs on the same Present
    // thread as every other cursor writer, so the seqlock stays single-writer.
    void PublishCursorModeTransition() {
        if (!g_shared || !g_base) return;
        // Runs at end-of-tick in EndScene, after the client's own per-frame cursor
        // update and any SetCursor it drove have already completed on this same
        // thread, so there is no transaction to race. A global-mode/busy change is
        // orthogonal to object picking (which only selects the role), so this must
        // NOT gate on the object-pick/coalescing latches -- doing so would block
        // every mode transition while the idle pointer hovers a world object.
        uint8_t* ui = *reinterpret_cast<uint8_t**>(g_base + kUiSystemGlobalRva);
        if (!ui) return;
        AcCursorState& state = g_shared->cursor_state;
        // Augment only an established FINAL commit. Its source DID, role, hotspot,
        // and classification were published by the SetCursor application boundary
        // and are RETAINED here as provenance -- never re-read from the client's
        // live manager, which during an in-flight object pick holds an intermediate
        // fallback/target shape the client has not finalized. A commit retained
        // across a bridge reload keeps its VALID flag, so a reattach is handled here
        // even though its epoch differs.
        if ((state.flags & AC_CURSOR_FLAG_VALID) == 0u) return;

        const int32_t busyCounter = *reinterpret_cast<int32_t*>(ui + kUiBusyOffset);
        const uint32_t mode = CurrentCursorMode(busyCounter);
        const bool epochChanged = state.bridge_epoch != g_bridgeEpoch;
        // Republish when the authoritative global mode has drifted from the last
        // commit with a stopped pointer, or when a bridge reattach must re-stamp the
        // retained commit under the new epoch. Both are grouped in issue #453's
        // closure criteria: resolve current combat/spell/busy state without a native
        // hover, click, focus change, or synthetic motion. The mode is authoritative
        // from the client counters, NOT the retained DID (which a stationary
        // transition leaves stale); the Remastered resolver derives family artwork
        // from the mode, so red/blue/hourglass appears immediately with a stopped
        // pointer, and the retained DID reconciles on the next SetCursor.
        if (!epochChanged && state.mode == mode) return;

        uint32_t flags = state.flags & ~AC_CURSOR_FLAG_POST_DISPATCH;  // client-authored
        if (busyCounter != 0) flags |= AC_CURSOR_FLAG_BUSY;
        else flags &= ~AC_CURSOR_FLAG_BUSY;

        ++g_cursorCommitSequence;
        // application_generation is NOT bumped: no SetCursor application occurred.
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(&state.seq));
        state.bridge_epoch = g_bridgeEpoch;
        state.commit_seq = g_cursorCommitSequence;
        state.client_tick_ms = GetTickCount();
        state.input_fence = 0u;
        state.mode = mode;
        state.flags = flags;
        state.busy_counter = busyCounter;
        // source_did, hotspot_x/y, role, classification, and application_generation
        // are retained from the last final application.
        _ReadWriteBarrier();
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(&state.seq));
        // ADR 0024 journal (no-op unless certification is enabled). For a stationary
        // transition the client applied no cursor, so the CLIENT boundary carries the
        // authoritative mode/busy over the RETAINED DID -- which is exactly what
        // BUSY_COUNTER_ONLY declares, on both records of the pair.
        AcCursorCert_EmitClient(state.source_did, state.hotspot_x, state.hotspot_y,
            state.role, mode, busyCounter, state.application_generation, 0u,
            AC_CURSOR_CERT_EVENT_BUSY_COUNTER_ONLY);
        AcCursorCert_EmitBridge(state, AC_CURSOR_CERT_EVENT_BUSY_COUNTER_ONLY);
    }

    uint32_t CurrentCursorFence() {
        if (g_hitTestDepth != 0u && g_hitTestFence != 0u) {
            return g_hitTestFence;
        }
        if (g_activeDispatchDepth != 0u) return g_activeDispatchFence;
        return FindMousePointFence();
    }

    bool UiElementMatchesType(void* element, uint32_t type) {
        if (!element) return false;
        void** vtable = *reinterpret_cast<void***>(element);
        if (!vtable ||
            !InClientImage(vtable[kUiDynamicCastVtableIndex])) return false;
        typedef void*(__thiscall* DynamicCastFn)(void*, uint32_t);
        return reinterpret_cast<DynamicCastFn>(
            vtable[kUiDynamicCastVtableIndex])(element, type) != nullptr;
    }

    uint32_t UiElementCursorHitKind(void* element) {
        if (UiElementMatchesType(element, kUiItemType)) {
            return UI_CURSOR_HIT_ITEM;
        }
        if (UiElementMatchesType(element, kUiSmartBoxWrapperType)) {
            return UI_CURSOR_HIT_WORLD;
        }
        return UI_CURSOR_HIT_OTHER;
    }

    bool __cdecl HookedFindObject(uint32_t x, uint32_t y) {
        const uint32_t correlatedFence = CurrentCursorFence();
        g_objectPickPending = true;
        if (correlatedFence != 0u &&
            (g_objectPickFence == 0u ||
             SequenceAfterOrEqual(correlatedFence, g_objectPickFence))) {
            g_objectPickFence = correlatedFence;
        }
        const uint32_t startedFence = g_objectPickFence;
        const bool started = g_origFindObject(x, y);
        if (!started && g_objectPickPending) {
            g_objectPickPending = false;
            g_objectPickFence = 0u;
            QueueCursorPublish(startedFence);
            if (g_hitTestDepth == 0u && g_activeDispatchDepth == 0u) {
                FlushCursorPublish();
            }
        }
        return started;
    }

    void __cdecl HookedSetFoundObject(uint32_t objectId,
                                      uint32_t selectionId) {
        const uint32_t pickFence = g_objectPickFence != 0u
            ? g_objectPickFence
            : CurrentCursorFence();
        g_origSetFoundObject(objectId, selectionId);

        // SetFoundObject completes both a hit and a miss (objectId == 0) on
        // paths that traverse this seam. Rapid FindObject calls are coalesced
        // by the client, so a local one-request/one-callback count is not
        // reliable and the latch also has semantic exit paths below.
        g_objectPickPending = false;
        g_objectPickFence = 0u;
        QueueCursorPublish(pickFence);
        if (g_hitTestDepth == 0u && g_activeDispatchDepth == 0u) {
            FlushCursorPublish();
        }
    }

    void __fastcall HookedSwitchMouseOver(void* self, void*, void* element) {
        const uint32_t priorFence = g_hitTestFence;
        const uint32_t correlatedFence = FindMousePointFence();
        if (element) {
            // The client emits a transient null before its resolved hit target.
            // Preserve picks within one semantic hit class, but clear the
            // prior class once when crossing item, world, and ordinary UI.
            const uint32_t hitKind = UiElementCursorHitKind(element);
            if (hitKind != g_mouseOverHitKind) {
                g_mouseOverHitKind = hitKind;
                g_objectPickPending = false;
                g_objectPickFence = 0u;
            }
        }
        ++g_hitTestDepth;
        if (correlatedFence != 0u) g_hitTestFence = correlatedFence;
        g_origSwitchMouseOver(self, element);
        g_hitTestFence = priorFence;
        --g_hitTestDepth;
        if (g_hitTestDepth == 0u && g_activeDispatchDepth == 0u) {
            FlushCursorPublish();
        }
    }

    void __fastcall HookedSetCursor(void* self, void*, uint32_t did,
                                    int32_t hotX, int32_t hotY,
                                    bool defaultCursor) {
        uint32_t correlatedFence = 0u;
        if (g_hitTestDepth != 0u && g_hitTestFence != 0u) {
            correlatedFence = g_hitTestFence;
        } else if (g_activeDispatchDepth != 0u) {
            correlatedFence = g_activeDispatchFence;
        }
        g_origSetCursor(self, did, hotX, hotY, defaultCursor);
        if (defaultCursor && g_objectPickPending &&
            !g_suppressedModeTransitionLogged && g_shared && g_base) {
            uint8_t* ui = *reinterpret_cast<uint8_t**>(
                g_base + kUiSystemGlobalRva);
            const AcCursorState& published = g_shared->cursor_state;
            if (ui && published.bridge_epoch == g_bridgeEpoch &&
                (published.flags & AC_CURSOR_FLAG_VALID) != 0u) {
                const int32_t busyCounter = *reinterpret_cast<int32_t*>(
                    ui + kUiBusyOffset);
                uint32_t role = AC_CURSOR_ROLE_UNKNOWN;
                uint32_t mode = AC_CURSOR_MODE_UNKNOWN;
                uint32_t classification = AC_CURSOR_CLASS_UNKNOWN;
                ClassifyCursor(did, busyCounter, role, mode, classification);
                if (classification == AC_CURSOR_CLASS_KNOWN &&
                    mode != published.mode) {
                    AcBridge_DiagLog(
                                     "cursor semantic latch suppressed a mode transition");
                    g_suppressedModeTransitionLogged = true;
                }
            }
        }
        if (!defaultCursor) {
            // Element-owned cursors (text, resize, and other UI overrides)
            // supersede the mutable world default and its outstanding pick.
            g_objectPickPending = false;
            g_objectPickFence = 0u;
        }
        if (correlatedFence != 0u &&
            (g_provenInputFence == 0u ||
             SequenceAfterOrEqual(correlatedFence, g_provenInputFence))) {
            g_provenInputFence = correlatedFence;
        }
        // SetCursor is imperative, not a final-state notification. Object picking
        // applies fallback shapes before SetFoundObject publishes the definitive
        // result, so keep every intermediate shape inside that client transaction.
        if (g_hitTestDepth != 0u || g_activeDispatchDepth != 0u ||
            g_objectPickPending) {
            const uint32_t publishFence = g_objectPickFence != 0u ?
                g_objectPickFence : g_provenInputFence;
            QueueCursorPublish(publishFence);
        } else {
            PublishCursorCommit(g_provenInputFence);
        }
        if (correlatedFence != 0u) ConsumeMousePointFence(correlatedFence);
    }

    bool __fastcall HookedCallKeyHit(void* self, void*, void* qualified,
                                     uint32_t* outAction) {
        const bool consumed = g_origCallKeyHit(self, qualified, outAction);
        FDispatchTrace* trace = g_trace;
        if (!trace || !trace->Event) return consumed;
        trace->KeyHit = true;
        trace->KeyHitConsumed = consumed;
        const AcLegacyInputEvent& event = *trace->Event;
        if ((event.flags & AC_LEGACY_INPUT_EVENT_RESERVED_TOGGLE) == 0u ||
            trace->TextMode) return consumed;

        if (IsKeyUp(event.message) && g_reservedToggleHeld) {
            g_reservedToggleHeld = false;
            return true;
        }
        if (IsKeyDown(event.message) &&
            (event.flags & AC_LEGACY_INPUT_EVENT_REPEAT) == 0u && !consumed) {
            trace->Toggle = true;
            g_reservedToggleHeld = true;
            return true;
        }
        return consumed;
    }

    void __fastcall HookedFireAction(void* self, void*, void* eventData) {
        FDispatchTrace* trace = g_trace;
        if (trace && trace->Event) {
            trace->ActionSeen = true;
            if ((trace->Event->flags &
                 AC_LEGACY_INPUT_EVENT_RESERVED_TOGGLE) != 0u &&
                !trace->TextMode) {
                return; // reserved shell action can never actuate client gameplay
            }
        }
        g_origFireAction(self, eventData);
    }

    LRESULT CALLBACK HookedDeviceWndProc(HWND hwnd, UINT message,
                                          WPARAM wparam, LPARAM lparam) {
        FDispatchTrace* trace = g_trace;
        if (trace && trace->Event && trace->Event->message == message &&
            trace->Event->wparam == static_cast<uint32_t>(wparam) &&
            trace->Event->lparam == static_cast<uint32_t>(lparam)) {
            trace->ClientReached = true;
        }
        // #2856: Decal passes the mouse moves UE forwards over its UI down to here (it may
        // swallow clicks), which is enough to keep the overlay readback at its full rate.
        AcBridge_OverlayNoteInput(message);
        if (message == WM_STYLECHANGING) {
            AcBridge_WindowHideOnStyleChanging(hwnd, wparam, lparam);
        } else if (message == WM_ACTIVATEAPP) {
            AcBridge_WindowHideOnActivateApp(hwnd, wparam, lparam);
        }
        return g_origDeviceWndProc(hwnd, message, wparam, lparam);
    }

    void TrackWindowEvent(const AcLegacyInputEvent& event) {
        const uint32_t slot = (event.wparam & 0xFFu) |
            ((event.lparam & (1u << 24)) != 0u ? 256u : 0u);
        if (IsKeyDown(event.message)) {
            g_forwardedKeys[slot] = true;
            g_keyLParams[slot] = event.lparam;
        } else if (IsKeyUp(event.message)) {
            g_forwardedKeys[slot] = false;
            g_keyLParams[slot] = 0u;
        }
        const uint32_t mask = MouseMask(event.message);
        if (IsMouseDown(event.message)) g_heldButtons |= mask;
        else if (IsMouseUp(event.message)) g_heldButtons &= ~mask;
        if (event.message >= WM_MOUSEFIRST && event.message <= WM_MOUSELAST) {
            g_lastX = event.client_x;
            g_lastY = event.client_y;
        }
        if (event.message == WM_IME_STARTCOMPOSITION) g_imeActive = true;
        else if (event.message == WM_IME_ENDCOMPOSITION) g_imeActive = false;
    }

      void DispatchSyntheticWindow(uint32_t message, uint32_t wparam,
                                   uint32_t lparam) {
          if (!IsOwnedClientWindow(g_hwnd)) return;
        AcLegacyInputEvent synthetic = {};
        synthetic.message = message;
        synthetic.wparam = wparam;
        synthetic.lparam = lparam;
        synthetic.flags = AC_LEGACY_INPUT_EVENT_SYNTHETIC;
        FDispatchTrace trace = {};
        trace.Event = &synthetic;
        trace.TextMode = GetTextMode();
        g_trace = &trace;
        WNDPROC proc = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(
            g_hwnd, GWLP_WNDPROC));
        if (proc) CallWindowProcW(proc, g_hwnd, message, wparam, lparam);
        g_trace = nullptr;
    }

      void ClearImeComposition() {
          if (!IsOwnedClientWindow(g_hwnd)) return;
        const HIMC context = ImmGetContext(g_hwnd);
        if (!context) return;
        ImmSetCompositionStringW(context, SCS_SETSTR, nullptr, 0u, nullptr, 0u);
        ImmReleaseContext(g_hwnd, context);
    }

    bool PrepareImeComposition(AcLegacyInputEvent& dispatch) {
        if (dispatch.message != WM_IME_COMPOSITION ||
            dispatch.ime_count == 0u) return true;
        if (dispatch.ime_count > AC_LEGACY_INPUT_IME_CAPACITY ||
            (dispatch.ime_flags & (GCS_COMPSTR | GCS_RESULTSTR)) == 0u) {
            return false;
        }
        const HIMC context = ImmGetContext(g_hwnd);
        if (!context) return false;
        const BOOL accepted = ImmSetCompositionStringW(
            context, SCS_SETSTR,
            const_cast<uint16_t*>(dispatch.ime_text),
            dispatch.ime_count * static_cast<DWORD>(sizeof(uint16_t)),
            nullptr, 0u);
        ImmReleaseContext(g_hwnd, context);
        if (!accepted) return false;

        // IMM32 cannot set a RESULTSTR directly. Replay it as a composition
        // preview; the source WM_IME_CHAR sequence remains the commit authority.
        dispatch.lparam = GCS_COMPSTR;
        g_imeActive = true;
        return true;
    }

    void ReleaseAllInternal(bool hardRelease) {
        if (g_hwnd) {
            for (uint32_t slot = 0; slot < kHeldKeySlots; ++slot) {
                if (!g_forwardedKeys[slot]) continue;
                const uint32_t down = g_keyLParams[slot];
                const bool alt = (down & (1u << 29)) != 0u;
                const uint32_t message = alt ? WM_SYSKEYUP : WM_KEYUP;
                DispatchSyntheticWindow(message, slot & 0xFFu,
                    down | (1u << 30) | (1u << 31));
            }
            const struct FMouseRelease { uint32_t Mask; uint32_t Message; } releases[] = {
                {MK_LBUTTON, WM_LBUTTONUP},
                {MK_RBUTTON, WM_RBUTTONUP},
                {MK_MBUTTON, WM_MBUTTONUP},
            };
            for (const FMouseRelease& release : releases) {
                if ((g_heldButtons & release.Mask) == 0u) continue;
                g_heldButtons &= ~release.Mask;
                DispatchSyntheticWindow(release.Message, g_heldButtons,
                    static_cast<uint32_t>(MAKELPARAM(g_lastX, g_lastY)));
            }
            if (g_imeActive) {
                ClearImeComposition();
                DispatchSyntheticWindow(WM_IME_ENDCOMPOSITION, 0u, 0u);
            }
            if (hardRelease) DispatchSyntheticWindow(WM_CANCELMODE, 0u, 0u);
        }
        memset(g_forwardedKeys, 0, sizeof(g_forwardedKeys));
        memset(g_keyLParams, 0, sizeof(g_keyLParams));
        g_heldButtons = 0u;
        g_reservedToggleHeld = false;
        g_imeActive = false;
        void* manager = hardRelease ? InputManager() : nullptr;
        if (manager && g_base) {
            typedef void(__thiscall* ReleasePressedKeysFn)(void*);
            reinterpret_cast<ReleasePressedKeysFn>(
                g_base + kReleasePressedKeysRva)(manager);
        }
    }

    void ApplyMouseLook(const AcLegacyInputEvent& event) {
        if (!g_base) return;
        uint8_t* smartBox = *reinterpret_cast<uint8_t**>(
            g_base + kSmartBoxGlobalRva);
        void* camera = smartBox ? *reinterpret_cast<void**>(
            smartBox + kSmartBoxCameraOffset) : nullptr;
        if (!camera) return;
        typedef void(__thiscall* MouseLookFn)(void*, int, int);
        reinterpret_cast<MouseLookFn>(g_base + kCameraMouseLookRva)(
            camera, event.delta_x, event.delta_y);
    }

    bool PublishResult(const AcLegacyInputEvent& event, uint32_t status,
                       uint32_t flags) {
        AcLegacyInput& channel = g_shared->legacy_input;
        const uint32_t resultRead = static_cast<uint32_t>(
            InterlockedCompareExchange(
                reinterpret_cast<volatile LONG*>(&channel.result_read_seq),
                0, 0));
        if (!AcLegacyInput_CanPublish(g_resultPublication, resultRead)) {
            channel.failure = AC_LEGACY_INPUT_FAILURE_RESULT_OVERFLOW;
            ReleaseAllInternal(true);
            return false;
        }
        const uint32_t publication = AcLegacyInput_NextSequence(
            g_resultPublication);
        AcLegacyInputResult& result = channel.results[
            AcLegacyInput_SlotIndex(publication)];
        result.sequence = event.sequence;
        result.bridge_epoch = g_bridgeEpoch;
        result.mode_generation = event.mode_generation;
        result.status = status;
        result.flags = flags;
        result.client_tick_ms = GetTickCount();
        result.cursor_did = CurrentCursorDid();
        result._reserved = 0u;
        _ReadWriteBarrier();
        InterlockedExchange(
            reinterpret_cast<volatile LONG*>(&channel.result_write_seq),
            static_cast<LONG>(publication));
        g_resultPublication = publication;
        return true;
    }

    void ProcessEvent(const AcLegacyInputEvent& event) {
        if (event.type == AC_LEGACY_INPUT_RELEASE_ALL) {
            const bool hardRelease =
                (event.flags & AC_LEGACY_INPUT_EVENT_HARD_RELEASE) != 0u;
            ReleaseAllInternal(hardRelease);
            PublishResult(event, AC_LEGACY_INPUT_RESULT_RELEASED,
                          AC_LEGACY_INPUT_RESULT_FLAG_NONE);
            return;
        }
        if (event.type == AC_LEGACY_INPUT_MOUSE_LOOK) {
            ApplyMouseLook(event);
            PublishResult(event, AC_LEGACY_INPUT_RESULT_NOT_CONSUMED,
                          AC_LEGACY_INPUT_RESULT_FLAG_CLIENT_REACHED);
            return;
        }
          if (!IsOwnedClientWindow(g_hwnd) && !ResolveClientWindow()) {
              g_shared->legacy_input.failure =
                  AC_LEGACY_INPUT_FAILURE_WINDOW_MISSING;
            PublishResult(event, AC_LEGACY_INPUT_RESULT_FAILED,
                          AC_LEGACY_INPUT_RESULT_FLAG_NONE);
            return;
        }

        AcLegacyInputEvent dispatch = event;
        if (dispatch.message == WM_MOUSEWHEEL) {
            POINT point = {dispatch.client_x, dispatch.client_y};
            ClientToScreen(g_hwnd, &point);
            dispatch.lparam = static_cast<uint32_t>(MAKELPARAM(
                static_cast<short>(point.x), static_cast<short>(point.y)));
        }
        if (!PrepareImeComposition(dispatch)) {
            PublishResult(event, AC_LEGACY_INPUT_RESULT_FAILED,
                          AC_LEGACY_INPUT_RESULT_FLAG_IME_UNAVAILABLE);
            return;
        }
        if (dispatch.message == WM_IME_ENDCOMPOSITION) ClearImeComposition();
        TrackWindowEvent(dispatch);
        FDispatchTrace trace = {};
          trace.Event = &dispatch;
          trace.TextMode = GetTextMode();
          g_trace = &trace;
          RecordMousePoint(dispatch);
          const uint32_t priorDispatchFence = g_activeDispatchFence;
          ++g_activeDispatchDepth;
          g_activeDispatchFence = dispatch.sequence;
          WNDPROC proc = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(
              g_hwnd, GWLP_WNDPROC));
        if (proc) {
            CallWindowProcW(proc, g_hwnd, dispatch.message,
                static_cast<WPARAM>(dispatch.wparam),
                  static_cast<LPARAM>(dispatch.lparam));
          }
        g_activeDispatchFence = priorDispatchFence;
        --g_activeDispatchDepth;
        if (g_activeDispatchDepth == 0u && g_hitTestDepth == 0u) {
            FlushCursorPublish();
        }
        g_trace = nullptr;

        uint32_t flags = 0u;
        if (trace.ClientReached) flags |= AC_LEGACY_INPUT_RESULT_FLAG_CLIENT_REACHED;
        if (trace.KeyHit) flags |= AC_LEGACY_INPUT_RESULT_FLAG_KEY_HIT;
        if (trace.KeyHitConsumed) flags |= AC_LEGACY_INPUT_RESULT_FLAG_KEY_HIT_CONSUMED;
        if (trace.TextMode) flags |= AC_LEGACY_INPUT_RESULT_FLAG_TEXT_MODE;
        if (trace.ActionSeen) flags |= AC_LEGACY_INPUT_RESULT_FLAG_ACTION_SEEN;

        uint32_t status = AC_LEGACY_INPUT_RESULT_CONSUMED;
        if (trace.Toggle) {
            status = AC_LEGACY_INPUT_RESULT_TOGGLE;
        } else if ((event.flags & AC_LEGACY_INPUT_EVENT_RESERVED_TOGGLE) != 0u &&
                   IsKeyDown(event.message) && !trace.TextMode &&
                   (event.flags & AC_LEGACY_INPUT_EVENT_REPEAT) == 0u &&
                   trace.ClientReached && !trace.KeyHit) {
            // The reserved recovery action is the sole fail-open event. FireAction
            // was suppressed while this trace was active, so it cannot dual-actuate.
            status = AC_LEGACY_INPUT_RESULT_TOGGLE;
            flags |= AC_LEGACY_INPUT_RESULT_FLAG_FAIL_OPEN;
            g_reservedToggleHeld = true;
        } else if (!trace.ClientReached) {
            flags |= AC_LEGACY_INPUT_RESULT_FLAG_PLUGIN_CONSUMED;
        } else if (!trace.TextMode &&
                   (!trace.KeyHit || !trace.KeyHitConsumed)) {
            status = AC_LEGACY_INPUT_RESULT_NOT_CONSUMED;
        }
        PublishResult(event, status, flags);
    }

      bool InstallHook(void* target, void* detour, void** original) {
          return target && InClientImage(target) &&
              MH_CreateHook(target, detour, original) == MH_OK &&
              MH_EnableHook(target) == MH_OK;
      }

      template <typename T>
      bool RemoveHook(void*& target, T& original) {
          if (!target) return true;
          const MH_STATUS removed = MH_RemoveHook(target);
          if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) return false;
          target = nullptr;
          original = nullptr;
          return true;
      }
}

void AcBridge_LegacyInputInitialize(AcBridgeShared* shared) {
    g_shared = shared;
    g_bridgeEpoch = shared ?
        shared->inventory_extension.header.bridge_epoch : 0u;
    g_modeGeneration = 0u;
    g_resultPublication = shared ? shared->legacy_input.result_write_seq : 0u;
    memset(g_forwardedKeys, 0, sizeof(g_forwardedKeys));
    memset(g_keyLParams, 0, sizeof(g_keyLParams));
    g_heldButtons = 0u;
      g_reservedToggleHeld = false;
      g_imeActive = false;
      g_activeDispatchFence = 0u;
      g_activeDispatchDepth = 0u;
      g_hitTestFence = 0u;
      g_hitTestDepth = 0u;
      g_provenInputFence = 0u;
      g_cursorCommitSequence = shared ? shared->cursor_state.commit_seq : 0u;
      g_cursorApplicationGeneration = shared ?
          shared->cursor_state.application_generation : 0u;
        g_pendingCursorFence = 0u;
        g_cursorPublishPending = false;
        g_objectPickFence = 0u;
        g_objectPickPending = false;
        g_mouseOverHitKind = UI_CURSOR_HIT_OTHER;
        g_suppressedModeTransitionLogged = false;
        memset(g_recentMousePoints, 0, sizeof(g_recentMousePoints));
  }

bool AcBridge_InstallLegacyInputHooks() {
    if (!g_shared || !ResolveClient()) return false;
    g_callKeyHitTarget = FollowRelativeJumps(reinterpret_cast<void*>(
        g_base + kCallKeyHitRva));
    g_fireActionTarget = FollowRelativeJumps(reinterpret_cast<void*>(
        g_base + kFireActionRva));
      g_deviceWndProcTarget = reinterpret_cast<void*>(
          g_base + kDeviceWndProcRva);
      g_switchMouseOverTarget = reinterpret_cast<void*>(
          g_base + kSwitchMouseOverRva);
      g_setCursorTarget = reinterpret_cast<void*>(g_base + kSetCursorRva);
      g_findObjectTarget = reinterpret_cast<void*>(g_base + kFindObjectRva);
      g_setFoundObjectTarget = reinterpret_cast<void*>(
          g_base + kSetFoundObjectRva);
      static const uint8_t kSwitchMouseOverPrefix[] = {
          0x53, 0x8B, 0x5C, 0x24, 0x08, 0x56, 0x8B, 0xF1,
          0x8B, 0x86, 0x44, 0x02, 0x00, 0x00, 0x57, 0x33
      };
      static const uint8_t kSetCursorPrefix[] = {
          0x8A, 0x44, 0x24, 0x10, 0x83, 0xEC, 0x08, 0x53,
          0x8B, 0x5C, 0x24, 0x14, 0x57, 0x8B, 0x7C, 0x24, 0x1C
      };
      static const uint8_t kFindObjectPrefix[] = {
          0x8B, 0x44, 0x24, 0x04, 0x8B, 0x4C, 0x24, 0x08,
          0x8B, 0x15, 0x40, 0x03, 0x87, 0x00, 0xA3, 0x4C
      };
      static const uint8_t kSetFoundObjectPrefix[] = {
          0x8B, 0x44, 0x24, 0x04, 0x8B, 0x4C, 0x24, 0x08,
          0x50, 0xA3, 0x44, 0xDA, 0x83, 0x00, 0x89, 0x0D
      };
      if (!BytesMatch(g_switchMouseOverTarget, kSwitchMouseOverPrefix,
                      sizeof(kSwitchMouseOverPrefix)) ||
          !BytesMatch(g_setCursorTarget, kSetCursorPrefix,
                      sizeof(kSetCursorPrefix)) ||
          !BytesMatch(g_findObjectTarget, kFindObjectPrefix,
                      sizeof(kFindObjectPrefix)) ||
          !BytesMatch(g_setFoundObjectTarget, kSetFoundObjectPrefix,
                      sizeof(kSetFoundObjectPrefix))) {
          g_shared->legacy_input.failure =
              AC_LEGACY_INPUT_FAILURE_HOOK_UNAVAILABLE;
          return false;
      }
      if (!InstallHook(g_callKeyHitTarget,
            reinterpret_cast<void*>(&HookedCallKeyHit),
            reinterpret_cast<void**>(&g_origCallKeyHit)) ||
        !InstallHook(g_fireActionTarget,
            reinterpret_cast<void*>(&HookedFireAction),
            reinterpret_cast<void**>(&g_origFireAction)) ||
            !InstallHook(g_deviceWndProcTarget,
                reinterpret_cast<void*>(&HookedDeviceWndProc),
                reinterpret_cast<void**>(&g_origDeviceWndProc)) ||
            !InstallHook(g_switchMouseOverTarget,
                reinterpret_cast<void*>(&HookedSwitchMouseOver),
                reinterpret_cast<void**>(&g_origSwitchMouseOver)) ||
          !InstallHook(g_setCursorTarget,
              reinterpret_cast<void*>(&HookedSetCursor),
              reinterpret_cast<void**>(&g_origSetCursor)) ||
          !InstallHook(g_findObjectTarget,
              reinterpret_cast<void*>(&HookedFindObject),
              reinterpret_cast<void**>(&g_origFindObject)) ||
            !InstallHook(g_setFoundObjectTarget,
                reinterpret_cast<void*>(&HookedSetFoundObject),
                reinterpret_cast<void**>(&g_origSetFoundObject))) {
          AcBridgeShared* shared = g_shared;
          if (!AcBridge_ShutdownLegacyInputHooks()) {
              // Preserve the failed target/original pair for the real teardown retry, but
              // detach the partially-installed feature from shared state immediately.
              g_hooksInstalled = false;
              g_trace = nullptr;
              g_shared = nullptr;
          }
          shared->legacy_input.failure =
              AC_LEGACY_INPUT_FAILURE_HOOK_UNAVAILABLE;
        return false;
    }
    g_hooksInstalled = true;
    g_shared->legacy_input.failure = AC_LEGACY_INPUT_FAILURE_NONE;
    g_shared->legacy_input.status_flags = AC_LEGACY_INPUT_STATUS_READY;
    return true;
}

void AcBridge_LegacyInputTick() {
    if (!g_shared || !g_hooksInstalled) return;
    // Join the ADR 0024 certification journal once the bridge epoch is established
    // (no-op unless AC_CURSOR_CERT_TOKEN was set at client launch). Re-runs cheaply;
    // a new epoch after a reload re-claims the ring. The tick also flushes a
    // coalesced run whose observation window has closed.
    AcCursorCert_Init(g_bridgeEpoch);
    AcCursorCert_Tick();
    AcLegacyInput& channel = g_shared->legacy_input;
    const uint32_t cursor = CurrentCursorDid();
    if (cursor != channel.cursor_did) {
        channel.cursor_did = cursor;
        InterlockedIncrement(
            reinterpret_cast<volatile LONG*>(&channel.cursor_seq));
    }
    uint32_t read = channel.event_read_seq;
    const uint32_t write = static_cast<uint32_t>(InterlockedCompareExchange(
        reinterpret_cast<volatile LONG*>(&channel.event_write_seq), 0, 0));
      if (AcLegacyInput_QueueDepth(write, read) > AC_LEGACY_INPUT_CAPACITY) {
          channel.failure = AC_LEGACY_INPUT_FAILURE_EVENT_OVERFLOW;
          ReleaseAllInternal(true);
          g_provenInputFence = 0u;
          g_pendingCursorFence = 0u;
            g_cursorPublishPending = false;
            g_objectPickFence = 0u;
            g_objectPickPending = false;
            g_mouseOverHitKind = UI_CURSOR_HIT_OTHER;
            memset(g_recentMousePoints, 0, sizeof(g_recentMousePoints));
          InterlockedExchange(
            reinterpret_cast<volatile LONG*>(&channel.event_read_seq),
            static_cast<LONG>(write));
        return;
    }
      while (read != write) {
        const uint32_t sequence = AcLegacyInput_NextSequence(read);
        const AcLegacyInputEvent event = channel.events[
            AcLegacyInput_SlotIndex(sequence)];
        _ReadWriteBarrier();
          const bool identityValid = AcLegacyInput_ValidateEvent(
              &event, sequence, g_bridgeEpoch, g_modeGeneration) != 0;
        if (!identityValid) {
            PublishResult(event, AC_LEGACY_INPUT_RESULT_FAILED,
                          AC_LEGACY_INPUT_RESULT_FLAG_NONE);
        } else {
            if (event.mode_generation != g_modeGeneration) {
                ReleaseAllInternal(false);
                g_modeGeneration = event.mode_generation;
                g_pendingCursorFence = 0u;
                g_cursorPublishPending = false;
                g_objectPickFence = 0u;
                g_objectPickPending = false;
                g_mouseOverHitKind = UI_CURSOR_HIT_OTHER;
                memset(g_recentMousePoints, 0, sizeof(g_recentMousePoints));
            }
            ProcessEvent(event);
        }
        read = sequence;
          InterlockedExchange(
              reinterpret_cast<volatile LONG*>(&channel.event_read_seq),
              static_cast<LONG>(read));
      }
      // The proven fence belongs only to the synchronously dispatched batch.
      // A later client-authored SetCursor application must publish fence zero.
      g_provenInputFence = 0u;

      // Text mode after this batch: a click or Enter just dispatched may have put
      // retail's focus in a text field, and UE stops claiming movement keys while
      // it is set (#4014), so a frame-old value would let the next letter move.
      if (GetTextMode()) channel.status_flags |= AC_LEGACY_INPUT_STATUS_TEXT_MODE;
      else channel.status_flags &= ~AC_LEGACY_INPUT_STATUS_TEXT_MODE;

      // After draining input (so a SetCursor driven by this batch has already
      // published), catch a client-authored global-mode/busy transition that a
      // stationary pointer left unpublished (ADR 0023 sec.1/sec.6, issue #453).
      PublishCursorModeTransition();
    }

void AcBridge_LegacyInputReleaseAll() {
    ReleaseAllInternal(true);
}

bool AcBridge_ShutdownLegacyInputHooks() {
    if (g_shared) g_shared->legacy_input.status_flags = AC_LEGACY_INPUT_STATUS_NONE;
    bool removedAll = true;
    removedAll = RemoveHook(g_callKeyHitTarget, g_origCallKeyHit) && removedAll;
    removedAll = RemoveHook(g_fireActionTarget, g_origFireAction) && removedAll;
    removedAll = RemoveHook(g_deviceWndProcTarget, g_origDeviceWndProc) && removedAll;
    removedAll = RemoveHook(g_switchMouseOverTarget, g_origSwitchMouseOver) && removedAll;
    removedAll = RemoveHook(g_setCursorTarget, g_origSetCursor) && removedAll;
    removedAll = RemoveHook(g_findObjectTarget, g_origFindObject) && removedAll;
    removedAll = RemoveHook(g_setFoundObjectTarget, g_origSetFoundObject) && removedAll;
    if (!removedAll) return false;
    g_hooksInstalled = false;
    g_pendingCursorFence = 0u;
    g_cursorPublishPending = false;
    g_objectPickFence = 0u;
    g_objectPickPending = false;
    g_mouseOverHitKind = UI_CURSOR_HIT_OTHER;
    g_suppressedModeTransitionLogged = false;
    g_trace = nullptr;
    g_shared = nullptr;
    AcCursorCert_Shutdown();
    return true;
}
