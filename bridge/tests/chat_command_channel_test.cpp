#include <cassert>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>

#include "ac_bridge_protocol.h"
#include "chat_command_wire.h"

// #2096 (v110): a typed chat command up to AC_CHAT_COMMAND_MAX - 1 bytes reaches the client whole.
int main() {
    static_assert(AC_CHAT_COMMAND_MAX == 2048u, "v110 chat command cap");
    static_assert(AC_ACTION_CHAT_MAX == AC_CHAT_COMMAND_MAX, "one cap for both chat channels");

    // The AcInput channel: the longest line that fits is accepted whole, one byte more is refused.
    std::unique_ptr<AcBridgeShared> shared(new AcBridgeShared());
    const std::string longest = "/say " + std::string(AC_CHAT_COMMAND_MAX - 1 - 5, 'x');
    assert(AcBridge_RequestChatCommand(shared.get(), longest.c_str()) == 1);
    assert(shared->input.chat_command_seq == 1u);
    assert(std::strlen(shared->input.chat_command) == AC_CHAT_COMMAND_MAX - 1);
    const std::string over = longest + "x";
    assert(AcBridge_RequestChatCommand(shared.get(), over.c_str()) == 0);
    assert(shared->input.chat_command_seq == 1u);
    assert(AcBridge_RequestChatCommand(shared.get(), "") == 0);

    using namespace AcChatCommandWire;
    uint16_t wide[WideCapacity] = {};

    // The whole accepted line converts; ASCII is one unit a byte.
    assert(ToWide(shared->input.chat_command, wide) == AC_CHAT_COMMAND_MAX - 1);
    assert(wide[0] == '/' && wide[AC_CHAT_COMMAND_MAX - 2] == 'x' && wide[AC_CHAT_COMMAND_MAX - 1] == 0);

    // A buffer with no NUL inside the cap is refused, not read past.
    char unterminated[AC_CHAT_COMMAND_MAX];
    std::memset(unterminated, 'y', sizeof(unterminated));
    assert(BoundedLength(unterminated) == 0 && ToWide(unterminated, wide) == 0 && wide[0] == 0);
    assert(ToWide(nullptr, wide) == 0 && ToWide("", wide) == 0);

    // Multibyte: 2-, 3- and 4-byte characters; the 4-byte one becomes a surrogate pair.
    assert(ToWide("\xC3\xA9", wide) == 1 && wide[0] == 0x00E9);
    assert(ToWide("\xE2\x82\xAC", wide) == 1 && wide[0] == 0x20AC);
    assert(ToWide("\xF0\x9F\x98\x80", wide) == 2 && wide[0] == 0xD83D && wide[1] == 0xDE00 && wide[2] == 0);

    // A 4-byte character ending exactly at the cap converts whole.
    std::string edge = "/say " + std::string(AC_CHAT_COMMAND_MAX - 1 - 5 - 4, 'z') + "\xF0\x9F\x98\x80";
    assert(edge.size() == AC_CHAT_COMMAND_MAX - 1);
    assert(ToWide(edge.c_str(), wide) == AC_CHAT_COMMAND_MAX - 1 - 4 + 2);
    assert(wide[AC_CHAT_COMMAND_MAX - 1 - 4] == 0xD83D && wide[AC_CHAT_COMMAND_MAX - 1 - 4 + 2] == 0);

    // Invalid UTF-8 is refused whole: a stray continuation, a truncated sequence, an overlong form,
    // an encoded surrogate and a value past U+10FFFF.
    const char* invalid[] = {"a\x80", "a\xE2\x82", "\xC0\xAF", "\xED\xA0\x80", "\xF4\x90\x80\x80"};
    for (const char* text : invalid) {
        assert(ToWide(text, wide) == 0 && wide[0] == 0);
    }
    return 0;
}
