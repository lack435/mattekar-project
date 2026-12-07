// Which backend a MattekarHost launch runs (ADR 0059 stage 5): native by default; on a developer's
// host, retail when the launch or its config asks for it; in a player install, always native.
#include "../tools/host_backend.h"

#include <cassert>
#include <cstdio>

int wmain() {
    using host_backend::Backend;
    using host_backend::Choose;

    // A shortcut or the front door with no arguments: the player default.
    assert(Choose({}, L"", false).Kind == Backend::Native);
    assert(Choose({L"-nomods"}, L"", false).Kind == Backend::Native);

    // A developer's MattekarHost.cfg can keep every launch on retail (or say native explicitly).
    assert(Choose({}, L"retail", false).Kind == Backend::Retail);
    assert(Choose({}, L"Retail", false).Kind == Backend::Retail);
    assert(Choose({}, L"native", false).Kind == Backend::Native);
    // An unknown value is no choice.
    assert(Choose({}, L"acclient", false).Kind == Backend::Native);

    // A launcher login uses the native one-shot credential handoff by default.
    const std::vector<std::wstring> Launcher{L"-a", L"acct", L"-v", L"pw", L"-h", L"host:9000"};
    assert(Choose(Launcher, L"", false).Kind == Backend::Native);
    assert(Choose(Launcher, L"retail", false).Kind == Backend::Retail);

    // The launch switch wins over the config and the launcher arguments.
    assert(Choose({L"-MattekarBackend=retail"}, L"native", false).Kind == Backend::Retail);
    assert(Choose({L"-MattekarBackend=native"}, L"retail", false).Kind == Backend::Native);
    assert(Choose({L"-MattekarBackend=native", L"-a", L"acct"}, L"", false).Kind == Backend::Native);
    assert(Choose({L"-mattekarbackend=RETAIL"}, L"", false).Kind == Backend::Retail);
    // An option's value is never the switch: here it is a character name.
    assert(Choose({L"-user", L"-MattekarBackend=retail"}, L"", false).Kind == Backend::Native);
    // An unrecognized switch value falls through to the next rule.
    assert(Choose({L"-MattekarBackend=gdle"}, L"retail", false).Kind == Backend::Retail);

    // A player install runs native only (#6607): a retail request from an older install's config or
    // a switch starts native and names what it ignored; native and the default are unchanged.
    assert(Choose({}, L"retail", true).Kind == Backend::Native);
    assert(std::wstring(Choose({}, L"retail", true).Reason).find(L"backend=retail") == 0);
    assert(Choose({L"-MattekarBackend=retail"}, L"", true).Kind == Backend::Native);
    assert(std::wstring(Choose({L"-MattekarBackend=retail"}, L"", true).Reason).find(L"-MattekarBackend=retail") == 0);
    assert(Choose(Launcher, L"retail", true).Kind == Backend::Native);
    assert(Choose({L"-MattekarBackend=native"}, L"retail", true).Kind == Backend::Native);
    assert(Choose({}, L"", true).Kind == Backend::Native);

    // The host leaves its switch out of the client's arguments, but never an option's value.
    const std::vector<bool> Positions = host_backend::SwitchPositions(
        {L"-MattekarBackend=retail", L"-a", L"-MattekarBackend=retail", L"-rodat", L"on"});
    assert((Positions == std::vector<bool>{true, false, false, false, false}));

    std::printf("host_backend_test: OK\n");
    return 0;
}
