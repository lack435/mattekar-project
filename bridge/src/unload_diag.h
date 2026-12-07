// unload_diag.h -- why the supported unload handshake declined.
//
// AcBridge_PrepareForUnload has dozens of fail-closed gates spread across the
// present hook, the overlay wrapper, the audio rendezvous, and the leaf-hook
// removals. Every one used to report only through OutputDebugStringA, which the
// out-of-process ejector never sees, so a refused eject surfaced as the bare
// "bridge unload preparation failed" (#1414). This module records the FIRST
// refusal reason of the current preparation attempt in an exported, fixed-size
// text buffer that acinject reads with ReadProcessMemory after a refusal.
#pragma once
#include <windows.h>

// Exported data: the most specific reason the current/last preparation attempt
// refused, as a NUL-terminated ASCII string. Empty when the last attempt did not
// refuse (or none ran yet). The ejector resolves this export in the target and
// reads AC_BRIDGE_UNLOAD_REASON_CCH bytes.
#define AC_BRIDGE_UNLOAD_REASON_CCH 256
extern "C" __declspec(dllexport) char AcBridge_UnloadRefusalText[AC_BRIDGE_UNLOAD_REASON_CCH];

// Clear the recorded reason at the start of a preparation attempt.
void AcBridge_ResetUnloadRefusal();

// Record a refusal reason. First writer wins within an attempt: the innermost,
// most specific gate (e.g. the overlay wrapper's own fence) records first and a
// generic caller-side tag afterwards does not overwrite it. EVERY reason is also
// written to the durable log (diag_log.h), including the ones this buffer drops,
// so a refusal that loses the first-writer race still leaves a trace on disk.
void AcBridge_NoteUnloadRefusal(const char* reason);
