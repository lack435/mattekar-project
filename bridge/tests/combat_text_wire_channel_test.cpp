#include <cassert>
#include <cstdint>
#include <cstring>

#include "ac_bridge_protocol.h"
#include "combat_text_wire.h"

int main() {
    const char retail[] = "Drudge Slinker is liquified by your attack!";
    uint8_t shortPacket[2 + sizeof(retail)] = {};
    const uint16_t shortLength = static_cast<uint16_t>(sizeof(retail));
    std::memcpy(shortPacket, &shortLength, sizeof(shortLength));
    std::memcpy(shortPacket + 2, retail, sizeof(retail));

    static char out[AC_UI_COMBAT_TEXT_MAX] = {};
    assert(AcCombatTextWire::Copy(shortPacket, sizeof(shortPacket), out, sizeof(out)));
    assert(std::strcmp(out, retail) == 0);

    const char extended[] = "You split Mite Scion apart!";
    uint8_t extendedPacket[6 + sizeof(extended)] = {};
    const uint16_t sentinel = 0xFFFFu;
    const uint32_t extendedLength = static_cast<uint32_t>(sizeof(extended));
    std::memcpy(extendedPacket, &sentinel, sizeof(sentinel));
    std::memcpy(extendedPacket + 2, &extendedLength, sizeof(extendedLength));
    std::memcpy(extendedPacket + 6, extended, sizeof(extended));
    assert(AcCombatTextWire::Copy(extendedPacket, sizeof(extendedPacket), out, sizeof(out)));
    assert(std::strcmp(out, extended) == 0);

    // v109: a 2047-byte sentence (the most AC_UI_COMBAT_TEXT_MAX holds) arrives whole in the
    // extended form; a longer one is cut at the cap.
    static uint8_t longPacket[6 + 3000] = {};
    const uint32_t longLength = 2048u;  // 2047 bytes + the NUL
    std::memcpy(longPacket, &sentinel, sizeof(sentinel));
    std::memcpy(longPacket + 2, &longLength, sizeof(longLength));
    std::memset(longPacket + 6, 'k', 2047);
    assert(AcCombatTextWire::Copy(longPacket, 6 + 2048, out, sizeof(out)));
    assert(std::strlen(out) == 2047);
    const uint32_t overLength = 3000u;
    std::memcpy(longPacket + 2, &overLength, sizeof(overLength));
    std::memset(longPacket + 6, 'k', 2999);
    assert(AcCombatTextWire::Copy(longPacket, sizeof(longPacket), out, sizeof(out)));
    assert(std::strlen(out) == 2047);

    // The client's bytes are Windows-1252; the record is UTF-8. 0xE9 is two UTF-8 bytes and 0x80 (the
    // euro sign) three. A copy the cap cuts never splits one: 2046 ASCII bytes then 0xE9, which would
    // need bytes 2047-2048, is left out; 2045 ASCII bytes and 0xE9 fit exactly (2047).
    std::memcpy(longPacket + 2, &overLength, sizeof(overLength));
    std::memset(longPacket + 6, 'k', 2999);
    longPacket[6 + 2046] = static_cast<uint8_t>(0xE9);
    assert(AcCombatTextWire::Copy(longPacket, sizeof(longPacket), out, sizeof(out)));
    assert(std::strlen(out) == 2046);
    longPacket[6 + 2045] = static_cast<uint8_t>(0xE9);
    assert(AcCombatTextWire::Copy(longPacket, sizeof(longPacket), out, sizeof(out)));
    assert(std::strlen(out) == 2047 && static_cast<uint8_t>(out[2045]) == 0xC3 &&
           static_cast<uint8_t>(out[2046]) == 0xA9);

    // The conversion itself: ASCII as is, 0xE9 -> U+00E9, 0x80 -> U+20AC, an undefined byte to its C1
    // code point, a NUL ends it, and a character that does not fit whole is left out.
    const char cp1252[] = {'C', static_cast<char>(0xE9), static_cast<char>(0x80), static_cast<char>(0x81), 0, 'x'};
    char small[16] = {};
    assert(AcCombatTextWire::CopyCp1252ToUtf8(cp1252, sizeof(cp1252), small, sizeof(small)) == 8);
    assert(std::strcmp(small, "C\xC3\xA9\xE2\x82\xAC\xC2\x81") == 0);
    char tight[5] = {};
    assert(AcCombatTextWire::CopyCp1252ToUtf8(cp1252, sizeof(cp1252), tight, sizeof(tight)) == 3);
    assert(std::strcmp(tight, "C\xC3\xA9") == 0);

    assert(!AcCombatTextWire::Copy(shortPacket, 1, out, sizeof(out)));
    assert(!AcCombatTextWire::Copy(shortPacket, 3, out, sizeof(out)));
    return 0;
}
