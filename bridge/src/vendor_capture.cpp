#include "vendor_capture.h"
#include "client_module.h"

#include "inventory_operation_policy.h"
#include "MinHook.h"

#include <windows.h>
#include <cmath>
#include <string.h>

namespace {
    const uint32_t RECV_OPEN_VENDOR_RVA = 0x0C62E0;
    const uint32_t OPEN_VENDOR_RVA = 0x0C5790;
    const uint32_t CLOSE_VENDOR_RVA = 0x0C3C10;
    const uint32_t RECV_CLOSE_VENDOR_RVA = 0x0C0F40;
    const uint32_t ON_OBJECT_RANGE_EXIT_RVA = 0x0C0F70;
    const uint32_t UPDATE_DRAG_OVER_RVA = 0x0C1030;
    const uint32_t VENDOR_SELL_PRICE_RVA = 0x1D2B00;

    const uint32_t NOTICE_VENDOR_IID = 0x10;
    const uint32_t VENDOR_TOTAL_VALUE = 0x640;
    const uint32_t VENDOR_PROFILE = 0x60C;
    const uint32_t VENDOR_IID = 0x608;
    const uint32_t VENDOR_LAST_SALE = 0x644;
    const uint32_t PROFILE_TRADE_NUM = 0x20;
    const uint32_t LIST_HEAD = 0x04;
    const uint32_t LIST_COUNT = 0x0C;
    const uint32_t ITEM_AMOUNT = 0x04;
    const uint32_t ITEM_IID = 0x08;
    const uint32_t ITEM_PWD = 0x0C;
    const uint32_t ITEM_NEXT = 0x10;
    const uint32_t ITEM_NODE_GUARD = 8192;
    const uint32_t PYREAL_WCID = 273;
    const uint32_t SEND_SHOP_EVENT_RVA = 0x0C0EA0;
    const uint32_t LIST_VTABLE_RVA = 0x3B6110;
    const uint32_t ITEM_PROFILE_VTABLE_RVA = 0x3E9A34;
    // ClientUISystem::GetUISystem, ClientUISystem::CloseVendor(bool updating) and the vendor IID
    // the UI system holds while a session is open (re/offsets/vendor.md "Closing a session").
    const uint32_t GET_UI_SYSTEM_RVA = 0x164D30;
    const uint32_t UI_SYSTEM_CLOSE_VENDOR_RVA = 0x164E10;
    const uint32_t UI_SYSTEM_VENDOR_IID = 0x20;

    typedef void (__thiscall* OpenVendorFn)(
        void* self, uint32_t vendorIid, void* profile, void* stock, uint32_t mode);
    typedef void (__thiscall* CloseVendorFn)(void* self, bool updating);
    typedef void (__thiscall* RangeExitFn)(void* self, uint32_t iid);
    typedef void (__thiscall* UpdateDragOverFn)(void* self);
    typedef int (__thiscall* VendorSellPriceFn)(
        void* profile, void* publicWeenieDesc, uint32_t amount);
    typedef void (__thiscall* SendShopEventFn)(
        void* self, uint32_t vendorIid, void* list,
        uint32_t currencyWcid, uint32_t shopEvent);
    typedef void* (__cdecl* GetUiSystemFn)();
    typedef void (__thiscall* UiSystemCloseVendorFn)(void* uiSystem, bool updating);

    struct RetailItemProfile {
        void* vtable;
        int32_t amount;
        uint32_t iid;
        void* pwd;
    };

    struct RetailItemNode {
        RetailItemProfile data;
        RetailItemNode* next;
        RetailItemNode* previous;
    };

    struct RetailItemList {
        void* vtable;
        RetailItemNode* head;
        RetailItemNode* tail;
        uint32_t count;
    };

    static_assert(sizeof(RetailItemProfile) == 16, "retail ItemProfile ABI");
    static_assert(sizeof(RetailItemNode) == 24, "retail ItemProfile node ABI");
    static_assert(sizeof(RetailItemList) == 16, "retail ItemProfile list ABI");

    OpenVendorFn g_originalRecvOpenVendor = nullptr;
    OpenVendorFn g_originalOpenVendor = nullptr;
    CloseVendorFn g_originalCloseVendor = nullptr;
    CloseVendorFn g_originalRecvCloseVendor = nullptr;
    RangeExitFn g_originalRangeExit = nullptr;
    UpdateDragOverFn g_originalUpdateDragOver = nullptr;
    VendorSellPriceFn g_vendorSellPrice = nullptr;
    SendShopEventFn g_sendShopEvent = nullptr;
    GetUiSystemFn g_getUiSystem = nullptr;
    UiSystemCloseVendorFn g_uiSystemCloseVendor = nullptr;

    volatile LONG g_captureLock = 0;
    volatile LONG g_inFlight = 0;
    volatile LONG g_shuttingDown = 0;
    AcVendorCapture g_capture{};
    PVOID volatile g_lastVendorUi = nullptr;
    uintptr_t g_hookTargets[6]{};
    uint32_t g_hookTargetCount = 0;

    struct InFlight {
        InFlight() { InterlockedIncrement(&g_inFlight); }
        ~InFlight() { InterlockedDecrement(&g_inFlight); }
    };

    struct CaptureLock {
        CaptureLock() {
            while (InterlockedCompareExchange(&g_captureLock, 1, 0) != 0)
                YieldProcessor();
        }
        ~CaptureLock() { InterlockedExchange(&g_captureLock, 0); }
    };

    bool IsShuttingDown() {
        return InterlockedCompareExchange(&g_shuttingDown, 0, 0) != 0;
    }

    uint32_t ReadU32(const void* address) {
        return *reinterpret_cast<const uint32_t*>(address);
    }

    int32_t ReadI32(const void* address) {
        return *reinterpret_cast<const int32_t*>(address);
    }

    float ReadFloat(const void* address) {
        return *reinterpret_cast<const float*>(address);
    }

    void CopyBounded(char* out, uint32_t capacity, const char* source) {
        if (!out || !capacity) return;
        uint32_t index = 0;
        if (source) {
            for (; index + 1u < capacity && source[index]; ++index)
                out[index] = source[index];
        }
        out[index] = 0;
    }

    void CopyPString(char* out, uint32_t capacity, const uint8_t* field) {
        const uintptr_t object = ReadU32(field);
        const char* bytes = object
            ? reinterpret_cast<const char*>(object + 0x14) : nullptr;
        CopyBounded(out, capacity, bytes);
    }

    bool GatherIncoming(uint32_t vendorIid, void* profile, void* list,
                        AcVendorCapture* out) {
        if (!vendorIid || !profile || !list || !out || !g_vendorSellPrice)
            return false;
        memset(out, 0, sizeof(*out));
        out->vendorIid = vendorIid;
        out->itemTypes = ReadU32(static_cast<uint8_t*>(profile) + 0x04);
        out->minimumValue = ReadI32(static_cast<uint8_t*>(profile) + 0x08);
        out->maximumValue = ReadI32(static_cast<uint8_t*>(profile) + 0x0C);
        out->acceptsMagic = ReadU32(static_cast<uint8_t*>(profile) + 0x10);
        out->buyPriceMultiplier = ReadFloat(static_cast<uint8_t*>(profile) + 0x14);
        out->sellPriceMultiplier = ReadFloat(static_cast<uint8_t*>(profile) + 0x18);
        const uint32_t tradeId = ReadU32(static_cast<uint8_t*>(profile) + 0x1C);
        out->currencyWcid = tradeId ? tradeId : PYREAL_WCID;
        if (tradeId) {
            out->flags |= AC_VENDOR_SNAPSHOT_ALTERNATE_CURRENCY;
            CopyPString(out->currencyName, AC_VENDOR_NAME_MAX,
                static_cast<uint8_t*>(profile) + 0x24);
        } else {
            CopyBounded(out->currencyName, AC_VENDOR_NAME_MAX, "Pyreal");
        }
        if (out->acceptsMagic > 1u ||
                !std::isfinite(out->buyPriceMultiplier) ||
                !std::isfinite(out->sellPriceMultiplier)) {
            out->flags |= AC_VENDOR_SNAPSHOT_MALFORMED;
            return true;
        }

        out->declaredItemCount = ReadU32(static_cast<uint8_t*>(list) + LIST_COUNT);
        uintptr_t node = ReadU32(static_cast<uint8_t*>(list) + LIST_HEAD);
        uint32_t walked = 0;
        while (node && walked < ITEM_NODE_GUARD) {
            if (out->itemCount >= AC_VENDOR_MAX_ITEMS) {
                out->flags |= AC_VENDOR_SNAPSHOT_OVERFLOW;
                break;
            }
            AcVendorCapturedItem* item = &out->items[out->itemCount];
            item->amount = ReadI32(reinterpret_cast<void*>(node + ITEM_AMOUNT));
            item->iid = ReadU32(reinterpret_cast<void*>(node + ITEM_IID));
            void* pwd = reinterpret_cast<void*>(
                ReadU32(reinterpret_cast<void*>(node + ITEM_PWD)));
            if (!item->iid || !pwd) {
                out->flags |= AC_VENDOR_SNAPSHOT_MALFORMED;
            } else {
                const int unitPrice = g_vendorSellPrice(profile, pwd, 1u);
                const uint32_t quantity = item->amount > 0
                    ? static_cast<uint32_t>(item->amount) : 1u;
                const int totalPrice =
                    g_vendorSellPrice(profile, pwd, quantity);
                if (unitPrice < 0 || totalPrice < 0) {
                    out->flags |= AC_VENDOR_SNAPSHOT_MALFORMED;
                } else {
                    item->unitPrice = static_cast<uint32_t>(unitPrice);
                    item->totalPrice = static_cast<uint32_t>(totalPrice);
                }
            }
            ++out->itemCount;
            ++walked;
            node = ReadU32(reinterpret_cast<void*>(node + ITEM_NEXT));
        }
        if (node || walked != out->declaredItemCount)
            out->flags |= AC_VENDOR_SNAPSHOT_MALFORMED;
        return true;
    }

    bool SafeGatherIncoming(uint32_t vendorIid, void* profile, void* list,
                            AcVendorCapture* out) {
        __try {
            return GatherIncoming(vendorIid, profile, list, out);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    void PublishOpen(const AcVendorCapture& incoming, uint32_t committedIid,
                     uint32_t availableCurrency) {
        if (committedIid != incoming.vendorIid)
            return;
        CaptureLock lock;
        const bool sameSession = g_capture.active &&
            g_capture.vendorIid == incoming.vendorIid &&
            g_capture.closeReason == AC_VENDOR_CLOSE_NONE;
        uint32_t nextSession = sameSession
            ? g_capture.sessionGeneration : g_capture.sessionGeneration + 1u;
        if (!nextSession) nextSession = 1u;
        uint32_t nextResponse = g_capture.responseGeneration + 1u;
        if (!nextResponse) nextResponse = 1u;
        g_capture = incoming;
        g_capture.active = 1u;
        g_capture.sessionGeneration = nextSession;
        g_capture.responseGeneration = nextResponse;
        g_capture.closeReason = AC_VENDOR_CLOSE_NONE;
        g_capture.availableCurrency = availableCurrency;
    }

    bool SafePublishOpen(const AcVendorCapture& incoming, void* noticeSelf) {
        __try {
            const uint32_t committedIid = noticeSelf
                ? ReadU32(static_cast<uint8_t*>(noticeSelf) + NOTICE_VENDOR_IID)
                : 0u;
            void* vendorUi = InterlockedCompareExchangePointer(
                &g_lastVendorUi, nullptr, nullptr);
            uint32_t availableCurrency = 0u;
            if (vendorUi) {
                if ((incoming.flags & AC_VENDOR_SNAPSHOT_ALTERNATE_CURRENCY) != 0u) {
                    void* profile = reinterpret_cast<void*>(ReadU32(
                        static_cast<uint8_t*>(vendorUi) + VENDOR_PROFILE));
                    const uint32_t tradeNum = profile
                        ? ReadU32(static_cast<uint8_t*>(profile) + PROFILE_TRADE_NUM) : 0u;
                    const uint32_t lastSale = ReadU32(
                        static_cast<uint8_t*>(vendorUi) + VENDOR_LAST_SALE);
                    availableCurrency = tradeNum > lastSale ? tradeNum - lastSale : 0u;
                } else {
                    availableCurrency = ReadU32(
                        static_cast<uint8_t*>(vendorUi) + VENDOR_TOTAL_VALUE);
                }
            }
            PublishOpen(incoming, committedIid, availableCurrency);
            return committedIid == incoming.vendorIid;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    void ClearCapture(uint32_t reason) {
        CaptureLock lock;
        g_capture.active = 0;
        g_capture.closeReason = reason;
        g_capture.itemCount = 0;
        g_capture.declaredItemCount = 0;
        InterlockedExchangePointer(&g_lastVendorUi, nullptr);
    }

    void __fastcall HookedRecvOpenVendor(void* self, void*, uint32_t vendorIid,
            void* profile, void* stock, uint32_t mode) {
        InFlight inFlight;
        if (IsShuttingDown()) {
            g_originalRecvOpenVendor(self, vendorIid, profile, stock, mode);
            return;
        }
        AcVendorCapture* incoming = static_cast<AcVendorCapture*>(
            HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
                sizeof(AcVendorCapture)));
        const bool gathered = incoming && SafeGatherIncoming(
            vendorIid, profile, stock, incoming);
        g_originalRecvOpenVendor(self, vendorIid, profile, stock, mode);
        if (!IsShuttingDown()) {
            if (!gathered || !SafePublishOpen(*incoming, self))
                ClearCapture(AC_VENDOR_CLOSE_SERVER);
        }
        if (incoming) HeapFree(GetProcessHeap(), 0, incoming);
    }

    void __fastcall HookedOpenVendor(void* self, void*, uint32_t vendorIid,
            void* profile, void* stock, uint32_t mode) {
        InFlight inFlight;
        g_originalOpenVendor(self, vendorIid, profile, stock, mode);
        if (!IsShuttingDown())
            InterlockedExchangePointer(&g_lastVendorUi, self);
    }

    void __fastcall HookedCloseVendor(void* self, void*, bool updating) {
        InFlight inFlight;
        g_originalCloseVendor(self, updating);
        if (!IsShuttingDown())
            ClearCapture(updating ? AC_VENDOR_CLOSE_SERVER : AC_VENDOR_CLOSE_USER);
    }

    void __fastcall HookedRecvCloseVendor(void* self, void*, bool updating) {
        InFlight inFlight;
        g_originalRecvCloseVendor(self, updating);
        if (!IsShuttingDown()) ClearCapture(AC_VENDOR_CLOSE_SERVER);
    }

    void __fastcall HookedRangeExit(void* self, void*, uint32_t iid) {
        InFlight inFlight;
        uint32_t rangeSession = 0;
        if (!IsShuttingDown()) {
            CaptureLock lock;
            if (g_capture.active && g_capture.vendorIid == iid)
                rangeSession = g_capture.sessionGeneration;
        }
        g_originalRangeExit(self, iid);
        if (IsShuttingDown() || !rangeSession) return;
        CaptureLock lock;
        if (g_capture.vendorIid == iid &&
                g_capture.sessionGeneration == rangeSession) {
            g_capture.active = 0;
            g_capture.closeReason = AC_VENDOR_CLOSE_RANGE;
            g_capture.itemCount = 0;
            g_capture.declaredItemCount = 0;
            InterlockedExchangePointer(&g_lastVendorUi, nullptr);
        }
    }

    void SafeRefreshVendorUi(void* self) {
        __try {
            if (self && ReadU32(static_cast<uint8_t*>(self) + VENDOR_IID) &&
                    ReadU32(static_cast<uint8_t*>(self) + VENDOR_PROFILE)) {
                InterlockedExchangePointer(&g_lastVendorUi, self);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    void __fastcall HookedUpdateDragOver(void* self, void*) {
        InFlight inFlight;
        g_originalUpdateDragOver(self);
        if (!IsShuttingDown()) SafeRefreshVendorUi(self);
    }

    bool InstallOne(uintptr_t target, void* detour, void** original) {
        const MH_STATUS created = MH_CreateHook(
            reinterpret_cast<void*>(target), detour, original);
        if (created != MH_OK && created != MH_ERROR_ALREADY_CREATED) return false;
        bool tracked = false;
        for (uint32_t index = 0; index < g_hookTargetCount; ++index)
            tracked = tracked || g_hookTargets[index] == target;
        if (!tracked && g_hookTargetCount < 6)
            g_hookTargets[g_hookTargetCount++] = target;
        const MH_STATUS enabled = MH_EnableHook(reinterpret_cast<void*>(target));
        return enabled == MH_OK || enabled == MH_ERROR_ENABLED;
    }
}

bool AcBridge_InstallVendorHooks() {
    HMODULE module = AcClientModule();
    if (!module) return false;
    InterlockedExchange(&g_shuttingDown, 0);
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    g_vendorSellPrice = reinterpret_cast<VendorSellPriceFn>(
        base + VENDOR_SELL_PRICE_RVA);
    g_sendShopEvent = reinterpret_cast<SendShopEventFn>(
        base + SEND_SHOP_EVENT_RVA);
    g_getUiSystem = reinterpret_cast<GetUiSystemFn>(base + GET_UI_SYSTEM_RVA);
    g_uiSystemCloseVendor = reinterpret_cast<UiSystemCloseVendorFn>(
        base + UI_SYSTEM_CLOSE_VENDOR_RVA);
    const bool recvOpenOk = InstallOne(base + RECV_OPEN_VENDOR_RVA,
        reinterpret_cast<void*>(&HookedRecvOpenVendor),
        reinterpret_cast<void**>(&g_originalRecvOpenVendor));
    const bool openOk = InstallOne(base + OPEN_VENDOR_RVA,
        reinterpret_cast<void*>(&HookedOpenVendor),
        reinterpret_cast<void**>(&g_originalOpenVendor));
    const bool closeOk = InstallOne(base + CLOSE_VENDOR_RVA,
        reinterpret_cast<void*>(&HookedCloseVendor),
        reinterpret_cast<void**>(&g_originalCloseVendor));
    const bool recvCloseOk = InstallOne(base + RECV_CLOSE_VENDOR_RVA,
        reinterpret_cast<void*>(&HookedRecvCloseVendor),
        reinterpret_cast<void**>(&g_originalRecvCloseVendor));
    const bool rangeOk = InstallOne(base + ON_OBJECT_RANGE_EXIT_RVA,
        reinterpret_cast<void*>(&HookedRangeExit),
        reinterpret_cast<void**>(&g_originalRangeExit));
    const bool dragOk = InstallOne(base + UPDATE_DRAG_OVER_RVA,
        reinterpret_cast<void*>(&HookedUpdateDragOver),
        reinterpret_cast<void**>(&g_originalUpdateDragOver));
    const bool installed =
        recvOpenOk && openOk && closeOk && recvCloseOk && rangeOk && dragOk;
    if (!installed) {
        CaptureLock lock;
        g_capture.flags |= AC_VENDOR_SNAPSHOT_UNSUPPORTED_STATE;
    }
    return installed;
}

void AcBridge_ShutdownVendorHooks() {
    InterlockedExchange(&g_shuttingDown, 1);
    for (uint32_t index = 0; index < g_hookTargetCount; ++index) {
        for (;;) {
            const MH_STATUS status = MH_DisableHook(
                reinterpret_cast<void*>(g_hookTargets[index]));
            if (status == MH_OK || status == MH_ERROR_DISABLED ||
                    status == MH_ERROR_NOT_CREATED)
                break;
            Sleep(5);
        }
    }
    while (InterlockedCompareExchange(&g_inFlight, 0, 0) != 0) Sleep(1);
    for (uint32_t index = 0; index < g_hookTargetCount; ++index) {
        for (;;) {
            const MH_STATUS status = MH_RemoveHook(
                reinterpret_cast<void*>(g_hookTargets[index]));
            if (status == MH_OK || status == MH_ERROR_NOT_CREATED) break;
            Sleep(5);
        }
    }
    memset(g_hookTargets, 0, sizeof(g_hookTargets));
    g_hookTargetCount = 0;
    g_vendorSellPrice = nullptr;
    g_sendShopEvent = nullptr;
    g_getUiSystem = nullptr;
    g_uiSystemCloseVendor = nullptr;
    g_originalUpdateDragOver = nullptr;
    AcBridge_ClearVendorCapture(AC_VENDOR_CLOSE_SERVER);
}

static bool ReadLiveAvailableCurrency(
        void* vendorUi, uint32_t flags, uint32_t* outAvailable) {
    __try {
        if ((flags & AC_VENDOR_SNAPSHOT_ALTERNATE_CURRENCY) != 0u) {
            void* profile = reinterpret_cast<void*>(ReadU32(
                static_cast<uint8_t*>(vendorUi) + VENDOR_PROFILE));
            const uint32_t tradeNum = profile
                ? ReadU32(static_cast<uint8_t*>(profile) + PROFILE_TRADE_NUM) : 0u;
            const uint32_t lastSale = ReadU32(
                static_cast<uint8_t*>(vendorUi) + VENDOR_LAST_SALE);
            *outAvailable = tradeNum > lastSale ? tradeNum - lastSale : 0u;
        } else {
            *outAvailable = ReadU32(
                static_cast<uint8_t*>(vendorUi) + VENDOR_TOTAL_VALUE);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool AcBridge_ReadVendorCapture(AcVendorCapture* out) {
    if (!out) return false;
    CaptureLock lock;
    memcpy(out, &g_capture, sizeof(*out));
    void* vendorUi = InterlockedCompareExchangePointer(
        &g_lastVendorUi, nullptr, nullptr);
    if (!out->active || !vendorUi) return true;
    if (!ReadLiveAvailableCurrency(
            vendorUi, out->flags, &out->availableCurrency)) {
        out->flags |= AC_VENDOR_SNAPSHOT_MALFORMED;
    }
    return true;
}

void AcBridge_ClearVendorCapture(uint32_t closeReason) {
    ClearCapture(closeReason);
}

uint32_t AcBridge_DispatchVendorTransaction(
        uint32_t vendorIid, uint32_t currencyWcid, bool buy,
        const AcVendorTransactionLine* lines, uint32_t lineCount, uint32_t total) {
    if (!vendorIid || !currencyWcid || !lines || !lineCount ||
            lineCount > AC_VENDOR_MAX_ITEMS || !g_sendShopEvent ||
            IsShuttingDown()) {
        return AC_INVENTORY_ERROR_INVALID_REQUEST;
    }
    void* vendorUi = InterlockedCompareExchangePointer(
        &g_lastVendorUi, nullptr, nullptr);
    if (!vendorUi) return AC_INVENTORY_ERROR_NATIVE_NOT_READY;

    const SIZE_T byteSize = sizeof(RetailItemList) +
        sizeof(RetailItemNode) * static_cast<SIZE_T>(lineCount);
    uint8_t* storage = static_cast<uint8_t*>(
        HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, byteSize));
    if (!storage) return AC_INVENTORY_ERROR_NATIVE_EXCEPTION;

    uint32_t error = AC_INVENTORY_ERROR_NONE;
    __try {
        if (ReadU32(static_cast<uint8_t*>(vendorUi) + VENDOR_IID) != vendorIid ||
                !ReadU32(static_cast<uint8_t*>(vendorUi) + VENDOR_PROFILE)) {
            error = AC_INVENTORY_ERROR_STALE_GENERATION;
            __leave;
        }
        HMODULE module = AcClientModule();
        if (!module) {
            error = AC_INVENTORY_ERROR_NATIVE_EXCEPTION;
            __leave;
        }
        const uintptr_t base = reinterpret_cast<uintptr_t>(module);
        RetailItemList* list = reinterpret_cast<RetailItemList*>(storage);
        RetailItemNode* nodes = reinterpret_cast<RetailItemNode*>(
            storage + sizeof(RetailItemList));
        list->vtable = reinterpret_cast<void*>(base + LIST_VTABLE_RVA);
        list->head = nodes;
        list->tail = nodes + lineCount - 1u;
        list->count = lineCount;
        for (uint32_t index = 0; index < lineCount; ++index) {
            if (!lines[index].iid || !lines[index].quantity ||
                    lines[index].quantity > 5000u) {
                error = AC_INVENTORY_ERROR_INVALID_REQUEST;
                __leave;
            }
            RetailItemNode& node = nodes[index];
            node.data.vtable = reinterpret_cast<void*>(
                base + ITEM_PROFILE_VTABLE_RVA);
            node.data.amount = static_cast<int32_t>(lines[index].quantity);
            node.data.iid = lines[index].iid;
            node.data.pwd = nullptr;
            node.next = index + 1u < lineCount ? &nodes[index + 1u] : nullptr;
            node.previous = index ? &nodes[index - 1u] : nullptr;
        }
        if (buy && currencyWcid != PYREAL_WCID) {
            *reinterpret_cast<uint32_t*>(
                static_cast<uint8_t*>(vendorUi) + VENDOR_LAST_SALE) =
                    static_cast<uint32_t>(total);
        }
        g_sendShopEvent(vendorUi, vendorIid, list, currencyWcid, buy ? 0u : 1u);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        error = AC_INVENTORY_ERROR_NATIVE_EXCEPTION;
    }
    HeapFree(GetProcessHeap(), 0, storage);
    return error;
}

// The native half of AcBridge_CloseVendorSession, apart from its InFlight guard (MSVC C2712: no __try
// in a function whose locals need unwinding). vendorUi is the gmVendorUI the capture was reading.
static uint32_t SafeCloseVendorThroughClient(uint32_t vendorIid, void* vendorUi) {
    __try {
        void* uiSystem = g_getUiSystem();
        if (!uiSystem) return AC_INVENTORY_ERROR_NATIVE_NOT_READY;
        uint8_t* ui = static_cast<uint8_t*>(uiSystem);
        if (ReadU32(ui + UI_SYSTEM_VENDOR_IID) != vendorIid)
            return AC_INVENTORY_ERROR_STALE_GENERATION;
        // Retail's system-level close (the one a ground container's open and the UI cleanup use): it
        // clears the vendor IID and sends the CloseVendor notice, whose receiver hides the vendor UI;
        // the UI's OnVisibilityChanged(false) runs the teardown (the sub-UIs close, the range handler
        // is unregistered, ResetShopState drops the profile and the vendor's stock objects). Proved in
        // the sim_only render mode by re/tools/frida/vendor_close_probe.js.
        g_uiSystemCloseVendor(uiSystem, false);
        if (ReadU32(ui + UI_SYSTEM_VENDOR_IID) != 0u ||
                (vendorUi && ReadU32(static_cast<uint8_t*>(vendorUi) + VENDOR_IID) != 0u)) {
            return AC_INVENTORY_ERROR_NATIVE_REJECTED;
        }
        return AC_INVENTORY_ERROR_NONE;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return AC_INVENTORY_ERROR_NATIVE_EXCEPTION;
    }
}

uint32_t AcBridge_CloseVendorSession(uint32_t vendorIid, uint32_t sessionGeneration) {
    if (!vendorIid) return AC_INVENTORY_ERROR_INVALID_REQUEST;
    if (!g_getUiSystem || !g_uiSystemCloseVendor || IsShuttingDown())
        return AC_INVENTORY_ERROR_NATIVE_NOT_READY;
    InFlight inFlight;
    {
        CaptureLock lock;
        if (!g_capture.active || g_capture.vendorIid != vendorIid ||
                g_capture.closeReason != AC_VENDOR_CLOSE_NONE) {
            return AC_INVENTORY_ERROR_INVALID_REQUEST;
        }
        if (!AcInventoryOperationVendorCloseSessionMatches(
                sessionGeneration, g_capture.sessionGeneration)) {
            return AC_INVENTORY_ERROR_STALE_GENERATION;
        }
    }
    // The lock is released before the native call: the close re-enters ClearCapture through the
    // CloseVendor notice hook (a spinlock, not re-entrant), which labels it SERVER and drops the UI.
    void* vendorUi = InterlockedCompareExchangePointer(&g_lastVendorUi, nullptr, nullptr);
    const uint32_t error = SafeCloseVendorThroughClient(vendorIid, vendorUi);
    if (error == AC_INVENTORY_ERROR_NONE) ClearCapture(AC_VENDOR_CLOSE_USER);
    return error;
}
