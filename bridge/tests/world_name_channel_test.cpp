// world_name_channel_test.cpp -- v115 world-name query policy (world tooltip WT-2, #2199).
#include "world_name_channel.h"

static uint64_t Pack(uint32_t seq, uint32_t iid) {
    return (static_cast<uint64_t>(seq) << 32) | iid;
}

static bool Same(const char* a, const char* b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

int main() {
    WorldNameChannel channel;
    uint32_t seq = 0, iid = 0;
    // Attach latches what is already published: a request from an earlier session is never answered.
    if (channel.Consume(Pack(4, 0x800001E6u), &seq, &iid)) return 1;
    if (channel.Consume(Pack(4, 0x800001E6u), &seq, &iid)) return 2;
    // Two publishes between ticks: only the latest is answered, once.
    if (!channel.Consume(Pack(6, 0x7A9B401Fu), &seq, &iid)) return 3;
    if (seq != 6u || iid != 0x7A9B401Fu) return 4;
    if (channel.Consume(Pack(6, 0x7A9B401Fu), &seq, &iid)) return 5;

    // Nothing is called for iid 0, with no player, or once the query is off.
    if (AcBridge_WorldNamePrecheck(0u, true, true) != AC_WORLD_NAME_INVALID) return 10;
    if (AcBridge_WorldNamePrecheck(0x800001E6u, false, true) != AC_WORLD_NAME_NOT_IN_WORLD) return 11;
    if (AcBridge_WorldNamePrecheck(0x800001E6u, true, false) != AC_WORLD_NAME_UNAVAILABLE) return 12;
    if (AcBridge_WorldNamePrecheck(0x800001E6u, true, true) != AC_WORLD_NAME_NONE) return 13;

    // No weenie, or a weenie with no name, is UNKNOWN; a name is NAMED.
    if (AcBridge_WorldNameLookupResult(false, nullptr) != AC_WORLD_NAME_UNKNOWN) return 20;
    if (AcBridge_WorldNameLookupResult(true, "") != AC_WORLD_NAME_UNKNOWN) return 21;
    if (AcBridge_WorldNameLookupResult(true, "Door") != AC_WORLD_NAME_NAMED) return 22;

    // A name over 63 bytes is truncated and still terminated; null copies as empty.
    char out[AC_WORLD_NAME_MAX];
    char longName[100];
    for (int i = 0; i < 99; ++i) longName[i] = static_cast<char>('a' + (i % 26));
    longName[99] = 0;
    if (AcBridge_WorldNameCopy(longName, out, AC_WORLD_NAME_MAX) != AC_WORLD_NAME_MAX - 1u) return 30;
    if (out[AC_WORLD_NAME_MAX - 1u] != 0 || out[62] != longName[62]) return 31;
    if (AcBridge_WorldNameCopy("Corpse of Brown Rat", out, AC_WORLD_NAME_MAX) != 19u) return 32;
    if (!Same(out, "Corpse of Brown Rat")) return 33;
    if (AcBridge_WorldNameCopy(nullptr, out, AC_WORLD_NAME_MAX) != 0u || out[0] != 0) return 34;

    // The prologue check: the live bytes match; one changed byte or a short read does not.
    uint8_t bytes[16];
    for (int i = 0; i < 16; ++i) bytes[i] = AC_WORLD_NAME_PROLOGUE[i];
    if (!AcBridge_WorldNamePrologueMatches(bytes, sizeof(bytes))) return 40;
    if (AcBridge_WorldNamePrologueMatches(bytes, 15)) return 41;
    bytes[7] = 0x90;
    if (AcBridge_WorldNamePrologueMatches(bytes, sizeof(bytes))) return 42;
    if (AcBridge_WorldNamePrologueMatches(nullptr, 16)) return 43;
    return 0;
}
