#include <assert.h>
#include <stdint.h>

#include "scene_ambience_policy.h"

int main() {
    // Only a launch that asked for it: unset, empty, "0" or anything else leaves a player's client alone.
    assert(AcSceneAmbience_Requested("1", 1));
    assert(!AcSceneAmbience_Requested("", 0));
    assert(!AcSceneAmbience_Requested(nullptr, 0));
    assert(!AcSceneAmbience_Requested("0", 1));
    assert(!AcSceneAmbience_Requested("10", 2));
    assert(!AcSceneAmbience_Requested("true", 4));

    // The 2015 build's bytes at each hook point (read from acclient.exe).
    const uint8_t addSound[] = { 0xA0, 0x7C, 0x00, 0x82, 0x00, 0x83, 0xEC, 0x10 };
    const uint8_t useTime[] = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x83, 0xEC };
    const uint8_t updateQueue[] = { 0xA0, 0x7C, 0x00, 0x82, 0x00, 0x84, 0xC0, 0x57 };
    assert(AcSceneAmbience_PrologueMatches(addSound, AC_AMBIENT_GATE_HOOKS[0]));
    assert(AcSceneAmbience_PrologueMatches(useTime, AC_AMBIENT_GATE_HOOKS[1]));
    assert(AcSceneAmbience_PrologueMatches(updateQueue, AC_AMBIENT_GATE_HOOKS[2]));

    // Another build's code, or a point another hook already patched, installs nothing.
    const uint8_t patched[] = { 0xE9, 0x00, 0x10, 0x00, 0x00, 0x83, 0xEC, 0x10 };
    assert(!AcSceneAmbience_PrologueMatches(patched, AC_AMBIENT_GATE_HOOKS[0]));
    assert(!AcSceneAmbience_PrologueMatches(useTime, AC_AMBIENT_GATE_HOOKS[0]));
    assert(!AcSceneAmbience_PrologueMatches(nullptr, AC_AMBIENT_GATE_HOOKS[2]));
    return 0;
}
