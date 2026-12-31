// ADR 0047 front door: <install root>\Mattekar.exe, the stable path a launcher
// (ThwargLauncher, a shortcut) starts. Unless -noupdate is given or update.json turns checks off,
// it first runs the current version's setup with --check-update and waits (that may offer and
// install a newer release from this channel; any failure there just
// plays the installed version). Then it reads current.json, starts
// versions\<version>\game\MattekarHost.exe with the launcher's arguments, waits, and returns the host's
// exit code. Never logs its arguments, and never passes them to the updater: the login password
// is among them. A windowed program with no console (frontdoor.vcxproj); see HostCreationFlags
// for the host's console window.
#include <windows.h>
#include <tlhelp32.h>

#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <iterator>
#include <string>
#include <vector>

#include "front_door.h"
#include "crash_dump.h"
#include "../src/client_module.h"
#include "crash_report_offer.h"
#include "host_config.h"
#include "file_access.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "advapi32.lib")

namespace {

FILE* g_log = nullptr;

void Log(const char* format, ...) {
    if (g_log == nullptr) {
        return;
    }
    SYSTEMTIME now;
    GetLocalTime(&now);
    fprintf(g_log, "%04u-%02u-%02u %02u:%02u:%02u ", now.wYear, now.wMonth, now.wDay, now.wHour,
            now.wMinute, now.wSecond);
    va_list arguments;
    va_start(arguments, format);
    vfprintf(g_log, format, arguments);
    va_end(arguments);
    fputc('\n', g_log);
    fflush(g_log);
}

// The player launched through a launcher and would otherwise see nothing happen.
int Fail(const std::wstring& message) {
    char narrow[1024] = {};
    WideCharToMultiByte(CP_UTF8, 0, message.c_str(), -1, narrow, sizeof(narrow) - 1, nullptr, nullptr);
    Log("[front door] %s", narrow);
    MessageBoxW(nullptr, message.c_str(), L"Mattekar", MB_OK | MB_ICONERROR);
    return 1;
}

// The host is a console program (a developer runs it in a terminal), so started from this
// windowed front door it would open a console window of its own. A player expects only the game:
// the host runs with no console window, and its log goes to MattekarHost.log as always. -console,
// or Shift held as the launch starts, gives it a console window that shows the log as it runs.
DWORD HostCreationFlags(bool bShowConsole) {
    return bShowConsole ? CREATE_NEW_CONSOLE : CREATE_NO_WINDOW;
}

std::wstring ExecutableDirectory() {
    wchar_t path[MAX_PATH * 4] = {};
    const DWORD length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    std::wstring full(path, length);
    const size_t slash = full.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : full.substr(0, slash);
}

// OutError is the Win32 error when the file cannot be opened or read (#9057).
bool ReadSmallFile(const std::wstring& path, std::string& out, DWORD& OutError) {
    HANDLE file = file_access::OpenForReading(path, OutError);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    char buffer[16 * 1024];
    DWORD read = 0;
    const BOOL ok = ReadFile(file, buffer, sizeof(buffer), &read, nullptr);
    OutError = ok ? ERROR_SUCCESS : GetLastError();
    CloseHandle(file);
    if (!ok) {
        return false;
    }
    out.assign(buffer, read);
    return true;
}

// Earlier front doors an update set aside (Mattekar.exe.old-<guid>): deleted once nothing runs
// them. One still running (its game is open) stays until a later launch.
void DeleteSetAsideFrontDoors(const std::wstring& root) {
    WIN32_FIND_DATAW found;
    HANDLE search = FindFirstFileW((root + L"\\Mattekar.exe.old*").c_str(), &found);
    if (search == INVALID_HANDLE_VALUE) {
        return;
    }
    do {
        DeleteFileW((root + L"\\" + found.cFileName).c_str());
    } while (FindNextFileW(search, &found));
    FindClose(search);
}

HANDLE StartSetup(const std::wstring& setup, const std::wstring& root, const wchar_t* mode, DWORD& OutError) {
    std::wstring command = front_door::SetupCommandLine(setup, root, mode);
    const std::wstring directory = setup.substr(0, setup.find_last_of(L'\\'));
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    if (!CreateProcessW(setup.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                        directory.c_str(), &startup, &process)) {
        OutError = GetLastError();
        return nullptr;
    }
    CloseHandle(process.hThread);
    return process.hProcess;
}

void SignalPrepareStop(const std::wstring& root) {
    const std::wstring name = front_door::PrepareStopEventName(root);
    HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, name.c_str());
    if (event != nullptr) {
        SetEvent(event);
        CloseHandle(event);
        Log("[front door] signaled background preparer to yield");
    }
}

void StartBackgroundUpdater(const std::wstring& root, const std::wstring& version, DWORD hostPid) {
    const std::wstring setup = front_door::SetupPath(root, version);
    if (GetFileAttributesW(setup.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return;
    }
    std::wstring command = front_door::BackgroundUpdateCommandLine(setup, root, hostPid);
    const std::wstring directory = setup.substr(0, setup.find_last_of(L'\\'));
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    if (CreateProcessW(setup.c_str(), command.data(), nullptr, nullptr, FALSE,
                       CREATE_NO_WINDOW | IDLE_PRIORITY_CLASS, nullptr, directory.c_str(),
                       &startup, &process)) {
        Log("[front door] background updater started (pid %lu, watching host %lu)",
            process.dwProcessId, hostPid);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    } else {
        Log("[front door] background updater did not start (error %lu)", GetLastError());
    }
}

// The launch-time update check: the current version's setup decides, prompts and installs.
void RunUpdater(const std::wstring& root, const std::wstring& version) {
    const std::wstring setup = front_door::SetupPath(root, version);
    if (GetFileAttributesW(setup.c_str()) == INVALID_FILE_ATTRIBUTES) {
        Log("[front door] no setup in the current version; skipping the update check");
        return;
    }
    DWORD error = ERROR_SUCCESS;
    HANDLE process = StartSetup(setup, root, L"--check-update", error);
    if (process == nullptr) {
        Log("[front door] update check did not start (error %lu); playing the installed version", error);
        if (error == ERROR_ELEVATION_REQUIRED || error == ERROR_ACCESS_DENIED) {
            // Otherwise every launch would skip updates without a word (#9057).
            MessageBoxW(nullptr, front_door::StartFailureMessage(L"check for updates", setup, error).c_str(), L"Mattekar",
                        MB_OK | MB_ICONWARNING | MB_SETFOREGROUND);
        }
        return;
    }
    WaitForSingleObject(process, INFINITE);
    DWORD exitCode = 0;
    GetExitCodeProcess(process, &exitCode);
    CloseHandle(process);
    Log("[front door] update check exited %lu%s", exitCode, exitCode == 10 ? " (updated)" : "");
}

int OpenSetup(const std::wstring& root, const std::wstring& version) {
    DWORD error = ERROR_SUCCESS;
    const std::wstring setup = front_door::SetupPath(root, version);
    HANDLE process = StartSetup(setup, root, nullptr, error);
    if (process == nullptr) {
        Log("[front door] Setup did not start (error %lu)", error);
        return Fail(front_door::StartFailureMessage(L"open Setup", setup, error));
    }
    CloseHandle(process);
    return 0;
}

struct ClientWindowSearch {
    DWORD Pid = 0;
    HWND Window = nullptr;
};

BOOL CALLBACK FindClientWindow(HWND window, LPARAM value) {
    ClientWindowSearch* search = reinterpret_cast<ClientWindowSearch*>(value);
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    wchar_t className[64] = {};
    if (pid == search->Pid && GetClassNameW(window, className, 64) != 0 &&
        wcscmp(className, L"Turbine Device Class") == 0) {
        search->Window = window;
        return FALSE;
    }
    return TRUE;
}

struct OrphanedClient {
    DWORD Pid = 0;
    HANDLE Process = nullptr;
};

// The host starts the legacy client hidden (#1939), and until the bridge is injected at the
// character list nothing inside the client re-shows it if the host dies. So once the host
// has exited, any client it started that is still running hidden is shown, never ended:
// the player can see it and close it (ending it by force locks the account). After a normal
// exit there is none -- the host closes its client before it returns.
//
// A client is the host's only if its parent pid matches AND it was created during the host's
// lifetime: the pid may already belong to a newer process. A host can die between resuming
// the client and the client creating its window, so each client is watched until its window
// appears or it exits, bounded like the host's own wait for that window.
void RevealOrphanedClients(DWORD hostPid, const FILETIME& hostCreated,
                           const FILETIME& hostExited) {
    std::vector<OrphanedClient> clients;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return;
    }
    PROCESSENTRY32W entry = {};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more;
         more = Process32NextW(snapshot, &entry)) {
        // Either client file name: a loader-launch client (acclient_mattekar.exe, #3127) can be the
        // orphan to reveal just as the retail-named one can.
        if (entry.th32ParentProcessID != hostPid || !AcIsClientFileName(entry.szExeFile)) {
            continue;
        }
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE,
                                     entry.th32ProcessID);
        if (!process) {
            continue;
        }
        FILETIME created = {};
        FILETIME exited = {};
        FILETIME kernel = {};
        FILETIME user = {};
        if (GetProcessTimes(process, &created, &exited, &kernel, &user) &&
            CompareFileTime(&created, &hostCreated) >= 0 &&
            CompareFileTime(&created, &hostExited) <= 0) {
            clients.push_back({ entry.th32ProcessID, process });
        } else {
            CloseHandle(process);
        }
    }
    CloseHandle(snapshot);

    const ULONGLONG deadline = GetTickCount64() + 30000;
    for (const OrphanedClient& client : clients) {
        for (;;) {
            ClientWindowSearch search;
            search.Pid = client.Pid;
            EnumWindows(FindClientWindow, reinterpret_cast<LPARAM>(&search));
            if (search.Window) {
                if (!IsWindowVisible(search.Window)) {
                    ShowWindowAsync(search.Window, SW_SHOWNORMAL);
                    Log("[front door] host left client pid %lu running hidden; showed its window",
                        client.Pid);
                }
                break;
            }
            if (WaitForSingleObject(client.Process, 100) != WAIT_TIMEOUT ||
                GetTickCount64() >= deadline) {
                break;   // exited (or gone) before it made a window, or out of patience
            }
        }
        CloseHandle(client.Process);
    }
}

// Whether this process runs with an elevated (administrator) token.
bool IsElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elevation = {};
    DWORD size = 0;
    const bool bElevated = GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) &&
                           elevation.TokenIsElevated != 0;
    CloseHandle(token);
    return bElevated;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    // First, while the click or key that started this launch is likely still down.
    const bool bShiftHeld = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    const std::wstring root = ExecutableDirectory();
    SetEnvironmentVariableW(host_config::kInstallRootEnvironment, root.c_str());
    const bool bOpenSetup = front_door::IsSetupLaunch(argc, argv);
    if (!bOpenSetup) {
        if (_wfopen_s(&g_log, (root + L"\\frontdoor.log").c_str(), L"w") != 0) {
            // #9057: a log an elevated run left unwritable; keep one in the temporary folder.
            wchar_t temporary[MAX_PATH + 1] = {};
            if (GetTempPathW(MAX_PATH + 1, temporary) != 0) {
                _wfopen_s(&g_log, (std::wstring(temporary) + L"Mattekar-frontdoor.log").c_str(), L"w");
            }
        }
        DeleteSetAsideFrontDoors(root);
        if (IsElevated()) {
            // #9053: files this run writes may not be usable when Mattekar later runs normally.
            Log("[front door] warning: running as administrator; Mattekar should be started without "
                "\"Run as administrator\"");
        }
    }

    std::string current;
    DWORD readError = ERROR_SUCCESS;
    if (!ReadSmallFile(root + L"\\current.json", current, readError)) {
        Log("[front door] current.json could not be read (error %lu)", readError);
        return Fail(front_door::UnreadableRecordMessage(readError));
    }
    auto version = front_door::ParseCurrentVersion(current);
    if (!version) {
        return Fail(L"Mattekar's install record (current.json) is damaged.\n\n"
                    L"Run MattekarSetup to repair it.");
    }
    if (bOpenSetup) {
        return OpenSetup(root, *version);
    }

    bool noUpdate = false;
    bool bConsoleArgument = false;
    const std::wstring forwarded = front_door::ForwardedArgs(argc, argv, &noUpdate, &bConsoleArgument);
    const bool bShowConsole = bConsoleArgument || bShiftHeld;
    // A crash of the front door itself leaves a password-blanked dump, offered next launch.
    crash_dump::Arm(crash_report::kFrontDoorProcess, *version,
                    crash_report::PasswordArgument(std::vector<std::wstring>(argv + 1, argv + argc)));
    std::string settings;
    DWORD settingsError = ERROR_SUCCESS;
    const bool bSettingsRead = ReadSmallFile(root + L"\\update.json", settings, settingsError);
    // No update.json means checks are off; one that exists but cannot be read leaves the decision
    // to setup, as an unreadable value inside it does (#9057).
    const bool bNoSettings = !bSettingsRead &&
        (settingsError == ERROR_FILE_NOT_FOUND || settingsError == ERROR_PATH_NOT_FOUND);
    if (!bSettingsRead && !bNoSettings) {
        Log("[front door] update.json could not be read (error %lu); setup decides", settingsError);
    }
    // Any post-quit background preparation yields immediately so launching Mattekar is never delayed.
    SignalPrepareStop(root);
    const std::string currentChannel = front_door::ParseJsonStringField(current, "channel");
    const bool checks = bSettingsRead ? front_door::ParseChecksEnabled(settings) : !bNoSettings;
    const bool backgroundUpdates = bSettingsRead
        ? front_door::ParseBackgroundUpdatesEnabled(settings, currentChannel)
        : (!bNoSettings && front_door::DefaultBackgroundUpdatesForChannel(currentChannel));
    if (noUpdate || !checks) {
        Log("[front door] update check skipped (%s)", noUpdate ? "-noupdate" : "checks off or no update.json");
    } else {
        RunUpdater(root, *version);
        // The check may have moved current.json to another version.
        if (!ReadSmallFile(root + L"\\current.json", current, readError) ||
            !(version = front_door::ParseCurrentVersion(current))) {
            return Fail(L"Mattekar's install record (current.json) is damaged.\n\n"
                        L"Run MattekarSetup to repair it.");
        }
    }
    const std::wstring host = front_door::HostPath(root, *version, [](const std::wstring& path) {
        const DWORD attributes = GetFileAttributesW(path.c_str());
        return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
    });
    if (host.empty()) {
        return Fail(L"Mattekar " + *version + L" is not fully installed (its host is missing).\n\n"
                    L"Run MattekarSetup to repair it.");
    }
    // The host's or this front door's crash dumps from an earlier run: offered once, before playing.
    if (const auto channel = crash_report::ParseCurrentChannel(current)) {
        crash_report::OfferPendingCrashReports(*channel, [](const std::string& line) { Log("%s", line.c_str()); });
    }

    std::wstring command;
    rodat_detail::AppendQuotedArg(command, host);
    if (!forwarded.empty()) {
        command += L' ';
        command += forwarded;
    }
    char narrowVersion[64] = {};
    WideCharToMultiByte(CP_UTF8, 0, version->c_str(), -1, narrowVersion, sizeof(narrowVersion) - 1,
                        nullptr, nullptr);
    char narrowHost[64] = {};
    WideCharToMultiByte(CP_UTF8, 0, host.c_str() + host.find_last_of(L'\\') + 1, -1, narrowHost,
                        sizeof(narrowHost) - 1, nullptr, nullptr);
    Log("[front door] version %s, host %s, %d argument(s)%s%s", narrowVersion, narrowHost, argc - 1,
        noUpdate ? ", -noupdate" : "",
        bConsoleArgument ? ", console (-console)" : bShiftHeld ? ", console (Shift held)" : "");

    // ThwargLauncher watches the process it started -- this one -- so the host's heartbeat
    // files carry this PID (thwarg_filter.cpp).
    wchar_t pid[16];
    _snwprintf_s(pid, _countof(pid), _TRUNCATE, L"%lu", GetCurrentProcessId());
    SetEnvironmentVariableW(L"MATTEKAR_FRONT_DOOR_PID", pid);

    const std::wstring directory = host.substr(0, host.find_last_of(L'\\'));
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    if (!CreateProcessW(host.c_str(), command.data(), nullptr, nullptr, FALSE,
                        HostCreationFlags(bShowConsole), nullptr, directory.c_str(), &startup,
                        &process)) {
        const DWORD error = GetLastError();
        Log("[front door] host did not start (error %lu)", error);
        return Fail(front_door::StartFailureMessage(L"start its host", host, error));
    }
    CloseHandle(process.hThread);
    Log("[front door] host pid %lu", process.dwProcessId);
    if (!noUpdate && checks && backgroundUpdates) {
        StartBackgroundUpdater(root, *version, process.dwProcessId);
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD exitCode = 1;
    GetExitCodeProcess(process.hProcess, &exitCode);
    FILETIME hostCreated = {};
    FILETIME hostExited = {};
    FILETIME hostKernel = {};
    FILETIME hostUser = {};
    const bool bHaveHostTimes = GetProcessTimes(process.hProcess, &hostCreated, &hostExited,
                                                &hostKernel, &hostUser) != FALSE;
    CloseHandle(process.hProcess);
    Log("[front door] host exited %lu", exitCode);
    if (bHaveHostTimes) {
        RevealOrphanedClients(process.dwProcessId, hostCreated, hostExited);
    }
    // The player has played a moved install and closed it: its setup removes the copy it was moved from (#10392).
    if (front_door::ShouldFinishMove(GetFileAttributesW(front_door::MoveRecordPath(root).c_str()),
                                     GetFileAttributesW(front_door::MovePlayedPath(root).c_str()))) {
        DWORD error = ERROR_SUCCESS;
        HANDLE setup = StartSetup(front_door::SetupPath(root, *version), root, L"--finish-move", error);
        if (setup != nullptr) {
            Log("[front door] setup removes the copy this install was moved from");
            CloseHandle(setup);
        } else {
            Log("[front door] the move was not finished (error %lu); the next launch tries again", error);
        }
    }
    if (g_log != nullptr) {
        fclose(g_log);
    }
    return static_cast<int>(exitCode);
}
