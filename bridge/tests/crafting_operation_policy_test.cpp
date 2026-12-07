#include <assert.h>
#include "crafting_operation_policy.h"

static uint32_t Validate(
        uint32_t count = 1u,
        uint32_t nodes = 1u,
        uint32_t flags = AC_CRAFTING_REQUEST_CAPACITY_CONFIRMED) {
    return AcCraftingValidateEnvelope(
        AC_CRAFTING_OPERATION_SCHEMA, true, true, true, true, true, true,
        count, nodes, flags);
}

int main() {
    assert(AcCraftingMutexAcquired(0u));
    assert(AcCraftingMutexAcquired(0x80u));
    assert(!AcCraftingMutexAcquired(0x102u));
    assert(!AcCraftingDeadlineReached(100u, 0u));
    assert(!AcCraftingDeadlineReached(99u, 100u));
    assert(AcCraftingDeadlineReached(100u, 100u));
    assert(AcCraftingDeadlineReached(101u, 100u));
    assert(Validate() == AC_CRAFTING_ERROR_NONE);
    assert(Validate(0u) == AC_CRAFTING_ERROR_INVALID_REQUEST);
    assert(Validate(AC_CRAFTING_MAX_ITEMS) == AC_CRAFTING_ERROR_NONE);
    assert(Validate(AC_CRAFTING_MAX_ITEMS + 1u) ==
           AC_CRAFTING_ERROR_INVALID_REQUEST);
    assert(Validate(1u, AC_INVENTORY_MAX_NODES + 1u) ==
           AC_CRAFTING_ERROR_INVALID_REQUEST);
    assert(Validate(1u, 1u, 0u) == AC_CRAFTING_ERROR_INVALID_REQUEST);
    assert(AcCraftingValidateEnvelope(
        AC_CRAFTING_OPERATION_SCHEMA, false, true, true, true, true, true,
        1u, 1u, AC_CRAFTING_REQUEST_CAPACITY_CONFIRMED) ==
        AC_CRAFTING_ERROR_STALE_EPOCH);
    assert(AcCraftingValidateEnvelope(
        AC_CRAFTING_OPERATION_SCHEMA, true, true, false, true, true, true,
        1u, 1u, AC_CRAFTING_REQUEST_CAPACITY_CONFIRMED) ==
        AC_CRAFTING_ERROR_STALE_INVENTORY);
    assert(AcCraftingValidateEnvelope(
        AC_CRAFTING_OPERATION_SCHEMA, true, true, true, false, true, true,
        1u, 1u, AC_CRAFTING_REQUEST_CAPACITY_CONFIRMED) ==
        AC_CRAFTING_ERROR_STALE_SESSION);
    return 0;
}
