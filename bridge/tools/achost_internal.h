// achost_internal.h -- what the achost*.cpp units of MattekarHost.exe share: the log, the config
// record, the bridge mapping, the acclient child state machine and the globals it guards, the
// client-start records, and the cross-unit entry points. Internal to the host.
#pragma once
#include <windows.h>
#include <functional>
#include <optional>
#include <string>
#include "ac_bridge_protocol.h"
#include "crash_report.h"

namespace AcHostPrivate {

    // ---- logging (achost.cpp) ------------------------------------------------
    extern std::wstring g_logPath;
    void Log(const char* fmt, ...);
    std::string Utf8(const std::wstring& text);

    // ---- paths / config (achost.cpp) -----------------------------------------
    struct Config {
        std::wstring acclient;  // explicit override; else setup's DAT folder, then retail default
        std::wstring bridge;    // default: <exedir>\acbridge.dll
        std::wstring injector;  // default: <exedir>\acinject.exe
        std::wstring boot_dll;  // default: <exedir>\acbridge_boot.dll (loader launch, #3127)
        // Loader launch (#3127): start a copy of acclient.exe that imports acbridge_boot.dll, so
        // the Windows loader brings the bridge and Decal in -- no remote memory writes, no remote
        // threads. OFF by default: the remote-injection path above stays the shipped default until
        // the anti-virus A/B (issue #3127 "Verify") clears the loader path on player machines.
        bool  loader_launch = false;
        // The player-facing UE client (Mattekar.exe / AC.exe). Empty -> auto-detect
        // a sibling next to this host; if none is found, the host still runs (the
        // world is viewable in the UE editor's PIE during development).
        std::wstring mattekar;
        bool  hide = true;      // set AC_BRIDGE_HIDE=1 for the client
        // Force acclient's -rodat on (dats open read-only) in the forwarded command
        // line. Default true: a caller passing -rodat off (e.g. ThwargLauncher, whose
        // published profiles default rodat off) would otherwise open the dats writable,
        // which collides with Decal's decaldat.dll and makes Decal's cDatLibrary::load
        // throw. Set allow_writable_dats=1 to opt out for a DAT-patching server.
        bool  force_rodat_on = true;
        bool  autoenter = false; // diagnostic-only legacy coordinate click
        int   enter_x = 341, enter_y = 385;  // char-select double-click coord
        // ThwargLauncher advanced-mode coexistence (P3): OFF by default (default
        // simple-launch mode needs nothing). Requires thwarg_server = the exact
        // ThwargLauncher server-profile name.
        // native or retail for every launch (host_backend.h); empty -> the player default.
        std::wstring backend;
        bool  thwarg_heartbeat = false;
        bool  thwarg_never_kill_clients_confirmed = false;
        std::wstring thwarg_server;
    };

    // ---- presentation scopes (achost.cpp) ------------------------------------
    std::wstring DerivePresentationScope(const std::wstring& endpoint,
                                         const std::wstring& account,
                                         const std::wstring* character);
    void SetPresentationScopes(const std::wstring& endpoint,
                               const std::wstring& account,
                               const std::wstring& character);

    // ---- bridge shared memory (achost.cpp) -----------------------------------
    extern HANDLE g_shmemMap;
    extern const AcBridgeShared* g_shared;

    // ---- child processes + graceful teardown (achost_teardown.cpp) -----------
    extern HANDLE g_child;
    extern DWORD g_childPid;
    extern HANDLE g_ue;
    extern DWORD g_uePid;
    extern std::wstring g_ueDir;
    extern HANDLE g_teardownDone;
    extern volatile LONG g_shutdownRequested;
    // Ownership of the acclient child, as a lock-free state machine.
    //
    // The client is created CREATE_SUSPENDED so the intro-movie patch lands before it
    // executes an instruction (intro_skip.h). That opens a window in which a teardown --
    // which can run on the console-close handler, a thread the OS kills after ~5s --
    // must NOT use WM_CLOSE: a frozen client has no window and no message pump, so the
    // only way not to orphan it is to end it. Getting that wrong in either direction is
    // a real failure (orphan a frozen client, or terminate a running one), so the state
    // is a single LONG moved only by InterlockedCompareExchange.
    //
    // g_child / g_childPid are written by the main thread before it publishes CHILD_FROZEN,
    // and not again for that child; reaching FROZEN or RUNNING through a CAS is therefore what
    // makes them safe to read. Nothing reads them outside a successful claim. (Lobby mode clears
    // them for the next login only inside ResetChildForNextLogin, while the state is parked
    // where no claim can succeed -- see there.)
    enum ChildState {
        CHILD_NONE = 0,    // no child, none claimed
        CHILD_LAUNCHING,   // wmain is inside CreateProcess; no handle exists yet
        CHILD_FROZEN,      // published, created suspended, provably not yet resumed
        CHILD_RESUMING,    // ResumeThread is in flight; it may ALREADY be running
        CHILD_RUNNING,     // resumed; has (or will have) a window to close
        // A teardown claimed the child and is the only path that may end it. The claim
        // records WHAT was claimed, because that is the one fact another teardown needs:
        // a loser that times out waiting can finish a frozen child's kill, and must
        // never touch a live one. Making it part of the claiming CAS is what keeps the
        // two facts from being separately observable.
        CHILD_OWNED_FROZEN,
        CHILD_OWNED_LIVE,
        CHILD_SEALED       // no child may be created (or published) any more
    };
    extern volatile LONG g_childState;

    // Atomic load of a state word moved only by CAS.
    inline LONG LoadState(volatile LONG* state) {
        return InterlockedCompareExchange(state, 0, 0);
    }

    void CloseUe(DWORD waitMs = 4000);
    void GracefulCloseClient(DWORD waitMs = 10000, bool bCloseHiddenFirst = false);
    int FailLaunch(const wchar_t* Reason);
    BOOL WINAPI CtrlHandler(DWORD type);
    bool ResetChildForNextLogin();
    int AwaitConsoleShutdown();

    // ---- the client start (achost.cpp) ---------------------------------------
    enum class ClientStart {
        Started,  // running, bridge mapped (g_shared)
        Failed,   // OutReason says why; the client (if any) is still to be closed by the caller
        Ended     // a teardown already ran (a console shutdown, or a failed resume): stop here
    };

    // Lobby mode reports progress and can call the start off; launcher mode passes neither.
    struct ClientStartHooks {
        std::function<void(const char* Phase, const char* Text)> OnPhase;
        std::function<bool()> IsCancelled;
        bool bFailWhenDisconnected = false;  // a refused login fails in seconds, not at 120 s
        std::wstring DecalInject;  // lobby Load Decal: Inject.dll, loaded before the client runs
        std::optional<std::wstring> DatDirectory; // the assigned folder, or no override on an old install
    };

    ClientStart StartClient(const Config& cfg, const std::wstring& Arguments,
                            const char* ArgumentSource, const std::wstring& ClientSetting,
                            bool thwarg, const ClientStartHooks& Hooks, std::wstring& OutReason);
    bool LaunchUe(const Config& cfg, const std::wstring& InstallRoot, const std::wstring& exedir,
                  const std::optional<crash_report::ReleaseIdentity>& Release,
                  const std::wstring& ExtraArguments);

    // ---- lobby mode (achost_lobby.cpp) ---------------------------------------
    int RunNative(const Config& Config, const std::wstring& InstallRoot, const std::wstring& ExeDirectory,
                  const std::optional<crash_report::ReleaseIdentity>& Release);
    int RunLobby(const Config& cfg, const std::wstring& InstallRoot, const std::wstring& exedir,
                 const std::optional<crash_report::ReleaseIdentity>& Release,
                 const std::wstring& ClientSetting);

} // namespace AcHostPrivate
