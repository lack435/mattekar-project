// gpu_priority.cpp -- see gpu_priority.h. Evidence: re/offsets/client-functions.md
// ("#1438 Decal under SIM_ONLY"), ADR 0044 "REALTIME GPU scheduling class".

#include <windows.h>
#include "gpu_priority.h"
#include "diag_log.h"

namespace {
    // D3DKMT_SCHEDULINGPRIORITYCLASS (d3dkmthk.h); the functions live in gdi32.dll and are
    // resolved at run time so the bridge keeps loading on a system that lacks them.
    const int CLS_NORMAL = 2;   // the documented default; what restore falls back to
    const int CLS_HIGH = 4;
    const int CLS_REALTIME = 5;
    typedef LONG (WINAPI* GetClassFn)(HANDLE process, int* out_class);
    typedef LONG (WINAPI* SetClassFn)(HANDLE process, int new_class);

    int  g_original = -1;   // class read before the raise; -1 = unknown / never read
    int  g_applied = -1;    // class the raise achieved; -1 = none
    SetClassFn g_set = nullptr;

    bool Resolve(GetClassFn* get, SetClassFn* set) {
        HMODULE gdi = GetModuleHandleA("gdi32.dll");
        if (!gdi) gdi = LoadLibraryA("gdi32.dll");
        if (!gdi) return false;
        *get = reinterpret_cast<GetClassFn>(GetProcAddress(gdi, "D3DKMTGetProcessSchedulingPriorityClass"));
        *set = reinterpret_cast<SetClassFn>(GetProcAddress(gdi, "D3DKMTSetProcessSchedulingPriorityClass"));
        return *get && *set;
    }
}

bool AcBridge_RaiseGpuSchedulingPriority() {
    if (g_applied == CLS_REALTIME) return true;
    {
        char v[8] = {};
        const DWORD n = GetEnvironmentVariableA("AC_BRIDGE_GPU_PRIORITY", v, sizeof(v));
        if (n == 1 && v[0] == '0') {
            AcBridge_DiagLog("gpu scheduling priority left at default (AC_BRIDGE_GPU_PRIORITY=0)");
            return false;
        }
    }
    GetClassFn get = nullptr;
    if (!Resolve(&get, &g_set)) {
        AcBridge_DiagLog("gpu scheduling priority: D3DKMT process class API unavailable");
        return false;
    }
    const HANDLE self = GetCurrentProcess();
    int current = -1;
    if (g_original < 0) {
        // The restore target. A failed read, or a class that is already elevated (only an
        // earlier bridge instance whose restore was refused could have left it there; a fresh
        // acclient is NORMAL), both resolve to the documented default, so a re-inject can never
        // adopt REALTIME as "original" and latch it for good.
        const bool readOk = (get(self, &current) == 0);
        g_original = (readOk && current < CLS_HIGH) ? current : CLS_NORMAL;
    }
    LONG st = g_set(self, CLS_REALTIME);
    if (st == 0) {
        g_applied = CLS_REALTIME;
        AcBridge_DiagLogf("gpu scheduling priority class %d -> REALTIME", g_original);
        return true;
    }
    const LONG realtimeStatus = st;
    st = g_set(self, CLS_HIGH);
    g_applied = (st == 0) ? CLS_HIGH : -1;
    AcBridge_DiagLogf("gpu scheduling priority: REALTIME refused (0x%08lx); HIGH %s",
                      static_cast<unsigned long>(realtimeStatus), st == 0 ? "applied (measured no effect)" : "refused too");
    return false;
}

bool AcBridge_RestoreGpuSchedulingPriority() {
    if (g_applied < 0 || !g_set) return true;
    const int target = g_original >= 0 ? g_original : CLS_NORMAL;
    const LONG st = g_set(GetCurrentProcess(), target);
    if (st != 0) {
        // Still raised: leave g_applied so the status bit stays truthful and a retry can try again.
        AcBridge_DiagLogf("gpu scheduling priority: restore to class %d refused (0x%08lx)",
                          target, static_cast<unsigned long>(st));
        return false;
    }
    g_applied = -1;
    return true;
}

bool AcBridge_GpuSchedulingPriorityRealtime() { return g_applied == CLS_REALTIME; }
