// loader_client places the loader-launch client copy and boot DLL in the AC folder (#3127). The
// path and staleness helpers are pure; this checks them (the file IO in Ensure is exercised live).
#include "../tools/loader_client.h"

#include <cassert>
#include <cstdio>
#include <string>

namespace {

void TestPaths() {
    const std::wstring Acclient = L"C:\\Turbine\\Asheron's Call\\acclient.exe";
    assert(loader_client::CopyPath(Acclient) ==
           L"C:\\Turbine\\Asheron's Call\\acclient_mattekar.exe");
    assert(loader_client::BootDllDestination(Acclient) ==
           L"C:\\Turbine\\Asheron's Call\\acbridge_boot.dll");
    // A bare name (no directory) still yields usable names in the current directory.
    assert(loader_client::CopyPath(L"acclient.exe") == L"acclient_mattekar.exe");
    // Forward slashes are accepted too.
    assert(loader_client::CopyPath(L"C:/AC/acclient.exe") == L"C:/AC\\acclient_mattekar.exe");
    std::printf("TestPaths: ok\n");
}

void TestNeedsRegeneration() {
    // Missing copy: always regenerate.
    assert(loader_client::NeedsRegeneration(false, 0, 100, 50));
    // Copy newer than both inputs: current.
    assert(!loader_client::NeedsRegeneration(true, 200, 100, 150));
    // Copy older than the source client: stale.
    assert(loader_client::NeedsRegeneration(true, 90, 100, 50));
    // Copy older than the boot DLL: stale (a new boot DLL must take effect).
    assert(loader_client::NeedsRegeneration(true, 120, 100, 150));
    // Equal times count as current (not older than).
    assert(!loader_client::NeedsRegeneration(true, 100, 100, 100));
    std::printf("TestNeedsRegeneration: ok\n");
}

void TestContract() {
    assert(std::string(loader_client::BootDllImportName()) == "acbridge_boot.dll");
    assert(std::string(loader_client::BootExportName()) == "AcBridgeBoot");
    std::printf("TestContract: ok\n");
}

}  // namespace

int main() {
    TestPaths();
    TestNeedsRegeneration();
    TestContract();
    std::printf("loader_client_test: all passed\n");
    return 0;
}
