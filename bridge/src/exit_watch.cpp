// exit_watch.cpp -- see exit_watch.h.
#include "exit_watch.h"

#include <dbghelp.h>

#include "diag_log.h"

namespace {
    typedef BOOL (WINAPI *MiniDumpWriteDumpFn)(HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
                                               PMINIDUMP_EXCEPTION_INFORMATION,
                                               PMINIDUMP_USER_STREAM_INFORMATION,
                                               PMINIDUMP_CALLBACK_INFORMATION);
    typedef USHORT (NTAPI *CaptureStackBackTraceFn)(ULONG, ULONG, PVOID*, PULONG);

    LPTOP_LEVEL_EXCEPTION_FILTER g_previousFilter = nullptr;
    volatile LONG g_installed = 0;
    volatile LONG g_reported = 0;   // one epitaph per process, whichever path gets there first
    HMODULE g_dbghelp = nullptr;
    MiniDumpWriteDumpFn g_miniDump = nullptr;
    CaptureStackBackTraceFn g_backTrace = nullptr;

    // Frames captured for a clean exit. Deep enough to get past ntdll's shutdown machinery
    // (ExitProcess -> RtlExitUserProcess -> LdrShutdownProcess -> our DllMain) and reach
    // whoever actually called it.
    const int kMaxFrames = 24;

    // "acclient.exe+0x1a0e2c", or "0x74123456" when the address is in no loaded module.
    // `out` needs 96 bytes. Uses UNCHANGED_REFCOUNT so this never takes a module reference
    // it would have to release -- it runs on the crash path.
    const char* DescribeAddress(char* out, const void* address) {
        HMODULE mod = nullptr;
        char path[MAX_PATH];
        const char* base = path;
        if (!out) return "";
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCSTR)address, &mod) && mod &&
            GetModuleFileNameA(mod, path, MAX_PATH)) {
            for (const char* p = path; *p; ++p) if (*p == '\\' || *p == '/') base = p + 1;
            wsprintfA(out, "%s+0x%x", base,
                      (unsigned)((const BYTE*)address - (const BYTE*)mod));
        } else {
            wsprintfA(out, "0x%08X", (unsigned)(UINT_PTR)address);
        }
        return out;
    }

    // Log up to kMaxFrames return addresses above this call, each as module+RVA. `skip`
    // drops our own frames. Best effort: x86 release code without frame pointers can end a
    // walk early, which is exactly why a minidump is written alongside on the crash path.
    // Measured on the clean-exit path (2026-09-16), the walk reaches the CRT's exit and the
    // thread-base thunk but not acclient's own caller, so the module chain is the evidence
    // there, and the phase/state lines above it are what actually say what was in flight.
    void LogBackTrace(const char* label, ULONG skip) {
        void* frames[kMaxFrames];
        USHORT n;
        if (!g_backTrace) return;
        n = g_backTrace(skip, (ULONG)kMaxFrames, frames, nullptr);
        for (USHORT i = 0; i < n; ++i) {
            char desc[96];
            AcBridge_DiagLogf("  %s frame %u: %s", label, (unsigned)i,
                              DescribeAddress(desc, frames[i]));
        }
    }

    // Write a minidump beside the log. Returns the path, or "" when it could not be
    // written. Everything it needs (dbghelp, the directory) was resolved at Start, so this
    // touches neither the loader nor the heap.
    // Failure reasons go on "minidump error:" lines, NOT "minidump:" -- the diag reader
    // (bridge_diag.py, _MINIDUMP = ^\s*minidump: (.+)$) keys the dump path off the single
    // terminal "minidump:" line the caller logs, and would otherwise read a reason as a path.
    const char* WriteMiniDump(char* out, EXCEPTION_POINTERS* ep) {
        MINIDUMP_EXCEPTION_INFORMATION info;
        SYSTEMTIME st;
        HANDLE file;
        BOOL ok;
        DWORD err;
        // Snapshot the writer once. AcBridge_StopExitWatch clears g_miniDump on the unload
        // path, which can run while this filter is mid-flight; the retry below must not deref a
        // pointer that went null between attempts. dbghelp is left loaded, so the snapshot
        // stays callable.
        MiniDumpWriteDumpFn dump = g_miniDump;
        out[0] = 0;
        // Neither should happen once "exit watch armed" logged the writer as available; if
        // one does, name it rather than returning "(none)" with no reason.
        if (!dump) { AcBridge_DiagLog("  minidump error: writer unavailable"); return out; }
        if (!AcBridge_DiagLogDir()[0]) {
            AcBridge_DiagLog("  minidump error: no log directory");
            return out;
        }
        GetLocalTime(&st);
        wsprintfA(out, "%s\\%s%lu-%04u%02u%02u-%02u%02u%02u.dmp", AcBridge_DiagLogDir(),
                  AC_DIAG_LOG_PREFIX, (unsigned long)GetCurrentProcessId(),
                  st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        file = CreateFileA(out, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            err = GetLastError();
            AcBridge_DiagLogf("  minidump error: create failed for '%s' (err %lu)",
                              out, (unsigned long)err);
            out[0] = 0;
            return out;
        }
        info.ThreadId = GetCurrentThreadId();
        info.ExceptionPointers = ep;
        info.ClientPointers = FALSE;
        // First attempt: stacks, modules and thread state -- enough to open in a debugger and
        // see where every thread was -- plus the pages the stacks point into. #1473's dumps had
        // the faulting stack but none of the objects on it (the emitter, the corrupted list
        // node), so the dump could name the crash but not what corrupted it. Indirect memory
        // is that middle ground: measured 0.4 MB and under 100 ms against a live in-world
        // client, where private read-write memory (the whole heap) was 476 MB -- the kind of
        // write a dying 32-bit process often never finishes.
        ok = dump(GetCurrentProcess(), GetCurrentProcessId(), file,
                  (MINIDUMP_TYPE)(MiniDumpNormal | MiniDumpWithThreadInfo |
                                  MiniDumpWithUnloadedModules | MiniDumpWithHandleData |
                                  MiniDumpWithIndirectlyReferencedMemory),
                  ep ? &info : nullptr, nullptr, nullptr);
        if (!ok) {
            err = GetLastError();
            // The rich streams make dbghelp allocate and enumerate -- exactly what a corrupted
            // heap/stack (e.g. a use-after-free crash) cannot satisfy, and the mode that lost
            // us the #1473 stack. Retry the bare dump: far less work, and a plain MiniDumpNormal
            // may still land a usable faulting-thread stack.
            AcBridge_DiagLogf("  minidump error: rich write failed (err 0x%08lX); retrying minimal",
                              (unsigned long)err);
            // Only retry onto a guaranteed-empty file. If truncation fails, MiniDumpNormal would
            // write after the partial rich dump and leave a non-empty but corrupt file that looks
            // like a valid path -- so skip the retry and let the delete below fire.
            if (SetFilePointer(file, 0, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER ||
                !SetEndOfFile(file)) {
                err = GetLastError();
                AcBridge_DiagLogf("  minidump error: could not truncate before retry (err %lu)",
                                  (unsigned long)err);
            } else {
                ok = dump(GetCurrentProcess(), GetCurrentProcessId(), file,
                          MiniDumpNormal, ep ? &info : nullptr, nullptr, nullptr);
                if (!ok) {
                    err = GetLastError();
                    AcBridge_DiagLogf("  minidump error: minimal write failed (err 0x%08lX)",
                                      (unsigned long)err);
                }
            }
        }
        CloseHandle(file);
        if (!ok) { DeleteFileA(out); out[0] = 0; }
        return out;
    }

    LONG WINAPI Filter(EXCEPTION_POINTERS* ep) {
        if (InterlockedCompareExchange(&g_reported, 1, 0) == 0 && ep && ep->ExceptionRecord) {
            const EXCEPTION_RECORD* er = ep->ExceptionRecord;
            char desc[96];
            char dump[MAX_PATH];
            AcBridge_DiagLogf(AC_DIAG_EXIT_TAG "crash: unhandled exception 0x%08X at %s"
                              " (flags 0x%x, %u parameter(s))",
                              (unsigned)er->ExceptionCode,
                              DescribeAddress(desc, er->ExceptionAddress),
                              (unsigned)er->ExceptionFlags,
                              (unsigned)er->NumberParameters);
            if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
                AcBridge_DiagLogf("  access violation: %s address 0x%08X",
                                  er->ExceptionInformation[0] == 0 ? "read from"
                                  : er->ExceptionInformation[0] == 1 ? "write to"
                                                                     : "execute at",
                                  (unsigned)er->ExceptionInformation[1]);
            }
#if defined(_M_IX86)
            if (ep->ContextRecord) {
                const CONTEXT* c = ep->ContextRecord;
                AcBridge_DiagLogf("  eip 0x%08X esp 0x%08X ebp 0x%08X eax 0x%08X ebx 0x%08X"
                                  " ecx 0x%08X edx 0x%08X esi 0x%08X edi 0x%08X",
                                  (unsigned)c->Eip, (unsigned)c->Esp, (unsigned)c->Ebp,
                                  (unsigned)c->Eax, (unsigned)c->Ebx, (unsigned)c->Ecx,
                                  (unsigned)c->Edx, (unsigned)c->Esi, (unsigned)c->Edi);
            }
#endif
            AcBridge_DiagLogContext("at crash");
            // NB: this walks the FILTER's stack (the exception dispatch chain), not the
            // faulting frames -- verified live 2026-09-16. It is worth the four lines
            // because it confirms which path reached us, but the fault site is `eip`
            // above and the faulting thread's real stack is in the minidump below.
            LogBackTrace("crash dispatch", 1);
            AcBridge_DiagLogf("  minidump: %s", WriteMiniDump(dump, ep)[0] ? dump : "(none)");
            AcBridge_DiagFlushBlocking();
        }
        // Chain, so whatever the client (or WER) had installed still runs and the process
        // ends exactly as it would have without us.
        if (g_previousFilter) return g_previousFilter(ep);
        return EXCEPTION_CONTINUE_SEARCH;
    }
}

void AcBridge_StartExitWatch() {
    if (InterlockedCompareExchange(&g_installed, 1, 0) != 0) return;
    // Resolve both helpers now: the crash path must never call LoadLibrary.
    // Load dbghelp from System32 by full path. A bare LoadLibraryA("dbghelp.dll") resolves the
    // application directory first, where Turbine ships an ancient dbghelp 6.1 (2003) next to
    // acclient.exe. That build predates MiniDumpWithThreadInfo (0x1000), so it rejects our rich
    // dump with E_INVALIDARG and only the minimal fallback survives (#1490). The System32 copy
    // supports every stream we ask for. Fall back to the default search only if this fails.
    {
        wchar_t dbgpath[MAX_PATH];
        UINT n = GetSystemDirectoryW(dbgpath, MAX_PATH);
        // n is the length written (no trailing backslash); "\dbghelp.dll" adds 12 chars + NUL,
        // so the append fits when n + 12 + 1 <= MAX_PATH, i.e. n <= MAX_PATH - 13.
        if (n > 0 && n <= MAX_PATH - 13) {
            lstrcatW(dbgpath, L"\\dbghelp.dll");
            g_dbghelp = LoadLibraryW(dbgpath);
        }
    }
    if (!g_dbghelp) g_dbghelp = LoadLibraryA("dbghelp.dll");
    if (g_dbghelp) {
        g_miniDump = (MiniDumpWriteDumpFn)GetProcAddress(g_dbghelp, "MiniDumpWriteDump");
    }
    {
        const HMODULE ntdll = GetModuleHandleA("ntdll.dll");
        if (ntdll) {
            g_backTrace = (CaptureStackBackTraceFn)
                GetProcAddress(ntdll, "RtlCaptureStackBackTrace");
        }
    }
    g_previousFilter = SetUnhandledExceptionFilter(Filter);
    // Record which dbghelp we bound: the 2003-vs-modern distinction is exactly what #1490
    // turned on, so make the next crash log name it outright rather than leave it to guesswork.
    {
        char dbg[MAX_PATH];
        dbg[0] = 0;
        if (g_dbghelp) GetModuleFileNameA(g_dbghelp, dbg, MAX_PATH);
        AcBridge_DiagLogf("exit watch armed (minidump %s, backtrace %s, dbghelp %s)",
                          g_miniDump ? "available" : "UNAVAILABLE",
                          g_backTrace ? "available" : "UNAVAILABLE",
                          dbg[0] ? dbg : "(none)");
    }
}

void AcBridge_StopExitWatch() {
    if (InterlockedCompareExchange(&g_installed, 0, 1) != 1) return;
    SetUnhandledExceptionFilter(g_previousFilter);
    g_previousFilter = nullptr;
    // dbghelp stays loaded on purpose: FreeLibrary here would race a crash that is already
    // inside the filter, and one leaked module reference in a client we are ejecting from
    // costs nothing.
    g_miniDump = nullptr;
}

void AcBridge_NoteProcessExit() {
    if (InterlockedCompareExchange(&g_reported, 1, 0) != 0) return;
    AcBridge_DiagLog(AC_DIAG_EXIT_TAG "clean: DLL_PROCESS_DETACH with lpvReserved set"
                     " (the process is exiting)");
    AcBridge_DiagLogContext("at exit");
    // Under the loader lock. RtlCaptureStackBackTrace only reads this thread's own stack,
    // so it is safe here, and it is what names the acclient RVA that chose to exit.
    LogBackTrace("exit", 1);
    AcBridge_DiagFlushBlocking();
}
