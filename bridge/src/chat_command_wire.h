#pragma once

#include <stddef.h>
#include <stdint.h>

#include "ac_bridge_protocol.h"

// The typed chat command on its way to the client (#2096, v110): a NUL-terminated UTF-8 line of
// at most AC_CHAT_COMMAND_MAX - 1 bytes becomes the NUL-terminated UTF-16 the client's PString
// constructor takes. UTF-8 never needs more UTF-16 units than it has bytes, so a buffer of
// AC_CHAT_COMMAND_MAX units always fits. Pure (no Win32), so the policy test runs it directly.
namespace AcChatCommandWire {
    // Units in the UTF-16 output buffer, incl the NUL.
    constexpr size_t WideCapacity = AC_CHAT_COMMAND_MAX;

    // The byte length of a bounded command, or 0 when it is empty or has no NUL inside the cap.
    inline size_t BoundedLength(const char* command) {
        if (!command) return 0;
        size_t length = 0;
        while (length < AC_CHAT_COMMAND_MAX && command[length]) ++length;
        return length == AC_CHAT_COMMAND_MAX ? 0 : length;
    }

    // Decodes one code point at text[index]; returns its byte count, or 0 for invalid UTF-8
    // (a stray continuation byte, a truncated sequence, an overlong form, a surrogate, or a value
    // past U+10FFFF) -- the same bytes MultiByteToWideChar's MB_ERR_INVALID_CHARS refuses.
    inline size_t DecodeOne(const unsigned char* text, size_t length, size_t index, uint32_t* OutCodePoint) {
        const unsigned char lead = text[index];
        size_t count = 0;
        uint32_t value = 0;
        uint32_t minimum = 0;
        if (lead < 0x80u) {
            *OutCodePoint = lead;
            return 1;
        } else if ((lead & 0xE0u) == 0xC0u) {
            count = 2;
            value = lead & 0x1Fu;
            minimum = 0x80u;
        } else if ((lead & 0xF0u) == 0xE0u) {
            count = 3;
            value = lead & 0x0Fu;
            minimum = 0x800u;
        } else if ((lead & 0xF8u) == 0xF0u) {
            count = 4;
            value = lead & 0x07u;
            minimum = 0x10000u;
        } else {
            return 0;
        }
        if (index + count > length) return 0;
        for (size_t offset = 1; offset < count; ++offset) {
            const unsigned char next = text[index + offset];
            if ((next & 0xC0u) != 0x80u) return 0;
            value = (value << 6) | (next & 0x3Fu);
        }
        if (value < minimum || value > 0x10FFFFu || (value >= 0xD800u && value <= 0xDFFFu)) return 0;
        *OutCodePoint = value;
        return count;
    }

    // Converts the command into OutWide (WideCapacity units). Returns the unit count without the
    // NUL, or 0 (OutWide untouched past [0] = 0) for an empty, unterminated or invalid command.
    inline size_t ToWide(const char* command, uint16_t (&OutWide)[WideCapacity]) {
        OutWide[0] = 0;
        const size_t length = BoundedLength(command);
        if (length == 0) return 0;
        const unsigned char* text = reinterpret_cast<const unsigned char*>(command);
        size_t units = 0;
        for (size_t index = 0; index < length;) {
            uint32_t codePoint = 0;
            const size_t used = DecodeOne(text, length, index, &codePoint);
            if (used == 0) {
                OutWide[0] = 0;
                return 0;
            }
            index += used;
            if (codePoint >= 0x10000u) {
                codePoint -= 0x10000u;
                OutWide[units++] = static_cast<uint16_t>(0xD800u + (codePoint >> 10));
                OutWide[units++] = static_cast<uint16_t>(0xDC00u + (codePoint & 0x3FFu));
            } else {
                OutWide[units++] = static_cast<uint16_t>(codePoint);
            }
        }
        OutWide[units] = 0;
        return units;
    }
}
