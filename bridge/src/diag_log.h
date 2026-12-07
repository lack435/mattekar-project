// diag_log.h -- the bridge's durable diagnostic log (#1443).
//
// The problem it solves: acclient sometimes exits with nothing to show for it. No crash
// dump, no bridge error, and the ~50 OutputDebugStringA lines the bridge already emits go
// to a debugger nobody is attached to, so they die with the process. After the fact there
// was no artifact that said what the bridge was doing, where the character was, or whether
// the client chose to exit or was cut down mid-instruction.
//
// This module makes those lines survive. AcBridge_DiagLog writes into a lock-free ring
// (diag_ring.h) -- no I/O, no allocation, safe from the FrameSleep tick, from a detour, and
// from an unhandled-exception filter -- and a dedicated drain thread appends them to
//
//     %USERPROFILE%\.mattekar\logs\acbridge-<pid>-<yyyymmdd-hhmmss>.log
//
// (the same per-user Mattekar directory ADR 0019 puts accounts.json in). The file handle is
// opened ONCE and kept open, so the exit paths -- which run under the loader lock, or on a
// thread whose heap may be corrupt -- only ever have to WriteFile, never CreateFile and
// never load a DLL.
//
// Every line also still goes to OutputDebugStringA, so attaching DebugView keeps working
// exactly as before.
//
// The file format is a contract with the reader side (stack/bridge_diag.py); the constants
// below are mirrored there and the mirror is checked by tools/harness/test_bridge_diag.py.
#pragma once

#include <windows.h>
#include <stdint.h>

// ---- file-format contract (mirrored in stack/bridge_diag.py) ----
// Bumped only when the reader would misparse an older file.
#define AC_DIAG_LOG_FORMAT 1
// Directory, relative to the user profile, and the file name shape.
#define AC_DIAG_LOG_DIR "\\.mattekar\\logs"
#define AC_DIAG_LOG_PREFIX "acbridge-"
#define AC_DIAG_LOG_EXT ".log"
// Body lines are "<tick_ms> <tid> <text>". A line whose text starts with this tag is the
// process's own epitaph and is what the reader classifies an exit from.
#define AC_DIAG_EXIT_TAG "EXIT "
// Newest log files kept in the directory; older ones are deleted when the bridge starts.
#define AC_DIAG_LOG_KEEP 20

// Open the log, write its header block, and start the drain thread. Safe to call twice
// (the second call is a no-op). Never fails the bridge: if the file cannot be opened, the
// OutputDebugStringA mirror below is forced ON regardless of the opt-in, so behavior
// degrades to exactly what it was before this module existed rather than to silence.
void AcBridge_DiagStart();

// Shutdown is two phases with a rollback between them, because the unload it serves can
// still be REFUSED after this point (the present hook's own gates), and a refused unload
// must leave the bridge exactly as it was -- still logging.
//
// Quiesce stops the drain thread and nothing else; the file stays open. FALSE means the
// thread did not exit, and the caller must refuse the unload: freeing the module out from
// under a running thread is precisely how you lose the client.
bool AcBridge_DiagQuiesce();
// Put the drain thread back after a refused unload. Safe after EITHER outcome of Quiesce:
// after a success it starts a fresh worker, and after a timeout it clears the stop signal
// the old worker has not acted on, so the bridge is never left permanently undrained.
void AcBridge_DiagResume();
// Final: drain what is left and close the file. Only once every gate has passed.
void AcBridge_DiagClose();

// Record one line. Any thread, any time, including before Start and after Stop.
void AcBridge_DiagLog(const char* text);
// wsprintfA formatting (%s/%d/%u/%x/%p only -- no CRT, so no %f; use AcBridge_DiagFixed2
// for floats). Truncated to AC_DIAG_TEXT_MAX.
void AcBridge_DiagLogf(const char* fmt, ...);

// "-12.34" for -12.345, into caller storage, because wsprintfA has no %f. `out` needs 16
// bytes. Returns `out` so it drops straight into a DiagLogf argument list.
const char* AcBridge_DiagFixed2(char* out, float value);

// Drain the ring on the CALLING thread and flush the file. For the exit paths, which have
// to get their last lines out before the process is gone and cannot wait for the drain
// thread's next pass (it may already be dead, or never scheduled again).
void AcBridge_DiagFlushBlocking();

// ---- rolling context: what the bridge was doing when it died ----
//
// A silent exit is diagnosed from the last few lines plus this. Phase is the coarse
// "what operation is in flight" string; it is logged when it CHANGES, and re-stated in
// the exit block, so a death names the step it died on without the log carrying a line
// per tick.
void AcBridge_DiagSetPhase(const char* phase);

// Called once per FrameSleep tick with the state a post-mortem wants: where the character
// was and what mode the client was in. Emits a line only when something material changes
// (in-world, render mode, landblock) or when the heartbeat interval has elapsed -- so the
// log's tail always bounds the death to within a few seconds of live loop, which is how
// "the client was alive until 800 ms before it vanished" becomes a readable fact.
// The caller reads the published frame header outside its seqlock; that is deliberate, as
// a diagnostic that took the seqlock would perturb the very hot path it is describing. A
// torn coordinate in one heartbeat line costs nothing.
void AcBridge_DiagNoteFrame(uint64_t frame_index, int in_world, int render_mode,
                            uint32_t cell_id, float x, float y, float z);

// Append the current context (phase, last frame note, ring loss count) to the log. Used by
// the exit paths; safe to call from an exception filter.
void AcBridge_DiagLogContext(const char* why);

// Directory the logs are written to ("<profile>\.mattekar\logs"), NUL-terminated, or an
// empty string if the profile could not be resolved. Exposed for the exit path, which
// writes its minidump next to the log.
const char* AcBridge_DiagLogDir();
// Full path of the log file this process is writing, or "" when it could not be opened.
const char* AcBridge_DiagLogPath();
