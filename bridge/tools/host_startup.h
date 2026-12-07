// Wait for the retail character UI before injecting the bridge. A game HWND
// exists during login, before UIFlow has received and displayed the roster.
// These read-only 2015 client offsets are shared with preworld_capture_internal.h;
// see re/offsets/pre-world-character-flow.md. No identity or credential is read.
#pragma once

#include <stdint.h>

template <typename Reader>
bool IsHostClientAtCharacterList(Reader ReadWord) {
    uint32_t Flow = 0;
    uint32_t Mode = 0;
    uint32_t Framework = 0;
    uint32_t Vtable = 0;
    uint32_t Persistent = 0;
    uint32_t ReceivedSet = 0;
    return ReadWord(0x83E72Cu, Flow) && Flow != 0 &&
        ReadWord(Flow + 0x8Cu, Mode) && Mode == 0x1000000Au &&
        ReadWord(Flow + 0x94u, Framework) && Framework != 0 &&
        ReadWord(Framework, Vtable) && Vtable == 0x7C3FB0u &&
        ReadWord(Flow + 0x98u, Persistent) && Persistent != 0 &&
        ReadWord(Persistent + 0x48u, ReceivedSet) && (ReceivedSet & 0xffu) != 0; // bool at +0x48; ignore padding
}

// The client is on its disconnected screen (UIFlow mode DisconnectedUI, 0x10000002;
// re/chorizite/enums.md). Observed live 2026-11-01 against ACE: a wrong password leaves the
// client there for good -- no dialog, no exit -- while a good login goes 0x10000003 ->
// 0x10000001 -> 0x1000000A without passing through it. Read-only, like the check above.
template <typename Reader>
bool IsHostClientDisconnected(Reader ReadWord) {
    uint32_t Flow = 0;
    uint32_t Mode = 0;
    return ReadWord(0x83E72Cu, Flow) && Flow != 0 &&
        ReadWord(Flow + 0x8Cu, Mode) && Mode == 0x10000002u;
}
