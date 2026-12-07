// client_dialog.cpp -- v149 (#3326): the client's own yes/no questions for the dialog ring.
//
// DialogFactory::MakeCallbackDialogInCurrentUI (0x478830) raises the client's yes/no questions (@die,
// @house abandon, the PK and NPK altars, a volatile rare, a spell's removal, ...): it makes the dialog
// and keeps its callback against the dialog's context. The one detour here only notes which contexts
// are callback dialogs; the client still makes, queues and shows them exactly as before. Each tick
// the dialog ring asks which of them the client shows now (DialogFactory's current-dialog table), reads
// its text through the client's own StringInfo::GetString, and answers it by pressing the dialog's own
// Yes or No (ConfirmationDialog::ListenToElementMessage), which closes it and runs its callback as a
// click does. Live-verified with re/tools/frida/client_dialog_probe.js (re/offsets/client-dialogs.md).
// Every call into the client runs on the game thread (the object walk's tick).

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <string.h>

#include "MinHook.h"
#include "client_dialog.h"

// DialogFactory::MakeCallbackDialogInCurrentUI: static cdecl (PropertyCollection const&, callback),
// plain `ret`, returns the dialog's context.
static const uint32_t MAKE_CALLBACK_DIALOG_RVA = 0x078830u;
static const uint8_t MAKE_CALLBACK_DIALOG_PROLOGUE[] = {
    0x51, 0xA1, 0x2C, 0xE7, 0x83, 0x00, 0x8B, 0x4C, 0x24, 0x08 };
// DialogFactory's current dialog per type: a hash (buckets +0x64, count +0x6C; a node is key +0,
// next +4, DialogInfo +8, whose Dialog* is at +0x78). The callback dialogs use the default type, 2.
static const uint32_t CURRENT_DIALOG_TABLE_RVA = 0x419E28u;
static const uint32_t TABLE_BUCKETS = 0x64u;
static const uint32_t TABLE_COUNT = 0x6Cu;
static const uint32_t NODE_NEXT = 0x04u;
static const uint32_t NODE_DIALOG = 0x08u + 0x78u;
static const uint32_t DEFAULT_DIALOG_TYPE = 2u;
// ConfirmationDialog (element class 0x13): its vtable, and Dialog's m_nContext and m_cData.
static const uint32_t CONFIRMATION_DIALOG_VTABLE_RVA = 0x39EE28u;
static const uint32_t DIALOG_CONTEXT = 0x5F8u;
static const uint32_t DIALOG_DATA = 0x5FCu;
// PropertyCollection's hash: buckets +0x68, count +0x70; a node is key +0, next +4, value +0xC.
static const uint32_t PROPERTIES_BUCKETS = 0x68u;
static const uint32_t PROPERTIES_COUNT = 0x70u;
static const uint32_t PROPERTY_NODE_VALUE = 0x0Cu;
static const uint32_t PROPERTY_TEXT = 0xC5u;
// BasePropertyValue's StringInfo getter: thiscall(value, StringInfo*) -> bool, vtable +0xC0.
static const uint32_t VALUE_GET_STRING_INFO_SLOT = 0xC0u;
static const uint32_t STRING_INFO_SIZE = 144u;
static const uint32_t STRING_INFO_CTOR_RVA = 0x02DC80u;  // thiscall(this)
static const uint32_t STRING_INFO_DTOR_RVA = 0x02E590u;  // thiscall(this)
static const uint32_t STRING_INFO_GET_RVA = 0x02E980u;   // thiscall(this, PStringBase<ushort>*, bool), ret 8
static const uint32_t PSTRING_WIDE_DTOR_RVA = 0x0011B0u; // thiscall(this)
// ConfirmationDialog::ListenToElementMessage: thiscall(this, UIElementMessageInfo*); a click is
// idMessage 1 on idElement 0x17 (Yes) or 0x19 (No).
static const uint32_t LISTEN_TO_ELEMENT_MESSAGE_RVA = 0x076A30u;
static const uint32_t MESSAGE_CLICK = 1u;
static const uint32_t ELEMENT_YES = 0x17u;
static const uint32_t ELEMENT_NO = 0x19u;
// UIElementMessageListenResult lrStopProcessing: the dialog took the click (lrDefault, 0, means it didn't).
static const uint32_t LISTEN_HANDLED = 2u;

using MakeCallbackDialogFn = uint32_t (__cdecl*)(void* properties, void* callback);

// The contexts the factory made callback dialogs with, newest last. Written by the detour and read
// by the tick, both on the game thread. Thirty-two is far more than the client ever queues.
static const uint32_t REMEMBERED_CONTEXTS = 32u;
static uint32_t g_callbackContexts[REMEMBERED_CONTEXTS] = {};
static uint32_t g_nextContextSlot = 0u;
static MakeCallbackDialogFn g_originalMakeCallbackDialog = nullptr;
static void* g_makeCallbackDialogHook = nullptr;

static uintptr_t ModuleBase() {
    return reinterpret_cast<uintptr_t>(AcClientModule());
}

static uint32_t __cdecl HookedMakeCallbackDialog(void* properties, void* callback) {
    const MakeCallbackDialogFn original = g_originalMakeCallbackDialog;
    const uint32_t context = original ? original(properties, callback) : 0u;
    if (context != 0u) {
        g_callbackContexts[g_nextContextSlot] = context;
        g_nextContextSlot = (g_nextContextSlot + 1u) % REMEMBERED_CONTEXTS;
    }
    return context;
}

static bool IsCallbackContext(uint32_t context) {
    if (context == 0u) return false;
    for (uint32_t index = 0u; index < REMEMBERED_CONTEXTS; ++index) {
        if (g_callbackContexts[index] == context) return true;
    }
    return false;
}

// Calls whose prototypes were typed live in Frida go through an ESP save/restore, so a wrong
// argument count cannot unbalance the caller's stack (re/offsets/client-functions.md; the
// frida-probe skill's porting note).
static uint32_t SafeThiscall0(uintptr_t fn, void* self) {
    uint32_t result = 0u;
    volatile uint32_t savedEsp = 0u;
    __asm {
        mov  savedEsp, esp
        mov  ecx, self
        call fn
        mov  esp, savedEsp
        mov  result, eax
    }
    return result;
}

static uint32_t SafeThiscall1(uintptr_t fn, void* self, uint32_t first) {
    uint32_t result = 0u;
    volatile uint32_t savedEsp = 0u;
    __asm {
        mov  savedEsp, esp
        push first
        mov  ecx, self
        call fn
        mov  esp, savedEsp
        mov  result, eax
    }
    return result;
}

static uint32_t SafeThiscall2(uintptr_t fn, void* self, uint32_t first, uint32_t second) {
    uint32_t result = 0u;
    volatile uint32_t savedEsp = 0u;
    __asm {
        mov  savedEsp, esp
        push second
        push first
        mov  ecx, self
        call fn
        mov  esp, savedEsp
        mov  result, eax
    }
    return result;
}

// The ConfirmationDialog the factory shows now for the default type, or 0.
static uintptr_t FindShownDialog(uintptr_t base) {
    __try {
        const uintptr_t table = base + CURRENT_DIALOG_TABLE_RVA;
        const uintptr_t buckets = *reinterpret_cast<const uintptr_t*>(table + TABLE_BUCKETS);
        const uint32_t count = *reinterpret_cast<const uint32_t*>(table + TABLE_COUNT);
        if (!buckets || count == 0u) return 0u;
        uintptr_t node = *reinterpret_cast<const uintptr_t*>(buckets + (DEFAULT_DIALOG_TYPE % count) * 4u);
        for (uint32_t guard = 0u; node && guard < 256u; ++guard) {
            if (*reinterpret_cast<const uint32_t*>(node) == DEFAULT_DIALOG_TYPE) {
                const uintptr_t dialog = *reinterpret_cast<const uintptr_t*>(node + NODE_DIALOG);
                if (!dialog) return 0u;
                const uintptr_t vtable = *reinterpret_cast<const uintptr_t*>(dialog);
                return vtable == base + CONFIRMATION_DIALOG_VTABLE_RVA ? dialog : 0u;
            }
            node = *reinterpret_cast<const uintptr_t*>(node + NODE_NEXT);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return 0u;
}

// The shown callback dialog with this context, or 0.
static uintptr_t FindShownCallbackDialog(uintptr_t base, uint32_t context) {
    const uintptr_t dialog = FindShownDialog(base);
    if (!dialog) return 0u;
    __try {
        return *reinterpret_cast<const uint32_t*>(dialog + DIALOG_CONTEXT) == context ? dialog : 0u;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
}

uint32_t AcBridge_ShownClientDialog() {
    const uintptr_t base = ModuleBase();
    if (!base || !g_makeCallbackDialogHook) return 0u;
    const uintptr_t dialog = FindShownDialog(base);
    if (!dialog) return 0u;
    uint32_t context = 0u;
    __try {
        context = *reinterpret_cast<const uint32_t*>(dialog + DIALOG_CONTEXT);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
    return IsCallbackContext(context) ? context : 0u;
}

// The BasePropertyValue of key in a PropertyCollection, or 0.
static uintptr_t FindPropertyValue(uintptr_t properties, uint32_t key) {
    const uintptr_t buckets = *reinterpret_cast<const uintptr_t*>(properties + PROPERTIES_BUCKETS);
    const uint32_t count = *reinterpret_cast<const uint32_t*>(properties + PROPERTIES_COUNT);
    if (!buckets || count == 0u) return 0u;
    uintptr_t node = *reinterpret_cast<const uintptr_t*>(buckets + (key % count) * 4u);
    for (uint32_t guard = 0u; node && guard < 256u; ++guard) {
        if (*reinterpret_cast<const uint32_t*>(node) == key) {
            return *reinterpret_cast<const uintptr_t*>(node + PROPERTY_NODE_VALUE);
        }
        node = *reinterpret_cast<const uintptr_t*>(node + NODE_NEXT);
    }
    return 0u;
}

// The dialog's text as UTF-16 into wide (terminated, cut to capacity). False when it can't be read.
static bool ReadDialogWideText(uintptr_t base, uintptr_t dialog, wchar_t* wide, uint32_t capacity) {
    wide[0] = L'\0';
    __declspec(align(8)) uint8_t stringInfo[STRING_INFO_SIZE + 16u] = {};
    uint32_t text = 0u; // PStringBase<ushort>: one word, the wide characters
    bool constructed = false;
    bool read = false;
    __try {
        const uintptr_t value = FindPropertyValue(dialog + DIALOG_DATA, PROPERTY_TEXT);
        if (!value) return false;
        SafeThiscall0(base + STRING_INFO_CTOR_RVA, stringInfo);
        constructed = true;
        const uintptr_t getter = (*reinterpret_cast<const uintptr_t* const*>(value))[VALUE_GET_STRING_INFO_SLOT / 4u];
        if ((SafeThiscall1(getter, reinterpret_cast<void*>(value), reinterpret_cast<uint32_t>(stringInfo)) & 0xFFu) != 0u) {
            SafeThiscall2(base + STRING_INFO_GET_RVA, stringInfo, reinterpret_cast<uint32_t>(&text), 0u);
            if (const wchar_t* chars = reinterpret_cast<const wchar_t*>(text)) {
                uint32_t length = 0u;
                while (length + 1u < capacity && chars[length] != L'\0') {
                    wide[length] = chars[length];
                    ++length;
                }
                wide[length] = L'\0';
                read = true;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        read = false;
    }
    __try {
        if (text) SafeThiscall0(base + PSTRING_WIDE_DTOR_RVA, &text);
        if (constructed) SafeThiscall0(base + STRING_INFO_DTOR_RVA, stringInfo);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return read;
}

bool AcBridge_ReadClientDialogText(uint32_t context, char* out, uint32_t capacity, uint32_t* outFullLength) {
    *outFullLength = 0u;
    if (capacity == 0u) return false;
    out[0] = '\0';
    const uintptr_t base = ModuleBase();
    const uintptr_t dialog = base ? FindShownCallbackDialog(base, context) : 0u;
    if (!dialog) return false;
    static wchar_t wide[2048];
    if (!ReadDialogWideText(base, dialog, wide, 2048u)) return false;
    // Retail's texts may open with a line break (the mana stone's); the plate has its own spacing.
    const wchar_t* start = wide;
    while (*start == L'\n' || *start == L'\r' || *start == L' ') ++start;
    static char utf8[8192];
    const int written = WideCharToMultiByte(CP_UTF8, 0, start, -1, utf8, sizeof(utf8), nullptr, nullptr);
    if (written <= 0) return false;
    const uint32_t full = static_cast<uint32_t>(written - 1);
    uint32_t length = full < capacity - 1u ? full : capacity - 1u;
    // Cut on a character boundary, never inside a UTF-8 sequence.
    while (length > 0u && length < full && (static_cast<uint8_t>(utf8[length]) & 0xC0u) == 0x80u) --length;
    memcpy(out, utf8, length);
    out[length] = '\0';
    *outFullLength = full;
    return true;
}

bool AcBridge_AnswerClientDialog(uint32_t context, bool yes) {
    const uintptr_t base = ModuleBase();
    const uintptr_t dialog = base ? FindShownCallbackDialog(base, context) : 0u;
    if (!dialog) return false;
    // UIElementMessageInfo: idElement +0, pElement +4, idMessage +8, then params and points.
    __declspec(align(8)) uint32_t message[16] = {};
    message[0] = yes ? ELEMENT_YES : ELEMENT_NO;
    message[2] = MESSAGE_CLICK;
    uint32_t result = 0u;
    __try {
        result = SafeThiscall1(base + LISTEN_TO_ELEMENT_MESSAGE_RVA, reinterpret_cast<void*>(dialog),
            reinterpret_cast<uint32_t>(message));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    // Only a handled click answered it; anything else leaves the question open for the reader to ask again.
    return result == LISTEN_HANDLED;
}

bool AcBridge_InstallClientDialogHook() {
    if (g_makeCallbackDialogHook) return true;
    const uintptr_t base = ModuleBase();
    if (!base) return false;
    void* target = reinterpret_cast<void*>(base + MAKE_CALLBACK_DIALOG_RVA);
    bool matches = false;
    __try {
        matches = memcmp(target, MAKE_CALLBACK_DIALOG_PROLOGUE, sizeof(MAKE_CALLBACK_DIALOG_PROLOGUE)) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        matches = false;
    }
    if (!matches) {
        OutputDebugStringA("acbridge: MakeCallbackDialogInCurrentUI prologue mismatch; client dialogs not hooked\n");
        return false;
    }
    if (MH_CreateHook(target, reinterpret_cast<void*>(&HookedMakeCallbackDialog),
            reinterpret_cast<void**>(&g_originalMakeCallbackDialog)) != MH_OK ||
        MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        g_originalMakeCallbackDialog = nullptr;
        return false;
    }
    g_makeCallbackDialogHook = target;
    return true;
}

bool AcBridge_RemoveClientDialogHook() {
    if (!g_makeCallbackDialogHook) return true;
    const MH_STATUS removed = MH_RemoveHook(g_makeCallbackDialogHook);
    if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) return false;
    g_makeCallbackDialogHook = nullptr;
    g_originalMakeCallbackDialog = nullptr;
    memset(g_callbackContexts, 0, sizeof(g_callbackContexts));
    return true;
}
