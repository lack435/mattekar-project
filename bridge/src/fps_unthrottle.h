#pragma once
// Defeat the AC client's background-FPS throttle so the render/sim loop runs at
// full rate even when the client window is not the foreground app. The product
// runs acclient.exe hidden behind the UE window, and the bridge mirrors the world
// at the client's frame rate -- so a backgrounded client made the UE mirror update
// at the client's throttled ~10 fps. See re/offsets/client-functions.md.
//
// Mechanism: a single-byte, reversible code patch to Device::DoFrameSleep that
// makes it always skip the inactive-window frame cap. Does NOT touch the
// m_bIsActiveApp flag itself, so every other behavior keyed off it (DirectInput
// (re)acquire, audio, cursor) is left exactly as the client intends.
//
// Applied from the bridge init thread; reverted during real FreeLibrary unload
// (before our code is unmapped). Idempotent and self-verifying: if the patch site
// does not match the expected bytes (e.g. a different client build), it no-ops.
void AcBridge_StartFpsUnthrottle();
void AcBridge_StopFpsUnthrottle();
