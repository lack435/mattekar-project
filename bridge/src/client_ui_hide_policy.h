#pragma once

#include <stdint.h>

// Original View without the original client's own UI (protocol v155, #2892).
//
// SceneTool::EndFrame (0x43FCD0) draws retail's whole UI pass -- RenderUI::RenderObjects and
// KeyStone_Update -- only while the byte SceneTool.RenderUIObjects (0x818C0C) is nonzero
// (`a0 0c 8c 81 00` at 0x43FD3E; re/offsets/client-functions.md). Clearing it leaves the world
// drawn and the panels gone, so a capture of Original View is the original picture alone. The
// bridge owns that byte only while UE asks (AC_LEGACY_CONTROL_HIDE_CLIENT_UI with a fresh
// request) and puts the client's value back afterwards.

typedef struct AcClientUiHideState {
    uint8_t applied; // the bridge cleared the byte and holds the client's value
    uint8_t saved;   // the value it found there
} AcClientUiHideState;

// One step: whether the UI should be hidden now and the byte's current value. Returns the value to
// write, or -1 to leave the byte alone. While hidden the byte is held at 0 even if the client sets
// it again. Releasing writes the saved value back only while the byte is still the 0 the bridge
// left, so a value the client set in the meantime is kept.
static inline int AcClientUiHide_Step(AcClientUiHideState* state, int wantHidden, uint8_t current)
{
    if (wantHidden) {
        if (!state->applied) {
            state->applied = 1u;
            state->saved = current;
        }
        return current != 0u ? 0 : -1;
    }
    if (!state->applied) return -1;
    state->applied = 0u;
    return current == 0u && state->saved != 0u ? (int)state->saved : -1;
}
