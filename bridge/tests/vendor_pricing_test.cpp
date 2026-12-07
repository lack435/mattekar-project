#include "ac_vendor_pricing.h"
#include <limits>

int main()
{
    if (AcVendorPurchasePrice(2u, 0u, 1.25f, 1u) != 3u) return 1;
    if (AcVendorPurchasePrice(2u, 0u, 1.25f, 5u) != 13u) return 2;
    if (AcVendorPurchasePrice(2u, 0u, 1.25f, 4u) != 10u) return 3;
    // Retail's float32 trade-note override, independent of the vendor rate.
    if (AcVendorPurchasePrice(100u, 0x40000u, 2.0f, 5u) != 575u) return 4;
    if (AcVendorPurchasePrice(0u, 0u, 1.25f, 5u) != 1u) return 5;
    if (AcVendorPurchasePrice(2u, 0u, 1.25f, 0u) != 0u) return 6;
    if (AcVendorPurchasePrice(2u, 0u, 1.25f, 5001u) != 0u) return 7;
    if (AcVendorPurchasePrice(INT32_MAX, 0u, 2.0f, 1u) != 0u) return 8;
    if (AcVendorPurchasePrice(2u, 0u, -1.0f, 5u) != 0u) return 9;
    if (AcVendorPurchasePrice(2u, 0u,
            std::numeric_limits<float>::quiet_NaN(), 5u) != 0u) return 10;
    return 0;
}
