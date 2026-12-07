// scene_ambience_policy.h -- #7255: the scene harness's stock ambient opt-in.
//
// Retail's ambient manager reads the "Ambient Sound Disabled" enable flag (0x82007c; 0 blocks,
// re/offsets/sound.md section 6) before anything reaches SoundManager_PlayAmbientSound, the
// ambient entry the sound hooks flip the gates around. A player's saved
// AmbientSoundDisabled=False loads that flag as 0, so a stock client never even tries terrain
// ambience and a stock scene take records none, while native plays it.
//
// A stock client launched for a scene take (launch_client scene_ambience=true sets the variable
// below) gets three more managed sound hooks: the ambient manager's three gate checks, each
// opening the gates only across its own synchronous call (the same per-call flip, so nothing
// persists through a preference Save). A player's client never has the variable, so it never
// installs them. The install checks each hook point's first bytes against this build's and
// installs none of the three on a mismatch.
#pragma once

#include <stdint.h>

// Mirrored by SCENE_AMBIENCE_ENV in stack/stack_process.py.
#define AC_BRIDGE_SCENE_AMBIENCE_ENV "AC_BRIDGE_SCENE_AMBIENCE"

#define AC_AMBIENT_GATE_HOOK_COUNT 3
#define AC_AMBIENT_GATE_PROLOGUE_BYTES 5

struct AcAmbientGateHookPoint {
    const char* name;
    uint32_t rva;  // module base 0x400000 (acclient has no ASLR)
    uint8_t prologue[AC_AMBIENT_GATE_PROLOGUE_BYTES];
};

// The three thiscall readers of 0x82007c in the ambient manager, with their opening bytes in the
// 2015 build: `a0 7c 00 82 00` is `mov al, [0x82007c]`, the gate read itself.
static const AcAmbientGateHookPoint AC_AMBIENT_GATE_HOOKS[AC_AMBIENT_GATE_HOOK_COUNT] = {
    // Ambient_AddSound(this, AmbientSTBDesc*, Position*): adds a landblock's sounds by distance.
    { "Ambient_AddSound", 0x152230, { 0xA0, 0x7C, 0x00, 0x82, 0x00 } },
    // Ambient_UseTime(this): plays the queued sounds that are due.
    { "Ambient_UseTime", 0x1524A0, { 0x55, 0x8B, 0xEC, 0x83, 0xE4 } },
    // Ambient_UpdatePlayQueue(this): re-weights the sounds and queues the ones not queued.
    { "Ambient_UpdatePlayQueue", 0x152670, { 0xA0, 0x7C, 0x00, 0x82, 0x00 } },
};

// The launch asked for scene ambience: the variable is exactly "1" (GetEnvironmentVariableA's
// value and length; length 0 means unset).
inline bool AcSceneAmbience_Requested(const char* value, uint32_t length) {
    return value && length == 1 && value[0] == '1';
}

// The code at a hook point starts with the bytes this build is known to have there.
inline bool AcSceneAmbience_PrologueMatches(const uint8_t* code, const AcAmbientGateHookPoint& point) {
    if (!code) {
        return false;
    }
    for (int i = 0; i < AC_AMBIENT_GATE_PROLOGUE_BYTES; ++i) {
        if (code[i] != point.prologue[i]) {
            return false;
        }
    }
    return true;
}
