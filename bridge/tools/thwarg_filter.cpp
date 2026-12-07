// thwarg_filter.cpp -- ThwargLauncher advanced-mode coexistence (ADR 0006 P3).
// See thwarg_filter.h for the why and the file formats.

#include <windows.h>
#include <stdio.h>
#include "thwarg_filter.h"

namespace {
    bool         g_enabled = false;
    std::wstring g_runningDir;   // %AppData%\ThwargLauncher\Running
    std::wstring g_launchDir;    // %AppData%\ThwargLauncher\LaunchFiles
    std::wstring g_server, g_account, g_character;
    DWORD        g_pid = 0;
    ULONGLONG    g_startTick = 0;

    std::wstring EnvVar(const wchar_t* name) {
        wchar_t buf[MAX_PATH];
        DWORD n = GetEnvironmentVariableW(name, buf, MAX_PATH);
        return (n > 0 && n < MAX_PATH) ? std::wstring(buf) : std::wstring();
    }

    // UTF-8 encode a wide string for on-disk content.
    std::string ToUtf8(const std::wstring& w) {
        if (w.empty()) return std::string();
        int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(),
                                    nullptr, 0, nullptr, nullptr);
        std::string s(n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
        return s;
    }

    // ISO-8601-ish timestamp (informational field; Thwarg keys freshness off the
    // file mtime, not this). Uses "Z" for UTC.
    std::string IsoNow(bool utc) {
        SYSTEMTIME st;
        if (utc) GetSystemTime(&st); else GetLocalTime(&st);
        char b[64];
        _snprintf_s(b, sizeof(b), _TRUNCATE,
                    "%04d-%02d-%02dT%02d:%02d:%02d.%03d0000%s",
                    st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                    st.wSecond, st.wMilliseconds, utc ? "Z" : "");
        return b;
    }

    // Atomic-ish write: CREATE_ALWAYS with SHARE_READ so Thwarg can poll while we
    // rewrite. Files are tiny; a rare partial read self-corrects on Thwarg's next poll.
    void WriteText(const std::wstring& path, const std::string& content) {
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        DWORD written = 0;
        WriteFile(h, content.data(), (DWORD)content.size(), &written, nullptr);
        CloseHandle(h);
    }

    std::wstring HeartbeatPath() {
        wchar_t name[64];
        _snwprintf_s(name, _countof(name), _TRUNCATE, L"\\game_%lu.txt", g_pid);
        return g_runningDir + name;
    }

    std::wstring LaunchResponsePath() {
        return g_launchDir + L"\\launchResponse_ThwargFilter_" + g_server + L"_" +
               g_account + L".txt";
    }
}

bool ThwargFilter_Init(const std::wstring& server, const std::wstring& account,
                       const std::wstring& character) {
    if (server.empty() || account.empty()) return false;
    std::wstring appdata = EnvVar(L"APPDATA");
    if (appdata.empty()) return false;
    std::wstring base = appdata + L"\\ThwargLauncher";
    g_runningDir = base + L"\\Running";
    g_launchDir = base + L"\\LaunchFiles";
    CreateDirectoryW(base.c_str(), nullptr);
    CreateDirectoryW(g_runningDir.c_str(), nullptr);
    CreateDirectoryW(g_launchDir.c_str(), nullptr);
    g_server = server;
    g_account = account;
    g_character = character;
    // ThwargLauncher watches the process it started. Behind the ADR 0047 front door that is
    // Mattekar.exe, not this host, so report the PID it hands down.
    g_pid = GetCurrentProcessId();
    const std::wstring frontDoor = EnvVar(L"MATTEKAR_FRONT_DOOR_PID");
    wchar_t* end = nullptr;
    const unsigned long frontDoorPid = frontDoor.empty() ? 0ul : wcstoul(frontDoor.c_str(), &end, 10);
    if (frontDoorPid != 0 && end != nullptr && *end == L'\0') {
        g_pid = frontDoorPid;
    }
    g_startTick = GetTickCount64();
    g_enabled = true;
    return true;
}

void ThwargFilter_WriteLaunchResponse() {
    if (!g_enabled) return;
    // CRLF is REQUIRED: ThwargLauncher's parser splits on "\r\n" only; a file with
    // bare "\n" parses as a single line and is rejected.
    char buf[512];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                "FileVersion:1.3\r\n"
                "TimeUtc:%s\r\n"
                "ProcessId:%lu\r\n"
                "ThwargFilterVersion:1.0.0.0\r\n"
                "ServerNameReported:%s\r\n",
                IsoNow(true).c_str(), g_pid, ToUtf8(g_server).c_str());
    WriteText(LaunchResponsePath(), buf);
}

void ThwargFilter_WriteHeartbeat(bool online) {
    if (!g_enabled) return;
    unsigned uptime = (unsigned)((GetTickCount64() - g_startTick) / 1000ull);
    // IsOnline reflects in-world; LastServerDispatchSecondsAgo is kept at 0 (the
    // client is connection-live even at char-select). This matters: ThwargLauncher
    // KILLS a session when IsOnline==false AND dispatch > GameInteractionTimeout
    // (~120s), so a large dispatch value would kill us if the player lingers at
    // char-select/creation (which can take minutes). 0 keeps that kill from firing;
    // freshness is anyway governed by the file mtime (rewritten each call).
    // CRLF is REQUIRED (see WriteLaunchResponse): the parser splits on "\r\n" only.
    const int dispatchAgo = 0;
    char buf[1024];
    _snprintf_s(buf, sizeof(buf), _TRUNCATE,
                "FileVersion:1.4\r\n"
                "UptimeSeconds:%u\r\n"
                "ServerName:%s\r\n"
                "AccountName:%s\r\n"
                "CharacterName:%s\r\n"
                "LogFilepath:\r\n"
                "ProcessId:%lu\r\n"
                "TeamList:\r\n"
                "ThwargFilterVersion:1.0.0.0\r\n"
                "ThwargFilterFilePath:\r\n"
                "IsOnline:%s\r\n"
                "LastServerDispatchSecondsAgo:%d\r\n"
                "CurrentTimeLocal:%s\r\n"
                "CurrentTimeUtc:%s\r\n"
                "CurrentExecutingAssembly:\r\n"
                "ActualServerName:%s\r\n"
                "ActualAccountName:%s\r\n"
                "ActualCharacterName:%s\r\n",
                uptime, ToUtf8(g_server).c_str(), ToUtf8(g_account).c_str(),
                ToUtf8(g_character).c_str(), g_pid, online ? "True" : "False",
                dispatchAgo, IsoNow(false).c_str(), IsoNow(true).c_str(),
                ToUtf8(g_server).c_str(), ToUtf8(g_account).c_str(),
                ToUtf8(g_character).c_str());
    WriteText(HeartbeatPath(), buf);
}

void ThwargFilter_Cleanup() {
    if (!g_enabled) return;
    DeleteFileW(HeartbeatPath().c_str());
}
