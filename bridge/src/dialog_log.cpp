// dialog_log.cpp -- see dialog_log.h. Moved out of client_display.cpp (#3502, where it covered only
// the bridge's forced display change) and widened to the bridge's lifetime (#4079).
//
// The slot never points into the bridge. It points at a gate: a few instructions in memory the
// bridge allocates once and never frees, which count the call in, call through a target pointer
// beside them (the logger while installed, the client's own pointer after removal), and count it
// out. Removal switches the target first and then requires the count to be zero, so a thread that
// read the slot at any moment either finds the client's pointer or is counted -- none can jump into
// an unloaded bridge, whatever thread it is.
#include "dialog_log.h"
#include "client_module.h"

#include <intrin.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "diag_log.h"
#include "display_reset_guard.h"

// acclient.exe (no ASLR; re/offsets/display-reset.md).
static const uint32_t MESSAGE_BOX_SLOT_RVA = 0x4373ACu;
static const uint32_t MESSAGE_BOX_CALL_RVA = 0x3D026u;
static const uint8_t MESSAGE_BOX_CALL_SIG[] = {0xFF, 0x15, 0xAC, 0x73, 0x83, 0x00};
static const uint32_t CLIENT_CODE_END_RVA = 0x390000u; // .text ends before the imports at 0x7930AC

using MessageBoxWFn = int(WINAPI*)(HWND, LPCWSTR, LPCWSTR, UINT);

// The gate's data page (read-write); its code page follows, made execute-read once written.
struct AcDialogGateData {
    volatile LONG Active;          // calls inside the gate
    void* volatile Target;         // what the gate calls
};

static uintptr_t g_ClientBase = 0u;
static MessageBoxWFn* g_Slot = nullptr;
static uint8_t* g_GateCode = nullptr;
static AcDialogGateData* g_Gate = nullptr;
// The client's pointer: the unicows stub, or what that stub bound the slot to on its first call.
static void* volatile g_ClientMessageBox = nullptr;
static bool g_bInstalled = false;
static volatile LONG g_ForcedChange = 0;
// The thread whose dialogs are held (0 = none), and how many this hold has answered.
static volatile LONG g_HoldThreadId = 0;
static volatile LONG g_HeldCount = 0;

static int WINAPI LoggedMessageBoxW(HWND Owner, LPCWSTR Text, LPCWSTR Caption, UINT Type);

// lock inc [Active]; push the four stdcall arguments again; call [Target]; lock dec [Active];
// ret 16. eax (the dialog's answer) passes through.
static bool CreateGate() {
    if (g_GateCode) {
        return true;
    }
    uint8_t* const Pages = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x2000, MEM_COMMIT | MEM_RESERVE,
                                                              PAGE_READWRITE));
    if (!Pages) {
        return false;
    }
    AcDialogGateData* const Data = reinterpret_cast<AcDialogGateData*>(Pages);
    uint8_t* const Code = Pages + 0x1000;
    const uint32_t ActiveAddress = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&Data->Active));
    const uint32_t TargetAddress = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&Data->Target));
    uint8_t Bytes[] = {
        0xF0, 0xFF, 0x05, 0, 0, 0, 0,   // lock inc dword ptr [Active]
        0xFF, 0x74, 0x24, 0x10,         // push dword ptr [esp+10h]  (Type)
        0xFF, 0x74, 0x24, 0x10,         // push dword ptr [esp+10h]  (Caption)
        0xFF, 0x74, 0x24, 0x10,         // push dword ptr [esp+10h]  (Text)
        0xFF, 0x74, 0x24, 0x10,         // push dword ptr [esp+10h]  (Owner)
        0xFF, 0x15, 0, 0, 0, 0,         // call dword ptr [Target]
        0xF0, 0xFF, 0x0D, 0, 0, 0, 0,   // lock dec dword ptr [Active]
        0xC2, 0x10, 0x00,               // ret 10h
    };
    memcpy(Bytes + 3, &ActiveAddress, 4);
    memcpy(Bytes + 25, &TargetAddress, 4);
    memcpy(Bytes + 32, &ActiveAddress, 4);
    memcpy(Code, Bytes, sizeof(Bytes));
    DWORD Previous = 0;
    if (!VirtualProtect(Code, 0x1000, PAGE_EXECUTE_READ, &Previous)) {
        VirtualFree(Pages, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), Code, sizeof(Bytes));
    Data->Active = 0;
    Data->Target = nullptr;
    g_Gate = Data;
    g_GateCode = Code;
    return true;
}

// ASCII for the log: anything else becomes '?', line breaks a space.
static void NarrowForLog(LPCWSTR Text, char* OutText, size_t Size) {
    size_t Length = 0u;
    __try {
        if (Text) {
            for (; Text[Length] != L'\0' && Length + 1u < Size; ++Length) {
                const wchar_t Character = Text[Length];
                OutText[Length] = (Character == L'\r' || Character == L'\n') ? ' '
                    : (Character >= 0x20 && Character < 0x7F) ? static_cast<char>(Character) : '?';
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    OutText[Length] = '\0';
}

// Up to eight words on the stack that point into the client's code, innermost first: the return
// addresses of the retail path that raised the dialog (a raw scan, as the #3937 dump was read;
// an occasional data word in range is expected).
static void DescribeClientStack(const void* Frame, char* OutText, size_t Size) {
    size_t Used = 0u;
    OutText[0] = '\0';
    int Found = 0;
    // Never past the top of this thread's stack: a call near it would read off the end.
    const NT_TIB* const Tib = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
    const uintptr_t StackTop = reinterpret_cast<uintptr_t>(Tib->StackBase);
    const uintptr_t Start = reinterpret_cast<uintptr_t>(Frame);
    const int Words = Start < StackTop ? static_cast<int>((StackTop - Start) / sizeof(uint32_t)) : 0;
    __try {
        const uint32_t* Word = static_cast<const uint32_t*>(Frame);
        for (int Index = 0; Index < 256 && Index < Words && Found < 8; ++Index) {
            const uint32_t Value = Word[Index];
            if (Value > g_ClientBase + 0x1000u && Value < g_ClientBase + CLIENT_CODE_END_RVA) {
                const int Written = _snprintf_s(OutText + Used, Size - Used, _TRUNCATE, "%s0x%06X",
                                                Found ? " " : "", Value);
                if (Written < 0) {
                    break;
                }
                Used += static_cast<size_t>(Written);
                ++Found;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// No Direct3D call here: the dialog can be raised in the middle of a reset. The device state is
// what the guard last saw at a safe point; the session query is not Direct3D.
static void LogDialog(LPCWSTR Text, LPCWSTR Caption, const void* Frame, bool bHeld) {
    char NarrowCaption[64];
    char NarrowText[384];
    char Stack[96];
    char Session[96];
    char Device[160];
    NarrowForLog(Caption, NarrowCaption, sizeof(NarrowCaption));
    NarrowForLog(Text, NarrowText, sizeof(NarrowText));
    DescribeClientStack(Frame, Stack, sizeof(Stack));
    AcBridge_DescribeSession(Session, sizeof(Session));
    AcBridge_DescribeLastDeviceCheck(Device, sizeof(Device));
    // Three lines: a diag line holds AC_DIAG_TEXT_MAX (256) characters.
    AcBridge_DiagLogf("retail raised \"%s\"%s: %s",
                      NarrowCaption,
                      bHeld ? " inside the bridge's device rebuild (held, not shown)"
                      : InterlockedCompareExchange(&g_ForcedChange, 0, 0) ? " during the bridge's forced display change" : "",
                      NarrowText);
    AcBridge_DiagLogf("retail dialog context: %s; %s", Device, Session);
    AcBridge_DiagLogf("retail dialog client stack: %s", Stack[0] ? Stack : "none");
}

static int WINAPI LoggedMessageBoxW(HWND Owner, LPCWSTR Text, LPCWSTR Caption, UINT Type) {
    const LONG HoldThreadId = InterlockedCompareExchange(&g_HoldThreadId, 0, 0);
    const bool bHeld = HoldThreadId != 0 && HoldThreadId == static_cast<LONG>(GetCurrentThreadId());
    // The caller's frame (the gate's, then retail's): just above this function's own arguments.
    LogDialog(Text, Caption, reinterpret_cast<const uint8_t*>(_AddressOfReturnAddress()) + 20, bHeld);
    if (bHeld) {
        // DisplayFinalString discards MessageBoxW's answer, so this is the user pressing OK at once.
        InterlockedIncrement(&g_HeldCount);
        return IDOK;
    }
    const MessageBoxWFn Client = reinterpret_cast<MessageBoxWFn>(
        InterlockedCompareExchangePointer(&g_ClientMessageBox, nullptr, nullptr));
    const int Result = Client ? Client(Owner, Text, Caption, Type) : 0;
    AcBridge_DiagLogf("retail dialog answered (%d)", Result);
    // The unicows stub may bind the slot to the resolved function on its first call: take that as
    // the client's pointer and put the gate back.
    __try {
        MessageBoxWFn* const Slot = g_Slot;
        const MessageBoxWFn Bound = Slot ? *Slot : nullptr;
        const MessageBoxWFn Gate = reinterpret_cast<MessageBoxWFn>(g_GateCode);
        if (Bound && Bound != Gate &&
            InterlockedCompareExchangePointer(reinterpret_cast<PVOID volatile*>(Slot),
                reinterpret_cast<PVOID>(Gate), reinterpret_cast<PVOID>(Bound)) ==
                reinterpret_cast<PVOID>(Bound)) {
            InterlockedExchangePointer(&g_ClientMessageBox, reinterpret_cast<PVOID>(Bound));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return Result;
}

bool AcBridge_InstallDialogLog() {
    if (g_bInstalled) {
        return true;
    }
    const uintptr_t Base = reinterpret_cast<uintptr_t>(AcClientModule());
    if (!Base || !CreateGate()) {
        return false;
    }
    __try {
        const uint8_t* Call = reinterpret_cast<const uint8_t*>(Base + MESSAGE_BOX_CALL_RVA);
        for (size_t Index = 0; Index < sizeof(MESSAGE_BOX_CALL_SIG); ++Index) {
            if (Call[Index] != MESSAGE_BOX_CALL_SIG[Index]) {
                return false;
            }
        }
        MessageBoxWFn* const Slot = reinterpret_cast<MessageBoxWFn*>(Base + MESSAGE_BOX_SLOT_RVA);
        const MessageBoxWFn Client = *Slot;
        if (!Client || Client == reinterpret_cast<MessageBoxWFn>(g_GateCode)) {
            return false;
        }
        g_ClientBase = Base;
        g_Slot = Slot;
        InterlockedExchangePointer(&g_ClientMessageBox, reinterpret_cast<PVOID>(Client));
        // The gate calls the logger before any caller can reach the gate.
        InterlockedExchangePointer(&g_Gate->Target, reinterpret_cast<PVOID>(&LoggedMessageBoxW));
        if (InterlockedCompareExchangePointer(reinterpret_cast<PVOID volatile*>(Slot),
                reinterpret_cast<PVOID>(g_GateCode), reinterpret_cast<PVOID>(Client)) !=
                reinterpret_cast<PVOID>(Client)) {
            InterlockedExchangePointer(&g_Gate->Target, reinterpret_cast<PVOID>(Client));
            return false;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    g_bInstalled = true;
    return true;
}

bool AcBridge_RemoveDialogLog(DWORD renderThreadId) {
    (void)renderThreadId;  // the gate's count covers every thread
    if (!g_bInstalled) {
        return true;
    }
    // From here a new call through the gate reaches the client directly. Then no call may still be
    // inside: an open dialog, or a caller that entered before the switch and may be in the logger.
    const PVOID Client = InterlockedCompareExchangePointer(&g_ClientMessageBox, nullptr, nullptr);
    InterlockedExchangePointer(&g_Gate->Target, Client);
    if (InterlockedCompareExchange(&g_Gate->Active, 0, 0) != 0) {
        InterlockedExchangePointer(&g_Gate->Target, reinterpret_cast<PVOID>(&LoggedMessageBoxW));
        return false;
    }
    // Hand the slot back too, if it is still the gate; anything else is not the bridge's to undo.
    // The gate itself stays (never freed): a thread holding its address still lands on the client.
    __try {
        InterlockedCompareExchangePointer(reinterpret_cast<PVOID volatile*>(g_Slot), Client,
                                          reinterpret_cast<PVOID>(g_GateCode));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    g_bInstalled = false;
    return true;
}

void AcBridge_DialogLogTick() {
    if (!g_bInstalled) {
        return;
    }
    __try {
        MessageBoxWFn* const Slot = g_Slot;
        const MessageBoxWFn Gate = reinterpret_cast<MessageBoxWFn>(g_GateCode);
        const MessageBoxWFn Bound = *Slot;
        if (Bound && Bound != Gate &&
            InterlockedCompareExchangePointer(reinterpret_cast<PVOID volatile*>(Slot),
                reinterpret_cast<PVOID>(Gate), reinterpret_cast<PVOID>(Bound)) ==
                reinterpret_cast<PVOID>(Bound)) {
            InterlockedExchangePointer(&g_ClientMessageBox, reinterpret_cast<PVOID>(Bound));
            AcBridge_DiagLogf("retail dialog logger: the slot was rebound past the gate (0x%08lX); "
                              "routed through the gate again", static_cast<unsigned long>(
                              reinterpret_cast<uintptr_t>(Bound)));
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void AcBridge_DialogLogNoteForcedChange(bool bActive) {
    InterlockedExchange(&g_ForcedChange, bActive ? 1 : 0);
}

bool AcBridge_DialogLogHoldBegin() {
    if (!g_bInstalled) {
        return false;
    }
    InterlockedExchange(&g_HeldCount, 0);
    InterlockedExchange(&g_HoldThreadId, static_cast<LONG>(GetCurrentThreadId()));
    return true;
}

uint32_t AcBridge_DialogLogHoldEnd() {
    InterlockedExchange(&g_HoldThreadId, 0);
    return static_cast<uint32_t>(InterlockedExchange(&g_HeldCount, 0));
}
