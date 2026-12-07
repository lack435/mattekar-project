#pragma once

#include <cmath>
#include <stdint.h>

// Retail ShopSystem::SellPrice: round once for the requested stack, with the
// trade-note rate override. Zero means the quote cannot be submitted.
static inline uint32_t AcVendorPurchasePrice(
    uint32_t unitValue, uint32_t itemType, float multiplier, uint32_t quantity)
{
    if (!quantity || quantity > 5000u || unitValue > INT32_MAX ||
            !std::isfinite(multiplier) || multiplier < 0.0f) {
        return 0u;
    }
    const float rate = itemType == 0x00040000u ? 1.15f : multiplier;
    const double price = std::ceil(
        static_cast<double>(rate) * unitValue * quantity - 0.1);
    if (!std::isfinite(price) || price < 0.0 || price > INT32_MAX) return 0u;
    return price < 1.0 ? 1u : static_cast<uint32_t>(price);
}
