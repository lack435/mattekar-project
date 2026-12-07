// fps_unthrottle.cpp -- run acclient.exe's loop at full rate while backgrounded,
// WITHOUT patching the exe on disk (a 1-byte, reversible in-memory code patch).
//
// The problem (2015 acclient.exe, fixed image base 0x400000; see
// re/offsets/client-functions.md):
//   Every tick, Client::UseTime (0x411fa0) ends by calling
//   Device::DoFrameSleep (0x4392b0), which frame-limits the WHOLE loop when the
//   window is not the active app:
//
//     0x4392b0  mov  al, [0x838197]     ; al = Device::m_bIsActiveApp (bool)
//     0x4392b6  xor  esi, esi           ; sleep_ms = 0
//     0x4392b8  test al, al
//     0x4392bb  mov  edi, [0x79354c]    ; edi = timeGetTime
//     0x4392c1  jne  0x4392d7           ; ACTIVE  -> skip the cap (esi stays 0)
//     0x4392c3  call edi                ; now = timeGetTime()
//     0x4392c5  sub  eax, [0x838314]    ; elapsed = now - last_frame
//     0x4392cb  cmp  eax, 0x63          ; 99 ms
//     0x4392ce  jae  0x4392d7           ; elapsed >= 99 -> no sleep
//     0x4392d0  mov  esi, 0x63
//     0x4392d5  sub  esi, eax           ; sleep_ms = 99 - elapsed (=> ~10 fps cap)
//     0x4392d7  push esi
//     0x4392d8  call Sleep              ; INACTIVE path caps the frame at ~10 fps
//     0x4392e1  mov  [0x838314], eax    ; last_frame = timeGetTime() (both paths)
//
//   m_bIsActiveApp is cleared by Device::Deactivate on WM_ACTIVATEAPP(inactive),
//   so a backgrounded client throttles its render/input/sim loop to ~10 fps
//   (measured ~8/s EndScene). The bridge
//   mirrors at the client's frame rate, so the UE mirror inherits that ~10 fps.
//
// The fix (data-minimal, reversible): flip the gate at 0x4392c1 from
//   `jne 0x4392d7` (75 14) to `jmp 0x4392d7` (eb 14)
//   so DoFrameSleep ALWAYS takes the active branch -- esi stays 0, the path
//   becomes Sleep(0) (still a cooperative yield, no busy-spin), and the loop runs
//   at full rate regardless of focus. This is exactly the foreground behavior.
//
// Why patch DoFrameSleep and NOT force m_bIsActiveApp=1: that flag is consulted
// in ~18 places (input acquire @0x430e09, render/sound @0x550-0x551xxx, ...). The
// client legitimately deactivates DirectInput etc. when backgrounded; forcing the
// flag true would make it attempt foreground-only input acquisition that fails,
// and would fight Device::WndProc, which rewrites the flag on every WM_ACTIVATEAPP.
// Patching only the frame cap is surgical: nothing else observes a changed flag.
//
// Thread-safety of live code patching: we flip ONE opcode byte (0x75 -> 0xeb).
// Both encodings are the same 2-byte instruction (same length, same operand), so
// the main thread -- which runs DoFrameSleep continuously -- can only ever fetch the
// old or the new instruction, never a torn mix. The worst case is one extra
// throttled/unthrottled frame around the store. No thread suspension is required;
// FlushInstructionCache covers cross-core i-cache coherence.

#include <windows.h>
#include "client_module.h"
#include <cstdint>
#include "fps_unthrottle.h"
#include "present_hook.h"  // AcBridge_FrameSleepHookAddr (#564 detour ownership)

namespace {
    // RVAs off the 0x400000 image base -- see re/offsets/client-functions.md.
    // The gate is the conditional jump that skips the inactive-window frame cap.
    const uint32_t PATCH_RVA = 0x392c1;  // Device::DoFrameSleep + 0x11 (the jcc)
    const uint8_t  ORIG_BYTE = 0x75;     // jne short 0x4392d7
    const uint8_t  PATCH_BYTE = 0xeb;    // jmp short 0x4392d7 (always skip cap)

    // Anchor signature to confirm we are at the right function before patching.
    // Function start (RVA 0x392b0): `mov al, [0x00838197]` reads m_bIsActiveApp --
    // distinctive -- followed by the gate `75 14` at PATCH_RVA. If either differs
    // (e.g. a different client build) we refuse to patch.
    //
    // #564: the prologue at SIG_RVA is legitimately DETOURED by the time we run. The
    // bridge's present hook installs the #531 Device::DoFrameSleep MinHook
    // (present_hook.cpp) to drive set_combat_mode off the EndScene stack, and DllMain
    // starts this unthrottle AFTER that (see the init order in dllmain.cpp). A MinHook
    // detour overwrites the first prologue bytes with a relative jmp, so `mov al,...`
    // is gone -- but that is coexistence on the same function, NOT a wrong build. The
    // frame-cap gate we actually patch sits at PATCH_RVA (function + 0x11), past the
    // 5-byte detour, and the MinHook never touches it. So the head anchor accepts
    // EITHER the pristine prologue OR a jmp detour, and the gate bytes (hook-immune)
    // are the authoritative identity + target check. Without this, the unthrottle
    // silently no-ops whenever the DoFrameSleep hook is present, and a backgrounded
    // client falls back to the ~10 fps cap -- which starves the ADR 0022 legacy-frame
    // capture so Original View entry never gets a fresh frame within its deadline.
    const uint32_t SIG_RVA = 0x392b0;
    const uint8_t  SIG_HEAD[] = { 0xa0, 0x97, 0x81, 0x83, 0x00 }; // mov al,[0x838197]
    const uint8_t  SIG_GATE[] = { 0x75, 0x14 };                   // jne short +0x14
    // MinHook (and any inline detour) overwrites the prologue with a near jmp; E9 is
    // its rel32 form, EB the rel8 form. Either at the head means "already detoured".
    const uint8_t  DETOUR_JMP_REL32 = 0xe9;
    const uint8_t  DETOUR_JMP_REL8  = 0xeb;

    uintptr_t g_base    = 0;       // acclient.exe base
    bool      g_patched = false;   // did we apply the byte? (so Stop reverts once)
    volatile bool g_shuttingDown = false; // set by Stop; blocks a late Start (see below)

    // Flip the single byte at `va` to `to`, going through VirtualProtect since
    // .text is normally PAGE_EXECUTE_READ. Returns true on success.
    bool WriteCodeByte(uintptr_t va, uint8_t to) {
        DWORD oldProt = 0;
        auto* p = reinterpret_cast<uint8_t*>(va);
        if (!VirtualProtect(p, 1, PAGE_EXECUTE_READWRITE, &oldProt))
            return false;
        *p = to;
        DWORD tmp = 0;
        VirtualProtect(p, 1, oldProt, &tmp);
        FlushInstructionCache(GetCurrentProcess(), p, 1);
        return true;
    }
}

void AcBridge_StartFpsUnthrottle() {
    if (g_patched || g_shuttingDown) return; // already patched, or unload beat us here
    g_base = reinterpret_cast<uintptr_t>(AcClientModule());
    // GetModuleHandleA takes the loader lock, so it can block behind an in-progress
    // DETACH; re-check g_shuttingDown afterward so a Stop that ran during that wait
    // wins and we don't re-apply the patch post-eject (orphaning it). Mirrors the
    // idle_guard ordering.
    if (!g_base || g_shuttingDown) return;

    __try {
        const uint8_t* head = reinterpret_cast<const uint8_t*>(g_base + SIG_RVA);
        const uint8_t* gate = reinterpret_cast<const uint8_t*>(g_base + PATCH_RVA);
        // Identify the function before touching anything (wrong build => no-op). The
        // prologue is either pristine, or a jmp detour left by OUR #531 DoFrameSleep
        // MinHook (see the SIG_RVA note). A detour is trusted ONLY when the bridge
        // reports its DoFrameSleep hook installed at EXACTLY this address -- that hook
        // validated the full 8-byte prologue before patching, so it proves the function
        // identity. A jmp we did NOT install (a foreign hook, or an incompatible build
        // that merely happens to hold a jump here) is refused, never patched blind.
        bool headPristine = true;
        for (size_t i = 0; i < sizeof(SIG_HEAD); ++i)
            if (head[i] != SIG_HEAD[i]) { headPristine = false; break; }
        const bool headIsJmp =
            head[0] == DETOUR_JMP_REL32 || head[0] == DETOUR_JMP_REL8;
        const bool ourDetour = headIsJmp &&
            AcBridge_FrameSleepHookAddr() ==
                reinterpret_cast<void*>(g_base + SIG_RVA);
        if (!headPristine && !ourDetour) return;
        if (gate[0] != SIG_GATE[0] || gate[1] != SIG_GATE[1]) return;
        if (gate[0] != ORIG_BYTE) return; // already patched / unexpected

        if (WriteCodeByte(g_base + PATCH_RVA, PATCH_BYTE))
            g_patched = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Region not mapped as expected -- leave the client untouched.
    }
}

void AcBridge_StopFpsUnthrottle() {
    g_shuttingDown = true; // set first: blocks a concurrent/late Start (see above)
    if (!g_patched || !g_base) return;
    __try {
        // Restore only if our patched byte is still in place (don't clobber a
        // value the client may have rewritten -- it never does for this site).
        auto* p = reinterpret_cast<uint8_t*>(g_base + PATCH_RVA);
        if (*p == PATCH_BYTE)
            WriteCodeByte(g_base + PATCH_RVA, ORIG_BYTE);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    g_patched = false;
}
