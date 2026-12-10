#pragma once

#include <stdint.h>
#include <string.h>

// The lobby link (ADR 0054): the named pipe between MattekarHost.exe and the UE app while
// Mattekar was started without launcher login arguments, or for a one-shot native launcher
// login. The host creates the pipe. Retail lobby mode uses -MattekarLobby=<pipe name> and
// starts the legacy client when UE sends LOGIN; native launcher mode uses
// -MattekarNativeLogin=<pipe name> and sends LAUNCHER_LOGIN once in the other direction.
// Nothing here touches the shared-memory contract (ac_bridge_protocol.h).
//
// Wire format, both directions, one message per frame:
//   uint32 body length (little-endian, <= AC_LOBBY_MAX_BODY)
//   body: uint8 kind, then fields until the end of the body; a field is
//         uint8 key, uint16 length (little-endian), that many UTF-8 bytes.
// A reader ignores a field key it does not know, and a field repeated in one message
// keeps its first value. AC_LOBBY_LINK_VERSION changes only when a message's meaning
// changes; a new optional field does not need it.
//
// The login request carries the account password: neither side ever logs a frame, and the
// pipe accepts only the current user on this machine.

#define AC_LOBBY_LINK_VERSION 1u
#define AC_LOBBY_PIPE_PREFIX "\\\\.\\pipe\\Mattekar.Lobby."
#define AC_LOBBY_MAX_BODY 4096u
#define AC_LOBBY_MAX_FIELD 1024u

enum AcLobbyKind {
    // host -> UE
    AC_LOBBY_HELLO = 1,          // VERSION: the pipe is ready for a login request
    AC_LOBBY_STATUS = 2,         // PHASE, TEXT: a login is in progress
    AC_LOBBY_READY = 3,          // ACCOUNT_SCOPE: the bridge is publishing; character select follows
    AC_LOBBY_FAILED = 4,         // TEXT: the login failed and the client is gone; send another
    AC_LOBBY_CLIENT_CLOSED = 5,  // TEXT: a ready client exited; send another login or quit
    AC_LOBBY_LAUNCHER_LOGIN = 6, // VERSION, HOST, PORT, EMULATOR, ACCOUNT, PASSWORD; optional CHARACTER
    // UE -> host
    AC_LOBBY_LOGIN = 16,         // SERVER_NAME, HOST, PORT, EMULATOR, ACCOUNT, PASSWORD; optional DECAL
    AC_LOBBY_CLOSE_CLIENT = 17   // (none): close the ready client gracefully (back to the server list)
};

enum AcLobbyField {
    AC_LOBBY_FIELD_VERSION = 1,        // decimal text
    AC_LOBBY_FIELD_PHASE = 2,          // "launching" | "connecting" | "starting-bridge"
    AC_LOBBY_FIELD_TEXT = 3,           // a player-facing sentence
    AC_LOBBY_FIELD_ACCOUNT_SCOPE = 4,  // the MATTEKAR_ACCOUNT_SCOPE token for this login
    AC_LOBBY_FIELD_SERVER_NAME = 5,
    AC_LOBBY_FIELD_HOST = 6,           // host name or IPv4 address, no port
    AC_LOBBY_FIELD_PORT = 7,           // decimal text, 1-65535
    AC_LOBBY_FIELD_EMULATOR = 8,       // "ACE" | "GDLE"
    AC_LOBBY_FIELD_ACCOUNT = 9,
    AC_LOBBY_FIELD_PASSWORD = 10,
    // Optional: "1" = load Decal into the client before it runs (ADR 0054 "Decal"). Absent, or any
    // other value, starts the client without Decal. The host checks Decal is installed first and
    // answers FAILED with the fix when it is not, or when the load fails.
    AC_LOBBY_FIELD_DECAL = 11,
    AC_LOBBY_FIELD_CHARACTER = 12,    // optional launcher character name
    AC_LOBBY_FIELD_DAT_DIRECTORY = 13 // optional absolute retail client data directory
};

typedef struct AcLobbyWriter {
    uint8_t* buffer;     // AC_LOBBY_MAX_BODY + 4 bytes
    uint32_t capacity;
    uint32_t length;     // bytes written so far, the 4-byte length prefix included
    int failed;          // set once a field did not fit; the frame must not be sent
} AcLobbyWriter;

static inline void AcLobby_Begin(AcLobbyWriter* writer, uint8_t* buffer, uint32_t capacity,
        uint8_t kind) {
    writer->buffer = buffer;
    writer->capacity = capacity;
    writer->length = 0u;
    writer->failed = capacity < 5u;
    if (!writer->failed) {
        writer->buffer[4] = kind;
        writer->length = 5u;
    }
}

static inline void AcLobby_AddField(AcLobbyWriter* writer, uint8_t key, const char* value,
        uint32_t value_length) {
    if (writer->failed) return;
    if (value_length > AC_LOBBY_MAX_FIELD || (value_length && !value) ||
        writer->length + 3u + value_length > writer->capacity ||
        writer->length + 3u + value_length - 4u > AC_LOBBY_MAX_BODY) {
        writer->failed = 1;
        return;
    }
    uint8_t* out = writer->buffer + writer->length;
    out[0] = key;
    out[1] = (uint8_t)(value_length & 0xFFu);
    out[2] = (uint8_t)(value_length >> 8);
    if (value_length) memcpy(out + 3, value, value_length);
    writer->length += 3u + value_length;
}

static inline void AcLobby_AddText(AcLobbyWriter* writer, uint8_t key, const char* text) {
    AcLobby_AddField(writer, key, text, text ? (uint32_t)strlen(text) : 0u);
}

// Writes the length prefix. Returns the frame size to send, or 0 when it did not fit.
static inline uint32_t AcLobby_Finish(AcLobbyWriter* writer) {
    if (writer->failed) return 0u;
    const uint32_t body = writer->length - 4u;
    writer->buffer[0] = (uint8_t)(body & 0xFFu);
    writer->buffer[1] = (uint8_t)((body >> 8) & 0xFFu);
    writer->buffer[2] = (uint8_t)((body >> 16) & 0xFFu);
    writer->buffer[3] = (uint8_t)(body >> 24);
    return writer->length;
}

// The body length a received 4-byte prefix announces, or 0 for an empty or oversized body
// (the peer is broken: close the link).
static inline uint32_t AcLobby_BodyLength(const uint8_t prefix[4]) {
    const uint32_t body = (uint32_t)prefix[0] | ((uint32_t)prefix[1] << 8) |
        ((uint32_t)prefix[2] << 16) | ((uint32_t)prefix[3] << 24);
    return (body == 0u || body > AC_LOBBY_MAX_BODY) ? 0u : body;
}

// Checks a received body's field framing. Returns the kind, or 0 for a malformed body.
static inline uint8_t AcLobby_Kind(const uint8_t* body, uint32_t body_length) {
    if (!body || body_length == 0u || body_length > AC_LOBBY_MAX_BODY) return 0u;
    uint32_t at = 1u;
    while (at < body_length) {
        if (body_length - at < 3u) return 0u;
        const uint32_t field = (uint32_t)body[at + 1] | ((uint32_t)body[at + 2] << 8);
        if (field > AC_LOBBY_MAX_FIELD || body_length - at - 3u < field) return 0u;
        at += 3u + field;
    }
    return body[0];
}

// Finds a field in a body AcLobby_Kind accepted. Returns 1 and points *value at its bytes
// (not NUL-terminated) when present.
static inline int AcLobby_FindField(const uint8_t* body, uint32_t body_length, uint8_t key,
        const char** value, uint32_t* value_length) {
    uint32_t at = 1u;
    while (at + 3u <= body_length) {
        const uint32_t field = (uint32_t)body[at + 1] | ((uint32_t)body[at + 2] << 8);
        if (at + 3u + field > body_length) return 0;
        if (body[at] == key) {
            *value = (const char*)(body + at + 3);
            *value_length = field;
            return 1;
        }
        at += 3u + field;
    }
    return 0;
}
