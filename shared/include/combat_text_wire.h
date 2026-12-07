#pragma once

#include <stdint.h>
#include <string.h>

// Decode the PStringBase<char> wire representation consumed by the retail victim/death
// handlers: uint16 byte length, or 0xFFFF followed by uint32 length, then string bytes.
// The declared length normally includes a trailing NUL; tolerate packets without one.
namespace AcCombatTextWire {
    // v109: the client's PStringBase<char> text is the server's Windows-1252 bytes (ACE writes every
    // string with code page 1252); the ring's text fields are UTF-8. Bytes 0x80-0x9F map through
    // the code page's table (its five undefined bytes to the same C1 code points, as Windows does),
    // every other byte to the same code point.
    inline uint32_t Cp1252CodePoint(uint8_t byte) {
        static const uint16_t High[32] = {
            0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
            0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
            0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
            0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};
        return byte >= 0x80u && byte < 0xA0u ? High[byte - 0x80u] : byte;
    }

    // v161: the UTF-8 bytes CopyCp1252ToUtf8 would need for all of src (at most srcLength bytes, stopping at a NUL),
    // so a caller can tell a cut copy from a whole one.
    inline uint32_t Cp1252Utf8Length(const char* src, uint32_t srcLength) {
        uint32_t length = 0;
        for (uint32_t index = 0; index < srcLength && src[index] != 0; ++index) {
            const uint32_t codePoint = Cp1252CodePoint(static_cast<uint8_t>(src[index]));
            length += codePoint < 0x80u ? 1u : codePoint < 0x800u ? 2u : 3u;
        }
        return length;
    }

    // Converts at most srcLength bytes of src (stopping at a NUL) to UTF-8 in dst, NUL-terminated,
    // stopping before a character that would not fit whole in cap - 1 bytes. Reads no further than
    // the output needs. Returns the bytes written.
    inline uint32_t CopyCp1252ToUtf8(const char* src, uint32_t srcLength, char* dst, uint32_t cap) {
        if (cap == 0) return 0;
        uint32_t written = 0;
        for (uint32_t index = 0; index < srcLength && src[index] != 0; ++index) {
            const uint32_t codePoint = Cp1252CodePoint(static_cast<uint8_t>(src[index]));
            uint8_t bytes[3] = {};
            uint32_t count = 0;
            if (codePoint < 0x80u) {
                bytes[count++] = static_cast<uint8_t>(codePoint);
            } else if (codePoint < 0x800u) {
                bytes[count++] = static_cast<uint8_t>(0xC0u | (codePoint >> 6));
                bytes[count++] = static_cast<uint8_t>(0x80u | (codePoint & 0x3Fu));
            } else {
                bytes[count++] = static_cast<uint8_t>(0xE0u | (codePoint >> 12));
                bytes[count++] = static_cast<uint8_t>(0x80u | ((codePoint >> 6) & 0x3Fu));
                bytes[count++] = static_cast<uint8_t>(0x80u | (codePoint & 0x3Fu));
            }
            if (written + count > cap - 1u) break;
            for (uint32_t byte = 0; byte < count; ++byte) {
                dst[written++] = static_cast<char>(bytes[byte]);
            }
        }
        dst[written] = 0;
        return written;
    }

    inline bool Copy(const void* packed, uint32_t available, char* dst, uint32_t cap) {
        if (cap == 0) return false;
        dst[0] = 0;
        if (!packed || available < 2) return false;

        const uint8_t* cursor = static_cast<const uint8_t*>(packed);
        uint16_t shortLength = 0;
        memcpy(&shortLength, cursor, sizeof(shortLength));
        uint32_t length = shortLength;
        uint32_t prefix = 2;
        if (shortLength == 0xFFFFu) {
            if (available < 6) return false;
            memcpy(&length, cursor + 2, sizeof(length));
            prefix = 6;
        }
        if (length == 0 || length > available - prefix) return false;

        const char* src = reinterpret_cast<const char*>(cursor + prefix);
        uint32_t written = CopyCp1252ToUtf8(src, length, dst, cap);
        while (written > 0 && dst[written - 1] == ' ') --written;
        dst[written] = 0;
        return written != 0;
    }
}
