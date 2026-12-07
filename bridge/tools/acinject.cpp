// acinject.cpp -- native 32-bit injector for acbridge.dll (ADR 0006 P0).
//
// Replaces the Frida injection path (bridge/tools/inject.py, eject.py) with a
// standalone, dependency-free Win32 tool that ships to end users AND de-Fridas
// the dev reload loop.
//
// Why native works where a 64-bit CreateRemoteThread would not: acclient.exe is
// 32-bit. This tool is ALSO built 32-bit, so kernel32.dll loads at the same base
// in this process and in the (WOW64) target, and the address we resolve for
// LoadLibraryW / FreeLibrary here is valid to hand to CreateRemoteThread there.
// Same-arch injection is the boring, reliable path -- a 64-bit launcher or the
// UE app just spawns this exe.
//
// Two correctness rules from ADR 0006 P0 are load-bearing here:
//   1. Write the DLL's ABSOLUTE path into the target -- it is not on the client's
//      module search path, so a bare name would fail LoadLibraryW in the target.
//   2. VERIFY the load by re-scanning the target's module list, NOT by the
//      CreateRemoteThread exit code. On WOW64 a 32-bit thread exit code is a
//      DWORD, so a returned HMODULE > 0x7FFFFFFF (or any high bit set) is fine,
//      but the classic bug is trusting a truncated/zero exit code; the module
//      list is the ground truth.
//
// Usage:
//   acinject.exe [--dll <path>] [--process acclient.exe | --pid <n>]
//   acinject.exe --eject [--module acbridge.dll] [--process acclient.exe | --pid <n>]
//
// Exit codes: 0 success, non-zero failure (with a message on stderr).

#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "rodat.h"
#include "intro_skip.h"
#include "windowed_patch.h"
#include "multi_client_patch.h"
#include "hidden_start_patch.h"

namespace {

    const wchar_t* kDefaultProcess = L"acclient.exe";
    const wchar_t* kDefaultModule = L"acbridge.dll";

    // Default DLL path relative to this exe: ..\Release\acbridge.dll (the exe
    // lands in bridge\Release next to the DLL, so ..\Release resolves to the same
    // folder -- kept explicit so it also works if the exe is copied elsewhere and
    // a --dll is not supplied).
    // Returns false on truncation (path too long for the caller's buffer).
    bool DefaultDllPath(wchar_t* out, size_t cch) {
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        // Strip the exe filename to get its directory.
        wchar_t* slash = wcsrchr(exe, L'\\');
        if (slash) *slash = 0;
        return swprintf(out, cch, L"%s\\acbridge.dll", exe) >= 0;
    }

    // Find a process by (case-insensitive) image name. Returns 0 if not found.
    // If more than one matches, returns the first and sets *multiple.
    DWORD FindPidByName(const wchar_t* name, bool* multiple) {
        if (multiple) *multiple = false;
        DWORD pid = 0;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) return 0;
        PROCESSENTRY32W pe;
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                if (_wcsicmp(pe.szExeFile, name) == 0) {
                    if (pid == 0) {
                        pid = pe.th32ProcessID;
                    } else if (multiple) {
                        *multiple = true;
                    }
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
        return pid;
    }

    // Scan the target's loaded modules for a case-insensitive basename match.
    // On success returns true and fills *base with the module's base address in
    // the target. This is both the pre-check ("already loaded?") and the
    // post-inject verification -- the module list is ground truth.
    bool FindModuleInProcess(DWORD pid, const wchar_t* moduleName, HMODULE* base) {
        bool found = false;
        // TH32CS_SNAPMODULE32 ensures we see the WOW64 (32-bit) module list even
        // if this tool were ever built 64-bit; harmless when already 32-bit.
        HANDLE snap = INVALID_HANDLE_VALUE;
        // The loader can change the module list while Toolhelp copies it.
        for (int attempt = 0; attempt < 20; ++attempt) {
            snap = CreateToolhelp32Snapshot(
                TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
            if (snap != INVALID_HANDLE_VALUE || GetLastError() != ERROR_BAD_LENGTH) break;
            Sleep(10);
        }
        if (snap == INVALID_HANDLE_VALUE) {
            fwprintf(stderr, L"module snapshot for pid %lu failed: %lu\n", pid, GetLastError());
            return false;
        }
        MODULEENTRY32W me;
        me.dwSize = sizeof(me);
        if (Module32FirstW(snap, &me)) {
            do {
                if (_wcsicmp(me.szModule, moduleName) == 0) {
                    found = true;
                    if (base) *base = me.hModule;
                    break;
                }
            } while (Module32NextW(snap, &me));
        }
        CloseHandle(snap);
        return found;
    }

    // Resolve a kernel32 export address. Valid to use in the target because
    // kernel32 is loaded at a shared base across same-arch processes.
    FARPROC Kernel32Proc(const char* name) {
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        if (!k32) return nullptr;
        return GetProcAddress(k32, name);
    }

    // Distinguishes "the remote thread never started" (its argument memory is
    // safe to free) from "it started but did not finish in time" (it may still be
    // reading its argument -- freeing that memory would be a UAF in the client).
    enum class RemoteResult { Completed, StartFailed, Timeout };

    // Run a one-arg kernel32 routine (LoadLibraryW / FreeLibrary) in the target
    // via CreateRemoteThread and wait for it. Callers verify the actual effect via
    // the module list; the exit code is deliberately never read (WOW64 HMODULE
    // truncation). The return distinguishes the two failure modes so the caller
    // can decide whether freeing the argument memory is safe.
    RemoteResult RunRemote(HANDLE proc, FARPROC routine, LPVOID arg, DWORD timeoutMs,
                           DWORD* exitCode = nullptr) {
        HANDLE thread = CreateRemoteThread(
            proc, nullptr, 0, (LPTHREAD_START_ROUTINE)routine, arg, 0, nullptr);
        if (!thread) return RemoteResult::StartFailed;
        DWORD wait = WaitForSingleObject(thread, timeoutMs);
        if (wait == WAIT_OBJECT_0 && exitCode && !GetExitCodeThread(thread, exitCode)) {
            CloseHandle(thread);
            return RemoteResult::StartFailed;
        }
        CloseHandle(thread);
        return wait == WAIT_OBJECT_0 ? RemoteResult::Completed : RemoteResult::Timeout;
    }

    enum class ExportResult { Completed, Missing, Failed };

    enum class TargetExportResult { Found, Missing, Invalid };

    bool ReadTarget(HANDLE proc, uintptr_t address, void* destination, SIZE_T size) {
        SIZE_T read = 0;
        return ReadProcessMemory(proc, reinterpret_cast<LPCVOID>(address),
                                 destination, size, &read) && read == size;
    }

    TargetExportResult ResolveTargetExport(HANDLE proc, HMODULE remoteBase,
                                           const char* exportName, FARPROC* result) {
        const uintptr_t base = reinterpret_cast<uintptr_t>(remoteBase);
        IMAGE_DOS_HEADER dos{};
        if (!ReadTarget(proc, base, &dos, sizeof(dos)) ||
                dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0)
            return TargetExportResult::Invalid;

        IMAGE_NT_HEADERS32 nt{};
        if (!ReadTarget(proc, base + static_cast<DWORD>(dos.e_lfanew),
                        &nt, sizeof(nt)) || nt.Signature != IMAGE_NT_SIGNATURE ||
                nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC)
            return TargetExportResult::Invalid;
        const IMAGE_DATA_DIRECTORY& directory =
            nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
        if (!directory.VirtualAddress || directory.Size < sizeof(IMAGE_EXPORT_DIRECTORY))
            return TargetExportResult::Missing;

        IMAGE_EXPORT_DIRECTORY exports{};
        if (!ReadTarget(proc, base + directory.VirtualAddress,
                        &exports, sizeof(exports)) ||
                exports.NumberOfNames > 65536 || !exports.AddressOfNames ||
                !exports.AddressOfNameOrdinals || !exports.AddressOfFunctions)
            return TargetExportResult::Invalid;

        for (DWORD index = 0; index < exports.NumberOfNames; ++index) {
            DWORD nameRva = 0;
            if (!ReadTarget(proc, base + exports.AddressOfNames + index * sizeof(DWORD),
                            &nameRva, sizeof(nameRva)))
                return TargetExportResult::Invalid;
            char name[256]{};
            if (!nameRva || !ReadTarget(proc, base + nameRva, name, sizeof(name)))
                return TargetExportResult::Invalid;
            name[sizeof(name) - 1] = 0;
            if (strcmp(name, exportName) != 0) continue;

            WORD ordinal = 0;
            if (!ReadTarget(proc, base + exports.AddressOfNameOrdinals +
                            index * sizeof(WORD), &ordinal, sizeof(ordinal)) ||
                    ordinal >= exports.NumberOfFunctions)
                return TargetExportResult::Invalid;
            DWORD functionRva = 0;
            if (!ReadTarget(proc, base + exports.AddressOfFunctions +
                            ordinal * sizeof(DWORD), &functionRva, sizeof(functionRva)) ||
                    !functionRva)
                return TargetExportResult::Invalid;
            if (functionRva >= directory.VirtualAddress &&
                    functionRva < directory.VirtualAddress + directory.Size)
                return TargetExportResult::Invalid; // forwarded export is not executable here
            *result = reinterpret_cast<FARPROC>(base + functionRva);
            return TargetExportResult::Found;
        }
        return TargetExportResult::Missing;
    }

    ExportResult CallRemoteExportSync(HANDLE proc, DWORD pid,
                                      const wchar_t* baseName, const char* exportName,
                                      DWORD* exitCode) {
        HMODULE remoteBase = nullptr;
        if (!FindModuleInProcess(pid, baseName, &remoteBase)) return ExportResult::Failed;
        FARPROC remoteProc = nullptr;
        const TargetExportResult resolved = ResolveTargetExport(
            proc, remoteBase, exportName, &remoteProc);
        if (resolved == TargetExportResult::Missing) return ExportResult::Missing;
        if (resolved != TargetExportResult::Found) return ExportResult::Failed;
        return RunRemote(proc, remoteProc, nullptr, 30000, exitCode) == RemoteResult::Completed
            ? ExportResult::Completed : ExportResult::Failed;
    }

    // #1414: after a refused unload preparation, read the bridge's exported refusal
    // reason (bridge/src/unload_diag.h: a fixed 256-byte ASCII buffer the DLL fills
    // with the FIRST gate that declined). Data export, so it resolves through the same
    // export-table walk as the entry point and is read with ReadProcessMemory. Returns
    // false when the loaded bridge predates the export or recorded nothing.
    bool ReadUnloadRefusalReason(HANDLE proc, DWORD pid, const wchar_t* baseName,
                                 char* out, size_t cch) {
        if (!out || cch == 0) return false;
        out[0] = 0;
        HMODULE remoteBase = nullptr;
        if (!FindModuleInProcess(pid, baseName, &remoteBase)) return false;
        FARPROC remoteText = nullptr;
        if (ResolveTargetExport(proc, remoteBase, "AcBridge_UnloadRefusalText",
                                &remoteText) != TargetExportResult::Found)
            return false;
        if (!ReadTarget(proc, reinterpret_cast<uintptr_t>(remoteText), out, cch)) {
            out[0] = 0;
            return false;
        }
        out[cch - 1] = 0;
        // Keep it printable: the buffer is bridge-written ASCII, but never trust it blindly.
        for (size_t i = 0; out[i]; ++i) {
            const unsigned char c = static_cast<unsigned char>(out[i]);
            if (c < 0x20 || c > 0x7e) out[i] = '?';
        }
        return out[0] != 0;
    }

    // Resolve an export's address IN THE TARGET and run it as a remote thread.
    // Used to call Decal's `DecalStartup` after injecting its Inject.dll (a bare
    // LoadLibrary runs DllMain but NOT DecalStartup, which is what actually boots
    // the plugin container + hooks). Same-arch, so the export's RVA is identical in
    // this process and the target: map the DLL here WITHOUT running its DllMain
    // (DONT_RESOLVE_DLL_REFERENCES), read the RVA, add the target's module base.
    // arg is null (DecalStartup takes none); a Timeout is not fatal -- Decal may
    // still be initializing on its own threads.
    int CallRemoteExport(HANDLE proc, DWORD pid, const wchar_t* absPath,
                         const wchar_t* baseName, const char* exportName) {
        HMODULE remoteBase = nullptr;
        if (!FindModuleInProcess(pid, baseName, &remoteBase)) {
            fwprintf(stderr, L"cannot find %s in target to call %hs\n", baseName, exportName);
            return 1;
        }
        HMODULE local = LoadLibraryExW(absPath, nullptr, DONT_RESOLVE_DLL_REFERENCES);
        if (!local) {
            fwprintf(stderr, L"local map of %s failed: %lu\n", absPath, GetLastError());
            return 1;
        }
        FARPROC localProc = GetProcAddress(local, exportName);
        uintptr_t rva = localProc ? (uintptr_t)localProc - (uintptr_t)local : 0;
        FreeLibrary(local);
        if (!localProc) {
            fwprintf(stderr, L"export not found: %hs\n", exportName);
            return 1;
        }
        FARPROC remoteProc = (FARPROC)((uintptr_t)remoteBase + rva);
        RemoteResult r = RunRemote(proc, remoteProc, nullptr, 30000);
        if (r == RemoteResult::StartFailed) {
            fwprintf(stderr, L"remote call %hs failed to start: %lu\n",
                     exportName, GetLastError());
            return 1;
        }
        wprintf(L"called %hs in target (%s)\n", exportName,
                r == RemoteResult::Completed ? L"returned" : L"still initializing");
        return 0;
    }

    int DoInject(DWORD pid, const wchar_t* dllPath, const char* callExport) {
        // Absolute path (rule 1): a bare/relative name is not on the client's
        // search path and would fail LoadLibraryW inside the target.
        wchar_t absPath[MAX_PATH];
        if (GetFullPathNameW(dllPath, MAX_PATH, absPath, nullptr) == 0) {
            fwprintf(stderr, L"cannot resolve DLL path: %s\n", dllPath);
            return 1;
        }
        if (GetFileAttributesW(absPath) == INVALID_FILE_ATTRIBUTES) {
            fwprintf(stderr, L"DLL not found: %s\n"
                     L"build it: msbuild bridge\\acbridge.vcxproj "
                     L"/p:Configuration=Release /p:Platform=Win32\n", absPath);
            return 1;
        }

        // Derive the basename for the load pre-check / verification.
        const wchar_t* slash = wcsrchr(absPath, L'\\');
        const wchar_t* baseName = slash ? slash + 1 : absPath;

        HANDLE proc = OpenProcess(
            PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
            PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ,
            FALSE, pid);
        if (!proc) {
            fwprintf(stderr, L"OpenProcess(%lu) failed: %lu "
                     L"(run elevated?)\n", pid, GetLastError());
            return 1;
        }

        int rc = 1;
        LPVOID remoteMem = nullptr;
        HMODULE existing = nullptr;
        if (FindModuleInProcess(pid, baseName, &existing)) {
            // Idempotent: LoadLibraryW again would only bump the refcount. Report and
            // stop so we do not leave an extra ref the eject loop must clear. Do NOT
            // re-invoke callExport: if the module is already loaded its init export
            // (e.g. Decal's DecalStartup) has already run, and running it twice can
            // re-init hooks / the plugin container and destabilize the client.
            wprintf(L"already loaded: %s @ 0x%p (pid %lu)%s\n", baseName, existing, pid,
                    callExport ? L" -- NOT re-invoking the requested export" : L"");
            rc = 0;
            goto cleanup;
        }

        {
            size_t bytes = (wcslen(absPath) + 1) * sizeof(wchar_t);
            remoteMem = VirtualAllocEx(proc, nullptr, bytes,
                                       MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            if (!remoteMem) {
                fwprintf(stderr, L"VirtualAllocEx failed: %lu\n", GetLastError());
                goto cleanup;
            }
            SIZE_T written = 0;
            if (!WriteProcessMemory(proc, remoteMem, absPath, bytes, &written) ||
                written != bytes) {
                fwprintf(stderr, L"WriteProcessMemory failed: %lu\n",
                         GetLastError());
                goto cleanup;
            }

            FARPROC loadLib = Kernel32Proc("LoadLibraryW");
            if (!loadLib) {
                fwprintf(stderr, L"cannot resolve LoadLibraryW\n");
                goto cleanup;
            }
            RemoteResult r = RunRemote(proc, loadLib, remoteMem, 15000);
            if (r != RemoteResult::Completed) {
                if (r == RemoteResult::Timeout) {
                    fwprintf(stderr, L"remote LoadLibraryW did not finish within 15000 ms; "
                             L"the DLL may still finish loading (not a confirmed load failure)\n");
                } else {
                    fwprintf(stderr, L"could not start remote LoadLibraryW: %lu\n", GetLastError());
                }
                if (r == RemoteResult::Timeout) {
                    // The loader thread may still be reading the path argument.
                    // Freeing it now would be a use-after-free in the client --
                    // and never destabilizing the client is the hard invariant.
                    // Deliberately leak this one page (a stuck loader thread means
                    // the target is already in trouble) by clearing the pointer so
                    // cleanup skips the VirtualFreeEx.
                    remoteMem = nullptr;
                }
                goto cleanup;
            }
        }

        // Rule 2: verify by re-scanning modules, NOT by the thread exit code.
        {
            HMODULE loaded = nullptr;
            if (FindModuleInProcess(pid, baseName, &loaded)) {
                wprintf(L"injected: %s @ 0x%p (pid %lu)\n",
                        baseName, loaded, pid);
                rc = 0;
            } else {
                fwprintf(stderr, L"injection failed: %s not present in target "
                         L"after LoadLibraryW (bad path, or DllMain rejected "
                         L"the load)\n", baseName);
            }
        }

        // Optionally boot the just-injected DLL via an exported entry (DecalStartup).
        // Reached only by fall-through from a successful fresh load -- the already
        // -loaded branch skips this (goto cleanup) so we never re-invoke the export.
        if (rc == 0 && callExport) {
            rc = CallRemoteExport(proc, pid, absPath, baseName, callExport);
        }

    cleanup:
        if (remoteMem) VirtualFreeEx(proc, remoteMem, 0, MEM_RELEASE);
        CloseHandle(proc);
        return rc;
    }

    // Launch a process SUSPENDED, inject (+ optionally boot via DecalStartup) BEFORE
    // it runs a single instruction, then resume. This is required for Decal: injecting
    // at the login screen boots only Decal's NATIVE core (the switchbar renders) but
    // misses the managed plugin layer -- no CLR, no Virindi/VTank -- because Decal
    // wires that up during the client's early startup, which has already passed. A
    // suspended child has a valid pid, so we reuse DoInject unchanged; the remote
    // LoadLibrary/DecalStartup threads run while the primary stays frozen. Mirrors
    // ThwargLauncher's injector.dll!LaunchInjected(cmdline, cwd, dll, "DecalStartup").
    int DoLaunch(const wchar_t* cmdLine, const wchar_t* cwd,
                 const wchar_t* dllPath, const char* callExport,
                 bool allowWritableDats) {
        // A Decal launch must open the dats READ-ONLY (-rodat on): acclient's writable
        // handle otherwise collides with Decal's decaldat.dll read-write open and
        // Decal's cDatLibrary::load throws. Normalize the caller's command line here --
        // the final Decal-enabled spawn boundary -- so a caller passing -rodat off
        // (e.g. ThwargLauncher's default) cannot reintroduce the crash.
        // --allow-writable-dats opts out for a server that needs client DAT patching.
        std::wstring launched(cmdLine);
        const AcSuspendedLaunchPatches patches =
            AcPlanSuspendedLaunchPatches(IsDecalLaunch(dllPath, callExport), allowWritableDats);
        if (patches.bAllowMultipleClients && patches.bShareDats) {
            std::wstring fixed = ForceRodatOn(launched);
            if (fixed != launched) {
                wprintf(L"  Decal launch: forcing -rodat on so the dats stay read-only "
                        L"(override with --allow-writable-dats)\n");
                launched.swap(fixed);
            }
        }
        // CreateProcessW may write to the command-line buffer, so give it a mutable copy.
        // Guard on length explicitly: swprintf returns -1 only on encoding error, NOT on
        // truncation, so an over-long cmdline would otherwise be silently cut (launching
        // the client with missing trailing args, e.g. -user <char>).
        wchar_t cmd[2048];
        if (launched.size() >= 2048) {
            fwprintf(stderr, L"command line too long (>= 2048 chars)\n");
            return 1;
        }
        swprintf(cmd, 2048, L"%s", launched.c_str());
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        ZeroMemory(&si, sizeof(si));
        si.cb = sizeof(si);
        ZeroMemory(&pi, sizeof(pi));
        // Detach and break out of any job object so the client OUTLIVES this
        // launcher -- otherwise a killed/timed-out launcher (whose job has
        // kill-on-close) takes the client down with it. Fall back without breakaway
        // if the job forbids it (then the client shares the launcher's lifetime).
        DWORD flags = CREATE_SUSPENDED | DETACHED_PROCESS | CREATE_BREAKAWAY_FROM_JOB;
        if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, flags,
                            nullptr, cwd, &si, &pi)) {
            flags = CREATE_SUSPENDED | DETACHED_PROCESS;
            if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, flags,
                                nullptr, cwd, &si, &pi)) {
                fwprintf(stderr, L"CreateProcess failed: %lu\n", GetLastError());
                return 1;
            }
        }
        wprintf(L"launched suspended pid %lu; injecting before resume...\n",
                pi.dwProcessId);
        int rc = DoInject(pi.dwProcessId, dllPath, callExport);
        // Skip the retail intro movies. The client is still SUSPENDED, so this lands
        // before gmIntroUI's constructor reads the branch. After DoInject, so a Decal
        // launch that already applied its own SplashDisable is reported as "already"
        // rather than raced. Fails open: never a reason to abandon the launch.
        AcIntroSkipOutcome intro = AcSkipIntroMovies(pi.hProcess);
        wprintf(L"  intro movies: %hs\n", intro.detail);
        // Keep the device windowed whatever the player's FullScreen= preference says: a
        // fullscreen-exclusive client cannot run hidden (#1937). Same timing and fail-open
        // policy as the intro skip.
        AcWindowedOutcome windowed = AcForceWindowed(pi.hProcess);
        wprintf(L"  display mode: %hs\n", windowed.detail);
        // Match the plain dev launch and MattekarHost for Decal (#5066). Generic
        // injection still only adjusts the DAT opens, as before.
        AcDatSharingOutcome dats{};
        bool bUnsafePatch = false;
        if (patches.bAllowMultipleClients) {
            const AcMultiClientOutcome multi = AcAllowMultipleClients(pi.hProcess, patches.bShareDats);
            wprintf(L"  single-instance check: %hs\n", multi.running_check.detail);
            wprintf(L"  unique client port: %hs\n", multi.unique_port.detail);
            wprintf(L"  cookie confirmation: %hs\n", multi.cookie_confirmation.detail);
            dats = multi.dats;
            bUnsafePatch = multi.Unsafe();
        } else if (patches.bShareDats) {
            dats = AcShareDats(pi.hProcess);
            bUnsafePatch = dats.Unsafe();
        }
        if (patches.bAllowMultipleClients || patches.bShareDats) {
            wprintf(L"  DAT files: %hs, %hs\n", dats.access.detail, dats.share.detail);
        }
        if (bUnsafePatch) {
            // A partial patch makes it unsafe to start the suspended primary thread.
            // As with a failed resume below, this child has had no game session.
            fwprintf(stderr, L"a startup patch could not be put back -- terminating the "
                     L"never-started client (pid %lu)\n", pi.dwProcessId);
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 5000);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return 1;
        }
        // A client that inherits AC_BRIDGE_HIDE=1 from us is going to be hidden by the
        // bridge, so it must not show its window before the bridge can (#1939). The same
        // test the bridge applies (window_hide.cpp HideRequested).
        char hide[8] = {};
        if (GetEnvironmentVariableA("AC_BRIDGE_HIDE", hide, sizeof(hide)) == 1 &&
            hide[0] == '1') {
            AcHiddenStartOutcome hiddenStart = AcStartHidden(pi.hProcess);
            wprintf(L"  startup window: %hs\n", hiddenStart.start);
            wprintf(L"  presentation style: %hs\n", hiddenStart.style);
        }
        // Resume regardless of injection result: a RUNNING client (even Decal-less)
        // is recoverable via graceful close, but a process left suspended wedges and
        // pins the dats against the next launch (the hard invariant: never wedge the
        // client). A failed resume is that wedge case, so end the child rather than
        // leave it frozen -- it never executed an instruction, so it holds no session
        // and there is no account to lock. Do NOT print PID= on this path: a caller
        // that parsed one would go on waiting for a client that can never run.
        if (ResumeThread(pi.hThread) == (DWORD)-1) {
            fwprintf(stderr, L"ResumeThread failed: %lu -- terminating the never-started "
                     L"client (pid %lu)\n", GetLastError(), pi.dwProcessId);
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 5000);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return 1;
        }
        if (rc != 0)
            fwprintf(stderr, L"injection failed; resumed the client anyway\n");
        wprintf(L"PID=%lu\n", pi.dwProcessId);  // parsed by the launcher script
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return rc;
    }

    int DoEject(DWORD pid, const wchar_t* moduleName) {
        HANDLE proc = OpenProcess(
            PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
            PROCESS_VM_OPERATION | PROCESS_VM_READ,
            FALSE, pid);
        if (!proc) {
            fwprintf(stderr, L"OpenProcess(%lu) failed: %lu\n",
                     pid, GetLastError());
            return 1;
        }

        DWORD prepared = 0;
        const ExportResult prepare = CallRemoteExportSync(
            proc, pid, moduleName, "AcBridge_PrepareForUnload", &prepared);
        if (prepare == ExportResult::Failed ||
                (prepare == ExportResult::Completed && prepared == 0)) {
            // Name the gate that declined (#1414). A bridge built before the reason
            // export exists reports "(no reason recorded ...)" rather than nothing.
            fwprintf(stderr, L"bridge unload preparation failed; leaving %s loaded\n",
                     moduleName);
            if (prepare == ExportResult::Failed) {
                // The remote preparation thread may still be RUNNING (30 s timeout) and
                // writing the reason buffer; a read now could be partial or stale, so
                // report it as unavailable rather than print a half-written line.
                fwprintf(stderr, L"  remote AcBridge_PrepareForUnload did not complete "
                         L"(thread start failure, or no return within 30 s)\n"
                         L"  reason: (unavailable until the remote call returns)\n");
            } else {
                char reason[256];
                const bool haveReason = ReadUnloadRefusalReason(
                    proc, pid, moduleName, reason, sizeof(reason));
                fwprintf(stderr, L"  reason: %hs\n",
                         haveReason ? reason
                                    : "(no reason recorded -- bridge predates the "
                                      "AcBridge_UnloadRefusalText export, or the "
                                      "declining gate did not tag itself)");
            }
            CloseHandle(proc);
            return 1;
        }
        if (prepare == ExportResult::Missing) {
            fwprintf(stderr, L"%s has no AcBridge_PrepareForUnload export; "
                     L"refusing unsafe direct FreeLibrary\n", moduleName);
            CloseHandle(proc);
            return 1;
        }
        wprintf(L"prepared %s for unload outside DllMain\n", moduleName);

        FARPROC freeLib = Kernel32Proc("FreeLibrary");
        if (!freeLib) {
            fwprintf(stderr, L"cannot resolve FreeLibrary\n");
            CloseHandle(proc);
            return 1;
        }

        // Injection normally owns one ref, so one prepared FreeLibrary unloads.
        // Loop (bounded) also handles accidental duplicate injection; re-scan
        // each pass and stop as soon as the module is gone.
        int freed = 0;
        HMODULE base = nullptr;
        for (int i = 0; i < 8; ++i) {
            if (!FindModuleInProcess(pid, moduleName, &base)) break;
            if (RunRemote(proc, freeLib, base, 15000) != RemoteResult::Completed) {
                fwprintf(stderr, L"remote FreeLibrary did not complete: %lu\n",
                         GetLastError());
                break;
            }
            ++freed;
        }
        CloseHandle(proc);

        bool gone = !FindModuleInProcess(pid, moduleName, nullptr);
        if (gone) {
            wprintf(L"ejected: %s unloaded (%d FreeLibrary call(s), pid %lu)\n",
                    moduleName, freed, pid);
            return 0;
        }
        fwprintf(stderr, L"WARNING: %s still loaded after %d FreeLibrary "
                 L"call(s)\n", moduleName, freed);
        return 1;
    }

    void Usage() {
        fwprintf(stderr,
            L"acinject -- native injector for acbridge.dll (ADR 0006)\n"
            L"usage:\n"
            L"  acinject [--dll <path>] [--call <export>] [--process <name> | --pid <n>]\n"
            L"  acinject --launch \"<cmdline>\" [--cwd <dir>] [--dll <path>] [--call <export>]\n"
            L"  acinject --eject [--module <name>] [--process <name> | --pid <n>]\n"
            L"defaults: --dll <exedir>\\acbridge.dll  --process acclient.exe"
            L"  --module acbridge.dll\n"
            L"--call  runs an export in the target after loading the DLL (e.g. DecalStartup).\n"
            L"--launch creates the process SUSPENDED, injects before it runs, then resumes\n"
            L"       (required for Decal -- late injection misses the managed plugin layer):\n"
            L"       acinject --launch \"\\\"...\\acclient.exe\\\" -a ...\" --cwd \"C:\\Turbine\\...\"\n"
            L"                --dll \"...\\Decal 3.0\\Inject.dll\" --call DecalStartup\n"
            L"--allow-writable-dats  do NOT force -rodat on for a Decal launch. A Decal\n"
            L"       launch normally rewrites the command line to -rodat on so acclient\n"
            L"       opens the .dat files read-only (otherwise its writable handle\n"
            L"       collides with Decal's and Decal's cDatLibrary::load throws). Pass\n"
            L"       this only for a server that needs client DAT patching.\n");
    }

} // namespace

int wmain(int argc, wchar_t** argv) {
    bool eject = false;
    const wchar_t* dllPath = nullptr;
    const wchar_t* processName = kDefaultProcess;
    const wchar_t* moduleName = kDefaultModule;
    const char* callExport = nullptr;
    static char callBuf[128];
    const wchar_t* launchCmd = nullptr;
    const wchar_t* cwd = nullptr;
    DWORD pid = 0;
    bool allowWritableDats = false;

    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], L"--eject") == 0) {
            eject = true;
        } else if (_wcsicmp(argv[i], L"--allow-writable-dats") == 0) {
            // Opt out of forcing -rodat on for a Decal launch. Only for a server
            // that genuinely needs client DAT patching -- it lets Decal and acclient
            // both hold writable DAT handles, which is what breaks Decal's dat load.
            allowWritableDats = true;
        } else if (_wcsicmp(argv[i], L"--call") == 0 && i + 1 < argc) {
            // Export to invoke in the target after injecting (e.g. DecalStartup).
            // Export names are ASCII; narrow-copy from the wide argv.
            const wchar_t* w = argv[++i];
            size_t j = 0;
            for (; w[j] && j < sizeof(callBuf) - 1; ++j) callBuf[j] = (char)w[j];
            callBuf[j] = 0;
            callExport = callBuf;
        } else if (_wcsicmp(argv[i], L"--dll") == 0 && i + 1 < argc) {
            dllPath = argv[++i];
        } else if (_wcsicmp(argv[i], L"--process") == 0 && i + 1 < argc) {
            processName = argv[++i];
        } else if (_wcsicmp(argv[i], L"--module") == 0 && i + 1 < argc) {
            moduleName = argv[++i];
        } else if (_wcsicmp(argv[i], L"--launch") == 0 && i + 1 < argc) {
            launchCmd = argv[++i];   // full command line to CreateProcess (quoted exe)
        } else if (_wcsicmp(argv[i], L"--cwd") == 0 && i + 1 < argc) {
            cwd = argv[++i];         // working directory for the launched process
        } else if (_wcsicmp(argv[i], L"--pid") == 0 && i + 1 < argc) {
            // Parse strictly: a non-numeric --pid must error, not silently fall
            // back to name-based lookup (pid 0 is also not a valid target).
            wchar_t* end = nullptr;
            unsigned long parsed = wcstoul(argv[++i], &end, 10);
            if (end == argv[i] || *end != L'\0' || parsed == 0) {
                fwprintf(stderr, L"invalid --pid: %s\n", argv[i]);
                return 2;
            }
            pid = (DWORD)parsed;
        } else if (_wcsicmp(argv[i], L"--help") == 0 ||
                   _wcsicmp(argv[i], L"-h") == 0) {
            Usage();
            return 0;
        } else {
            fwprintf(stderr, L"unknown argument: %s\n", argv[i]);
            Usage();
            return 2;
        }
    }

    // Launch mode: we create the (suspended) process ourselves, so there is no
    // existing pid to resolve. Pass --dll <Inject.dll> --call DecalStartup to bring
    // up Decal at process creation (the only timing that loads the managed plugins).
    if (launchCmd) {
        wchar_t launchDll[MAX_PATH];
        if (!dllPath) {
            if (!DefaultDllPath(launchDll, MAX_PATH)) {
                fwprintf(stderr, L"default DLL path too long; pass --dll explicitly\n");
                return 1;
            }
            dllPath = launchDll;
        }
        return DoLaunch(launchCmd, cwd, dllPath, callExport, allowWritableDats);
    }

    // Resolve the target: explicit --pid wins, else find by image name.
    if (pid == 0) {
        bool multiple = false;
        pid = FindPidByName(processName, &multiple);
        if (pid == 0) {
            fwprintf(stderr, L"process '%s' not running "
                     L"(launch the client first)\n", processName);
            return 1;
        }
        if (multiple) {
            fwprintf(stderr, L"WARNING: multiple '%s' running; using pid %lu. "
                     L"Pass --pid to disambiguate.\n", processName, pid);
        }
    }

    if (eject) {
        return DoEject(pid, moduleName);
    }

    wchar_t defaultDll[MAX_PATH];
    if (!dllPath) {
        if (!DefaultDllPath(defaultDll, MAX_PATH)) {
            fwprintf(stderr, L"default DLL path too long; pass --dll explicitly\n");
            return 1;
        }
        dllPath = defaultDll;
    }
    return DoInject(pid, dllPath, callExport);
}
