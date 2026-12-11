// ADR 0047 front door logic: version validation, current.json parsing, argument forwarding, and
// which host it starts.
#include "../tools/front_door.h"

#include <cassert>
#include <cstdio>
#include <set>
#include <vector>
#include <shellapi.h>

#pragma comment(lib, "shell32.lib")

// Round-trip: what the host's CommandLineToArgvW sees for the forwarded string.
static std::vector<std::wstring> Tokens(const std::wstring& line) {
    int count = 0;
    std::wstring withExe = L"host.exe " + line;
    wchar_t** argv = CommandLineToArgvW(withExe.c_str(), &count);
    std::vector<std::wstring> out;
    for (int i = 1; i < count; ++i) {
        out.emplace_back(argv[i]);
    }
    LocalFree(argv);
    return out;
}

int wmain() {
    using namespace front_door;

    // Versions: YYYY.MM.DD.N, N >= 1 without a leading zero, nothing that could name another folder.
    assert(IsVersion(L"2026.09.26.1"));
    assert(IsVersion(L"2026.09.26.123456"));
    for (const wchar_t* bad : {L"", L"2026.9.26.1", L"2026.09.26.0", L"2026.09.26.01",
                               L"2026.09.26", L"2026.09.26.1.2", L"..\\..\\x", L"2026.09.26.1\\..",
                               L"2026.09.26.1234567", L"abcd.09.26.1"}) {
        assert(!IsVersion(bad));
    }

    // current.json as setup writes it (canonical JSON), and damaged forms.
    auto version = ParseCurrentVersion("{\n  \"channel\": \"stable\",\n  \"version\": \"2026.09.26.2\"\n}\n");
    assert(version && *version == L"2026.09.26.2");
    assert(ParseCurrentVersion("{\"version\":\"2026.09.26.3\"}").value() == L"2026.09.26.3");
    assert(!ParseCurrentVersion(""));
    assert(!ParseCurrentVersion("{\"channel\": \"stable\"}"));
    assert(!ParseCurrentVersion("{\"version\": 20260926}"));
    assert(!ParseCurrentVersion("{\"version\": \"..\\\\..\\\\evil\"}"));
    assert(!ParseCurrentVersion("{\"version\": \"2026.09.26.1"));

    // Arguments reach the host exactly, minus the front door's own -noupdate.
    const wchar_t* argv[] = {L"Mattekar.exe", L"-a", L"acct", L"-v", L"p w\"d\\", L"-noupdate",
                             L"-h", L"127.0.0.1:9000", L"-user", L"Refive"};
    bool noUpdate = false;
    auto forwarded = Tokens(ForwardedArgs(10, argv, &noUpdate));
    assert(noUpdate);
    assert((forwarded == std::vector<std::wstring>{L"-a", L"acct", L"-v", L"p w\"d\\", L"-h",
                                                   L"127.0.0.1:9000", L"-user", L"Refive"}));

    // A password that is literally "-noupdate" is a value, not the flag: it is forwarded.
    const wchar_t* valueArgv[] = {L"Mattekar.exe", L"-v", L"-noupdate", L"-a", L"acct"};
    noUpdate = true;
    forwarded = Tokens(ForwardedArgs(5, valueArgv, &noUpdate));
    assert(!noUpdate);
    assert((forwarded == std::vector<std::wstring>{L"-v", L"-noupdate", L"-a", L"acct"}));

    // -console (either spelling, any case) asks for the host's console window and never reaches
    // the host; as the value of -v it is a password like any other.
    const wchar_t* consoleArgv[] = {L"Mattekar.exe", L"-a", L"acct", L"--Console", L"-v", L"-console"};
    bool console = false;
    forwarded = Tokens(ForwardedArgs(6, consoleArgv, &noUpdate, &console));
    assert(console && !noUpdate);
    assert((forwarded == std::vector<std::wstring>{L"-a", L"acct", L"-v", L"-console"}));
    const wchar_t* singleDash[] = {L"Mattekar.exe", L"-console"};
    assert(ForwardedArgs(2, singleDash, nullptr, &console).empty() && console);
    forwarded = Tokens(ForwardedArgs(5, valueArgv, &noUpdate, &console));
    assert(!console);

    // No arguments (a double-click, or a future in-game login) forwards nothing.
    const wchar_t* bare[] = {L"Mattekar.exe"};
    assert(ForwardedArgs(1, bare).empty());
    assert(!IsSetupLaunch(1, bare));
    const wchar_t* setupLaunch[] = {L"Mattekar.exe", L"--setup"};
    assert(IsSetupLaunch(2, setupLaunch));
    const wchar_t* setupValue[] = {L"Mattekar.exe", L"-h", L"--setup"};
    assert(!IsSetupLaunch(3, setupValue));
    assert((Tokens(ForwardedArgs(3, setupValue)) == std::vector<std::wstring>{L"-h", L"--setup"}));

    // The host is the version's game\MattekarHost.exe (#1751); the name before the rename,
    // achost.exe, is not a host (#1827).
    const std::wstring game = L"C:\\Users\\p\\AppData\\Local\\Mattekar\\versions\\2026.09.26.1\\game\\";
    auto folderWith = [](std::set<std::wstring> files) {
        return [files](const std::wstring& path) { return files.count(path) != 0; };
    };
    const std::wstring root = L"C:\\Users\\p\\AppData\\Local\\Mattekar";
    assert(HostPath(root, L"2026.09.26.1", folderWith({game + L"MattekarHost.exe"})) ==
           game + L"MattekarHost.exe");
    assert(HostPath(root, L"2026.09.26.1", folderWith({game + L"achost.exe"})).empty());
    assert(HostPath(root, L"2026.09.26.1", folderWith({})).empty());
    // Another version's host is not this version's.
    assert(HostPath(root, L"2026.09.26.2", folderWith({game + L"MattekarHost.exe"})).empty());
    assert(SetupPath(L"C:\\M", L"2026.09.26.1") ==
           L"C:\\M\\versions\\2026.09.26.1\\setup\\MattekarSetup.exe");

    // update.json: only an explicit "checks": false turns the launch-time check off.
    assert(ParseChecksEnabled("{\n  \"base_url\": \"https://x/player/\",\n  \"checks\": true\n}\n"));
    assert(!ParseChecksEnabled("{\n  \"base_url\": \"https://x/player/\",\n  \"checks\": false\n}\n"));
    assert(!ParseChecksEnabled("{\"checks\":false}"));
    assert(ParseChecksEnabled("{}"));
    assert(ParseChecksEnabled("not json"));

    // The updater gets the root and nothing of the launcher's (the login stays with the host).
    const std::wstring updater =
        SetupCommandLine(L"C:\\Users\\p q\\Mattekar\\versions\\2026.09.26.1\\setup\\MattekarSetup.exe",
                         L"C:\\Users\\p q\\Mattekar", L"--check-update");
    assert((Tokens(updater) ==
            std::vector<std::wstring>{L"C:\\Users\\p q\\Mattekar\\versions\\2026.09.26.1\\setup\\MattekarSetup.exe",
                                      L"--check-update", L"--root", L"C:\\Users\\p q\\Mattekar"}));

    const std::wstring setupRoot = L"C:\\Users\\p q\\Mattekar-test";
    const auto updated = ParseCurrentVersion("{\"version\":\"2026.09.26.3\"}");
    assert(updated);
    const auto setup = SetupPath(setupRoot, *updated);
    assert((Tokens(SetupCommandLine(setup, setupRoot, L"--game-data-folders")) ==
            std::vector<std::wstring>{L"C:\\Users\\p q\\Mattekar-test\\versions\\2026.09.26.3\\setup\\MattekarSetup.exe",
                                      L"--game-data-folders", L"--root", setupRoot}));

    std::puts("front_door_test: ok");
    return 0;
}
