// file_access.h -- file operations that ride out another program holding a file (#9057).
//
// Antivirus scanners, backup tools and the search indexer open a freshly written file for a
// moment. The front door and the host read their install records and move their logs and crash
// dumps while that can happen, so each of these shares the file fully and retries briefly on a
// sharing or lock violation. Every other error (a file this account may not open, a missing
// file) is returned at once for the caller to report.
#pragma once

#include <windows.h>
#include <string>

namespace file_access {

inline constexpr int kAttempts = 5;
inline constexpr DWORD kRetryMilliseconds = 50;

using RetryWaitFunction = void (*)(DWORD Milliseconds, void* Context);

inline void SleepRetry(DWORD Milliseconds, void*) {
    Sleep(Milliseconds);
}

inline void WaitForRetry(RetryWaitFunction Wait, void* WaitContext) {
    if (Wait != nullptr) {
        Wait(kRetryMilliseconds, WaitContext);
    } else {
        Sleep(kRetryMilliseconds);
    }
}

inline bool IsHeldByAnotherProgram(DWORD Error) {
    return Error == ERROR_SHARING_VIOLATION || Error == ERROR_LOCK_VIOLATION;
}

// Path opened for reading, sharing read, write and delete; INVALID_HANDLE_VALUE with OutError.
inline HANDLE OpenForReading(const std::wstring& Path, DWORD& OutError,
                             RetryWaitFunction Wait = SleepRetry, void* WaitContext = nullptr) {
    OutError = ERROR_SUCCESS;
    for (int Attempt = 0; Attempt < kAttempts; ++Attempt) {
        if (Attempt > 0) {
            WaitForRetry(Wait, WaitContext);
        }
        HANDLE File = CreateFileW(Path.c_str(), GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (File != INVALID_HANDLE_VALUE) {
            OutError = ERROR_SUCCESS;
            return File;
        }
        OutError = GetLastError();
        if (!IsHeldByAnotherProgram(OutError)) {
            break;
        }
    }
    return INVALID_HANDLE_VALUE;
}

// MoveFileExW, retried while another program holds either file. A move refused for access is
// retried too: a scanner holding the destination shows as ERROR_ACCESS_DENIED to a replace.
// Plain pointers and no allocation: the crash-dump writer calls it inside a crashed process.
inline bool Move(const wchar_t* From, const wchar_t* To, DWORD Flags, DWORD& OutError,
                 RetryWaitFunction Wait = SleepRetry, void* WaitContext = nullptr) {
    OutError = ERROR_SUCCESS;
    for (int Attempt = 0; Attempt < kAttempts; ++Attempt) {
        if (Attempt > 0) {
            WaitForRetry(Wait, WaitContext);
        }
        if (MoveFileExW(From, To, Flags)) {
            OutError = ERROR_SUCCESS;
            return true;
        }
        OutError = GetLastError();
        if (!IsHeldByAnotherProgram(OutError) && OutError != ERROR_ACCESS_DENIED) {
            break;
        }
    }
    return false;
}

// DeleteFileW, retried the same way; a file already gone counts as deleted.
inline bool Delete(const std::wstring& Path, DWORD& OutError,
                   RetryWaitFunction Wait = SleepRetry, void* WaitContext = nullptr) {
    OutError = ERROR_SUCCESS;
    for (int Attempt = 0; Attempt < kAttempts; ++Attempt) {
        if (Attempt > 0) {
            WaitForRetry(Wait, WaitContext);
        }
        if (DeleteFileW(Path.c_str())) {
            OutError = ERROR_SUCCESS;
            return true;
        }
        OutError = GetLastError();
        if (OutError == ERROR_FILE_NOT_FOUND) {
            OutError = ERROR_SUCCESS;
            return true;
        }
        if (!IsHeldByAnotherProgram(OutError) && OutError != ERROR_ACCESS_DENIED) {
            break;
        }
    }
    return false;
}

// Whether this account can delete Path now: it can be opened for DELETE, which needs the file's
// delete right (or the folder's) and no other open handle that refuses to share delete.
inline bool CanDelete(const std::wstring& Path, DWORD& OutError) {
    HANDLE File = CreateFileW(Path.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (File == INVALID_HANDLE_VALUE) {
        OutError = GetLastError();
        return false;
    }
    OutError = ERROR_SUCCESS;
    CloseHandle(File);
    return true;
}

}  // namespace file_access
