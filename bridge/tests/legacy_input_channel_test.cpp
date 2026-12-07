#include <assert.h>
#include <stdint.h>

#include "ac_legacy_input_policy.h"

int main() {
    assert(AcLegacyInput_QueueDepth(7u, 3u) == 4u);
    assert(AcLegacyInput_CanPublish(63u, 0u));
    assert(!AcLegacyInput_CanPublish(64u, 0u));
    assert(AcLegacyInput_CanPublish(2u, UINT32_MAX - 5u));
    assert(!AcLegacyInput_CanPublish(58u, UINT32_MAX - 5u));
    assert(AcLegacyInput_NextSequence(UINT32_MAX) == 0u);
    assert(AcLegacyInput_SlotIndex(1u) == 0u);
    assert(AcLegacyInput_SlotIndex(64u) == 63u);
    assert(AcLegacyInput_SlotIndex(65u) == 0u);
    assert(AcLegacyInput_SlotIndex(0u) == 63u);

    AcLegacyInputEvent event = {};
    event.sequence = 9u;
    event.bridge_epoch = 4u;
    event.mode_generation = 7u;
    event.type = AC_LEGACY_INPUT_WINDOW;
    event.message = 0x0100u; // WM_KEYDOWN
    assert(AcLegacyInput_ValidateEvent(&event, 9u, 4u, 7u));
    assert(AcLegacyInput_ValidateEvent(&event, 9u, 4u, 0u));
    assert(AcLegacyInput_ValidateEvent(&event, 9u, 4u, 6u));
    assert(!AcLegacyInput_ValidateEvent(&event, 8u, 4u, 7u));
    assert(!AcLegacyInput_ValidateEvent(&event, 9u, 5u, 7u));
    assert(!AcLegacyInput_ValidateEvent(&event, 9u, 4u, 8u));
    event.type = 99u;
    assert(!AcLegacyInput_ValidateEvent(&event, 9u, 4u, 7u));

    event.type = AC_LEGACY_INPUT_RELEASE_ALL;
    event.message = 0u;
    event.flags = AC_LEGACY_INPUT_EVENT_HARD_RELEASE;
    assert(AcLegacyInput_ValidateEvent(&event, 9u, 4u, 7u));
    event.type = AC_LEGACY_INPUT_WINDOW;
    event.message = 0x0100u;
    assert(!AcLegacyInput_ValidateEvent(&event, 9u, 4u, 7u));
    event.flags = AC_LEGACY_INPUT_EVENT_NONE;

    event.message = 0x000Cu; // WM_SETTEXT is never an input event
    assert(!AcLegacyInput_ValidateEvent(&event, 9u, 4u, 7u));

    event.message = 0x010Fu; // WM_IME_COMPOSITION
    event.ime_count = 1u;
    assert(!AcLegacyInput_ValidateEvent(&event, 9u, 4u, 7u));
    event.ime_flags = AC_LEGACY_INPUT_IME_COMPSTR;
    event.ime_text[0] = 0x00E9u;
    assert(AcLegacyInput_ValidateEvent(&event, 9u, 4u, 7u));
    event.ime_count = AC_LEGACY_INPUT_IME_CAPACITY + 1u;
    assert(!AcLegacyInput_ValidateEvent(&event, 9u, 4u, 7u));
    event.ime_count = 1u;
    event._ime_reserved = 1u;
    assert(!AcLegacyInput_ValidateEvent(&event, 9u, 4u, 7u));

    AcLegacyInputResult result = {};
    result.sequence = 9u;
    result.bridge_epoch = 4u;
    result.mode_generation = 7u;
    result.status = AC_LEGACY_INPUT_RESULT_TOGGLE;
    assert(AcLegacyInput_ValidateResult(&result, 9u, 4u, 7u));
    result.status = AC_LEGACY_INPUT_RESULT_NONE;
    assert(!AcLegacyInput_ValidateResult(&result, 9u, 4u, 7u));
    result.status = AC_LEGACY_INPUT_RESULT_FAILED + 1u;
    assert(!AcLegacyInput_ValidateResult(&result, 9u, 4u, 7u));
    return 0;
}
