#include "../tools/host_startup.h"
#include <assert.h>
#include <map>

int main() {
    std::map<uint32_t, uint32_t> Memory;
    const auto ReadWord = [&](uint32_t Address, uint32_t& Value) {
        const auto Found = Memory.find(Address);
        if (Found == Memory.end()) return false;
        Value = Found->second;
        return true;
    };
    // Startup can expose a game window while UIFlow or its roster is absent.
    assert(!IsHostClientAtCharacterList(ReadWord));
    Memory[0x83E72Cu] = 0;
    assert(!IsHostClientAtCharacterList(ReadWord));
    Memory[0x83E72Cu] = 0x1000u;
    Memory[0x108Cu] = 0;
    Memory[0x1094u] = 0x2000u;
    Memory[0x2000u] = 0x7C3FB0u;
    Memory[0x1098u] = 0x3000u;
    Memory[0x3048u] = 1;
    assert(!IsHostClientAtCharacterList(ReadWord));
    Memory[0x108Cu] = 0x1000000Au;
    // An empty account is ready too: no character count or identity is needed.
    assert(IsHostClientAtCharacterList(ReadWord));
    Memory[0x3048u] = 0xFFFFFF00u; // a false bool with nonzero padding
    assert(!IsHostClientAtCharacterList(ReadWord));
    Memory[0x3048u] = 1;
    Memory[0x2000u] = 0x7C2F88u; // a different UI still being replaced
    assert(!IsHostClientAtCharacterList(ReadWord));
    Memory[0x2000u] = 0x7C3FB0u;
    Memory.erase(0x1098u); // failed process-memory read stays pending
    assert(!IsHostClientAtCharacterList(ReadWord));
    // The disconnected screen (a refused login) is told apart from the character list.
    assert(!IsHostClientDisconnected(ReadWord));
    Memory[0x108Cu] = 0x10000002u;
    assert(IsHostClientDisconnected(ReadWord));
    assert(!IsHostClientAtCharacterList(ReadWord));
    Memory[0x83E72Cu] = 0; // no UIFlow yet
    assert(!IsHostClientDisconnected(ReadWord));
    return 0;
}
