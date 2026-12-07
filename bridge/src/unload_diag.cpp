// unload_diag.cpp -- see unload_diag.h.
#include "unload_diag.h"
#include "diag_log.h"
#include <string.h>

extern "C" __declspec(dllexport) char AcBridge_UnloadRefusalText[AC_BRIDGE_UNLOAD_REASON_CCH] = {0};

namespace {
    // Serializes the first-writer-wins claim; the refusal paths run on the eject
    // thread today, but the overlay rollback can also emit from its own helpers.
    volatile LONG g_claimed = 0;
}

void AcBridge_ResetUnloadRefusal() {
    AcBridge_UnloadRefusalText[0] = 0;
    InterlockedExchange(&g_claimed, 0);
}

void AcBridge_NoteUnloadRefusal(const char* reason) {
    if (!reason || !reason[0]) return;
    AcBridge_DiagLogf("unload refused: %s", reason);
    if (InterlockedCompareExchange(&g_claimed, 1, 0) != 0) return; // keep the first reason
    static const char kPrefix[] = "[acbridge] ";
    if (strncmp(reason, kPrefix, sizeof(kPrefix) - 1) == 0) reason += sizeof(kPrefix) - 1;
    size_t n = strlen(reason);
    if (n >= AC_BRIDGE_UNLOAD_REASON_CCH) n = AC_BRIDGE_UNLOAD_REASON_CCH - 1;
    memcpy(AcBridge_UnloadRefusalText, reason, n);
    // Strip a trailing newline so the ejector prints one clean line.
    while (n > 0 && (AcBridge_UnloadRefusalText[n - 1] == '\n' || AcBridge_UnloadRefusalText[n - 1] == '\r')) --n;
    AcBridge_UnloadRefusalText[n] = 0;
}
