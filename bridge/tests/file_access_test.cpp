// file_access.h (#9057): reads, moves and deletes ride out another program holding a file for a
// moment, and a file this account may not open reports why at once.
#include "../tools/file_access.h"

#include <sddl.h>

#pragma comment(lib, "advapi32.lib")

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

static void Fail(const char* Step, DWORD Error, const char* Detail = "") {
    if (Detail != nullptr && Detail[0] != '\0') {
        std::fprintf(stderr, "file_access_test FAIL [%s]: error=%lu (%s)\n",
                     Step, static_cast<unsigned long>(Error), Detail);
    } else {
        std::fprintf(stderr, "file_access_test FAIL [%s]: error=%lu\n",
                     Step, static_cast<unsigned long>(Error));
    }
    std::fflush(stderr);
    std::exit(1);
}

static void Check(bool Condition, const char* Step, DWORD Error = 0, const char* Detail = "") {
    if (!Condition) {
        Fail(Step, Error, Detail);
    }
}

static std::wstring TestDirectory() {
    wchar_t Temporary[MAX_PATH + 1] = {};
    const DWORD Length = GetTempPathW(MAX_PATH + 1, Temporary);
    const DWORD TempError = (Length > 0 && Length <= MAX_PATH) ? ERROR_SUCCESS : GetLastError();
    Check(Length > 0 && Length <= MAX_PATH, "GetTempPathW", TempError);
    const std::wstring Directory = std::wstring(Temporary) + L"mattekar-file-access-" +
        std::to_wstring(GetCurrentProcessId());
    if (!CreateDirectoryW(Directory.c_str(), nullptr)) {
        const DWORD Error = GetLastError();
        Check(Error == ERROR_ALREADY_EXISTS, "CreateDirectoryW", Error);
    }
    return Directory;
}

// The account running the test as icacls takes it ("*S-1-..."): a CI runner's service account has no
// USERDOMAIN\USERNAME that icacls can resolve.
static std::wstring CurrentAccountForIcacls() {
    HANDLE Token = nullptr;
    const BOOL OpenedToken = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &Token);
    const DWORD OpenTokenError = OpenedToken ? ERROR_SUCCESS : GetLastError();
    Check(OpenedToken != 0, "OpenProcessToken", OpenTokenError);
    DWORD Size = 0;
    GetTokenInformation(Token, TokenUser, nullptr, 0, &Size);
    const DWORD SizeError = Size > 0 ? ERROR_SUCCESS : GetLastError();
    if (Size == 0) {
        CloseHandle(Token);
    }
    Check(Size > 0, "GetTokenInformation(size)", SizeError);
    std::string Buffer(Size, '\0');
    const BOOL GotToken = GetTokenInformation(Token, TokenUser, Buffer.data(), Size, &Size);
    const DWORD InfoError = GotToken ? ERROR_SUCCESS : GetLastError();
    CloseHandle(Token);
    Check(GotToken != 0, "GetTokenInformation", InfoError);
    wchar_t* Text = nullptr;
    const BOOL Converted = ConvertSidToStringSidW(
        reinterpret_cast<TOKEN_USER*>(Buffer.data())->User.Sid, &Text);
    const DWORD ConvertError = Converted ? ERROR_SUCCESS : GetLastError();
    Check(Converted != 0, "ConvertSidToStringSidW", ConvertError);
    const std::wstring Account = std::wstring(L"*") + Text;
    LocalFree(Text);
    return Account;
}

static void WriteTestFile(const std::wstring& Path, const char* Text) {
    HANDLE File = CreateFileW(Path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    const DWORD OpenError = (File != INVALID_HANDLE_VALUE) ? ERROR_SUCCESS : GetLastError();
    Check(File != INVALID_HANDLE_VALUE, "WriteTestFile.CreateFileW", OpenError);
    DWORD Written = 0;
    const DWORD Expected = static_cast<DWORD>(std::strlen(Text));
    const BOOL Ok = ::WriteFile(File, Text, Expected, &Written, nullptr);
    const DWORD WriteError = Ok ? ERROR_SUCCESS : GetLastError();
    CloseHandle(File);
    Check(Ok != 0 && Written == Expected, "WriteTestFile.WriteFile", WriteError);
}

static HANDLE OpenExclusive(const std::wstring& Path, const char* Step) {
    HANDLE File = CreateFileW(Path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    const DWORD OpenError = (File != INVALID_HANDLE_VALUE) ? ERROR_SUCCESS : GetLastError();
    Check(File != INVALID_HANDLE_VALUE, Step, OpenError);
    return File;
}

// Deterministic retry-wait hook (#10051): tracks how many retries occurred and what delay was
// requested, and optionally closes a held handle on a chosen retry so transient-hold tests do
// not race against the OS scheduler.
struct FRetryProbe {
    HANDLE HeldFile = INVALID_HANDLE_VALUE;
    int ReleaseOnWaitCall = 0;
    int WaitCalls = 0;
    DWORD LastDelayMilliseconds = 0;
    bool bReleased = false;
    DWORD CloseError = ERROR_SUCCESS;
};

static void ProbeWait(DWORD Milliseconds, void* Context) {
    FRetryProbe* Probe = static_cast<FRetryProbe*>(Context);
    Probe->LastDelayMilliseconds = Milliseconds;
    ++Probe->WaitCalls;
    if (Probe->ReleaseOnWaitCall > 0 && Probe->WaitCalls == Probe->ReleaseOnWaitCall &&
        Probe->HeldFile != INVALID_HANDLE_VALUE) {
        if (!CloseHandle(Probe->HeldFile)) {
            Probe->CloseError = GetLastError();
        }
        Probe->HeldFile = INVALID_HANDLE_VALUE;
        Probe->bReleased = true;
    }
}

static void CheckRetryResult(const char* Step, bool Succeeded, DWORD Error, const FRetryProbe& Probe,
                             int ExpectedWaitCalls, bool ExpectReleased) {
    if (Succeeded && Error == ERROR_SUCCESS && Probe.WaitCalls == ExpectedWaitCalls &&
        Probe.bReleased == ExpectReleased && Probe.CloseError == ERROR_SUCCESS &&
        (ExpectedWaitCalls == 0 || Probe.LastDelayMilliseconds == file_access::kRetryMilliseconds)) {
        return;
    }
    char Detail[256] = {};
    std::snprintf(Detail, sizeof(Detail),
                  "succeeded=%d waits=%d (expected %d) released=%d (expected %d) "
                  "delay_ms=%lu close_error=%lu",
                  Succeeded ? 1 : 0, Probe.WaitCalls, ExpectedWaitCalls,
                  Probe.bReleased ? 1 : 0, ExpectReleased ? 1 : 0,
                  static_cast<unsigned long>(Probe.LastDelayMilliseconds),
                  static_cast<unsigned long>(Probe.CloseError));
    Fail(Step, Error, Detail);
}

static void CheckProbeFailure(const char* Step, bool FailedAsExpected, DWORD Error, DWORD ExpectedError,
                              const FRetryProbe& Probe, int ExpectedWaitCalls) {
    if (FailedAsExpected && Error == ExpectedError && Probe.WaitCalls == ExpectedWaitCalls &&
        (ExpectedWaitCalls == 0 || Probe.LastDelayMilliseconds == file_access::kRetryMilliseconds)) {
        return;
    }
    char Detail[256] = {};
    std::snprintf(Detail, sizeof(Detail),
                  "failed=%d error=%lu (expected %lu) waits=%d (expected %d) delay_ms=%lu",
                  FailedAsExpected ? 1 : 0,
                  static_cast<unsigned long>(Error), static_cast<unsigned long>(ExpectedError),
                  Probe.WaitCalls, ExpectedWaitCalls,
                  static_cast<unsigned long>(Probe.LastDelayMilliseconds));
    Fail(Step, Error, Detail);
}

int wmain() {
    const std::wstring Directory = TestDirectory();
    const std::wstring Path = Directory + L"\\record.json";
    WriteTestFile(Path, "{}");

    // A file held briefly opens once it is let go during retry.
    DWORD Error = 0;
    FRetryProbe ReadProbe{};
    ReadProbe.HeldFile = OpenExclusive(Path, "transient-read.hold");
    ReadProbe.ReleaseOnWaitCall = 2;
    HANDLE File = file_access::OpenForReading(Path, Error, ProbeWait, &ReadProbe);
    CheckRetryResult("transient-read", File != INVALID_HANDLE_VALUE, Error, ReadProbe, 2, true);
    CloseHandle(File);

    // One held throughout fails as held across the full retry count, including the default Sleep
    // retry path, and cannot be deleted; one that is missing fails at once without retrying.
    HANDLE Holder = OpenExclusive(Path, "held-throughout.hold");
    File = file_access::OpenForReading(Path, Error);
    if (File != INVALID_HANDLE_VALUE) {
        CloseHandle(File);
    }
    Check(File == INVALID_HANDLE_VALUE && Error == ERROR_SHARING_VIOLATION,
          "held-throughout.default-open", Error);

    FRetryProbe HeldReadProbe{};
    File = file_access::OpenForReading(Path, Error, ProbeWait, &HeldReadProbe);
    if (File != INVALID_HANDLE_VALUE) {
        CloseHandle(File);
    }
    CheckProbeFailure("held-throughout.retry-count", File == INVALID_HANDLE_VALUE, Error,
                      ERROR_SHARING_VIOLATION, HeldReadProbe, file_access::kAttempts - 1);

    const bool CanDeleteHeld = file_access::CanDelete(Path, Error);
    Check(!CanDeleteHeld && Error == ERROR_SHARING_VIOLATION,
          "held-throughout.can-delete", Error);

    FRetryProbe HeldDeleteProbe{};
    const bool HeldDeleted = file_access::Delete(Path, Error, ProbeWait, &HeldDeleteProbe);
    CheckProbeFailure("held-throughout.delete", !HeldDeleted, Error,
                      ERROR_SHARING_VIOLATION, HeldDeleteProbe, file_access::kAttempts - 1);
    CloseHandle(Holder);

    FRetryProbe MissingProbe{};
    File = file_access::OpenForReading(Directory + L"\\missing.json", Error, ProbeWait, &MissingProbe);
    if (File != INVALID_HANDLE_VALUE) {
        CloseHandle(File);
    }
    CheckProbeFailure("missing-file.open", File == INVALID_HANDLE_VALUE, Error,
                      ERROR_FILE_NOT_FOUND, MissingProbe, 0);

    // A file this account may not read reports access denied at once without retrying.
    const std::wstring Deny = L"icacls \"" + Path + L"\" /deny " + CurrentAccountForIcacls() + L":(R) >nul";
    const int DenyResult = _wsystem(Deny.c_str());
    Check(DenyResult == 0, "access-denied.icacls-deny", static_cast<DWORD>(DenyResult));
    FRetryProbe DeniedProbe{};
    File = file_access::OpenForReading(Path, Error, ProbeWait, &DeniedProbe);
    if (File != INVALID_HANDLE_VALUE) {
        CloseHandle(File);
    }
    _wsystem((L"icacls \"" + Path + L"\" /reset >nul").c_str());
    CheckProbeFailure("access-denied.open", File == INVALID_HANDLE_VALUE, Error,
                      ERROR_ACCESS_DENIED, DeniedProbe, 0);

    // A move retries past a held destination, and a delete retries past a held file and succeeds
    // immediately on a file that is already gone.
    const std::wstring Moved = Directory + L"\\moved.json";
    WriteTestFile(Moved, "old");
    FRetryProbe MoveProbe{};
    MoveProbe.HeldFile = OpenExclusive(Moved, "transient-move.hold");
    MoveProbe.ReleaseOnWaitCall = 2;
    const bool MovedOk = file_access::Move(Path.c_str(), Moved.c_str(), MOVEFILE_REPLACE_EXISTING,
                                           Error, ProbeWait, &MoveProbe);
    CheckRetryResult("transient-move", MovedOk, Error, MoveProbe, 2, true);

    const bool CanDeleteMoved = file_access::CanDelete(Moved, Error);
    Check(CanDeleteMoved && Error == ERROR_SUCCESS, "unheld.can-delete", Error);

    FRetryProbe DeleteProbe{};
    DeleteProbe.HeldFile = OpenExclusive(Moved, "transient-delete.hold");
    DeleteProbe.ReleaseOnWaitCall = 2;
    const bool DeletedOk = file_access::Delete(Moved, Error, ProbeWait, &DeleteProbe);
    CheckRetryResult("transient-delete", DeletedOk, Error, DeleteProbe, 2, true);

    FRetryProbe GoneProbe{};
    const bool GoneDeleted = file_access::Delete(Moved, Error, ProbeWait, &GoneProbe);
    CheckRetryResult("gone-file.delete", GoneDeleted, Error, GoneProbe, 0, false);

    RemoveDirectoryW(Directory.c_str());

    std::puts("file_access_test: ok");
    return 0;
}
