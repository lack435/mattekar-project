// boot_policy decides what the loader-launched boot DLL does from its environment (#3127). The
// gate is AC_BRIDGE_BOOT=1: without it the plan is inert (no patches, no loads) so a bare run of
// acclient_mattekar.exe behaves like retail; with it, the flags and paths drive the conditional
// steps. Pure, so this drives it with a fake environment.
#include "../src/boot_policy.h"

#include <cassert>
#include <cstdio>
#include <map>
#include <string>

using boot_policy::Plan;
using boot_policy::PlanFromEnvironment;

namespace {

// A getter over an in-memory environment: present keys return their value, others are unset.
auto MakeGetter(const std::map<std::wstring, std::wstring>& Environment) {
    return [&Environment](const wchar_t* Name, std::wstring& OutValue) -> bool {
        const auto Found = Environment.find(Name);
        if (Found == Environment.end()) {
            return false;
        }
        OutValue = Found->second;
        return true;
    };
}

void TestInertWithoutMarker() {
    // Every other variable is set, but without AC_BRIDGE_BOOT the plan does nothing.
    std::map<std::wstring, std::wstring> Environment = {
        {L"AC_BRIDGE_HIDE", L"1"},
        {L"AC_BRIDGE_BOOT_RODAT", L"1"},
        {L"AC_BRIDGE_BOOT_DLL", L"C:\\mattekar\\acbridge.dll"},
        {L"AC_BRIDGE_BOOT_DECAL", L"C:\\Decal\\Inject.dll"},
    };
    const Plan Out = PlanFromEnvironment(MakeGetter(Environment));
    assert(!Out.bActive);
    assert(!Out.bHide);
    assert(!Out.bShareDats);
    assert(Out.BridgeDll.empty());
    assert(Out.DecalInject.empty());
    assert(!Out.bShouldLoadBridge());
    assert(!Out.bShouldLoadDecal());
    std::printf("TestInertWithoutMarker: ok\n");
}

void TestActivePlan() {
    std::map<std::wstring, std::wstring> Environment = {
        {L"AC_BRIDGE_BOOT", L"1"},
        {L"AC_BRIDGE_HIDE", L"1"},
        {L"AC_BRIDGE_BOOT_RODAT", L"1"},
        {L"AC_BRIDGE_BOOT_DLL", L"C:\\mattekar\\acbridge.dll"},
        {L"AC_BRIDGE_BOOT_DECAL", L"C:\\Decal\\Inject.dll"},
    };
    const Plan Out = PlanFromEnvironment(MakeGetter(Environment));
    assert(Out.bActive);
    assert(Out.bHide);
    assert(Out.bShareDats);
    assert(Out.BridgeDll == L"C:\\mattekar\\acbridge.dll");
    assert(Out.DecalInject == L"C:\\Decal\\Inject.dll");
    assert(Out.bShouldLoadBridge());
    assert(Out.bShouldLoadDecal());
    std::printf("TestActivePlan: ok\n");
}

void TestActiveMinimal() {
    // Active, no Decal, no hide: byte patches run (always, when active) and the bridge loads, but
    // Decal and the hidden-start patch do not.
    std::map<std::wstring, std::wstring> Environment = {
        {L"AC_BRIDGE_BOOT", L"1"},
        {L"AC_BRIDGE_BOOT_DLL", L"acbridge.dll"},
    };
    const Plan Out = PlanFromEnvironment(MakeGetter(Environment));
    assert(Out.bActive);
    assert(!Out.bHide);
    assert(!Out.bShareDats);
    assert(Out.bShouldLoadBridge());
    assert(!Out.bShouldLoadDecal());
    std::printf("TestActiveMinimal: ok\n");
}

void TestMarkerMustBeExactlyOne() {
    std::map<std::wstring, std::wstring> Environment = {{L"AC_BRIDGE_BOOT", L"0"}};
    assert(!PlanFromEnvironment(MakeGetter(Environment)).bActive);
    Environment[L"AC_BRIDGE_BOOT"] = L"true";
    assert(!PlanFromEnvironment(MakeGetter(Environment)).bActive);
    Environment[L"AC_BRIDGE_BOOT"] = L"1";
    assert(PlanFromEnvironment(MakeGetter(Environment)).bActive);
    std::printf("TestMarkerMustBeExactlyOne: ok\n");
}

void TestConstants() {
    assert(std::string(boot_policy::BootExportName()) == "AcBridgeBoot");
    assert(boot_policy::ClientEntryPointVa() == 0x5DF16Au);
    std::printf("TestConstants: ok\n");
}

}  // namespace

int main() {
    TestInertWithoutMarker();
    TestActivePlan();
    TestActiveMinimal();
    TestMarkerMustBeExactlyOne();
    TestConstants();
    std::printf("boot_policy_test: all passed\n");
    return 0;
}
