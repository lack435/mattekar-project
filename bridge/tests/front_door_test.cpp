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

    // The host's -flavor switch passes through beside a login; the front door's own switch after it
    // is still taken.
    const wchar_t* flavorArgv[] = {L"Mattekar.exe", L"-flavor", L"beta", L"-noupdate", L"-a", L"acct"};
    forwarded = Tokens(ForwardedArgs(6, flavorArgv, &noUpdate));
    assert(noUpdate);
    assert((forwarded == std::vector<std::wstring>{L"-flavor", L"beta", L"-a", L"acct"}));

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

    // update.json: absent background_updates defaults on for test and off for beta/stable;
    // an explicit choice always wins on every channel.
    assert(ParseBackgroundUpdatesEnabled("{\"channel\": \"test\"}"));
    assert(!ParseBackgroundUpdatesEnabled("{\"channel\": \"beta\"}"));
    assert(!ParseBackgroundUpdatesEnabled("{\"channel\": \"stable\"}"));
    assert(ParseBackgroundUpdatesEnabled("{\"channel\": \"beta\", \"background_updates\": true}"));
    assert(!ParseBackgroundUpdatesEnabled("{\"channel\": \"test\", \"background_updates\": false}"));
    assert(!ParseBackgroundUpdatesEnabled("{\n  \"channel\": \"test\",\n  \"background_updates\":false\n}"));
    assert(ParseBackgroundUpdatesEnabled("{}", "test"));
    assert(!ParseBackgroundUpdatesEnabled("{}", "beta"));
    assert(!ParseBackgroundUpdatesEnabled("{\"checks\": true}"));

    // Per-root stop event naming: ASCII case- and trailing-slash-insensitive, locale-independent
    // on Unicode paths (exact match with BackgroundEnvironment.RootEventSuffix in C#).
    assert(RootEventSuffix(L"C:\\Users\\p\\AppData\\Local\\Mattekar-test\\") ==
           RootEventSuffix(L"c:/users/p/appdata/local/mattekar-test"));
    assert(RootEventSuffix(L"C:\\Users\\p\\AppData\\Local\\Mattekar-test") !=
           RootEventSuffix(L"C:\\Users\\p\\AppData\\Local\\Mattekar-beta"));
    assert(RootEventSuffix(L"C:\\Users\\J\u00f6hn\\Caf\u00e9\\Mattekar-test\\") == L"648d49b1a02ea6f3");
    assert(RootEventSuffix(L"c:/users/J\u00f6hn/Caf\u00e9/mattekar-test") == L"648d49b1a02ea6f3");
    assert(PrepareStopEventName(L"C:\\M").rfind(L"Local\\MattekarBgPrepareStop-", 0) == 0);
    assert(RootEventSuffix(L"C:\\M").size() == 16);

    const std::wstring bgCmd = BackgroundUpdateCommandLine(
        L"C:\\M\\versions\\2026.09.26.1\\setup\\MattekarSetup.exe", L"C:\\M", 4242);
    assert((Tokens(bgCmd) ==
            std::vector<std::wstring>{L"C:\\M\\versions\\2026.09.26.1\\setup\\MattekarSetup.exe",
                                      L"--background-update", L"--root", L"C:\\M",
                                      L"--watch-pid", L"4242"}));

    // A moved install's earlier copy goes only once the game has noted a normal close, and only when there is one
    // (#10392, #10453).
    assert(MoveRecordPath(L"D:\\M") == L"D:\\M\\move.json");
    assert(MovePlayedPath(L"D:\\M") == L"D:\\M\\move.played");
    const DWORD none = INVALID_FILE_ATTRIBUTES;
    assert(ShouldFinishMove(FILE_ATTRIBUTE_NORMAL, FILE_ATTRIBUTE_NORMAL));
    assert(!ShouldFinishMove(FILE_ATTRIBUTE_NORMAL, none));
    assert(!ShouldFinishMove(FILE_ATTRIBUTE_NORMAL, FILE_ATTRIBUTE_DIRECTORY));
    assert(!ShouldFinishMove(none, FILE_ATTRIBUTE_NORMAL));
    assert(!ShouldFinishMove(FILE_ATTRIBUTE_DIRECTORY, FILE_ATTRIBUTE_NORMAL));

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
    assert((Tokens(SetupCommandLine(setup, setupRoot, nullptr)) ==
            std::vector<std::wstring>{L"C:\\Users\\p q\\Mattekar-test\\versions\\2026.09.26.3\\setup\\MattekarSetup.exe",
                                      L"--root", setupRoot}));

    // #8405: a start Windows Security refused reads calmly and says how to allow it; any other
    // failure keeps its code.
    for (DWORD blocked : {static_cast<DWORD>(ERROR_VIRUS_INFECTED), static_cast<DWORD>(ERROR_VIRUS_DELETED)}) {
        assert(IsWindowsSecurityBlock(blocked));
        const std::wstring message = StartFailureMessage(L"start its host", L"C:\\M\\MattekarHost.exe", blocked);
        assert(message.find(L"Protection history") != std::wstring::npos);
        assert(message.find(L"virus") == std::wstring::npos && message.find(L"unwanted") == std::wstring::npos);
    }
    assert(!IsWindowsSecurityBlock(ERROR_FILE_NOT_FOUND));
    assert(!IsWindowsSecurityBlock(ERROR_ACCESS_DENIED));
    assert(StartFailureMessage(L"open Setup", L"C:\\M\\MattekarSetup.exe", ERROR_FILE_NOT_FOUND) ==
           L"Mattekar could not open Setup (error 2).\n\nRun MattekarSetup to repair it.");

    // #9057: "Run as administrator" on a Mattekar file, or a file this account may not open, says so.
    // The program named is the one Windows refused, such as the game itself (review of #9057).
    const std::wstring elevated =
        StartFailureMessage(L"start the game", L"C:\\M\\versions\\1\\game\\Mattekar.exe", ERROR_ELEVATION_REQUIRED);
    assert(elevated.find(L"Compatibility tab") != std::wstring::npos);
    assert(elevated.find(L"Right-click Mattekar.exe in C:\\M\\versions\\1\\game,") != std::wstring::npos);
    assert(elevated.find(L"MattekarHost.exe") == std::wstring::npos);
    assert(StartFailureMessage(L"start its host", L"C:\\M\\MattekarHost.exe", ERROR_ACCESS_DENIED).find(L"denied access") != std::wstring::npos);
    assert(UnreadableRecordMessage(ERROR_ACCESS_DENIED).find(L"denied access") != std::wstring::npos);
    assert(UnreadableRecordMessage(ERROR_FILE_NOT_FOUND).find(L"is missing") != std::wstring::npos);

    std::puts("front_door_test: ok");
    return 0;
}
