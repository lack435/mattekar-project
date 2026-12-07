// display_wait.h -- the client cannot start without a display (re/offsets/display-reset.md).
//
// The client creates its Direct3D 9 device at startup and exits when that fails. A session with
// no display -- an RDP session while it is disconnected -- has no Direct3D 9 adapter at all, so
// the creation fails outright: there is nothing to work around, only a display to wait for (a
// reconnect, or a console session with a monitor or a dummy plug attached).
#pragma once

#include <windows.h>
#include <d3d9.h>
#include <wtsapi32.h>

#pragma comment(lib, "d3d9.lib")
#pragma comment(lib, "wtsapi32.lib")

// How long after the session connects before a launch: an RDP connect's adapter appears about a
// second before a device can be created on it.
const ULONGLONG AC_DISPLAY_SETTLE_MS = 3000u;

// The Direct3D 9 adapters this session has now: what the client's device creation will see.
inline UINT AcDisplayAdapterCount() {
    IDirect3D9* Direct3D = Direct3DCreate9(D3D_SDK_VERSION);
    if (!Direct3D) {
        return 0u;
    }
    const UINT Count = Direct3D->GetAdapterCount();
    Direct3D->Release();
    return Count;
}

// Milliseconds since this session last connected (an RDP connect or reconnect, or the console
// logon); ~0 when Windows does not say, which counts as settled.
inline ULONGLONG AcSessionConnectedMs() {
    WTSINFOW* Info = nullptr;
    DWORD Bytes = 0u;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSSessionInfo,
                                     reinterpret_cast<LPWSTR*>(&Info), &Bytes) || !Info) {
        return ~0ull;
    }
    const LONGLONG Elapsed = Info->CurrentTime.QuadPart - Info->ConnectTime.QuadPart;
    WTSFreeMemory(Info);
    return Elapsed > 0 ? static_cast<ULONGLONG>(Elapsed / 10000) : 0u; // 100 ns units
}

// A client can create its device now: the session has an adapter and connected long enough ago.
inline bool AcDisplayReady() {
    return AcDisplayAdapterCount() != 0u && AcSessionConnectedMs() >= AC_DISPLAY_SETTLE_MS;
}

// Poll until AcDisplayReady. bStop is asked between polls and ends the wait (false) when it says
// so; OnWaiting is called once, before the first poll that waits.
template <typename StopType, typename WaitingType>
inline bool AcWaitForDisplay(StopType bStop, WaitingType OnWaiting, DWORD PollMs = 500u) {
    if (AcDisplayReady()) {
        return true;
    }
    OnWaiting();
    for (;;) {
        if (bStop()) {
            return false;
        }
        Sleep(PollMs);
        if (AcDisplayReady()) {
            return true;
        }
    }
}
