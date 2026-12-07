// gpu_priority.h -- #1438: keep the client's GPU work from being starved by the mirror.
//
// Windows' GPU scheduler favors the FOREGROUND process. The mirror (Mattekar / the editor) is
// the foreground window while the player plays, and acclient is a background process whose
// every EndScene flush then waits for the scheduler to get round to its context -- measured
// live 2026-09-17 at ~450 ms per EndScene (12 remote-display refreshes on an RDP session) with
// Mattekar in front, and ~2 ms the moment any other window took the foreground. Raising the
// process's D3DKMT scheduling priority class to REALTIME removes the wait entirely (185-192
// EndScenes/s, 2 ms average, Mattekar still foreground and still at ~118 fps); HIGH does
// nothing, which is why ADR 0044 recorded "GPU priority: no effect". No privilege is needed:
// verified from a non-elevated session without SeIncreaseBasePriorityPrivilege.
//
// Process-local and reversible: Restore puts the original class back on unload.
// AC_BRIDGE_GPU_PRIORITY=0 in the client's environment leaves the class alone (A/B switch).
#pragma once

// Read the current class, raise to REALTIME (HIGH as a logged fallback). True when REALTIME
// took. Idempotent.
bool AcBridge_RaiseGpuSchedulingPriority();
// Put the original class back. True when the process is no longer raised (including when
// nothing was ever raised); false when the driver refused and the class is still REALTIME.
bool AcBridge_RestoreGpuSchedulingPriority();
// True while the process runs at the REALTIME class (published as control.status 0x80).
bool AcBridge_GpuSchedulingPriorityRealtime();
