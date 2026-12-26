// The host's -flavor switch: what reaches the game, and what must stay the client's.
#include "../tools/flavor.h"
#include "../tools/native_launcher_login.h"

#include <cassert>
#include <cstdio>

int wmain() {
    using flavor::Find;
    using flavor::GameArgument;
    using Flags = std::vector<bool>;

    assert(!Find({}).Value);
    assert(!Find({L"-nomods"}).Value);
    assert(*Find({L"-flavor", L"beta"}).Value == L"beta");
    assert(*Find({L"-Flavor", L"test", L"-flavor", L"beta"}).Value == L"beta");

    // Beside a launcher's login, on either side of it: only the switch and its value are the
    // host's, and the login reads the same.
    const std::vector<std::wstring> Before{L"-flavor", L"beta", L"-a", L"acct", L"-v", L"pw", L"-h", L"host:9000"};
    assert((Find(Before).Positions == Flags{true, true, false, false, false, false, false, false}));
    const std::vector<std::wstring> After{L"-a", L"acct", L"-v", L"pw", L"-h", L"host:9000", L"-flavor", L"beta"};
    assert((Find(After).Positions == Flags{false, false, false, false, false, false, true, true}));
    for (const auto& Arguments : {Before, After}) {
        assert(lobby_login::HasLauncherLogin(Arguments));
        native_launcher_login::Request Login;
        assert(native_launcher_login::Parse(Arguments, Login).empty());
        const lobby_login::LauncherIdentity Identity = lobby_login::ReadLauncherIdentity(Arguments);
        assert(Identity.Account == L"acct" && Identity.Endpoint == L"host:9000");
    }
    assert(!lobby_login::HasLauncherLogin({L"-flavor", L"beta"}));

    // A login value is never the switch.
    const flavor::Switch Password = Find({L"-v", L"-flavor", L"-a", L"beta"});
    assert(!Password.Value && (Password.Positions == Flags{false, false, false, false}));

    // Without a value it does not swallow the login option after it.
    const flavor::Switch Bare = Find({L"-flavor", L"-a", L"acct"});
    assert(Bare.Value->empty() && (Bare.Positions == Flags{true, false, false}));
    assert(Find({L"-flavor"}).Value->empty());

    assert(GameArgument(L"beta") == L" -MattekarFlavor=beta");
    assert(GameArgument(L"Stable") == L" -MattekarFlavor=stable");
    assert(GameArgument(L"test") == L" -MattekarFlavor=test");
    for (const wchar_t* Unknown : {L"", L"nightly", L"beta -ExecCmds=quit"}) {
        assert(GameArgument(Unknown).empty());
    }

    std::printf("flavor_test: OK\n");
    return 0;
}
