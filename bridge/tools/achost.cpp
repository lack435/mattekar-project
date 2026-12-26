// achost.cpp -- the client-host orchestrator (ADR 0006 P2), built as MattekarHost.exe
// (#1751: the name Task Manager, firewall prompts and launchers show; the project and
// sources keep the achost name).
//
// This is the exe that stands in for acclient.exe: the Mattekar.exe front door (ADR 0047),
// which a launcher (e.g. ThwargLauncher's "client path") points at, starts it with the
// launcher's arguments. The modern app hosts the old client: the host forwards
// the login args it was given (-a/-v/-h/-rodat/-user ...) to the REAL acclient.exe,
// but launches it hidden and wired to the bridge so the player only ever sees the
// UE app. Sequence:
//
//   1. launch the real acclient.exe with the forwarded command line, working dir
//      = the client's dir, and AC_BRIDGE_HIDE=1 + AC_HOST_PID=<us> in its
//      environment (so the bridge self-hides the window on init AND re-shows it if
//      WE die -- the liveness handshake below);
//   2. wait for the client's game window to exist;
//   3. inject acbridge.dll via acinject.exe (--pid <child>);
//   4. map the connected bridge and launch the UE app at character selection;
//   5. (diagnostic only) optionally post the legacy coordinate click;
//   6. monitor; on our own termination (Ctrl-C / console close / launcher stop)
//      gracefully WM_CLOSE the client, then exit -- never task-kill (a kill locks
//      the account server-side ~15s; graceful is preferred).
//
// Liveness handshake (never leave a hidden orphan): the bridge is told our PID via
// AC_HOST_PID. If the host dies for ANY reason (crash, launcher TerminateProcess)
// while the client is hidden, the bridge notices our process handle signal and
// re-shows the client window (see bridge/src/window_hide.cpp). So a dead host can
// never leave the client invisible-and-unowned -- worst case it becomes a normal,
// closeable window.
//
// Lobby mode (ADR 0054): started with no launcher login (neither -a nor -h) and a UE client
// configured, the host starts UE FIRST with -MattekarLobby=<pipe>, and runs steps 1-4 only when
// UE sends a login over that pipe (RunLobby). A failed login, or a client that exits or that UE
// asks to close, goes back to UE's lobby instead of ending the host; the child state machine is
// re-armed for the next attempt (ResetChildForNextLogin).
//
// Config is read from MattekarHost.cfg (key=value; see LoadConfig): at the install root in an
// ADR 0047 player install, else next to this exe (host_config.h). Everything on the command
// line is forwarded verbatim to the client. All actions are logged to MattekarHost.log next to
// the exe (a launcher runs us with no visible console, so the log is the record for a manual
// test); its first line names the config read or looked for.
//
// Split by concern: achost_teardown.cpp owns the child state machine, the graceful teardown and
// the console handler; achost_lobby.cpp owns lobby mode; achost_internal.h is what they share.

#include <windows.h>
#include <tlhelp32.h>
#include <shellapi.h>
#include <stdio.h>
#include <algorithm>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>
#include "ac_bridge_protocol.h"
#include "thwarg_filter.h"
#include "rodat.h"
#include "intro_skip.h"
#include "windowed_patch.h"
#include "multi_client_patch.h"
#include "hidden_start_patch.h"
#include "loader_client.h"
#include "../src/client_module.h"
#include "../src/bridge_instance.h"
#include "achost_launch.h"
#include "host_startup.h"
#include "host_config.h"
#include "retail_dat_directory.h"
#include "host_log.h"
#include "mod_scan.h"
#include "crash_report_offer.h"
#include "crash_dump.h"
#include "decal_inject.h"
#include "display_wait.h"
#include "lobby_login.h"
#include "host_backend.h"
#include "flavor.h"
#include "host_windows.h"
#include "achost_internal.h"
#include "file_access.h"
#include "front_door.h"

namespace AcHostPrivate {

    // ---- logging -----------------------------------------------------------
    static FILE* g_log = nullptr;
    std::wstring g_logPath;  // <exedir>\MattekarHost.log; named in a launch-failure message
    std::wstring g_launchFailureDetail;  // why the game did not start, when Windows says (#9057)

    void Log(const char* fmt, ...) {
        char buf[1024];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        printf("%s\n", buf);
        if (g_log) { fprintf(g_log, "%s\n", buf); fflush(g_log); }
        OutputDebugStringA(buf);
    }

    // ---- paths / config ----------------------------------------------------
    static std::wstring ExeDir() {
        wchar_t p[MAX_PATH];
        GetModuleFileNameW(nullptr, p, MAX_PATH);
        wchar_t* slash = wcsrchr(p, L'\\');
        if (slash) *slash = 0;
        return p;
    }

    static std::wstring Trim(const std::wstring& s) {
        size_t a = s.find_first_not_of(L" \t\r\n");
        size_t b = s.find_last_not_of(L" \t\r\n");
        return a == std::wstring::npos ? L"" : s.substr(a, b - a + 1);
    }

    // UTF-8 for the narrow log: a path under %LocalAppData% carries the user's name, and %ls
    // would fail on any character outside the C locale.
    std::string Utf8(const std::wstring& text) {
        const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr, 0, nullptr, nullptr);
        if (size <= 1) return std::string();
        std::string out(static_cast<size_t>(size), '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, out.data(), size, nullptr, nullptr);
        out.pop_back();  // the terminator WideCharToMultiByte wrote
        return out;
    }

    // Returns the config's path, read or not: a launch failure names it as the place to fix.
    static std::wstring LoadConfig(Config& cfg, const std::wstring& exedir) {
        cfg.bridge = exedir + L"\\acbridge.dll";
        cfg.injector = exedir + L"\\acinject.exe";
        cfg.boot_dll = exedir + L"\\acbridge_boot.dll";
        // In a player install the config is at the install root, so it outlives each version
        // folder (host_config.h); elsewhere it sits beside this exe.
        const host_config::Choice choice = host_config::ChooseConfig(
            exedir, [](const std::wstring& path) {
                const DWORD attributes = GetFileAttributesW(path.c_str());
                return attributes != INVALID_FILE_ATTRIBUTES &&
                       (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
            });
        Log("[host] %s", Utf8(choice.note).c_str());
        if (!choice.found) return choice.path;
        FILE* f = _wfopen(choice.path.c_str(), L"rt, ccs=UTF-8");
        if (!f) { Log("[host] could not open %s; using defaults", Utf8(choice.path).c_str()); return choice.path; }
        wchar_t line[1024];
        while (fgetws(line, 1024, f)) {
            std::wstring s = Trim(line);
            if (s.empty() || s[0] == L'#') continue;
            size_t eq = s.find(L'=');
            if (eq == std::wstring::npos) continue;
            std::wstring k = Trim(s.substr(0, eq));
            std::wstring v = Trim(s.substr(eq + 1));
            if (k == L"acclient") cfg.acclient = v;
            else if (k == L"bridge") cfg.bridge = v;
            else if (k == L"injector") cfg.injector = v;
            else if (k == L"boot_dll") cfg.boot_dll = v;
            else if (k == L"loader_launch") cfg.loader_launch = (v == L"1");
            else if (k == L"mattekar" || k == L"ue") cfg.mattekar = v;  // "ue" kept as an alias
            else if (k == L"hide") cfg.hide = (v == L"1");
            else if (k == L"allow_writable_dats") cfg.force_rodat_on = (v != L"1");
            else if (k == L"autoenter") cfg.autoenter = (v == L"1");
            else if (k == L"enter_click") swscanf(v.c_str(), L"%d,%d", &cfg.enter_x, &cfg.enter_y);
            else if (k == L"thwarg_heartbeat") cfg.thwarg_heartbeat = (v == L"1");
            else if (k == L"thwarg_never_kill_clients_confirmed")
                cfg.thwarg_never_kill_clients_confirmed = (v == L"1");
            else if (k == L"thwarg_server") cfg.thwarg_server = v;
            else if (k == L"backend") cfg.backend = v;
        }
        fclose(f);
        return choice.path;
    }

    static std::wstring DirOf(const std::wstring& file);

    // Resolve the UE client path: explicit config wins; else auto-detect a sibling
    // Mattekar.exe (then AC.exe) next to this host (the ADR 0004 bundle ships them
    // together). A 32-bit sibling is the front door a developer's bridge\Release also
    // holds (#3779), not the game, so it is passed over. A staged root executable is
    // only a bootstrap, so prefer its inner runtime process; that is the lifecycle
    // owner the host must monitor.
    static void ResolveMattekar(Config& cfg, const std::wstring& exedir) {
        if (cfg.mattekar.empty()) {
            const wchar_t* names[] = { L"\\Mattekar.exe", L"\\AC.exe" };
            for (const wchar_t* n : names) {
                std::wstring p = exedir + n;
                if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) {
                    continue;
                }
                if (!IsWin64File(p)) {
                    Log("[host] %s is not a 64-bit game (the front door?); not using it as the UE client",
                        Utf8(p).c_str());
                    continue;
                }
                cfg.mattekar = p;
                break;
            }
        }
        if (cfg.mattekar.empty()) return;

        const std::wstring root = DirOf(cfg.mattekar);
        const std::wstring runtimes[] = {
            root + L"\\Mattekar\\Binaries\\Win64\\Mattekar.exe",
            root + L"\\Mattekar\\Binaries\\Win64\\Mattekar-Win64-Shipping.exe"
        };
        for (const std::wstring& runtime : runtimes) {
            if (GetFileAttributesW(runtime.c_str()) != INVALID_FILE_ATTRIBUTES) {
                cfg.mattekar = runtime;
                Log("[host] resolved packaged runtime: %s", Utf8(runtime).c_str());
                return;
            }
        }
    }

    // This launch's backend (host_backend.h): native unless a switch or config explicitly selects
    // retail outside a player install.
    static host_backend::Choice ChooseBackend(const Config& cfg, bool bPlayerInstall) {
        int ArgumentCount = 0;
        LPWSTR* Arguments = CommandLineToArgvW(GetCommandLineW(), &ArgumentCount);
        std::vector<std::wstring> Forwarded;
        if (Arguments) {
            Forwarded.assign(Arguments + 1, Arguments + ArgumentCount);
            LocalFree(Arguments);
        }
        return host_backend::Choose(Forwarded, cfg.backend, bPlayerInstall);
    }

    // Re-quote the client's arguments. CommandLineToArgvW also handles a launcher's
    // unquoted executable path containing spaces.
    static std::wstring ForwardedArgs() {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (!argv) return L"";
        // -nomods is the host's own switch (ADR 0050); the client never sees it, but an option
        // value that reads "-nomods" (a password) is the client's and passes through.
        const std::vector<std::wstring> arguments(argv + 1, argv + argc);
        const std::vector<bool> noMods = mod_scan::NoModsSwitches(arguments, rodat_detail::IsValueOption);
        // So is the backend switch (host_backend.h).
        const std::vector<bool> backendSwitch = host_backend::SwitchPositions(arguments);
        // And -flavor with its value (flavor.h).
        const std::vector<bool> flavorSwitch = flavor::Find(arguments).Positions;
        std::wstring out;
        for (int i = 1; i < argc; ++i) {
            const size_t position = static_cast<size_t>(i - 1);
            if (noMods[position] || backendSwitch[position] || flavorSwitch[position]) continue;
            if (!out.empty()) out += L' ';
            // Correct CommandLineToArgvW-inverse quoting (escapes embedded quotes and
            // trailing backslashes), so a password like a"b survives -- both when
            // forwarded directly and when ForceRodatOn re-tokenizes this string.
            rodat_detail::AppendQuotedArg(out, argv[i]);
        }
        LocalFree(argv);
        return out;
    }

    // The game's argument for this launch's -flavor switch (flavor.h); empty without one.
    static std::wstring FlavorArgument() {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (!argv) return L"";
        const flavor::Switch found = flavor::Find(std::vector<std::wstring>(argv + 1, argv + argc));
        LocalFree(argv);
        if (!found.Value) return L"";
        const std::wstring argument = flavor::GameArgument(*found.Value);
        // The value itself is not logged: a mistyped launcher line could put a login there.
        if (argument.empty()) {
            Log("[host] -flavor ignored: its value is not test, beta or stable");
        } else {
            Log("[host] -flavor: starting the game with%s", Utf8(argument).c_str());
        }
        return argument;
    }

    static std::wstring DirOf(const std::wstring& file) {
        size_t slash = file.find_last_of(L'\\');
        return slash == std::wstring::npos ? L"." : file.substr(0, slash);
    }

    // ---- player UI mods (ADR 0050 section 4) ---------------------------------
    static bool HasNoModsArg() {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (!argv) return false;
        const std::vector<bool> noMods = mod_scan::NoModsSwitches(
            std::vector<std::wstring>(argv + 1, argv + argc), rodat_detail::IsValueOption);
        LocalFree(argv);
        return std::find(noMods.begin(), noMods.end(), true) != noMods.end();
    }

    // The folder names directly under path (none when it is missing).
    static std::vector<std::wstring> ListFolders(const std::wstring& path) {
        std::vector<std::wstring> names;
        WIN32_FIND_DATAW entry{};
        HANDLE find = FindFirstFileW((path + L"\\*").c_str(), &entry);
        if (find == INVALID_HANDLE_VALUE) return names;
        do {
            const std::wstring name = entry.cFileName;
            if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && name != L"." && name != L"..") {
                names.push_back(name);
            }
        } while (FindNextFileW(find, &entry));
        FindClose(find);
        return names;
    }

    // Bounded UTF-8 read. The default is sized for mod descriptors and release metadata.
    static std::optional<std::wstring> ReadUtf8File(const std::wstring& path, LONGLONG MaximumBytes = 64 * 1024) {
        // Shared and retried, so a scanner holding the file does not drop it (#9057).
        DWORD OpenError = ERROR_SUCCESS;
        HANDLE file = file_access::OpenForReading(path, OpenError);
        if (file == INVALID_HANDLE_VALUE) {
            if (OpenError != ERROR_FILE_NOT_FOUND && OpenError != ERROR_PATH_NOT_FOUND) {
                Log("[host] %s could not be read (error %lu)", Utf8(path).c_str(), OpenError);
            }
            return std::nullopt;
        }
        LARGE_INTEGER size{};
        std::string bytes;
        bool ok = GetFileSizeEx(file, &size) && size.QuadPart <= MaximumBytes;
        if (ok) {
            bytes.resize(static_cast<size_t>(size.QuadPart));
            DWORD read = 0;
            ok = bytes.empty() || (ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()),
                                            &read, nullptr) && read == bytes.size());
        }
        CloseHandle(file);
        if (!ok) return std::nullopt;
        if (bytes.empty()) return std::wstring();
        const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                                               static_cast<int>(bytes.size()), nullptr, 0);
        if (length <= 0) return std::nullopt;
        std::wstring text(static_cast<size_t>(length), L'\0');
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                            static_cast<int>(bytes.size()), text.data(), length);
        return text;
    }

    // The game's -PLUGIN= arguments for the player's mods under <root>\Mods, logging each mod
    // and each one skipped. A developer host or a bundle (no install root) passes none: there
    // the packaged game scans its own Mattekar\Mods.
    static std::wstring ModArguments(const std::wstring& installRoot, const std::wstring& exedir) {
        if (installRoot.empty()) return std::wstring();
        std::optional<mod_scan::BuildPlugins> build;
        if (const auto text = ReadUtf8File(exedir + L"\\" + mod_scan::kShippedPluginsName)) {
            build = mod_scan::ParseBuildPlugins(*text);
        }
        // Off for this launch (-nomods), or until the player turns them back on in setup.
        std::wstring off;
        if (HasNoModsArg()) {
            off = L"-nomods given";
        } else if (const auto settings = ReadUtf8File(installRoot + L"\\update.json");
                   settings && mod_scan::ModsTurnedOff(*settings)) {
            off = L"turned off in setup";
        }
        const mod_scan::Scan scan = mod_scan::ScanMods(installRoot, build, off, ListFolders,
            [](const std::wstring& Path) { return ReadUtf8File(Path); });
        for (const std::wstring& note : scan.notes) Log("[host] %s", Utf8(note).c_str());
        return mod_scan::PluginArguments(scan.descriptors);
    }

    // The account password in the forwarded login args (-v), so a crash report can blank it.
    static std::wstring LoginPassword() {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (!argv) return L"";
        const std::wstring password =
            crash_report::PasswordArgument(std::vector<std::wstring>(argv + 1, argv + argc));
        LocalFree(argv);
        return password;
    }

    // Pull the non-password identity fields out of the forwarded login args (ACE or GDLE shape).
    // Empty fields fail closed for character-scoped presentation persistence.
    static void ParseLoginArgs(std::wstring& account, std::wstring& character,
                        std::wstring& endpoint) {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (!argv) return;
        const lobby_login::LauncherIdentity Identity =
            lobby_login::ReadLauncherIdentity(std::vector<std::wstring>(argv + 1, argv + argc));
        LocalFree(argv);
        account = Identity.Account;
        character = Identity.Character;
        endpoint = Identity.Endpoint;
    }

    std::wstring DerivePresentationScope(const std::wstring& endpoint,
                                         const std::wstring& account,
                                         const std::wstring* character) {
        if (endpoint.empty() || account.empty() ||
            (character != nullptr && character->empty())) return L"";
        uint64_t hash = 14695981039346656037ull;
        std::wstring identity = endpoint + L"\n" + account;
        if (character != nullptr) identity += L"\n" + *character;
        for (wchar_t value : identity) {
            wchar_t normalized = value;
            if (normalized >= L'A' && normalized <= L'Z') normalized += L'a' - L'A';
            hash ^= static_cast<uint16_t>(normalized);
            hash *= 1099511628211ull;
        }
        wchar_t scope[32];
        swprintf(scope, 32, L"v1-%016llx", static_cast<unsigned long long>(hash));
        return scope;
    }

    void SetPresentationScopes(const std::wstring& endpoint,
                               const std::wstring& account,
                               const std::wstring& character) {
        const std::wstring accountScope =
            DerivePresentationScope(endpoint, account, nullptr);
        const std::wstring inventoryScope =
            DerivePresentationScope(endpoint, account, &character);
        SetEnvironmentVariableW(L"MATTEKAR_ACCOUNT_SCOPE",
            accountScope.empty() ? nullptr : accountScope.c_str());
        // Legacy v1 recovery identifier. Production UE inventory persistence derives
        // its writable v2 scope from the opaque account scope plus live player_object_id.
        SetEnvironmentVariableW(L"MATTEKAR_INVENTORY_SCOPE",
            inventoryScope.empty() ? nullptr : inventoryScope.c_str());
    }

    // ---- bridge shared memory (read-only) ----------------------------------
    HANDLE g_shmemMap = nullptr;
    const AcBridgeShared* g_shared = nullptr;
    unsigned g_instance = 0u;  // this game's bridge instance (bridge_instance.h), claimed in wmain

    // True when any client is running (a dev-stack client, or another game's) -- under either file
    // name, so a loader-launch client (acclient_mattekar.exe, #3127) is counted for the instance
    // claim as the retail-named one is.
    static bool AnotherClientRunning() {
        HANDLE Snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (Snapshot == INVALID_HANDLE_VALUE) {
            return false;
        }
        PROCESSENTRY32W Entry = {};
        Entry.dwSize = sizeof(Entry);
        bool bFound = false;
        for (BOOL bMore = Process32FirstW(Snapshot, &Entry); bMore && !bFound;
             bMore = Process32NextW(Snapshot, &Entry)) {
            bFound = AcIsClientFileName(Entry.szExeFile);
        }
        CloseHandle(Snapshot);
        return bFound;
    }

    static bool MapShared(DWORD ClientPid) {
        char Global[64], Local[64];
        if (!AcBridge_InstanceName(Global, sizeof(Global), AC_BRIDGE_SHMEM_NAME, g_instance) ||
            !AcBridge_InstanceName(Local, sizeof(Local), AC_BRIDGE_SHMEM_NAME_LOCAL, g_instance)) {
            return false;
        }
        for (const char* Name : {static_cast<const char*>(Global), static_cast<const char*>(Local)}) {
            HANDLE Mapping = OpenFileMappingA(FILE_MAP_READ, FALSE, Name);
            if (!Mapping) { continue; }
            const AcBridgeShared* Shared = static_cast<const AcBridgeShared*>(
                MapViewOfFile(Mapping, FILE_MAP_READ, 0, 0, sizeof(AcBridgeShared)));
            if (Shared && IsHostBridgeReady(Shared->control, ClientPid)) {
                g_shmemMap = Mapping;
                g_shared = Shared;
                return true;
            }
            if (Shared) { UnmapViewOfFile(Shared); }
            CloseHandle(Mapping);
        }
        return false;
    }

    static bool InWorld() {
        if (!g_shared || g_shared->control.magic != AC_BRIDGE_MAGIC) return false;
        unsigned idx = ((unsigned)g_shared->control.active_index) & 1u;
        // A torn read of flags is benign here -- it only gates the boolean
        // "in world yet?" decision; no seqlock retry needed.
        return (g_shared->buffers[idx].header.flags & AC_FRAME_IN_WORLD) != 0;
    }

    // ---- the client start (steps 1-4) ----------------------------------------
    // Starts the real client with `Arguments` (login arguments; never logged), hidden and wired
    // to the bridge: steps 1-4 of the file comment.
    ClientStart StartClient(const Config& cfg, const std::wstring& Arguments,
                            const char* ArgumentSource, const std::wstring& ClientSetting,
                            bool thwarg, const ClientStartHooks& Hooks, std::wstring& OutReason) {
        const auto Phase = [&Hooks](const char* Name, const char* Text) {
            if (Hooks.OnPhase) {
                Hooks.OnPhase(Name, Text);
            }
        };
        const auto Cancelled = [&Hooks, &OutReason]() {
            if (Hooks.IsCancelled && Hooks.IsCancelled()) {
                Log("[host] the login was cancelled");
                OutReason = L"The login was cancelled.";
                return true;
            }
            return false;
        };
        std::wstring cwd = DirOf(cfg.acclient);
        if (Hooks.DatDirectory) {
            const std::filesystem::path Directory(*Hooks.DatDirectory);
            std::error_code FileError;
            if (Hooks.DatDirectory->find(L'\0') != std::wstring::npos || !Directory.is_absolute() ||
                !std::filesystem::is_regular_file(Directory / L"client_portal.dat", FileError) ||
                !std::filesystem::is_regular_file(Directory / L"client_cell_1.dat", FileError)) {
                OutReason = L"The DAT folder for this server is unavailable. Choose a folder in Mattekar.";
                return ClientStart::Failed;
            }
            cwd = Directory.wstring();
        }
        Phase("launching", "Starting the game client.");
        // Loader launch (#3127): start a copy of acclient.exe that imports acbridge_boot.dll, so
        // the Windows loader brings in the bridge (and Decal) with no remote memory writes or
        // threads. The copy and the boot DLL go in the AC folder; the host then only waits, never
        // patches or injects. A failure to prepare the copy fails the launch before any client runs.
        std::wstring clientExe = cfg.acclient;
        if (cfg.loader_launch) {
            const loader_client::EnsureResult Prepared =
                loader_client::Ensure(cfg.acclient, cfg.boot_dll, [](const char* Line) { Log("%s", Line); });
            Log("[host] loader launch: %s", Prepared.Detail.c_str());
            if (!Prepared.bOk) {
                OutReason = L"The game client could not be prepared for a loader launch (see "
                            L"MattekarHost.log). Set loader_launch=0 in MattekarHost.cfg to use the "
                            L"standard launch.";
                return ClientStart::Failed;
            }
            clientExe = Prepared.CopyPath;
            // The boot DLL reads these from the inherited environment (boot_policy.h).
            SetEnvironmentVariableW(L"AC_BRIDGE_BOOT", L"1");
            SetEnvironmentVariableW(L"AC_BRIDGE_BOOT_DLL", cfg.bridge.c_str());
            SetEnvironmentVariableW(L"AC_BRIDGE_BOOT_RODAT", cfg.force_rodat_on ? L"1" : L"0");
            SetEnvironmentVariableW(L"AC_BRIDGE_BOOT_DECAL",
                                    Hooks.DecalInject.empty() ? L"" : Hooks.DecalInject.c_str());
        }
        std::wstring cmd = L"\"" + clientExe + L"\" " + Arguments;
        // Force -rodat on so the hosted client opens the dats read-only. Whatever the
        // caller (ThwargLauncher, a manual invocation) forwarded, a writable-dat client
        // collides with Decal and mutates the shared game dats; allow_writable_dats=1
        // opts out for a DAT-patching server. (Rewrites/appends -rodat on -- see rodat.h.)
        if (cfg.force_rodat_on) cmd = ForceRodatOn(cmd);
        // The arguments include the account password. Never write the assembled
        // client command line to MattekarHost.log.
        Log("[host] launching client with %s login arguments (-rodat %s)", ArgumentSource,
            cfg.force_rodat_on ? "on enforced" : "as forwarded -- allow_writable_dats");
        std::vector<wchar_t> mut(cmd.begin(), cmd.end());
        mut.push_back(0);
        STARTUPINFOW si{}; si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        // CREATE_SUSPENDED so the intro-movie patch (intro_skip.h) lands before the client
        // executes an instruction. Every step below moves g_childState by CAS, so a teardown
        // racing this block always ends up on one side of a decided transition -- see the
        // ChildState comment for the protocol.

        // A disconnected RDP session has no display adapter, and a client started in one fails
        // to create its device and exits. Wait for one; a teardown meanwhile seals the state and
        // ends the wait.
        const DWORD DisplayWaitStart = GetTickCount();
        const bool bDisplay = AcWaitForDisplay(
            [] { return LoadState(&g_childState) != CHILD_NONE || LoadState(&g_shutdownRequested) != 0; },
            [] { Log("[host] waiting for a display: this session has no display adapter (a disconnected "
                     "RDP session?); the client cannot start without one"); });
        if (!bDisplay) {
            Log("[host] shutdown signalled while waiting for a display; not launching");
            return ClientStart::Ended;
        }
        if (GetTickCount() - DisplayWaitStart >= 1000u) {
            Log("[host] a display appeared after %lu ms; launching",
                static_cast<unsigned long>(GetTickCount() - DisplayWaitStart));
        }
        // Reserve the right to create. Losing this means a teardown already ran and sealed
        // us: creating a client now would hand it to nobody (that path's next move is
        // ExitProcess) and it would outlive us frozen. A console shutdown that began while the
        // lobby re-armed (ResetChildForNextLogin) has set the flag without sealing; it ends
        // the process too, so do not begin a launch under it either.
        if (LoadState(&g_shutdownRequested) != 0 ||
            InterlockedCompareExchange(&g_childState, CHILD_LAUNCHING, CHILD_NONE) != CHILD_NONE) {
            Log("[host] shutdown signalled before the client was created; not launching");
            return ClientStart::Ended;
        }
        if (!CreateProcessW(nullptr, mut.data(), nullptr, nullptr, FALSE,
                            CREATE_SUSPENDED, nullptr, cwd.c_str(), &si, &pi)) {
            const DWORD err = GetLastError();
            InterlockedCompareExchange(&g_childState, CHILD_NONE, CHILD_LAUNCHING);
            OutReason = L"Could not start " + cfg.acclient + L" (Windows error " +
                std::to_wstring(err) + L"). Check " + ClientSetting + L".";
            return ClientStart::Failed;
        }
        // Write the handles BEFORE publishing, so anything that reaches FROZEN or RUNNING
        // through a CAS is guaranteed to see them.
        g_child = pi.hProcess; g_childPid = pi.dwProcessId;
        if (InterlockedCompareExchange(&g_childState, CHILD_FROZEN, CHILD_LAUNCHING) != CHILD_LAUNCHING) {
            // A teardown gave up waiting for this CreateProcess and sealed us. It never saw
            // a handle, so the cleanup is ours -- and this client never ran an instruction.
            TerminateProcess(pi.hProcess, 1);
            Log("[host] shutdown sealed the launch mid-CreateProcess; terminated client pid %lu",
                pi.dwProcessId);
            WaitForSingleObject(pi.hProcess, 5000);
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
            g_child = nullptr; g_childPid = 0;
            return ClientStart::Ended;
        }
        // Loader launch (#3127) does none of the below in the host: the boot DLL applies the byte
        // patches in-process, loads Decal at the entry hook and the bridge at the character list.
        // The host only resumes and waits. The standard path keeps the remote writes + injection.
        if (!cfg.loader_launch) {
            if (!Hooks.DecalInject.empty() && !decal_inject::LoadIntoFrozenClient(cfg.injector, pi.dwProcessId,
                    Hooks.DecalInject, [](const std::wstring& Command) { return RunHostInjector(Command, Log, 60000); }, Log, OutReason)) {
                CloseHandle(pi.hThread);
                return ClientStart::Failed;  // never resumed (CHILD_FROZEN): the caller's teardown terminates it
            }
            AcIntroSkipOutcome intro = AcSkipIntroMovies(pi.hProcess);
            Log("[host] intro movies: %s", intro.detail);
            // The client runs hidden, so its D3D9 device must be windowed whatever the player's
            // FullScreen= preference says: a fullscreen-exclusive client takes over the screen and
            // the bridge never becomes ready (#1937). UserPreferences.ini is never touched.
            AcWindowedOutcome windowed = AcForceWindowed(pi.hProcess);
            Log("[host] display mode: %s", windowed.detail);
            // #4238: the client starts and connects beside another client on this machine.
            const AcMultiClientOutcome multi = AcAllowMultipleClients(pi.hProcess, cfg.force_rodat_on);
            Log("[host] single-instance check: %s; unique client port: %s; DAT files: %s, %s",
                multi.running_check.detail, multi.unique_port.detail, multi.dats.access.detail,
                multi.dats.share.detail);
            Log("[host] cookie confirmation: %s", multi.cookie_confirmation.detail);
            if (multi.Unsafe()) {
                OutReason = L"The game client could not be prepared to start (see MattekarHost.log).";
                CloseHandle(pi.hThread);
                return ClientStart::Failed;  // never resumed (CHILD_FROZEN): the caller's teardown terminates it
            }
            // A hidden client never shows its window before the bridge can hide it either: the
            // client creates it visible and re-shows it when its character list comes up (#1939).
            // Only when this host hides the client (hide=0 leaves a visible client alone).
            if (cfg.hide) {
                AcHiddenStartOutcome hiddenStart = AcStartHidden(pi.hProcess);
                Log("[host] startup window: %s", hiddenStart.start);
                Log("[host] presentation style: %s", hiddenStart.style);
            }
        }
        // Leave CHILD_FROZEN BEFORE resuming. ResumeThread returns as soon as the thread is
        // runnable, and this thread can then be descheduled for an unbounded time before it
        // records RUNNING -- while the client runs and can reach a server session. A
        // teardown must not terminate that, so CHILD_FROZEN has to stop meaning "frozen" the
        // moment a resume is in flight, not the moment it is recorded.
        if (InterlockedCompareExchange(&g_childState, CHILD_RESUMING, CHILD_FROZEN) != CHILD_FROZEN) {
            CloseHandle(pi.hThread);
            Log("[host] shutdown claimed the client before resume; waiting for it to finish");
            GracefulCloseClient();
            return ClientStart::Ended;
        }
        const bool resumed = ResumeThread(pi.hThread) != (DWORD)-1;
        const DWORD resumeErr = resumed ? 0 : GetLastError();
        CloseHandle(pi.hThread);
        if (!resumed) {
            Log("[host] ResumeThread failed: %lu -- terminating the never-started client",
                resumeErr);
            // Nothing was resumed, so it is provably frozen again and safe to terminate.
            InterlockedCompareExchange(&g_childState, CHILD_FROZEN, CHILD_RESUMING);
            GracefulCloseClient();   // claims CHILD_FROZEN: terminate + reap
            return ClientStart::Ended;
        }
        if (InterlockedCompareExchange(&g_childState, CHILD_RUNNING, CHILD_RESUMING) != CHILD_RESUMING) {
            // A teardown claimed the child while we were resuming it. It owns the child, so
            // do not race it -- but do NOT just return either: returning from wmain exits
            // the process, and that would kill a teardown running on the console handler
            // before it reached its TerminateProcess, leaving the child alive. This call
            // sees g_tearingDown already claimed and blocks on the completion event.
            Log("[host] shutdown claimed the client during resume; waiting for it to finish");
            GracefulCloseClient();
            return ClientStart::Ended;
        }
        Log("[host] client pid %lu", g_childPid);

        // 2. wait for the game window (up to ~30s).
        HWND hwnd = nullptr;
        for (int i = 0; i < 300 && !hwnd; ++i) {
            if (WaitForSingleObject(g_child, 0) == WAIT_OBJECT_0) {
                // The handle has PROCESS_ALL_ACCESS and has signalled, so this cannot report
                // STILL_ACTIVE; a failure is logged and the code shown as 0.
                DWORD ExitCode = 0;
                if (!GetExitCodeProcess(g_child, &ExitCode)) {
                    Log("[host] GetExitCodeProcess failed: %lu", GetLastError());
                    ExitCode = 0;
                }
                Log("[host] client exited before window appeared (exit code %lu, 0x%08lX)", ExitCode,
                    ExitCode);
                OutReason = ClientExitedEarlyReason(cfg.acclient, ExitCode, ClientSetting);
                return ClientStart::Failed;
            }
            if (Cancelled()) {
                return ClientStart::Failed;
            }
            hwnd = FindWindowForPid(g_childPid);
            if (!hwnd) Sleep(100);
        }
        if (!hwnd) {
            OutReason = L"The legacy client's game window did not appear.";
            return ClientStart::Failed;
        }
        Log("[host] game window 0x%p", (void*)hwnd);

        // A HWND is created during login, before the character UI is ready. Early
        // injection can leave the native client on "Connected!" forever (#1888), even
        // with a ticking bridge and rendering enabled. Wait on client-owned state,
        // not an arbitrary startup delay or a nonempty roster (empty accounts work).
        Phase("connecting", "Logging in to the server.");
        Log("[host] waiting for the native character list before bridge injection");
        const ULONGLONG RosterDeadline = GetTickCount64() + 120000;
        ULONGLONG DisconnectedSince = 0;
        const auto ReadClientWord = [](uint32_t Address, uint32_t& Value) {
            SIZE_T Received = 0;
            return ReadProcessMemory(g_child, reinterpret_cast<LPCVOID>(
                static_cast<uintptr_t>(Address)), &Value, sizeof(Value), &Received) &&
                Received == sizeof(Value);
        };
        while (!IsHostClientAtCharacterList(ReadClientWord)) {
            if (WaitForSingleObject(g_child, 0) == WAIT_OBJECT_0) {
                OutReason = L"The legacy client exited before its character list became ready.";
                return ClientStart::Failed;
            }
            if (GetTickCount64() >= RosterDeadline) {
                OutReason = L"The legacy client's character list did not become ready. Check the server connection and login details, then try again.";
                return ClientStart::Failed;
            }
            if (Cancelled()) {
                return ClientStart::Failed;
            }
            // A refused login (a wrong password) parks the client on its disconnected screen.
            const bool bDisconnected = Hooks.bFailWhenDisconnected && IsHostClientDisconnected(ReadClientWord);
            DisconnectedSince = !bDisconnected ? 0 : DisconnectedSince ? DisconnectedSince : GetTickCount64();
            if (DisconnectedSince && GetTickCount64() - DisconnectedSince >= 5000) {
                Log("[host] the client is on its disconnected screen: the server refused the login");
                OutReason = L"The server did not accept the login. Check the account name and password, and that the server is running.";
                return ClientStart::Failed;
            }
            Sleep(100);
        }
        Log("[host] native character list ready");

        // 3. bring the bridge in. The loader launch (#3127) loads it in-process: the boot DLL's
        // entry hook started a watcher that LoadLibrary's the bridge at this same character-list
        // point, so the host injects nothing and only waits for the shared section below. The
        // standard path injects acbridge.dll with acinject.exe.
        Phase("starting-bridge", "Starting the Mattekar bridge.");
        DWORD injrc = 0;
        if (cfg.loader_launch) {
            Log("[host] loader launch: the boot DLL loads the bridge in-process at the character list");
        } else {
            std::wstring inj = L"\"" + cfg.injector + L"\" --pid " + std::to_wstring(g_childPid)
                             + L" --dll \"" + cfg.bridge + L"\"";
            Log("[host] injecting: %s", Utf8(inj).c_str());
            injrc = RunHostInjector(inj, Log);
            Log("[host] injector exit code %lu; checking the client's bridge", injrc);
        }

        // Write the ThwargLauncher launch-response NOW (right after inject), so it lands
        // well within ThwargLauncher's ~120s login-confirm timeout -- do not defer it
        // behind the shmem-map + auto-enter waits below. Shmem is not mapped yet, so the
        // initial heartbeat reports not-in-world; the monitor loop updates it for real.
        if (thwarg) {
            ThwargFilter_WriteLaunchResponse();
            ThwargFilter_WriteHeartbeat(false);
        }

        // 4. The UE roster is the product entry path, so establish the bridge
        // connection before launching it. Both player-facing and headless hosts fail
        // closed if their injected bridge never starts publishing. 30 s: the bridge's hook
        // install has taken ~12 s on a loaded machine, past the 10 s this used to allow.
        for (int i = 0; i < 300; ++i) {
            if (WaitForSingleObject(g_child, 0) == WAIT_OBJECT_0) {
                OutReason = L"The legacy client exited while starting the bridge.";
                return ClientStart::Failed;
            }
            if (MapShared(g_childPid)) { break; }
            if (Cancelled()) {
                return ClientStart::Failed;
            }
            Sleep(100);
        }
        if (!g_shared) {
            OutReason = L"The bridge did not become ready in the legacy client.";
            return ClientStart::Failed;
        }
        if (injrc != 0) {
            Log("[host] warning: injector returned %lu, but this client's bridge is ready; continuing",
                injrc);
        }
        Log("[host] bridge ready (pid %lu, protocol %u)", g_childPid, AC_BRIDGE_PROTOCOL_VERSION);
        return ClientStart::Started;
    }

    // Starts the UE client with `ExtraArguments` after the mods and release arguments. False
    // when it could not be started (logged).
    bool LaunchUe(const Config& cfg, const std::wstring& InstallRoot, const std::wstring& exedir,
                  const std::optional<crash_report::ReleaseIdentity>& Release,
                  const std::wstring& ExtraArguments) {
        Log("[host] launching UE client: %s", Utf8(cfg.mattekar).c_str());
    std::wstring ucmd = L"\"" + cfg.mattekar + L"\"";
    if (!InstallRoot.empty()) {
        // UE keeps Saved (including settings, logs and the shader pipeline cache) across
        // versions in this install's root. The ordinary developer launch keeps UE's default.
        ucmd += L" -UserDir=\"" + InstallRoot + L"\"";
    }
    ucmd += ModArguments(InstallRoot, exedir);
        if (Release) ucmd += crash_report::GameArguments(*Release);
        ucmd += FlavorArgument();
        ucmd += ExtraArguments;
        std::vector<wchar_t> umut(ucmd.begin(), ucmd.end()); umut.push_back(0);
        STARTUPINFOW usi{}; usi.cb = sizeof(usi); PROCESS_INFORMATION upi{};
        if (!CreateProcessW(nullptr, umut.data(), nullptr, nullptr, FALSE, 0, nullptr,
                            DirOf(cfg.mattekar).c_str(), &usi, &upi)) {
            const DWORD Error = GetLastError();
            Log("[host] CreateProcess(UE client) failed: %lu", Error);
            if (Error == ERROR_ELEVATION_REQUIRED || Error == ERROR_ACCESS_DENIED ||
                front_door::IsWindowsSecurityBlock(Error)) {
                g_launchFailureDetail = front_door::StartFailureMessage(L"start the game", cfg.mattekar, Error);
            }
            return false;
        }
        g_ue = upi.hProcess; g_uePid = upi.dwProcessId;
        g_ueDir = DirOf(cfg.mattekar);  // termination gate: only kill under here
        CloseHandle(upi.hThread);
        Log("[host] UE client pid %lu", g_uePid);
        return true;
    }

} // namespace AcHostPrivate

int wmain() {
    using namespace AcHostPrivate;
    std::wstring exedir = ExeDir();
    // #4238: claim this game's bridge instance before anything else, since it names both the
    // bridge's shared memory and this log. Instance 0 keeps today's names, so it is taken only
    // when no other client is running: a dev-stack client whose bridge is not injected yet has
    // not claimed 0, but it will use 0. The claim is held until this host exits; the client and
    // the UE game inherit AC_BRIDGE_INSTANCE from this process's environment.
    const unsigned FirstInstance = AnotherClientRunning() ? 1u : 0u;
    HANDLE InstanceClaim = nullptr;
    const bool bInstanceClaimed = AcBridgeInstance_ClaimFree(FirstInstance, &g_instance, &InstanceClaim);
    if (bInstanceClaimed) {
        AcBridgeInstance_SetEnvironment(g_instance);
    }
    g_logPath = exedir + L"\\" + host_log::InstanceLogName(host_config::kLogName, g_instance);
    // Keep the last run's log: a player retrying after a failed launch must not erase
    // the only record of that failure (#1938).
    const std::wstring PreviousLogPath = exedir + L"\\" +
        host_log::InstanceLogName(host_log::kPreviousLogName, g_instance);
    DWORD RotationError = 0;
    const host_log::Rotation LogRotation = host_log::RotateLog(g_logPath, PreviousLogPath,
        RotationError);
    // Narrow (byte) stream: Log() writes with fprintf. Do NOT use ccs=UTF-8 here --
    // that makes the stream wide-oriented and silently drops narrow fprintf writes.
    g_log = _wfopen(g_logPath.c_str(), L"w");
    if (!g_log) {
        // #9057: a log an elevated run left unwritable. Log to the temporary folder instead, and
        // name that file in a launch-failure message.
        wchar_t Temporary[MAX_PATH + 1] = {};
        if (GetTempPathW(MAX_PATH + 1, Temporary) != 0) {
            g_logPath = std::wstring(Temporary) + L"Mattekar-" +
                host_log::InstanceLogName(host_config::kLogName, g_instance);
            g_log = _wfopen(g_logPath.c_str(), L"w");
        }
    }

    Config cfg;
    const std::wstring ConfigPath = LoadConfig(cfg, exedir);  // logs the first line
    if (LogRotation == host_log::Rotation::Rotated) {
        Log("[host] the previous launch's log is %s", Utf8(PreviousLogPath).c_str());
    } else if (LogRotation == host_log::Rotation::Failed) {
        Log("[host] could not keep the previous launch's log (error %lu)", RotationError);
    }
    if (!bInstanceClaimed) {
        Log("[host] every bridge instance from %u up is taken", FirstInstance);
        return FailLaunch(L"Too many Mattekar games are already running on this machine.");
    }
    Log("[host] bridge instance %u%s", g_instance,
        FirstInstance > 0u ? " (another client is running)" : "");
    // The game folder chosen in setup is read only in a player install (ADR 0047): a
    // developer's bridge\Release or a bundle's game\ has no install root and no update.json.
    const std::wstring InstallRoot = host_config::InstallRoot(exedir);
    SetEnvironmentVariableW(host_config::kInstallRootEnvironment, InstallRoot.empty() ? nullptr : InstallRoot.c_str());
    const std::wstring UpdatePath = InstallRoot.empty() ? std::wstring()
        : InstallRoot + L"\\update.json";
    // The release this install runs (its version folder and setup's channel), for crash reports.
    const std::optional<crash_report::ReleaseIdentity> Release = crash_report::ReadReleaseIdentity(
        exedir, [](const std::wstring& path, std::string& text) {
            const auto wide = ReadUtf8File(path);
            if (wide) text = crash_report::AsciiOf(*wide);  // the parser accepts ASCII only
            return wide.has_value();
        });
    if (Release) {
        Log("[host] release %s (%s)", Utf8(Release->Version).c_str(), Utf8(Release->Channel).c_str());
        // A crash of the host itself leaves a password-blanked dump the front door offers next launch.
        crash_dump::Arm(crash_report::kHostProcess, Release->Version, LoginPassword());
    }
    const host_backend::Choice BackendChoice = ChooseBackend(cfg, !InstallRoot.empty());
    Log("[host] Mattekar backend: %s (%s)",
        BackendChoice.Kind == host_backend::Backend::Native ? "native" : "retail", Utf8(BackendChoice.Reason).c_str());
    if (BackendChoice.Kind == host_backend::Backend::Native) {
        ResolveMattekar(cfg, exedir);
        return RunNative(cfg, InstallRoot, exedir, Release);
    }
    std::wstring DatDirectory;
    if (cfg.acclient.empty() && !InstallRoot.empty()) {
        if (FILE* Settings = _wfopen(UpdatePath.c_str(), L"rt, ccs=UTF-8")) {
            std::wstring Json;
            wchar_t Line[1024]{};
            while (fgetws(Line, 1024, Settings) && Json.size() <= 65536) {
                Json += Line;
            }
            if (!ferror(Settings) && Json.size() <= 65536) {
                DatDirectory = host_config::ParseDatDirectory(Json);
            }
            fclose(Settings);
            if (DatDirectory.empty()) {
                Log("[host] no game folder recorded in %s", Utf8(UpdatePath).c_str());
            }
        }
    }
    const bool bClientConfigured = !cfg.acclient.empty();
    const host_config::Choice Client = host_config::ChooseClient(cfg.acclient, ConfigPath,
        DatDirectory, UpdatePath, [](const std::wstring& Path) {
            const DWORD Attributes = GetFileAttributesW(Path.c_str());
            return Attributes != INVALID_FILE_ATTRIBUTES && !(Attributes & FILE_ATTRIBUTE_DIRECTORY);
        });
    cfg.acclient = Client.path;
    Log("[host] %s", Utf8(Client.note).c_str());
    const std::wstring ClientSetting = L"acclient= in " + ConfigPath;
    if (!Client.found) {
        std::wstring Reason = L"The legacy client was not found at " + cfg.acclient + L".";
        if (bClientConfigured) {
            Reason += L"\n\nThat path is set by " + ClientSetting +
                L". Correct it to the full path of acclient.exe, or remove the line.";
        } else {
            if (!DatDirectory.empty()) {
                // No fallback to another installation: its client would read other DATs than
                // the ones Mattekar built its content from.
                Reason += L" That is the game folder chosen in setup, " + DatDirectory +
                    L", and Mattekar starts the client from there so it reads the same game "
                    L"files Mattekar was built from.";
            }
            Reason += L"\n\nSet " + ClientSetting + L" to the full path of acclient.exe, "
                L"or run setup again and choose the Asheron's Call folder that has acclient.exe.";
        }
        return FailLaunch(Reason.c_str());
    }
    ResolveMattekar(cfg, exedir);  // config path, else auto-detect a sibling
    // Manual-reset, created BEFORE the handler that can wait on it: a teardown that
    // loses the g_tearingDown race waits here for the winner to finish. Without it a
    // loser does not wait at all, so say so rather than failing silently.
    g_teardownDone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_teardownDone)
        Log("[host] CreateEvent(teardown) failed: %lu -- a losing teardown will not "
            "wait for the winner", GetLastError());
    SetConsoleCtrlHandler(CtrlHandler, TRUE);

    // Retail backend only (native returned above): without launcher arguments, show the lobby;
    // with -a or -h, forward the login through the existing retail launcher path.
    bool bLobby = false;
    {
        int ArgumentCount = 0;
        LPWSTR* Arguments = CommandLineToArgvW(GetCommandLineW(), &ArgumentCount);
        const bool bLauncherLogin = !Arguments || lobby_login::HasLauncherLogin(
            std::vector<std::wstring>(Arguments + 1, Arguments + ArgumentCount));
        if (Arguments) LocalFree(Arguments);
        bLobby = !bLauncherLogin && !cfg.mattekar.empty();
        if (bLobby) {
            Log("[host] lobby mode: no launcher login arguments; Mattekar shows the server lobby");
        } else if (!bLauncherLogin) {
            Log("[host] launcher mode: no login arguments, but no UE client to show a lobby");
        } else {
            Log("[host] launcher mode: forwarding the launcher's login arguments");
        }
    }

    std::wstring loginAccount, loginCharacter, loginEndpoint;
    ParseLoginArgs(loginAccount, loginCharacter, loginEndpoint);
    SetPresentationScopes(loginEndpoint, loginAccount, loginCharacter);

    // ThwargLauncher advanced-mode coexistence (P3): opt-in; off by default (the
    // default simple-launch mode leaves us alone). Identity: server from config,
    // account/character from the login args we were handed.
    bool thwarg = false;
    if (bLobby && cfg.thwarg_heartbeat) {
        Log("[host] thwarg_heartbeat ignored in lobby mode: there is no launcher to report to");
        cfg.thwarg_heartbeat = false;
    }
    if (cfg.thwarg_heartbeat &&
        !cfg.thwarg_never_kill_clients_confirmed) {
        Log("[host] thwarg_heartbeat disabled for pre-world launch: "
            "set NeverKillClients=true in ThwargLauncher and "
            "thwarg_never_kill_clients_confirmed=1 in MattekarHost.cfg");
        cfg.thwarg_heartbeat = false;
    }
    if (cfg.thwarg_heartbeat) {
        thwarg = ThwargFilter_Init(cfg.thwarg_server, loginAccount, loginCharacter);
        if (thwarg) Log("[host] ThwargLauncher heartbeat enabled (server=%s)", Utf8(cfg.thwarg_server).c_str());
        else Log("[host] thwarg_heartbeat set but disabled (need thwarg_server + -a account)");
    }

    // 1. launch the real client, hidden, with the forwarded args. Pass our PID so
    //    the bridge can re-show the window if we die (liveness handshake).
    if (cfg.hide) {
        SetEnvironmentVariableW(L"AC_BRIDGE_HIDE", L"1");
        wchar_t pidbuf[16];
        swprintf(pidbuf, 16, L"%lu", GetCurrentProcessId());
        SetEnvironmentVariableW(L"AC_HOST_PID", pidbuf);
    }
    if (bLobby) {
        return RunLobby(cfg, InstallRoot, exedir, Release, ClientSetting);
    }
    ClientStartHooks Hooks;
    if (!InstallRoot.empty() && !loginEndpoint.empty()) {
        const auto Settings = ReadUtf8File(UpdatePath, 1024 * 1024);
        if (Settings) {
            const auto Lobby = ReadUtf8File(InstallRoot + L"\\Login\\lobby.json", 1024 * 1024);
            Hooks.DatDirectory = retail_dat_directory::ForLauncher(*Settings, Lobby.value_or(L""), loginEndpoint);
        }
    }
    SetEnvironmentVariableW(L"MATTEKAR_RETAIL_DAT_DIRECTORY", Hooks.DatDirectory && !Hooks.DatDirectory->empty()
        ? Hooks.DatDirectory->c_str() : nullptr);
    // Steps 1-4 (StartClient). A failure shows the player why; a teardown that already ran
    // (a console shutdown) has nothing left for us.
    std::wstring StartFailure;
    const ClientStart Start = StartClient(cfg, ForwardedArgs(), "forwarded", ClientSetting, thwarg,
                                            Hooks, StartFailure);
    if (Start == ClientStart::Failed) {
        return FailLaunch(StartFailure.c_str());
    }
    if (Start == ClientStart::Ended) {
        return 1;
    }

    // Launch the UE client while acclient is still at character selection. If
    // none is configured/found, the host still supports editor PIE development.
    if (!cfg.mattekar.empty()) {
        if (!LaunchUe(cfg, InstallRoot, exedir, Release, L" -MattekarBackend=retail")) {
            return FailLaunch(L"The Mattekar game could not be started.");
        }
    } else {
        Log("[host] no UE client configured/found; running headless (use PIE to view)");
    }

    // 5. Explicit diagnostic fallback only. Product configuration leaves
    // autoenter=0 and enters through the versioned native mailbox.
    if (cfg.autoenter && g_shared) {
        bool inworld = false;
        const int kAttempts = 20;
        Log("[host] DIAGNOSTIC autoenter enabled");
        for (int i = 0; i < kAttempts && !inworld; ++i) {
            if (InWorld()) { inworld = true; break; }
            HWND w = FindWindowForPid(g_childPid);
            if (!w) { Log("[host] client window gone during enter"); break; }
            PostEnterClick(w, cfg.enter_x, cfg.enter_y);
            Sleep(1000);
        }
        if (inworld) Log("[host] IN-WORLD (diagnostic click)");
        else Log("[host] diagnostic click did not reach in-world");
    }

    // 6. monitor BOTH processes. The player interacts with the UE client, so if it
    // exits (player quit) we gracefully close the hidden acclient; if acclient exits
    // (crash/disconnect) we close the now-dead-mirror UE client. Either way tear the
    // pair down together. The Ctrl handler covers the "we are asked to stop" case
    // (and ExitProcess), so this thread never races it on the handles. With the
    // Thwarg heartbeat on we wake every ~3s to keep the heartbeat file fresh.
    if (thwarg) {
        ThwargFilter_WriteLaunchResponse();      // satisfy the login-confirm wait
        ThwargFilter_WriteHeartbeat(InWorld());  // register the live session
    }
    Log("[host] running; monitoring client pid %lu%s", g_childPid,
        g_ue ? " + UE client" : "");
    HANDLE waits[2] = { g_child, g_ue };
    DWORD nwaits = g_ue ? 2 : 1;
    bool clientExited = false;
    for (;;) {
        DWORD w = WaitForMultipleObjects(nwaits, waits, FALSE, thwarg ? 3000 : INFINITE);
        if (w == WAIT_OBJECT_0) { clientExited = true; break; }        // acclient exited
        if (nwaits == 2 && w == WAIT_OBJECT_0 + 1) break;              // UE client exited
        if (w == WAIT_TIMEOUT) { if (thwarg) ThwargFilter_WriteHeartbeat(InWorld()); continue; }
        break;  // WAIT_FAILED etc.
    }
    if (clientExited) {
        Log("[host] client exited; closing UE client");
        CloseUe();
        // A player install offers to report a crash the bridge caught (never a developer's host).
        if (Release) {
            FILETIME started{}, exited{}, kernel{}, user{};
            GetProcessTimes(g_child, &started, &exited, &kernel, &user);
            crash_report::OfferClientCrashReport(*Release, g_childPid, started, LoginPassword(),
                [](const std::string& line) { Log("%s", line.c_str()); });
        }
    } else {
        Log("[host] UE client exited; closing acclient");
        GracefulCloseClient(10000, cfg.hide);
    }
    if (thwarg) ThwargFilter_Cleanup();
    // Deliberately do NOT CloseHandle g_child/g_ue or unmap the shmem here: we are
    // returning from wmain, so process teardown reclaims them. Closing g_child
    // explicitly would race a concurrent CtrlHandler that may be mid-wait on it, and
    // there is nothing to reuse after this point. (This is why GracefulCloseClient's
    // g_tearingDown guard is only about the CtrlHandler-vs-main WM_CLOSE race, not
    // handle lifetime.) Lobby mode does reuse them, and closes them only inside
    // ResetChildForNextLogin, under the conditions argued there.
    return 0;
}
