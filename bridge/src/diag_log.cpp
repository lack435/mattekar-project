// diag_log.cpp -- see diag_log.h.
#include "diag_log.h"

#include <stdarg.h>
#include <stdint.h>
#include <string.h>

#include "ac_bridge_protocol.h"
#include "diag_ring.h"

namespace {
    AcDiagRing g_ring;                       // zero-initialized; usable before Start
    HANDLE     g_file = INVALID_HANDLE_VALUE;
    HANDLE     g_thread = nullptr;
    HANDLE     g_stopEvent = nullptr;
    volatile LONG g_started = 0;
    volatile LONG g_draining = 0;            // 0/1: someone is inside Drain()
    volatile LONG g_mirrorToDebugger = 0;    // AC_BRIDGE_DIAG_DEBUGSTRING=1 (see AcBridge_DiagLog)
    LONG       g_cursor = 0;                 // last sequence written to the file
    char       g_dir[MAX_PATH] = {0};
    char       g_path[MAX_PATH] = {0};

    // How often the drain thread empties the ring. Four times a second keeps the file
    // within a quarter second of live without making the thread a cost.
    const DWORD kDrainPeriodMs = 250;
    // A heartbeat line at most this often, so the log's tail always says how recently the
    // client loop was alive even when nothing changed.
    const DWORD kHeartbeatMs = 5000;

    // ---- rolling context (see diag_log.h) ----
    // Plain fixed buffers rather than a lock: every writer is the client's own single
    // thread or the exit path, the values are advisory, and a lock is exactly what must
    // not exist on a path an exception filter runs.
    char     g_phase[AC_DIAG_TEXT_MAX] = {0};
    DWORD    g_phaseTick = 0;
    uint64_t g_lastFrameIndex = 0;
    LONG     g_lastInWorld = -1;
    LONG     g_lastRenderMode = -1;
    uint32_t g_lastCell = 0;
    float    g_lastOrigin[3] = {0.0f, 0.0f, 0.0f};
    DWORD    g_lastFrameTick = 0;
    DWORD    g_lastHeartbeatTick = 0;

    void RingWrite(const char* text) {
        AcDiag_RingWrite(&g_ring, GetTickCount(), GetCurrentThreadId(), text);
    }

    // Append one already-formatted body line to the open file. Callers batch.
    void AppendBytes(const char* bytes, DWORD count) {
        DWORD wrote = 0;
        if (g_file == INVALID_HANDLE_VALUE || count == 0) return;
        WriteFile(g_file, bytes, count, &wrote, nullptr);
    }

    // Drain every pending record into the file. Serialized with a flag rather than a real
    // lock: the blocking flush can run while the drain thread has been TERMINATED holding
    // it (that is what ExitProcess does to every other thread), and a deadlock there would
    // hang the client's own exit.
    //
    // So a caller that cannot claim the flag after a bounded spin proceeds ANYWAY, but on
    // a strictly separate path: it drains from a LOCAL cursor and never touches the shared
    // one or clears a flag it does not hold. Without that separation an unowned drain
    // would advance g_cursor under the owner and then release its flag, which can drop or
    // reorder records -- the opposite of what a forensic log is for. The cost of the
    // separate path is that its lines may repeat what the owner also writes, and it says
    // so in the file.
    void Drain(bool patient) {
        char batch[4096];
        DWORD used = 0;
        AcDiagRecord rec;
        LONG lost = 0;
        LONG localCursor = 0;
        LONG* cursor;
        bool owned;
        int spins = patient ? 1000 : 50;
        while ((owned = (InterlockedCompareExchange(&g_draining, 1, 0) == 0)) == false &&
               spins-- > 0) {
            Sleep(0);
        }
        if (g_file == INVALID_HANDLE_VALUE) {
            if (owned) InterlockedExchange(&g_draining, 0);
            return;
        }
        if (owned) {
            cursor = &g_cursor;
        } else {
            localCursor = InterlockedCompareExchange(&g_cursor, 0, 0);
            cursor = &localCursor;
            const char kNote[] = "0 0 DIAG contended flush: the lines below may repeat\r\n";
            AppendBytes(kNote, (DWORD)(sizeof(kNote) - 1));
        }
        while (AcDiag_RingDrain(&g_ring, cursor, &rec, &lost)) {
            char line[AC_DIAG_TEXT_MAX + 64];
            int n;
            if (lost > 0) {
                char note[128];
                int m = wsprintfA(note, "%lu 0 DIAG %ld log record(s) lost (ring overrun)\r\n",
                                  (unsigned long)rec.tick, (long)lost);
                if (m > 0 && used + (DWORD)m < sizeof(batch)) {
                    memcpy(batch + used, note, (size_t)m);
                    used += (DWORD)m;
                }
            }
            n = wsprintfA(line, "%lu %lu %s\r\n", (unsigned long)rec.tick,
                          (unsigned long)rec.tid, rec.text);
            if (n <= 0) continue;
            if (used + (DWORD)n >= sizeof(batch)) { AppendBytes(batch, used); used = 0; }
            memcpy(batch + used, line, (size_t)n);
            used += (DWORD)n;
        }
        AppendBytes(batch, used);
        FlushFileBuffers(g_file);
        if (owned) InterlockedExchange(&g_draining, 0);
    }

    // The worker's lifecycle, as a state a stop request can be WITHDRAWN from. The event
    // is only a wakeup; this is the decision. A worker that latched "stop" before its
    // drain and acted on it afterwards would exit even though a refused unload had since
    // asked it to carry on -- leaving nothing draining, which is exactly the state an
    // outside kill loses everything from.
    enum { DRAIN_RUNNING = 0, DRAIN_STOPPING = 1, DRAIN_STOPPED = 2 };
    volatile LONG g_drainState = DRAIN_STOPPED;

    DWORD WINAPI DrainThread(LPVOID) {
        for (;;) {
            WaitForSingleObject(g_stopEvent, kDrainPeriodMs);
            Drain(true);
            // Commit to exiting only if the request still stands. Resume withdraws it with
            // the opposite compare-exchange, so exactly one of the two wins and neither can
            // act on a decision the other has already reversed.
            if (InterlockedCompareExchange(&g_drainState, DRAIN_STOPPED, DRAIN_STOPPING)
                    == DRAIN_STOPPING) {
                return 0;
            }
        }
    }

    // "<profile>\.mattekar\logs", created if needed. False when the profile is unknown.
    bool ResolveLogDir() {
        char profile[MAX_PATH];
        const DWORD n = GetEnvironmentVariableA("USERPROFILE", profile, MAX_PATH);
        if (n == 0 || n >= MAX_PATH) return false;
        if (wsprintfA(g_dir, "%s%s", profile, AC_DIAG_LOG_DIR) <= 0) return false;
        // Create both levels; an existing directory is success.
        {
            char parent[MAX_PATH];
            wsprintfA(parent, "%s\\.mattekar", profile);
            CreateDirectoryA(parent, nullptr);
        }
        if (!CreateDirectoryA(g_dir, nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
            g_dir[0] = 0;
            return false;
        }
        return true;
    }

    // Delete all but the newest AC_DIAG_LOG_KEEP-1 logs, so a machine that has run the
    // client for months is not carrying every launch it ever made.
    void PruneOldLogs() {
        struct Entry { FILETIME stamp; char name[MAX_PATH]; };
        Entry entries[128];
        int count = 0;
        char pattern[MAX_PATH];
        WIN32_FIND_DATAA fd;
        HANDLE find;
        if (!g_dir[0]) return;
        wsprintfA(pattern, "%s\\%s*%s", g_dir, AC_DIAG_LOG_PREFIX, AC_DIAG_LOG_EXT);
        find = FindFirstFileA(pattern, &fd);
        if (find == INVALID_HANDLE_VALUE) return;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (count >= (int)(sizeof(entries) / sizeof(entries[0]))) break;
            entries[count].stamp = fd.ftLastWriteTime;
            lstrcpynA(entries[count].name, fd.cFileName, MAX_PATH);
            ++count;
        } while (FindNextFileA(find, &fd));
        FindClose(find);
        if (count <= AC_DIAG_LOG_KEEP - 1) return;
        // Insertion sort, newest first. `count` is bounded at 128, so this is trivial.
        for (int i = 1; i < count; ++i) {
            Entry key = entries[i];
            int j = i - 1;
            while (j >= 0 && CompareFileTime(&entries[j].stamp, &key.stamp) < 0) {
                entries[j + 1] = entries[j];
                --j;
            }
            entries[j + 1] = key;
        }
        for (int i = AC_DIAG_LOG_KEEP - 1; i < count; ++i) {
            char victim[MAX_PATH];
            wsprintfA(victim, "%s\\%s", g_dir, entries[i].name);
            DeleteFileA(victim);
        }
    }

    void EnvLine(char* out, const char* name) {
        char value[64];
        const DWORD n = GetEnvironmentVariableA(name, value, sizeof(value));
        if (n == 0 || n >= sizeof(value)) { out[0] = 0; return; }
        wsprintfA(out, " %s=%s", name, value);
    }

    // The block at the top of every log: everything a reader needs to place the file
    // without asking the process that wrote it (it will be gone).
    void WriteHeader() {
        char block[1536];
        char exe[MAX_PATH] = {0};
        char env1[96] = {0}, env2[96] = {0}, env3[96] = {0};
        FILETIME created = {0}, ignored = {0};
        SYSTEMTIME st;
        int n;
        GetModuleFileNameA(nullptr, exe, MAX_PATH);
        // A pid is not an identity -- Windows recycles them -- so publish the writer's
        // process creation time with it. That pair is what lets a reader say "this log's
        // client is still running" without the risk of meaning some unrelated process
        // that inherited the number.
        GetProcessTimes(GetCurrentProcess(), &created, &ignored, &ignored, &ignored);
        GetLocalTime(&st);
        EnvLine(env1, "AC_BRIDGE_SIM_ONLY");
        EnvLine(env2, "AC_BRIDGE_HIDE");
        EnvLine(env3, "AC_HOST_PID");
        n = wsprintfA(block,
                      "=== acbridge diagnostic log ===\r\n"
                      "format %u\r\n"
                      "pid %lu\r\n"
                      "pid_created %lu:%lu\r\n"
                      "protocol %u\r\n"
                      "started %04u-%02u-%02uT%02u:%02u:%02u tick %lu\r\n"
                      "exe %s\r\n"
                      "env%s%s%s\r\n"
                      "===\r\n",
                      (unsigned)AC_DIAG_LOG_FORMAT,
                      (unsigned long)GetCurrentProcessId(),
                      (unsigned long)created.dwHighDateTime,
                      (unsigned long)created.dwLowDateTime,
                      (unsigned)AC_BRIDGE_PROTOCOL_VERSION,
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                      (unsigned long)GetTickCount(),
                      exe, env1, env2, env3);
        if (n > 0) AppendBytes(block, (DWORD)n);
    }
}

void AcBridge_DiagStart() {
    char name[MAX_PATH];
    SYSTEMTIME st;
    if (InterlockedCompareExchange(&g_started, 1, 0) != 0) return;
    {
        char opt[8] = {0};
        const DWORD n = GetEnvironmentVariableA("AC_BRIDGE_DIAG_DEBUGSTRING", opt, sizeof(opt));
        InterlockedExchange(&g_mirrorToDebugger, (n == 1 && opt[0] == '1') ? 1 : 0);
    }
    if (!ResolveLogDir()) {
        // No file means the ring is a dead end, so fall back to the behavior these call
        // sites had before this module existed rather than swallowing them entirely.
        InterlockedExchange(&g_mirrorToDebugger, 1);
        OutputDebugStringA("[acbridge] diag log: no USERPROFILE; file logging disabled, "
                           "falling back to OutputDebugString\n");
        return;
    }
    PruneOldLogs();
    GetLocalTime(&st);
    // One file per SESSION, never a shared one. The name is only pid plus wall-clock
    // seconds, and rebuild_bridge can eject and reinject inside one second -- appending a
    // second header and body to the first session's file. A reader scanning that file
    // would then classify a fresh silent exit using the previous session's exit record.
    // CREATE_NEW plus a suffix makes the collision impossible rather than unlikely.
    for (int attempt = 0; attempt < 16; ++attempt) {
        if (attempt == 0) {
            wsprintfA(name, "%s\\%s%lu-%04u%02u%02u-%02u%02u%02u%s", g_dir,
                      AC_DIAG_LOG_PREFIX, (unsigned long)GetCurrentProcessId(),
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                      AC_DIAG_LOG_EXT);
        } else {
            wsprintfA(name, "%s\\%s%lu-%04u%02u%02u-%02u%02u%02u-%d%s", g_dir,
                      AC_DIAG_LOG_PREFIX, (unsigned long)GetCurrentProcessId(),
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                      attempt, AC_DIAG_LOG_EXT);
        }
        lstrcpynA(g_path, name, MAX_PATH);
        // FILE_SHARE_READ|WRITE so the log is readable (and prunable) while the client runs.
        g_file = CreateFileA(g_path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (g_file != INVALID_HANDLE_VALUE) break;
        if (GetLastError() != ERROR_FILE_EXISTS) break;  // a real failure, not a collision
    }
    if (g_file == INVALID_HANDLE_VALUE) {
        g_path[0] = 0;
        InterlockedExchange(&g_mirrorToDebugger, 1);   // same fallback as above
        OutputDebugStringA("[acbridge] diag log: could not open the log file, "
                           "falling back to OutputDebugString\n");
        return;
    }
    WriteHeader();
    g_stopEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    if (g_stopEvent) {
        InterlockedExchange(&g_drainState, DRAIN_RUNNING);
        g_thread = CreateThread(nullptr, 0, DrainThread, nullptr, 0, nullptr);
    }
    if (!g_thread) {
        // The file is open but nothing will move records into it, and an outside kill runs
        // no exit path to flush them -- so the very case this exists for would leave a log
        // with nothing but a header. Same fallback as an unopenable file.
        InterlockedExchange(&g_mirrorToDebugger, 1);
        OutputDebugStringA("[acbridge] diag log: drain thread not started, "
                           "falling back to OutputDebugString\n");
    }
}

bool AcBridge_DiagQuiesce() {
    if (!g_thread) return true;
    InterlockedExchange(&g_drainState, DRAIN_STOPPING);
    if (g_stopEvent) SetEvent(g_stopEvent);
    // Fail closed on a thread that will not leave. Closing the handles and letting the
    // unload proceed would hand a still-running thread a closed file handle (which the OS
    // may have recycled to something else) and then unmap the code it is executing -- an
    // unload that takes the client down, which is the one outcome this whole change exists
    // to prevent. The drain period is 250 ms, so 5 s means something is genuinely wrong.
    if (WaitForSingleObject(g_thread, 5000) != WAIT_OBJECT_0) return false;
    CloseHandle(g_thread);
    g_thread = nullptr;
    return true;
}

void AcBridge_DiagResume() {
    if (g_file == INVALID_HANDLE_VALUE) return;
    // A TIMED-OUT Quiesce leaves the old worker in place. Clearing g_thread is not an
    // option -- we do not know it has finished with the module -- so withdraw the stop
    // request instead. Exactly one of these two compare-exchanges wins against the
    // worker's own: either it has not committed and keeps running, or it has and we reap
    // it. There is no ordering in which both act.
    if (g_thread) {
        if (InterlockedCompareExchange(&g_drainState, DRAIN_RUNNING, DRAIN_STOPPING)
                == DRAIN_STOPPING) {
            if (g_stopEvent) ResetEvent(g_stopEvent);
            AcBridge_DiagLog("diag log: drain resumed (the previous worker kept running)");
            return;
        }
        // It committed. Let it finish and reap it; a fresh worker takes over below.
        if (WaitForSingleObject(g_thread, 2000) == WAIT_OBJECT_0) {
            CloseHandle(g_thread);
            g_thread = nullptr;
        } else {
            // It committed but will not finish. We cannot reap it, and starting a second
            // worker would orphan its handle -- so take the fallback every other logging
            // failure takes rather than returning with nothing draining at all.
            AcBridge_DiagLog("diag log: the stopping worker did not finish; drain NOT resumed");
            InterlockedExchange(&g_mirrorToDebugger, 1);
            AcBridge_DiagFlushBlocking();
            return;
        }
    }
    if (!g_thread) {
        if (g_stopEvent) ResetEvent(g_stopEvent);
        else g_stopEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
        if (g_stopEvent) {
            InterlockedExchange(&g_drainState, DRAIN_RUNNING);
            g_thread = CreateThread(nullptr, 0, DrainThread, nullptr, 0, nullptr);
        }
    }
    AcBridge_DiagLog(g_thread ? "diag log: drain resumed after a refused unload"
                              : "diag log: drain could NOT be resumed after a refused unload");
    if (!g_thread) {
        // With no worker, only the exit paths' blocking flush would ever move records --
        // and an outside kill runs none of them. Fall back the way every other logging
        // failure does, so that case is not the one we go blind on.
        InterlockedExchange(&g_mirrorToDebugger, 1);
        AcBridge_DiagFlushBlocking();
    }
}

void AcBridge_DiagClose() {
    if (InterlockedCompareExchange(&g_started, 0, 1) != 1) return;
    AcBridge_DiagQuiesce();   // no-op when the caller already quiesced
    Drain(true);
    if (g_stopEvent) { CloseHandle(g_stopEvent); g_stopEvent = nullptr; }
    if (g_file != INVALID_HANDLE_VALUE) { CloseHandle(g_file); g_file = INVALID_HANDLE_VALUE; }
}

void AcBridge_DiagLog(const char* text) {
    if (!text || !text[0]) return;
    RingWrite(text);
    // The DebugView mirror is OPT-IN, and deliberately off by default. OutputDebugStringA
    // takes a machine-wide mutex and round-trips an event pair; called from HookedEndScene
    // it stalls the render thread, which this repo has already been bitten by (see the
    // warnings in sound_egress.cpp and sound_hook.cpp, where diagnostics had to be
    // throttled or removed for exactly that reason). The ring is free and the file is
    // strictly more durable, so the default path is now the one that costs nothing. Set
    // AC_BRIDGE_DIAG_DEBUGSTRING=1 in the client's environment to get the old behavior
    // back when you are actually sitting in front of a debugger.
    if (InterlockedCompareExchange(&g_mirrorToDebugger, 0, 0) != 1) return;
    OutputDebugStringA("[acbridge] ");
    OutputDebugStringA(text);
    OutputDebugStringA("\n");
}

void AcBridge_DiagLogf(const char* fmt, ...) {
    // wvsprintfA does not bound its output, and the documented safe buffer is 1024 bytes.
    char buf[1024];
    va_list args;
    if (!fmt) return;
    va_start(args, fmt);
    wvsprintfA(buf, fmt, args);
    va_end(args);
    AcBridge_DiagLog(buf);
}

const char* AcBridge_DiagFixed2(char* out, float value) {
    long scaled, whole, frac;
    if (!out) return "";
    // Round half away from zero, then split. Guards the NaN/huge cases into a marker
    // rather than letting the cast produce garbage.
    if (!(value > -1.0e9f && value < 1.0e9f)) { lstrcpynA(out, "?", 16); return out; }
    scaled = (long)(value * 100.0f + (value < 0.0f ? -0.5f : 0.5f));
    whole = scaled / 100;
    frac = scaled % 100;
    if (frac < 0) frac = -frac;
    if (scaled < 0 && whole == 0) wsprintfA(out, "-0.%02ld", frac);
    else                          wsprintfA(out, "%ld.%02ld", whole, frac);
    return out;
}

void AcBridge_DiagFlushBlocking() {
    Drain(false);
}

void AcBridge_DiagSetPhase(const char* phase) {
    if (!phase) phase = "";
    if (lstrcmpA(g_phase, phase) == 0) return;
    AcDiag_CopyText(g_phase, phase);
    g_phaseTick = GetTickCount();
    if (g_phase[0]) AcBridge_DiagLogf("phase: %s", g_phase);
}

void AcBridge_DiagNoteFrame(uint64_t frame_index, int in_world, int render_mode,
                            uint32_t cell_id, float x, float y, float z) {
    const DWORD now = GetTickCount();
    const bool worldChanged = (LONG)(in_world != 0) != g_lastInWorld;
    const bool modeChanged = (LONG)render_mode != g_lastRenderMode;
    // Only the LANDBLOCK half is a material move; the cell half changes on every indoor
    // step and would make this a per-tick log.
    const bool blockChanged = (cell_id & 0xFFFF0000u) != (g_lastCell & 0xFFFF0000u);
    const bool heartbeat = (now - g_lastHeartbeatTick) >= kHeartbeatMs;

    g_lastFrameIndex = frame_index;
    g_lastInWorld = (LONG)(in_world != 0);
    g_lastRenderMode = (LONG)render_mode;
    g_lastCell = cell_id;
    g_lastFrameTick = now;
    g_lastOrigin[0] = x;
    g_lastOrigin[1] = y;
    g_lastOrigin[2] = z;

    if (!worldChanged && !modeChanged && !blockChanged && !heartbeat) return;
    g_lastHeartbeatTick = now;
    AcBridge_DiagLogContext(worldChanged ? "in-world changed"
                            : modeChanged ? "render mode changed"
                            : blockChanged ? "landblock changed"
                                           : "alive");
}

void AcBridge_DiagLogContext(const char* why) {
    char x[16], y[16], z[16];
    const DWORD now = GetTickCount();
    AcBridge_DiagLogf("state (%s): frame %u in_world=%ld render=%s cell 0x%08X at %s %s %s"
                      " tick_age %lums phase '%s' %lums ago lost %ld",
                      (why && why[0]) ? why : "context",
                      (unsigned)(g_lastFrameIndex & 0xFFFFFFFFu),
                      (long)g_lastInWorld,
                      g_lastRenderMode == 1 ? "sim_only" : g_lastRenderMode == 2 ? "world_skip" : g_lastRenderMode == 0 ? "render" : "?",
                      g_lastCell,
                      AcBridge_DiagFixed2(x, g_lastOrigin[0]),
                      AcBridge_DiagFixed2(y, g_lastOrigin[1]),
                      AcBridge_DiagFixed2(z, g_lastOrigin[2]),
                      (unsigned long)(g_lastFrameTick ? now - g_lastFrameTick : 0),
                      g_phase,
                      (unsigned long)(g_phaseTick ? now - g_phaseTick : 0),
                      (long)InterlockedCompareExchange(&g_ring.lost, 0, 0));
}

const char* AcBridge_DiagLogDir() { return g_dir; }
const char* AcBridge_DiagLogPath() { return g_path; }
