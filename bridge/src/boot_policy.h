// boot_policy.h -- what the loader-launched boot DLL does, decided from its environment (#3127).
//
// acbridge_boot.dll is statically imported by acclient_mattekar.exe (import_inject.h), so the
// Windows loader initializes it before the client's entry point. It is the in-process replacement
// for MattekarHost's suspended-launch writes and acinject's remote injection: it applies the byte
// patches in DllMain, and from a one-shot hook on the client entry point it loads Decal and, at the
// character list, the real bridge. It does all this ONLY when MattekarHost launched the client,
// which the host signals with AC_BRIDGE_BOOT=1 in the environment; a bare run of the copy (or the
// loader binding the import in some other process) finds no marker and the boot DLL stays inert, so
// the client behaves exactly like retail. This header is the pure decision layer so
// bridge/tests/boot_policy_test.cpp exercises it; the system calls live in boot_dll.cpp.
#pragma once

#include <string>

namespace boot_policy {

// The export acclient_mattekar.exe imports; binding it is all that makes the loader map the boot
// DLL. The function body does nothing -- the work happens in DllMain and the entry hook.
inline const char* BootExportName() {
    return "AcBridgeBoot";
}

// The client entry point (AddressOfEntryPoint + image base; acclient has no ASLR). The boot DLL
// hooks this to run once after the loader finishes and before the client's own startup.
inline constexpr unsigned long ClientEntryPointVa() {
    return 0x5DF16Au;
}

// A reader of a process environment variable: returns the value, or std::nullopt when unset.
// Abstracted so the test drives decisions without touching the real environment.
struct Plan {
    bool bActive = false;       // AC_BRIDGE_BOOT=1: MattekarHost launched us; otherwise stay inert
    bool bHide = false;         // AC_BRIDGE_HIDE=1: apply the hidden-start patch
    bool bShareDats = false;    // AC_BRIDGE_BOOT_RODAT=1: the client opens DATs read-only, so share them
    std::wstring BridgeDll;     // AC_BRIDGE_BOOT_DLL: acbridge.dll to load at the character list
    std::wstring DecalInject;   // AC_BRIDGE_BOOT_DECAL: Decal's Inject.dll to load at the entry hook

    // The byte patches (intro skip, force windowed, multi-client) always run when active; the
    // hidden-start patch and the Decal/bridge loads are conditional on the fields above.
    bool bShouldLoadBridge() const { return bActive && !BridgeDll.empty(); }
    bool bShouldLoadDecal() const { return bActive && !DecalInject.empty(); }
};

// Build the plan from a getter `Get(name) -> (bHasValue, value)`. Only AC_BRIDGE_BOOT=1 activates;
// every other variable is read but ignored when inactive, so an inert boot DLL never patches or
// loads anything.
template <typename GetterType>
inline Plan PlanFromEnvironment(GetterType Get) {
    Plan Out;
    std::wstring Value;
    const auto Flag = [&](const wchar_t* Name) {
        return Get(Name, Value) && Value == L"1";
    };
    const auto Text = [&](const wchar_t* Name, std::wstring& OutValue) {
        if (Get(Name, OutValue) && !OutValue.empty()) {
            return;
        }
        OutValue.clear();
    };
    Out.bActive = Flag(L"AC_BRIDGE_BOOT");
    if (!Out.bActive) {
        return Out;  // inert: leave every other field at its default
    }
    Out.bHide = Flag(L"AC_BRIDGE_HIDE");
    Out.bShareDats = Flag(L"AC_BRIDGE_BOOT_RODAT");
    Text(L"AC_BRIDGE_BOOT_DLL", Out.BridgeDll);
    Text(L"AC_BRIDGE_BOOT_DECAL", Out.DecalInject);
    return Out;
}

}  // namespace boot_policy
