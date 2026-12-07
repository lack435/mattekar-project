#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

struct AcVendorCapturedItem {
    uint32_t iid;
    int32_t amount;
    uint32_t unitPrice;
    uint32_t totalPrice;
};

struct AcVendorCapture {
    uint32_t active;
    uint32_t vendorIid;
    uint32_t sessionGeneration;
    uint32_t responseGeneration;
    uint32_t closeReason;
    uint32_t flags;
    uint32_t declaredItemCount;
    uint32_t itemCount;
    uint32_t itemTypes;
    int32_t minimumValue;
    int32_t maximumValue;
    uint32_t acceptsMagic;
    float buyPriceMultiplier;
    float sellPriceMultiplier;
    uint32_t currencyWcid;
    uint32_t availableCurrency;
    char currencyName[AC_VENDOR_NAME_MAX];
    AcVendorCapturedItem items[AC_VENDOR_MAX_ITEMS];
};

// ADR 0017 P5a: server-notice hooks capture the authoritative vendor session,
// packet-owned stock descriptors, and exact retail prices before those
// descriptors are released. The capture path itself never sends a shop event;
// P5b dispatch is exposed separately below.
bool AcBridge_InstallVendorHooks();
void AcBridge_ShutdownVendorHooks();
bool AcBridge_ReadVendorCapture(AcVendorCapture* out);
void AcBridge_ClearVendorCapture(uint32_t closeReason);

// ADR 0017 P5b: dispatch one validated buy or sell list through the retail
// gmVendorUI sender. Must be called from the client's main/render thread.
uint32_t AcBridge_DispatchVendorTransaction(
    uint32_t vendorIid, uint32_t currencyWcid, bool buy,
    const AcVendorTransactionLine* lines, uint32_t lineCount, uint32_t total);

// ADR 0017 s19 (protocol v100): end the open vendor session through the client, as retail's close
// does -- ClientUISystem::CloseVendor(false), whose notice runs the vendor UI's own teardown. Nothing
// goes to the server. The capture must still be this vendor's (the session, or the one before it when a
// refresh raced the request); on success it reads closed with reason USER. Returns an
// AcInventoryOperationError. Must be called from the client's main thread.
uint32_t AcBridge_CloseVendorSession(uint32_t vendorIid, uint32_t sessionGeneration);
