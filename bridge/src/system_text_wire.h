#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

// v105: the pure half of the AddTextToScroll capture (ui_events_hook.cpp). Which of retail's chat types
// publish an AC_UI_EVENT_SYSTEM_TEXT record, which of them retail also shows centre-screen, and the
// UTF-16 -> UTF-8 copy of the client's composed line.
namespace AcSystemTextWire {
    // Retail chat types (ACE ChatMessageType names).
    const uint32_t CHAT_TYPE_BROADCAST = 0x00;
    const uint32_t CHAT_TYPE_SPEECH = 0x02;
    const uint32_t CHAT_TYPE_TELL = 0x03;
    const uint32_t CHAT_TYPE_OUTGOING_TELL = 0x04;
    const uint32_t CHAT_TYPE_SYSTEM = 0x05;
    const uint32_t CHAT_TYPE_COMBAT = 0x06;
    const uint32_t CHAT_TYPE_MAGIC = 0x07;
    const uint32_t CHAT_TYPE_CHANNEL = 0x08;
    const uint32_t CHAT_TYPE_CHANNEL_SEND = 0x09;
    const uint32_t CHAT_TYPE_SOCIAL = 0x0A;
    const uint32_t CHAT_TYPE_SOCIAL_SEND = 0x0B;
    const uint32_t CHAT_TYPE_EMOTE = 0x0C;
    const uint32_t CHAT_TYPE_ADVANCEMENT = 0x0D;
    const uint32_t CHAT_TYPE_ABUSE = 0x0E;
    const uint32_t CHAT_TYPE_HELP = 0x0F;
    const uint32_t CHAT_TYPE_APPRAISAL = 0x10;
    const uint32_t CHAT_TYPE_SPELLCASTING = 0x11;
    const uint32_t CHAT_TYPE_ALLEGIANCE = 0x12;
    const uint32_t CHAT_TYPE_FELLOWSHIP = 0x13;
    const uint32_t CHAT_TYPE_WORLD_BROADCAST = 0x14;
    const uint32_t CHAT_TYPE_COMBAT_ENEMY = 0x15;
    const uint32_t CHAT_TYPE_COMBAT_SELF = 0x16;
    const uint32_t CHAT_TYPE_RECALL = 0x17;
    const uint32_t CHAT_TYPE_CRAFT = 0x18;
    const uint32_t CHAT_TYPE_SALVAGING = 0x19;
    // The transient type: gmSpewBoxUI (RecvNotice_DisplayFinalStringInfo 0x4D6D00) shows only this one.
    const uint32_t CHAT_TYPE_TRANSIENT = 0x1A;
    // v108: the chat rooms (re/offsets/chat.md). General, Trade and LFG live-verified; the rest by
    // retail's colour table (ChatInterface::BuildChatColorLookupTable).
    const uint32_t CHAT_TYPE_GENERAL = 0x1B;
    const uint32_t CHAT_TYPE_TRADE = 0x1C;
    const uint32_t CHAT_TYPE_LFG = 0x1D;
    const uint32_t CHAT_TYPE_ROLEPLAY = 0x1E;
    const uint32_t CHAT_TYPE_ADMIN_TELL = 0x1F;
    const uint32_t CHAT_TYPE_SOCIETY = 0x20;
    const uint32_t CHAT_TYPE_ALLEGIANCE_ROOM = 0x21;

    // Every line the chat window shows, except speech and tells (their own AC_UI_EVENT_CHAT record).
    // v105 published the system types; v108 adds the channels, rooms, emotes, help, appraisal, spell
    // words, and the sent-tell echo; v109 the three combat types, whose lines the hooked combat
    // handlers print themselves ShouldPublish holds back (their combat record carries them).
    inline bool IsPublishedType(uint32_t chatType) {
        switch (chatType) {
        case CHAT_TYPE_BROADCAST:
        case CHAT_TYPE_OUTGOING_TELL:
        case CHAT_TYPE_SYSTEM:
        case CHAT_TYPE_COMBAT:
        case CHAT_TYPE_MAGIC:
        case CHAT_TYPE_CHANNEL:
        case CHAT_TYPE_CHANNEL_SEND:
        case CHAT_TYPE_SOCIAL:
        case CHAT_TYPE_SOCIAL_SEND:
        case CHAT_TYPE_EMOTE:
        case CHAT_TYPE_ADVANCEMENT:
        case CHAT_TYPE_ABUSE:
        case CHAT_TYPE_HELP:
        case CHAT_TYPE_APPRAISAL:
        case CHAT_TYPE_SPELLCASTING:
        case CHAT_TYPE_ALLEGIANCE:
        case CHAT_TYPE_FELLOWSHIP:
        case CHAT_TYPE_WORLD_BROADCAST:
        case CHAT_TYPE_COMBAT_ENEMY:
        case CHAT_TYPE_COMBAT_SELF:
        case CHAT_TYPE_RECALL:
        case CHAT_TYPE_CRAFT:
        case CHAT_TYPE_SALVAGING:
        case CHAT_TYPE_TRANSIENT:
        case CHAT_TYPE_GENERAL:
        case CHAT_TYPE_TRADE:
        case CHAT_TYPE_LFG:
        case CHAT_TYPE_ROLEPLAY:
        case CHAT_TYPE_ADMIN_TELL:
        case CHAT_TYPE_SOCIETY:
        case CHAT_TYPE_ALLEGIANCE_ROOM:
            return true;
        default:
            return false;
        }
    }

    inline bool IsScreenType(uint32_t chatType) { return chatType == CHAT_TYPE_TRANSIENT; }

    // A Magic line the combat-text parser already published as a combat record is not repeated. v109:
    // nor is any line the client prints inside a hooked combat notification handler (live,
    // re/offsets/chat.md: the hit and evasion lines, 0x15/0x16, and the killer and victim sentences,
    // type 0x00), because that call's AC_UI_EVENT_COMBAT record already carries it.
    inline bool ShouldPublish(uint32_t chatType, bool parsedAsMagicCombat, bool bInsideCombatHandler) {
        if (bInsideCombatHandler || !IsPublishedType(chatType)) return false;
        return !(chatType == CHAT_TYPE_MAGIC && parsedAsMagicCombat);
    }

    // v118 (P4-8b): the speaker the first complete link tag in a line names. iid is the tag's own
    // (decimal, or 0x-prefixed hex as retail's TextTag_IIDString::BuildStartTagData writes it; 0 when
    // absent or unparsable -- live, every room line carries 0), name the tag's payload name, and
    // offset/length the shown name's UTF-8 byte span in the stripped text.
    struct AcTellSpeaker {
        bool bFound = false;
        uint32_t iid = 0u;
        uint32_t offset = 0u;
        uint32_t length = 0u;
        char name[AC_UI_CHAT_NAME_MAX] = {};
    };

    // An all-digit decimal, or 0x/0X then hex digits, that fits 32 bits; anything else is 0.
    inline uint32_t ParseTellIid(const char* begin, const char* end) {
        uint32_t base = 10u;
        if (end - begin > 2 && begin[0] == '0' && (begin[1] == 'x' || begin[1] == 'X')) {
            base = 16u;
            begin += 2;
        }
        if (begin >= end) return 0u;
        uint64_t value = 0u;
        for (const char* at = begin; at < end; ++at) {
            uint32_t digit = 0u;
            if (*at >= '0' && *at <= '9') {
                digit = static_cast<uint32_t>(*at - '0');
            } else if (base == 16u && *at >= 'a' && *at <= 'f') {
                digit = static_cast<uint32_t>(*at - 'a' + 10);
            } else if (base == 16u && *at >= 'A' && *at <= 'F') {
                digit = static_cast<uint32_t>(*at - 'A' + 10);
            } else {
                return 0u;
            }
            value = value * base + digit;
            if (value > 0xFFFFFFFFull) return 0u;
        }
        return static_cast<uint32_t>(value);
    }

    // Reads a tag body "<kind>:<iid>:<name>" (between "<Tell:" and ">") into iid and a NUL-terminated
    // name, cut before a UTF-8 character that would not fit whole. False when it has no second colon.
    inline bool ParseTellTag(const char* body, const char* end, uint32_t* outIid, char (&outName)[AC_UI_CHAT_NAME_MAX]) {
        const char* firstColon = body;
        while (firstColon < end && *firstColon != ':') ++firstColon;
        if (firstColon >= end) return false;
        const char* secondColon = firstColon + 1;
        while (secondColon < end && *secondColon != ':') ++secondColon;
        if (secondColon >= end) return false;
        *outIid = ParseTellIid(firstColon + 1, secondColon);
        const char* name = secondColon + 1;
        uint32_t length = static_cast<uint32_t>(end - name);
        if (length > AC_UI_CHAT_NAME_MAX - 1u) {
            length = AC_UI_CHAT_NAME_MAX - 1u;
            while (length > 0u && (static_cast<unsigned char>(name[length]) & 0xC0u) == 0x80u) --length;
        }
        for (uint32_t index = 0u; index < length; ++index) outName[index] = name[index];
        outName[length] = 0;
        return true;
    }

    // #2349: retail prints some channel lines (live: the Audit channel, 0x08) with the link's payload name
    // left as the unformatted "%s" while the shown name is formatted. No character name holds a '%', so a
    // name that does is a format template, never a name.
    inline bool IsFormatTemplate(const char* name) {
        for (const char* at = name; *at != 0; ++at) {
            if (*at == '%') return true;
        }
        return false;
    }

    // Copies the shown name text[offset, offset + length) into outName, NUL-terminated, cut before a UTF-8
    // character that would not fit whole, as a payload name is.
    inline void CopyShownName(const char* text, uint32_t offset, uint32_t length, char (&outName)[AC_UI_CHAT_NAME_MAX]) {
        if (length > AC_UI_CHAT_NAME_MAX - 1u) {
            length = AC_UI_CHAT_NAME_MAX - 1u;
            while (length > 0u && (static_cast<unsigned char>(text[offset + length]) & 0xC0u) == 0x80u) --length;
        }
        for (uint32_t index = 0u; index < length; ++index) outName[index] = text[offset + index];
        outName[length] = 0;
    }

    // v108: a room line names its speaker as retail's link markup, "<Tell:IIDString:<iid>:<name>>" +
    // shown name + "<\Tell>" (live: "[General] <Tell:IIDString:0:+Re>+Re<\Tell> says, ..."). Keeps the
    // shown name and drops the markup around it, in place. A tag cut off by the length cap stays as is.
    // v118: outSpeaker (may be null) receives the first complete tag -- open tag, shown name and close
    // tag all present, with a non-empty shown name and payload name. #2349: a payload name that is a format
    // template takes the shown name instead; a link whose shown name is one too names no speaker.
    inline void StripTellMarkup(char* text, AcTellSpeaker* outSpeaker) {
        if (outSpeaker) *outSpeaker = AcTellSpeaker{};
        if (!text) return;
        const char open[] = "<Tell:";
        const char close[] = "<\\Tell>";
        const uint32_t openLength = sizeof(open) - 1u;
        const uint32_t closeLength = sizeof(close) - 1u;
        uint32_t read = 0u;
        uint32_t write = 0u;
        AcTellSpeaker pending{};
        bool bPending = false;
        while (text[read] != 0) {
            bool matchedOpen = true;
            for (uint32_t index = 0u; index < openLength; ++index) {
                if (text[read + index] != open[index]) { matchedOpen = false; break; }
            }
            if (matchedOpen) {
                uint32_t end = read + openLength;
                while (text[end] != 0 && text[end] != '>') ++end;
                if (text[end] == '>') {
                    if (outSpeaker && !outSpeaker->bFound) {
                        pending = AcTellSpeaker{};
                        bPending = ParseTellTag(text + read + openLength, text + end, &pending.iid, pending.name);
                        pending.offset = write;
                    }
                    read = end + 1u;
                    continue;
                }
            }
            bool matchedClose = true;
            for (uint32_t index = 0u; index < closeLength; ++index) {
                if (text[read + index] != close[index]) { matchedClose = false; break; }
            }
            if (matchedClose) {
                if (bPending && write > pending.offset && pending.name[0] != 0) {
                    pending.length = write - pending.offset;
                    if (IsFormatTemplate(pending.name)) {
                        CopyShownName(text, pending.offset, pending.length, pending.name);
                    }
                    if (!IsFormatTemplate(pending.name)) {
                        pending.bFound = true;
                        *outSpeaker = pending;
                    }
                }
                bPending = false;
                read += closeLength;
                continue;
            }
            text[write++] = text[read++];
        }
        text[write] = 0;
    }

    // v120 (#2261): the sender the client's room receive (gmCCommunicationSystem::uiChatInterfaceProvider::
    // OnSendToRoom) was handed, held for the line it prints on the same thread while it runs. bActive only
    // when the sender id was read; name is the sender name as UTF-8, cut as a tag's payload name is.
    struct AcRoomSender {
        bool bActive = false;
        uint32_t iid = 0u;
        char name[AC_UI_CHAT_NAME_MAX] = {};
    };

    // The speaker iid a line publishes: the link's own when it carries one; else, when the line is printed
    // inside OnSendToRoom (roomSender active, may be null) and the link names that same sender, the real
    // sender id; else 0 (unknown -- retail's room links carry 0 on every live line).
    inline uint32_t ResolveSpeakerIid(const AcTellSpeaker& speaker, const AcRoomSender* roomSender) {
        if (!speaker.bFound) return 0u;
        if (speaker.iid != 0u) return speaker.iid;
        if (!roomSender || !roomSender->bActive || roomSender->iid == 0u) return 0u;
        for (uint32_t index = 0u; index < AC_UI_CHAT_NAME_MAX; ++index) {
            if (speaker.name[index] != roomSender->name[index]) return 0u;
            if (speaker.name[index] == 0) break;
        }
        return speaker.name[0] != 0 ? roomSender->iid : 0u;
    }

    // v124 (#2330): the actor the client's emote handler (ClientCommunicationSystem::
    // Handle_Communication__HearEmote) was handed -- its id and name -- held, as a room sender is, for the
    // 0x0C line it prints on the same thread while it runs (re/offsets/chat.md "Emote actor").
    using AcEmoteActor = AcRoomSender;

    // #4694: retail's speaker marker (re/offsets/chat.md "Speaker markers"). HearSpeech, HearDirectSpeech and
    // HearEmote each look for a '^' anywhere in the sender name, else a '&', and trim that character from the
    // name's end only (AC1Legacy trim, right side) before printing: '&' names an Olthoi speaker, '^' a line
    // never garbled (HearSoulEmote appends it).
    const uint32_t SPEAKER_MARKER_NONE = 0u;
    const uint32_t SPEAKER_MARKER_CARET = 1u;
    const uint32_t SPEAKER_MARKER_OLTHOI = 2u;

    inline bool NameHolds(const char* name, char wanted) {
        for (const char* at = name; *at != 0; ++at) {
            if (*at == wanted) return true;
        }
        return false;
    }

    // Trims retail's marker from a NUL-terminated UTF-8 name in place, as retail does, and says which it was.
    inline uint32_t StripSpeakerMarker(char* name) {
        if (!name) return SPEAKER_MARKER_NONE;
        char marker = 0;
        uint32_t kind = SPEAKER_MARKER_NONE;
        if (NameHolds(name, '^')) {
            marker = '^';
            kind = SPEAKER_MARKER_CARET;
        } else if (NameHolds(name, '&')) {
            marker = '&';
            kind = SPEAKER_MARKER_OLTHOI;
        } else {
            return SPEAKER_MARKER_NONE;
        }
        uint32_t length = 0u;
        while (name[length] != 0) ++length;
        while (length > 0u && name[length - 1u] == marker) name[--length] = 0;
        return kind;
    }

    // Copies the emote handler's 8-bit name (each byte one code point, as retail widens it into the line) as
    // UTF-8, NUL-terminated, cut before a character that would not fit whole, less retail's trailing speaker
    // marker (StripSpeakerMarker). False (out empty) when no name is left.
    inline bool CopyEmoteNameToUtf8(const char* src, uint32_t maxBytes, char (&out)[AC_UI_CHAT_NAME_MAX]) {
        out[0] = 0;
        if (!src) return false;
        uint32_t read = 0u;
        uint32_t written = 0u;
        for (; read < maxBytes && src[read] != 0; ++read) {
            const uint8_t byte = static_cast<uint8_t>(src[read]);
            const uint32_t length = byte < 0x80u ? 1u : 2u;
            if (written + length > AC_UI_CHAT_NAME_MAX - 1u) break;
            if (length == 1u) {
                out[written++] = static_cast<char>(byte);
            } else {
                out[written++] = static_cast<char>(0xC0u | (byte >> 6));
                out[written++] = static_cast<char>(0x80u | (byte & 0x3Fu));
            }
        }
        out[written] = 0;
        StripSpeakerMarker(out);
        return out[0] != 0;
    }

    // #4694: whether the line HearSpeech / HearDirectSpeech printed (as captured, trimmed) is retail's garble.
    // When the speaker's '&' differs from the listener's Olthoi-ness, retail swaps the words for a random line
    // (GetRandomOlthoiText / GetRandomHumanText) and prints "<name> <words>" -- the words the server sent stay
    // hidden. The normal lines are "<name> says, \"" / "<name> tells you, \"" (a player's inside link markup,
    // so not starting with the bare name), "You say, " or "You think, ". A '^' name is never garbled. On true
    // outSpeaker names the speaker as an emote line's actor is: offset 0, the name's length, senderIid.
    inline bool FindGarbledSpeech(const char* line, const char* name, uint32_t marker, uint32_t senderIid,
                                  AcTellSpeaker* outSpeaker) {
        if (outSpeaker) *outSpeaker = AcTellSpeaker{};
        if (!line || !name || name[0] == 0 || !outSpeaker || marker == SPEAKER_MARKER_CARET) return false;
        uint32_t length = 0u;
        while (name[length] != 0) {
            if (length >= AC_UI_CHAT_NAME_MAX - 1u || line[length] != name[length]) return false;
            ++length;
        }
        if (line[length] != ' ' || line[length + 1u] == 0) return false;
        const char* words = line + length + 1u;
        const char* const normal[] = { "says, \"", "tells you, \"" };
        for (const char* prefix : normal) {
            uint32_t index = 0u;
            while (prefix[index] != 0 && words[index] == prefix[index]) ++index;
            if (prefix[index] == 0) return false;
        }
        outSpeaker->bFound = true;
        outSpeaker->iid = senderIid;
        outSpeaker->offset = 0u;
        outSpeaker->length = length;
        for (uint32_t index = 0u; index <= length; ++index) outSpeaker->name[index] = name[index];
        return true;
    }

    // The emote line's actor (outSpeaker): when the line starts with the active actor's name followed by a
    // space, an apostrophe or the end (retail composes "<name> <text>", or "<name><text>" for a text that
    // starts with an apostrophe), its UTF-8 byte span at 0 with the actor's id and name. Anything else --
    // no actor, or a line that does not start with its name (retail's garbled Olthoi line) -- finds none.
    inline bool FindEmoteActor(const char* text, const AcEmoteActor* actor, AcTellSpeaker* outSpeaker) {
        if (outSpeaker) *outSpeaker = AcTellSpeaker{};
        if (!text || !actor || !actor->bActive || actor->name[0] == 0 || !outSpeaker) return false;
        uint32_t length = 0u;
        while (length < AC_UI_CHAT_NAME_MAX && actor->name[length] != 0) {
            if (text[length] != actor->name[length]) return false;
            ++length;
        }
        const char next = text[length];
        if (next != 0 && next != ' ' && next != '\'') return false;
        outSpeaker->bFound = true;
        outSpeaker->iid = actor->iid;
        outSpeaker->offset = 0u;
        outSpeaker->length = length;
        for (uint32_t index = 0u; index < AC_UI_CHAT_NAME_MAX; ++index) outSpeaker->name[index] = actor->name[index];
        return true;
    }

    // Copies at most maxUnits UTF-16 units (stopping at a NUL) into out as UTF-8, NUL-terminated,
    // never splitting a code point across the cap. An unpaired surrogate becomes U+FFFD. Trailing
    // CR, LF, tab and space are trimmed. Returns false (out empty) when nothing is left.
    inline bool CopyUtf16ToUtf8Trimmed(const uint16_t* src, uint32_t maxUnits, char* out, uint32_t cap) {
        if (!out || cap == 0u) return false;
        out[0] = 0;
        if (!src) return false;
        uint32_t written = 0u;
        for (uint32_t index = 0u; index < maxUnits && src[index] != 0u; ++index) {
            uint32_t codePoint = src[index];
            if (codePoint >= 0xD800u && codePoint <= 0xDBFFu && index + 1u < maxUnits &&
                src[index + 1u] >= 0xDC00u && src[index + 1u] <= 0xDFFFu) {
                codePoint = 0x10000u + ((codePoint - 0xD800u) << 10) + (src[index + 1u] - 0xDC00u);
                ++index;
            } else if (codePoint >= 0xD800u && codePoint <= 0xDFFFu) {
                codePoint = 0xFFFDu;
            }
            uint8_t bytes[4] = {};
            uint32_t length = 0u;
            if (codePoint < 0x80u) {
                bytes[length++] = static_cast<uint8_t>(codePoint);
            } else if (codePoint < 0x800u) {
                bytes[length++] = static_cast<uint8_t>(0xC0u | (codePoint >> 6));
                bytes[length++] = static_cast<uint8_t>(0x80u | (codePoint & 0x3Fu));
            } else if (codePoint < 0x10000u) {
                bytes[length++] = static_cast<uint8_t>(0xE0u | (codePoint >> 12));
                bytes[length++] = static_cast<uint8_t>(0x80u | ((codePoint >> 6) & 0x3Fu));
                bytes[length++] = static_cast<uint8_t>(0x80u | (codePoint & 0x3Fu));
            } else {
                bytes[length++] = static_cast<uint8_t>(0xF0u | (codePoint >> 18));
                bytes[length++] = static_cast<uint8_t>(0x80u | ((codePoint >> 12) & 0x3Fu));
                bytes[length++] = static_cast<uint8_t>(0x80u | ((codePoint >> 6) & 0x3Fu));
                bytes[length++] = static_cast<uint8_t>(0x80u | (codePoint & 0x3Fu));
            }
            if (written + length > cap - 1u) break;
            for (uint32_t byte = 0u; byte < length; ++byte) {
                out[written++] = static_cast<char>(bytes[byte]);
            }
        }
        while (written > 0u && (out[written - 1u] == ' ' || out[written - 1u] == '\t' ||
                                out[written - 1u] == '\r' || out[written - 1u] == '\n')) {
            --written;
        }
        out[written] = 0;
        return written != 0u;
    }
}
