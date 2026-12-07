#pragma once

#include <stdint.h>
#include "ac_bridge_protocol.h"

static inline bool AcCraftingMutexAcquired(uint32_t waitResult) {
    return waitResult == 0u || waitResult == 0x80u;
}

static inline bool AcCraftingDeadlineReached(uint64_t now, uint64_t deadline) {
    return deadline != 0u && now >= deadline;
}

static inline uint32_t AcCraftingValidateEnvelope(
        uint32_t schema,
        bool bridgeEpochMatches,
        bool playerEpochMatches,
        bool inventoryGenerationMatches,
        bool sessionGenerationMatches,
        bool toolMatches,
        bool sessionOpen,
        uint32_t itemCount,
        uint32_t inventoryNodeCount,
        uint32_t flags) {
    if (!bridgeEpochMatches || !playerEpochMatches)
        return AC_CRAFTING_ERROR_STALE_EPOCH;
    if (!inventoryGenerationMatches)
        return AC_CRAFTING_ERROR_STALE_INVENTORY;
    if (!sessionGenerationMatches)
        return AC_CRAFTING_ERROR_STALE_SESSION;
    if (schema != AC_CRAFTING_OPERATION_SCHEMA || !toolMatches || !sessionOpen ||
        itemCount == 0u || itemCount > AC_CRAFTING_MAX_ITEMS ||
        inventoryNodeCount > AC_INVENTORY_MAX_NODES ||
        (flags & AC_CRAFTING_REQUEST_CAPACITY_CONFIRMED) == 0u ||
        (flags & ~AC_CRAFTING_REQUEST_CAPACITY_CONFIRMED) != 0u)
        return AC_CRAFTING_ERROR_INVALID_REQUEST;
    return AC_CRAFTING_ERROR_NONE;
}
