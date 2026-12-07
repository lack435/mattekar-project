// boot_dll.cpp -- acbridge_boot.dll: the loader-launched entry for the bridge (#3127).
//
// acclient_mattekar.exe (a copy of acclient.exe with one added import descriptor; import_inject.h)
// imports this DLL, so the Windows loader maps and initializes it before the client's entry point.
// That removes the process-injection shape of the old launch: MattekarHost no longer creates the
// client suspended, writes its memory, or runs remote threads. Instead:
//
//   DllMain(DLL_PROCESS_ATTACH)   our own loader-lock-safe moment, before the client runs:
//       * apply the byte patches on our own image (intro skip, force windowed, multi-client, and
//         -- when hidden -- hidden start). These are VirtualProtect + write on this process, the
//         same patches the host used to write remotely, now in-process.
//       * install a one-shot hook on the client entry point. LoadLibrary is illegal under the
//         loader lock, so everything that needs it is deferred to that hook.
//
//   entry-point hook (runs once, on the client's startup thread, loader lock released):
//       * load Decal (AC_BRIDGE_BOOT_DECAL) and call DecalStartup, at acinject's old timing.
//       * start a watcher thread that waits for the native character list and then loads the real
//         bridge (AC_BRIDGE_BOOT_DLL) -- the same point #1888 established for injection, where
//         d3d9.dll is already present for the EndScene hook.
//       * restore the entry bytes and continue into the client.
//
// The boot DLL acts ONLY when MattekarHost launched the client (AC_BRIDGE_BOOT=1); otherwise it is
// inert and the client behaves exactly like retail (boot_policy.h). Every step fails open: a patch
// the build does not match is skipped, a missing bridge path leaves the client running without the
// bridge rather than not running.

#include <windows.h>

#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#include "boot_policy.h"
#include "client_module.h"
#include "../tools/host_startup.h"
#include "../tools/intro_skip.h"
#include "../tools/windowed_patch.h"
#include "../tools/multi_client_patch.h"
#include "../tools/hidden_start_patch.h"

// File-local state and helpers are static, not in an anonymous namespace (house style).
//
// The client entry point, and the trampoline it is redirected to. The entry hook is a 6-byte
// absolute indirect jump (FF 25) through g_trampolinePointer, so it is immune to the rel32 range a
// relative jump from the fixed client image to this (relocatable) DLL could in principle exceed.
static boot_policy::Plan g_plan;
static const uintptr_t g_entryAddress = boot_policy::ClientEntryPointVa();
static void (*g_trampolinePointer)() = nullptr;
static unsigned char g_savedEntry[6] = {0, 0, 0, 0, 0, 0};
static bool g_entryHooked = false;
static volatile LONG g_entryFired = 0;

// The boot DLL runs before any bridge log exists, so it reports through the debugger channel only;
// it never writes a path or a credential.
static void BootLog(const char* Message) {
    OutputDebugStringA("[acbridge_boot] ");
    OutputDebugStringA(Message);
    OutputDebugStringA("\n");
}

static bool GetEnvironment(const wchar_t* Name, std::wstring& OutValue) {
    wchar_t Buffer[1024];
    const DWORD Length =
        GetEnvironmentVariableW(Name, Buffer, static_cast<DWORD>(std::size(Buffer)));
    if (Length == 0 || Length >= std::size(Buffer)) {
        OutValue.clear();
        return Length != 0;  // present-but-too-long still counts as set, but we cannot use it
    }
    OutValue.assign(Buffer, Length);
    return true;
}

// Apply the in-process byte patches and allow startup only with intact instructions.
static bool ApplyBytePatches() {
    HANDLE Self = GetCurrentProcess();
    const AcIntroSkipOutcome Intro = AcSkipIntroMovies(Self);
    BootLog(Intro.detail);
    const AcWindowedOutcome Windowed = AcForceWindowed(Self);
    BootLog(Windowed.detail);
    const AcMultiClientOutcome Multi = AcAllowMultipleClients(Self, g_plan.bShareDats);
    BootLog(Multi.running_check.detail);
    BootLog(Multi.unique_port.detail);
    BootLog(Multi.cookie_confirmation.detail);
    BootLog(Multi.dats.access.detail);
    BootLog(Multi.dats.share.detail);
    if (Multi.Unsafe()) {
        BootLog("startup patch could not be restored");
        return false;
    }
    if (g_plan.bHide) {
        const AcHiddenStartOutcome Hidden = AcStartHidden(Self);
        BootLog(Hidden.start);
        BootLog(Hidden.style);
    }
    return true;
}

static void LoadDecal() {
    if (!g_plan.bShouldLoadDecal()) {
        return;
    }
    const HMODULE Decal = LoadLibraryW(g_plan.DecalInject.c_str());
    if (!Decal) {
        BootLog("Decal Inject.dll failed to load; continuing without Decal");
        return;
    }
    // DecalStartup has the thread-proc shape acinject used for the remote call.
    using DecalStartupFn = DWORD(WINAPI*)(LPVOID);
    const DecalStartupFn Startup =
        reinterpret_cast<DecalStartupFn>(GetProcAddress(Decal, "DecalStartup"));
    if (!Startup) {
        BootLog("Decal loaded but DecalStartup was not found; continuing");
        return;
    }
    Startup(nullptr);
    BootLog("Decal loaded and DecalStartup called");
}

// Wait (bounded) for the native character list, then load the real bridge. Reads client memory
// directly; SEH guards an early read of a not-yet-populated pointer chain.
static DWORD WINAPI BridgeWatcher(LPVOID) {
    const auto ReadWord = [](uint32_t Address, uint32_t& Value) -> bool {
        __try {
            Value = *reinterpret_cast<const volatile uint32_t*>(static_cast<uintptr_t>(Address));
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    };
    const ULONGLONG Deadline = GetTickCount64() + 120000;
    while (!IsHostClientAtCharacterList(ReadWord)) {
        if (GetTickCount64() >= Deadline) {
            BootLog("character list did not become ready within 120 s; not loading the bridge");
            return 1;
        }
        Sleep(100);
    }
    if (!LoadLibraryW(g_plan.BridgeDll.c_str())) {
        BootLog("the bridge DLL failed to load at the character list");
        return 2;
    }
    BootLog("bridge loaded at the character list");
    return 0;
}

// The work the entry hook does, once, before the client's startup runs.
static void RunEntryHook() {
    if (InterlockedExchange(&g_entryFired, 1) != 0) {
        return;
    }
    // Restore the client entry bytes so the real entry runs after we return to it.
    if (g_entryHooked) {
        DWORD Old = 0;
        if (VirtualProtect(reinterpret_cast<void*>(g_entryAddress), sizeof(g_savedEntry),
                           PAGE_EXECUTE_READWRITE, &Old)) {
            memcpy(reinterpret_cast<void*>(g_entryAddress), g_savedEntry, sizeof(g_savedEntry));
            DWORD Restored = 0;
            VirtualProtect(reinterpret_cast<void*>(g_entryAddress), sizeof(g_savedEntry), Old,
                           &Restored);
            FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(g_entryAddress),
                                  sizeof(g_savedEntry));
        }
    }
    LoadDecal();
    if (g_plan.bShouldLoadBridge()) {
        const HANDLE Thread = CreateThread(nullptr, 0, BridgeWatcher, nullptr, 0, nullptr);
        if (Thread) {
            CloseHandle(Thread);
        } else {
            BootLog("could not start the bridge watcher thread");
        }
    }
}

// The naked trampoline the hooked entry point jumps to: preserve all registers and flags, do the
// boot work, restore them, and jump to the (now-restored) client entry point. One-shot and
// single-threaded at this point, so re-running the restored entry is clean.
static __declspec(naked) void EntryTrampoline() {
    __asm {
        pushad
        pushfd
        call RunEntryHook
        popfd
        popad
        jmp dword ptr[g_entryAddress]
    }
}

// Overwrite the first six bytes of the client entry point with an absolute indirect jump to the
// trampoline. A plain byte patch, safe under the loader lock (no LoadLibrary). Fails open: if the
// image does not validate, we do not hook, and the byte patches still took effect.
static void InstallEntryHook() {
    g_trampolinePointer = &EntryTrampoline;
    std::vector<unsigned char> Image;
    if (intro_skip_detail::ReadClientImage(GetCurrentProcess(), 0x8, Image) != nullptr) {
        BootLog("entry hook skipped: client image did not validate");
        return;
    }
    DWORD Old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(g_entryAddress), sizeof(g_savedEntry),
                        PAGE_EXECUTE_READWRITE, &Old)) {
        BootLog("entry hook skipped: could not unprotect the entry point");
        return;
    }
    memcpy(g_savedEntry, reinterpret_cast<void*>(g_entryAddress), sizeof(g_savedEntry));
    unsigned char* const EntryBytes = reinterpret_cast<unsigned char*>(g_entryAddress);
    // FF 25 <abs32>: jmp dword ptr [&g_trampolinePointer]. The operand is the absolute address of
    // our pointer variable; the CPU reads the trampoline address from it.
    const uintptr_t PointerAddress = reinterpret_cast<uintptr_t>(&g_trampolinePointer);
    EntryBytes[0] = 0xFF;
    EntryBytes[1] = 0x25;
    EntryBytes[2] = static_cast<unsigned char>(PointerAddress & 0xFF);
    EntryBytes[3] = static_cast<unsigned char>((PointerAddress >> 8) & 0xFF);
    EntryBytes[4] = static_cast<unsigned char>((PointerAddress >> 16) & 0xFF);
    EntryBytes[5] = static_cast<unsigned char>((PointerAddress >> 24) & 0xFF);
    DWORD Restored = 0;
    VirtualProtect(reinterpret_cast<void*>(g_entryAddress), sizeof(g_savedEntry), Old, &Restored);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(g_entryAddress),
                          sizeof(g_savedEntry));
    g_entryHooked = true;
}

// Imported by acclient_mattekar.exe. Binding it is what pulls the boot DLL in; it does nothing.
extern "C" __declspec(dllexport) void AcBridgeBoot() {
}

BOOL APIENTRY DllMain(HMODULE Module, DWORD Reason, LPVOID) {
    if (Reason != DLL_PROCESS_ATTACH) {
        return TRUE;
    }
    DisableThreadLibraryCalls(Module);
    g_plan = boot_policy::PlanFromEnvironment(GetEnvironment);
    if (!g_plan.bActive) {
        return TRUE;  // not a MattekarHost launch: stay inert, the client runs as retail
    }
    if (!ApplyBytePatches()) {
        return FALSE;
    }
    InstallEntryHook();
    return TRUE;
}
