// client_capture.h -- capture one acclient backbuffer frame to a PNG on disk.
//
// This is the bridge-native replacement for the Frida client_screenshot.js probe
// (ADR 0043): the MCP capture_client_frame tool now rides the action mailbox, and
// the bridge does the D3D9 readback from its own EndScene hook using the real
// device it already holds -- no Frida attach. Render-thread only (the surface is
// only valid while the scene is active inside the EndScene detour).
#pragma once
#include <stdint.h>
#include <d3d9.h>

// Read backbuffer 0 into system memory and write it to `path` as an 8-bit RGB PNG.
// On success returns true and fills the out params with the captured surface's
// dimensions/format (width, height, row pitch in bytes, D3DFORMAT). On any D3D or
// file-write failure returns false and leaves the out params untouched. Guarded:
// a client/D3D exception is caught and reported as a plain failure.
// `out_step` (optional) receives a diagnostic stage code on failure: 1 get-backbuffer,
// 2 get-desc, 3 create-offscreen, 4 get-rendertarget-data, 5 lock-rect, 6 unsupported
// format, 7 png-write, 8 caught exception, 9 bad args. 0 on success.
bool AcBridge_CaptureBackbufferPng(IDirect3DDevice9* device, const char* path,
                                   uint32_t* out_width, uint32_t* out_height,
                                   uint32_t* out_pitch, uint32_t* out_format,
                                   uint32_t* out_step);
