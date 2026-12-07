#include "../tools/host_log.h"
#include <assert.h>
#include <string.h>
#include <string>

// Two launches in a scratch folder: the second must keep the first one's log (#1938).

static void WriteText(const std::wstring& Path, const char* Text) {
    HANDLE File = CreateFileW(Path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL, nullptr);
    assert(File != INVALID_HANDLE_VALUE);
    DWORD Written = 0;
    assert(WriteFile(File, Text, (DWORD)strlen(Text), &Written, nullptr));
    CloseHandle(File);
}

static std::string ReadText(const std::wstring& Path) {
    HANDLE File = CreateFileW(Path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (File == INVALID_HANDLE_VALUE) {
        return "<missing>";
    }
    char Buffer[256] = {};
    DWORD Read = 0;
    ReadFile(File, Buffer, sizeof(Buffer) - 1, &Read, nullptr);
    CloseHandle(File);
    return std::string(Buffer, Read);
}

int main() {
    // A second game on the machine logs beside the first (#4238); the first keeps its names.
    assert(host_log::InstanceLogName(L"MattekarHost.log", 0u) == L"MattekarHost.log");
    assert(host_log::InstanceLogName(L"MattekarHost.log", 2u) == L"MattekarHost.i2.log");
    assert(host_log::InstanceLogName(host_log::kPreviousLogName, 2u) == L"MattekarHost.i2.previous.log");
    assert(host_log::InstanceLogName(L"MattekarHost", 1u) == L"MattekarHost.i1");

    wchar_t Temp[MAX_PATH] = {};
    assert(GetTempPathW(MAX_PATH, Temp) != 0);
    const std::wstring Folder = std::wstring(Temp) + L"mattekar_host_log_test_" +
        std::to_wstring(GetCurrentProcessId());
    assert(CreateDirectoryW(Folder.c_str(), nullptr));
    const std::wstring Log = Folder + L"\\MattekarHost.log";
    const std::wstring Previous = Folder + L"\\" + host_log::kPreviousLogName;
    DWORD Error = 0;

    // A first launch has nothing to keep.
    assert(host_log::RotateLog(Log, Previous, Error) == host_log::Rotation::NothingToKeep);
    assert(Error == 0);
    WriteText(Log, "failed launch\n");

    // The retry keeps the failed launch's log.
    assert(host_log::RotateLog(Log, Previous, Error) == host_log::Rotation::Rotated);
    assert(ReadText(Previous) == "failed launch\n");
    assert(ReadText(Log) == "<missing>");
    WriteText(Log, "retry\n");

    // The next launch replaces the older previous log.
    assert(host_log::RotateLog(Log, Previous, Error) == host_log::Rotation::Rotated);
    assert(ReadText(Previous) == "retry\n");
    WriteText(Log, "third\n");

    // A log another host still holds open cannot move: reported, and the kept copy is
    // unchanged.
    HANDLE Held = CreateFileW(Log.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    assert(Held != INVALID_HANDLE_VALUE);
    assert(host_log::RotateLog(Log, Previous, Error) == host_log::Rotation::Failed);
    assert(Error != 0);
    assert(ReadText(Previous) == "retry\n");
    CloseHandle(Held);

    DeleteFileW(Log.c_str());
    DeleteFileW(Previous.c_str());
    RemoveDirectoryW(Folder.c_str());
    return 0;
}
