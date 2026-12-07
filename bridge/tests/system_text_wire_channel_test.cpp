#include <cassert>
#include <cstdint>
#include <cstring>

#include "ac_bridge_protocol.h"
#include "system_text_wire.h"

static void Widen(const char* ascii, uint16_t* out, size_t cap) {
    size_t index = 0;
    for (; ascii[index] && index + 1 < cap; ++index) out[index] = static_cast<uint8_t>(ascii[index]);
    out[index] = 0;
}

template <size_t Size>
static void Set(char (&out)[Size], const char* text) {
    const size_t length = std::strlen(text);
    assert(length < sizeof(out));
    std::memcpy(out, text, length + 1);
}

int main() {
    using namespace AcSystemTextWire;

    // The system types publish (v105), since v108 the channels, rooms, emotes, help, appraisal, spell
    // words and the sent-tell echo, and since v109 the three combat types. Speech and tells (their own
    // chat record) and AllChannels do not. Only 0x1A is a screen line.
    const uint32_t published[] = {0x00, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E,
        0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F,
        0x20, 0x21};
    for (uint32_t type : published) assert(IsPublishedType(type) && ShouldPublish(type, false, false));
    const uint32_t unpublished[] = {0x01, 0x02, 0x03, 0x22, 0xFFFFFFFFu};
    for (uint32_t type : unpublished) assert(!IsPublishedType(type) && !ShouldPublish(type, false, false));
    // v109: nothing printed inside a hooked combat handler publishes (its combat record carries it):
    // the hit/evasion lines (0x15/0x16) and the killer/victim sentence (live, type 0x00).
    for (uint32_t type : published) assert(!ShouldPublish(type, false, true));
    assert(IsScreenType(0x1A) && !IsScreenType(0x00) && !IsScreenType(0x07) && !IsScreenType(0x1B));

    // A Magic line the combat parser already published is not repeated; other Magic lines are.
    assert(!ShouldPublish(0x07, true, false));
    assert(ShouldPublish(0x07, false, false));
    assert(ShouldPublish(0x1A, true, false));
    assert(ShouldPublish(0x11, true, false) && ShouldPublish(0x1B, true, false));
    assert(!ShouldPublish(0x02, false, false));

    // A room line keeps the speaker's shown name and loses retail's link markup (live General line).
    char room[AC_UI_SYSTEM_TEXT_MAX] = {};
    Set(room, "[General] <Tell:IIDString:0:+Re>+Re<\\Tell> says, \"probe general\"");
    StripTellMarkup(room, nullptr);
    assert(std::strcmp(room, "[General] +Re says, \"probe general\"") == 0);
    // Two speakers, a line without markup, and a tag the length cap cut off.
    Set(room, "<Tell:IIDString:1342177300:Dw>Dw<\\Tell> and <Tell:IIDString:5:A b>A b<\\Tell>");
    StripTellMarkup(room, nullptr);
    assert(std::strcmp(room, "Dw and A b") == 0);
    Set(room, "You say, \"<not a tag>\"");
    StripTellMarkup(room, nullptr);
    assert(std::strcmp(room, "You say, \"<not a tag>\"") == 0);
    Set(room, "[Trade] <Tell:IIDString:0:+R");
    StripTellMarkup(room, nullptr);
    assert(std::strcmp(room, "[Trade] <Tell:IIDString:0:+R") == 0);
    StripTellMarkup(nullptr, nullptr);

    // v118: the first complete tag names the tellSpeaker -- its iid, payload name and shown span.
    AcTellSpeaker tellSpeaker{};
    Set(room, "[General] <Tell:IIDString:0:+Rethree>+Rethree<\\Tell> says, \"hi\"");
    StripTellMarkup(room, &tellSpeaker);
    assert(std::strcmp(room, "[General] +Rethree says, \"hi\"") == 0);
    assert(tellSpeaker.bFound && tellSpeaker.iid == 0u && std::strcmp(tellSpeaker.name, "+Rethree") == 0);
    assert(tellSpeaker.offset == 10u && tellSpeaker.length == 8u && std::strncmp(room + tellSpeaker.offset, "+Rethree", 8) == 0);
    // A hex iid (retail's own BuildStartTagData writes 0x%08X) and a decimal one.
    Set(room, "[Trade] <Tell:IIDString:0x50000016:Ann>Ann<\\Tell> says, \"x\"");
    StripTellMarkup(room, &tellSpeaker);
    assert(tellSpeaker.bFound && tellSpeaker.iid == 0x50000016u && tellSpeaker.offset == 8u && tellSpeaker.length == 3u);
    Set(room, "<Tell:IIDString:1342177302:Ann>Ann<\\Tell>");
    StripTellMarkup(room, &tellSpeaker);
    assert(tellSpeaker.bFound && tellSpeaker.iid == 1342177302u && tellSpeaker.offset == 0u);
    // An unparsable or overflowing iid is 0; the name still stands.
    Set(room, "<Tell:IIDString:12ab:Ann>Ann<\\Tell>");
    StripTellMarkup(room, &tellSpeaker);
    assert(tellSpeaker.bFound && tellSpeaker.iid == 0u);
    Set(room, "<Tell:IIDString:99999999999:Ann>Ann<\\Tell>");
    StripTellMarkup(room, &tellSpeaker);
    assert(tellSpeaker.bFound && tellSpeaker.iid == 0u);
    // No markup: no tellSpeaker.
    Set(room, "You say, \"<not a tag>\"");
    StripTellMarkup(room, &tellSpeaker);
    assert(!tellSpeaker.bFound);
    // A tag the cap cut (no close tag, or the open tag itself cut): no tellSpeaker.
    Set(room, "[Trade] <Tell:IIDString:0:+Re>+R");
    StripTellMarkup(room, &tellSpeaker);
    assert(std::strcmp(room, "[Trade] +R") == 0 && !tellSpeaker.bFound);
    Set(room, "[Trade] <Tell:IIDString:0:+R");
    StripTellMarkup(room, &tellSpeaker);
    assert(!tellSpeaker.bFound);
    // A tag without the kind:iid:name shape, or with an empty shown name: no tellSpeaker.
    Set(room, "<Tell:Ann>Ann<\\Tell>");
    StripTellMarkup(room, &tellSpeaker);
    assert(std::strcmp(room, "Ann") == 0 && !tellSpeaker.bFound);
    Set(room, "<Tell:IIDString:5:Ann><\\Tell> hi");
    StripTellMarkup(room, &tellSpeaker);
    assert(!tellSpeaker.bFound);
    // Two tags: the first complete one wins, its span in the stripped text.
    Set(room, "<Tell:IIDString:7:Dw>Dw<\\Tell> and <Tell:IIDString:5:A b>A b<\\Tell>");
    StripTellMarkup(room, &tellSpeaker);
    assert(std::strcmp(room, "Dw and A b") == 0);
    assert(tellSpeaker.bFound && tellSpeaker.iid == 7u && std::strcmp(tellSpeaker.name, "Dw") == 0 && tellSpeaker.offset == 0u &&
           tellSpeaker.length == 2u);
    Set(room, "<Tell:IIDString:7:Dw>Dw and <Tell:IIDString:5:Ann>Ann<\\Tell>");
    StripTellMarkup(room, &tellSpeaker);
    assert(tellSpeaker.bFound && tellSpeaker.iid == 5u && std::strcmp(tellSpeaker.name, "Ann") == 0 && tellSpeaker.offset == 7u);
    // A multibyte name: the span counts UTF-8 bytes ("C\xC3\xA9o" is 4 bytes, 3 characters).
    Set(room, "[General] <Tell:IIDString:0:C\xC3\xA9o>C\xC3\xA9o<\\Tell> says, \"hi\"");
    StripTellMarkup(room, &tellSpeaker);
    assert(tellSpeaker.bFound && tellSpeaker.offset == 10u && tellSpeaker.length == 4u);
    assert(std::strcmp(tellSpeaker.name, "C\xC3\xA9o") == 0);
    // A payload name past AC_UI_CHAT_NAME_MAX is cut before a character that would not fit whole.
    const char longOpen[] = "<Tell:IIDString:0:";
    const char longClose[] = "\xC3\xA9\xC3\xA9>x<\\Tell>";
    std::memset(room, 0, sizeof(room));
    std::memcpy(room, longOpen, sizeof(longOpen) - 1);
    std::memset(room + sizeof(longOpen) - 1, 'a', 38);
    std::memcpy(room + sizeof(longOpen) - 1 + 38, longClose, sizeof(longClose));
    StripTellMarkup(room, &tellSpeaker);
    assert(tellSpeaker.bFound && std::strlen(tellSpeaker.name) == 38u && tellSpeaker.length == 1u);

    // #2349: an Audit channel line (0x08) whose link payload is retail's unformatted "%s" names the shown
    // speaker instead (live: "+Refive says on the Audit channel, ..."); a normal room line is unchanged.
    Set(room, "<Tell:IIDString:0:%s>+Refive<\\Tell> says on the Audit channel, \"+Refive has created 2 Gigas Raider\"");
    StripTellMarkup(room, &tellSpeaker);
    assert(std::strcmp(room, "+Refive says on the Audit channel, \"+Refive has created 2 Gigas Raider\"") == 0);
    assert(tellSpeaker.bFound && tellSpeaker.iid == 0u && std::strcmp(tellSpeaker.name, "+Refive") == 0);
    assert(tellSpeaker.offset == 0u && tellSpeaker.length == 7u);
    Set(room, "[General] <Tell:IIDString:0:+Refive>+Refive<\\Tell> says, \"hi\"");
    StripTellMarkup(room, &tellSpeaker);
    assert(tellSpeaker.bFound && std::strcmp(tellSpeaker.name, "+Refive") == 0 && tellSpeaker.offset == 10u &&
           tellSpeaker.length == 7u);
    // Any template payload (an unformatted iid too) takes the shown name; a template shown name is no
    // speaker, and a later complete link still is.
    Set(room, "<Tell:IIDString:%d:%ls>Ann<\\Tell> says on the Audit channel, \"x\"");
    StripTellMarkup(room, &tellSpeaker);
    assert(tellSpeaker.bFound && tellSpeaker.iid == 0u && std::strcmp(tellSpeaker.name, "Ann") == 0);
    Set(room, "<Tell:IIDString:0:%s>%s<\\Tell> says on the Audit channel, \"x\"");
    StripTellMarkup(room, &tellSpeaker);
    assert(!tellSpeaker.bFound);
    Set(room, "<Tell:IIDString:0:%s>%s<\\Tell> and <Tell:IIDString:5:Ann>Ann<\\Tell>");
    StripTellMarkup(room, &tellSpeaker);
    assert(tellSpeaker.bFound && tellSpeaker.iid == 5u && std::strcmp(tellSpeaker.name, "Ann") == 0 && tellSpeaker.offset == 7u);
    // A shown name past the cap is cut before a character that would not fit whole.
    std::memset(room, 0, sizeof(room));
    std::memcpy(room, "<Tell:IIDString:0:%s>", 21);
    std::memset(room + 21, 'b', 38);
    std::memcpy(room + 21 + 38, "\xC3\xA9<\\Tell>", 10);
    StripTellMarkup(room, &tellSpeaker);
    assert(tellSpeaker.bFound && std::strlen(tellSpeaker.name) == 38u && tellSpeaker.length == 40u);

    // v120 (#2261): a room line printed inside OnSendToRoom takes the real sender id when its link
    // carries 0 and names the same sender (live: /general, /trade and /a from +Rethree, 0x50000016).
    AcRoomSender roomSender{};
    roomSender.bActive = true;
    roomSender.iid = 0x50000016u;
    {
        uint16_t wideName[32] = {};
        Widen("+Rethree", wideName, 32);
        assert(CopyUtf16ToUtf8Trimmed(wideName, AC_UI_CHAT_NAME_MAX, roomSender.name, sizeof(roomSender.name)));
    }
    Set(room, "[General] <Tell:IIDString:0:+Rethree>+Rethree<\\Tell> says, \"hi\"");
    StripTellMarkup(room, &tellSpeaker);
    assert(ResolveSpeakerIid(tellSpeaker, &roomSender) == 0x50000016u);
    // Outside OnSendToRoom (no scope, or one whose id could not be read): the link's 0 stands.
    assert(ResolveSpeakerIid(tellSpeaker, nullptr) == 0u);
    AcRoomSender inactive = roomSender;
    inactive.bActive = false;
    assert(ResolveSpeakerIid(tellSpeaker, &inactive) == 0u);
    AcRoomSender zeroId = roomSender;
    zeroId.iid = 0u;
    assert(ResolveSpeakerIid(tellSpeaker, &zeroId) == 0u);
    // A line naming someone else, or a prefix of the sender's name, keeps 0.
    Set(room, "[General] <Tell:IIDString:0:+Retwo>+Retwo<\\Tell> says, \"hi\"");
    StripTellMarkup(room, &tellSpeaker);
    assert(ResolveSpeakerIid(tellSpeaker, &roomSender) == 0u);
    Set(room, "[General] <Tell:IIDString:0:+Rethre>+Rethre<\\Tell> says, \"hi\"");
    StripTellMarkup(room, &tellSpeaker);
    assert(ResolveSpeakerIid(tellSpeaker, &roomSender) == 0u);
    // A link that carries its own iid keeps it; a line with no link has no speaker at all.
    Set(room, "[Trade] <Tell:IIDString:0x50000099:+Rethree>+Rethree<\\Tell> says, \"x\"");
    StripTellMarkup(room, &tellSpeaker);
    assert(ResolveSpeakerIid(tellSpeaker, &roomSender) == 0x50000099u);
    Set(room, "You do not belong to a Fellowship.");
    StripTellMarkup(room, &tellSpeaker);
    assert(ResolveSpeakerIid(tellSpeaker, &roomSender) == 0u);

    // v124 (#2330): an emote line printed inside HearEmote names its actor (live: "+Rethree waves at
    // probe2330" from 0x50000016). The name arrives as 8-bit text, a soul emote's with retail's trailing '^'
    // marker (#4694: retail trims it from the end, never the start).
    AcEmoteActor actor{};
    actor.iid = 0x50000016u;
    assert(CopyEmoteNameToUtf8("+Rethree^", 64, actor.name) && std::strcmp(actor.name, "+Rethree") == 0);
    actor.bActive = true;
    AcTellSpeaker emoteSpeaker{};
    assert(FindEmoteActor("+Rethree waves at probe2330", &actor, &emoteSpeaker));
    assert(emoteSpeaker.bFound && emoteSpeaker.offset == 0u && emoteSpeaker.length == 8u &&
           emoteSpeaker.iid == 0x50000016u && std::strcmp(emoteSpeaker.name, "+Rethree") == 0);
    assert(ResolveSpeakerIid(emoteSpeaker, nullptr) == 0x50000016u);
    // Retail joins a text starting with an apostrophe straight on; a bare name is the whole line.
    assert(FindEmoteActor("+Rethree's eyes narrow", &actor, &emoteSpeaker) && emoteSpeaker.length == 8u);
    assert(FindEmoteActor("+Rethree", &actor, &emoteSpeaker) && emoteSpeaker.length == 8u);
    // A line that does not start with the whole name (another name, a longer one, the Olthoi garble) has none.
    assert(!FindEmoteActor("+Retwo waves", &actor, &emoteSpeaker) && !emoteSpeaker.bFound);
    assert(!FindEmoteActor("+Rethreeish waves", &actor, &emoteSpeaker));
    assert(!FindEmoteActor("Hssk ss thraak", &actor, &emoteSpeaker));
    // Outside HearEmote, or with no id read, nothing.
    assert(!FindEmoteActor("+Rethree waves", nullptr, &emoteSpeaker));
    AcEmoteActor idle = actor;
    idle.bActive = false;
    assert(!FindEmoteActor("+Rethree waves", &idle, &emoteSpeaker));
    // An 8-bit name byte widens to its code point as UTF-8; an empty or marker-only name is none.
    char latin[AC_UI_CHAT_NAME_MAX] = {};
    assert(CopyEmoteNameToUtf8("C\xE9o", 64, latin) && std::strcmp(latin, "C\xC3\xA9o") == 0);
    assert(!CopyEmoteNameToUtf8("&", 64, latin) && latin[0] == 0);
    assert(!CopyEmoteNameToUtf8(nullptr, 64, latin));
    // A name past the cap is cut before a character that would not fit whole.
    char longName[64] = {};
    std::memset(longName, 'a', 38);
    longName[38] = static_cast<char>(0xE9);
    assert(CopyEmoteNameToUtf8(longName, 64, latin) && std::strlen(latin) == 38u);

    // #4694: retail's speaker marker. An Olthoi's name ends in '&' (live: "Baby Olthoi&" in Mattekar's chat,
    // "Baby Olthoi" in retail's). Retail looks for '^' first, else '&', anywhere in the name, and trims only
    // that character, only from the end.
    char marked[AC_UI_CHAT_NAME_MAX] = "Baby Olthoi&";
    assert(StripSpeakerMarker(marked) == SPEAKER_MARKER_OLTHOI && std::strcmp(marked, "Baby Olthoi") == 0);
    Set(marked, "Ann^");
    assert(StripSpeakerMarker(marked) == SPEAKER_MARKER_CARET && std::strcmp(marked, "Ann") == 0);
    Set(marked, "Ann&^");
    assert(StripSpeakerMarker(marked) == SPEAKER_MARKER_CARET && std::strcmp(marked, "Ann&") == 0);
    Set(marked, "Ann");
    assert(StripSpeakerMarker(marked) == SPEAKER_MARKER_NONE && std::strcmp(marked, "Ann") == 0);
    Set(marked, "&Ann");
    assert(StripSpeakerMarker(marked) == SPEAKER_MARKER_OLTHOI && std::strcmp(marked, "&Ann") == 0);
    assert(StripSpeakerMarker(nullptr) == SPEAKER_MARKER_NONE);
    // The emote path drops it the same way, so an Olthoi's emote line names its actor.
    assert(CopyEmoteNameToUtf8("Baby Olthoi&", 64, actor.name) && std::strcmp(actor.name, "Baby Olthoi") == 0);
    assert(FindEmoteActor("Baby Olthoi glares menacingly.", &actor, &emoteSpeaker) && emoteSpeaker.length == 11u);

    // #4694: retail's garble. The line printed inside the speech call is "<name> <words>" with the words swapped
    // when the speaker's Olthoi-ness differs from the listener's (live: "Baby Olthoi hisses some kind of
    // threat."); it names its speaker at offset 0 with the sender id.
    AcTellSpeaker garbled{};
    assert(FindGarbledSpeech("Baby Olthoi hisses some kind of threat.", "Baby Olthoi", SPEAKER_MARKER_OLTHOI,
                             0x80001234u, &garbled));
    assert(garbled.bFound && garbled.offset == 0u && garbled.length == 11u && garbled.iid == 0x80001234u &&
           std::strcmp(garbled.name, "Baby Olthoi") == 0);
    // An unmarked speaker garbled for an Olthoi listener reads the same way.
    assert(FindGarbledSpeech("Ann mumbles something.", "Ann", SPEAKER_MARKER_NONE, 1u, &garbled));
    // Retail's normal lines are not the garble: the words the server sent stay the chat record's.
    assert(!FindGarbledSpeech("Baby Olthoi says, \"Daddy, daddy!\"", "Baby Olthoi", SPEAKER_MARKER_OLTHOI, 1u,
                              &garbled) && !garbled.bFound);
    assert(!FindGarbledSpeech("Ann tells you, \"hi\"", "Ann", SPEAKER_MARKER_NONE, 1u, &garbled));
    assert(!FindGarbledSpeech("<Tell:IIDString:1342177302:Ann>Ann<\\Tell> says, \"hi\"", "Ann", SPEAKER_MARKER_NONE,
                              1u, &garbled));
    assert(!FindGarbledSpeech("You say, \"hi\"", "Ann", SPEAKER_MARKER_NONE, 1u, &garbled));
    // A '^' name is never garbled; another name, a longer one, a bare name or no name is not the garble.
    assert(!FindGarbledSpeech("Ann hisses.", "Ann", SPEAKER_MARKER_CARET, 1u, &garbled));
    assert(!FindGarbledSpeech("Annie hisses.", "Ann", SPEAKER_MARKER_NONE, 1u, &garbled));
    assert(!FindGarbledSpeech("Bob hisses.", "Ann", SPEAKER_MARKER_NONE, 1u, &garbled));
    assert(!FindGarbledSpeech("Ann", "Ann", SPEAKER_MARKER_NONE, 1u, &garbled));
    assert(!FindGarbledSpeech("Ann ", "Ann", SPEAKER_MARKER_NONE, 1u, &garbled));
    assert(!FindGarbledSpeech("Ann hisses.", "", SPEAKER_MARKER_NONE, 1u, &garbled));
    assert(!FindGarbledSpeech(nullptr, "Ann", SPEAKER_MARKER_NONE, 1u, &garbled));

    // Trailing CR/LF/space trimmed, as the client's server lines end in "\n".
    uint16_t wide[512] = {};
    char out[AC_UI_SYSTEM_TEXT_MAX] = {};
    Widen("Re is already at full health! \r\n", wide, 512);
    assert(CopyUtf16ToUtf8Trimmed(wide, 512, out, sizeof(out)));
    assert(std::strcmp(out, "Re is already at full health!") == 0);

    // Whitespace-only and empty lines are dropped.
    Widen(" \n", wide, 512);
    assert(!CopyUtf16ToUtf8Trimmed(wide, 512, out, sizeof(out)) && out[0] == 0);
    assert(!CopyUtf16ToUtf8Trimmed(nullptr, 512, out, sizeof(out)) && out[0] == 0);

    // Non-ASCII is UTF-8; a surrogate pair is one 4-byte code point; a lone surrogate is U+FFFD.
    const uint16_t accented[] = { 'C', 0x00E9, 0xD83D, 0xDE00, 0xDC00, 0 };
    assert(CopyUtf16ToUtf8Trimmed(accented, 16, out, sizeof(out)));
    assert(std::strcmp(out, "C\xC3\xA9\xF0\x9F\x98\x80\xEF\xBF\xBD") == 0);

    // v109: a 2047-byte line (the most AC_UI_SYSTEM_TEXT_MAX holds) arrives whole.
    static_assert(AC_UI_SYSTEM_TEXT_MAX == 2048u, "the long-line cases below assume the v109 cap");
    static uint16_t longWide[4096] = {};
    for (size_t index = 0; index < 2047; ++index) longWide[index] = static_cast<uint16_t>('a' + index % 26);
    longWide[2047] = 0;
    assert(CopyUtf16ToUtf8Trimmed(longWide, 4096, out, sizeof(out)));
    assert(std::strlen(out) == 2047 && out[0] == 'a' && out[2046] == static_cast<char>('a' + 2046 % 26));
    // A 3000-unit line (an admin dump) is cut at the cap.
    for (size_t index = 0; index < 3000; ++index) longWide[index] = 'x';
    longWide[3000] = 0;
    assert(CopyUtf16ToUtf8Trimmed(longWide, 4096, out, sizeof(out)));
    assert(std::strlen(out) == 2047);

    // The cut falls on a code-point boundary: 2045 ASCII bytes then a 4-byte code point that would
    // need bytes 2046-2049 is left out, never half-written; 2043 + 4 = 2047 fits exactly.
    for (size_t index = 0; index < 2045; ++index) longWide[index] = 'a';
    longWide[2045] = 0xD83D;
    longWide[2046] = 0xDE00;
    longWide[2047] = 'b';
    longWide[2048] = 0;
    assert(CopyUtf16ToUtf8Trimmed(longWide, 4096, out, sizeof(out)));
    assert(std::strlen(out) == 2045);
    longWide[2043] = 0xD83D;
    longWide[2044] = 0xDE00;
    longWide[2045] = 0;
    assert(CopyUtf16ToUtf8Trimmed(longWide, 4096, out, sizeof(out)));
    assert(std::strlen(out) == 2047);
    assert(static_cast<unsigned char>(out[2043]) == 0xF0 && static_cast<unsigned char>(out[2046]) == 0x80);

    // A room line near the cap still loses its link markup.
    const char speaker[] = "[General] <Tell:IIDString:0:+Re>+Re<\\Tell> says, \"";
    std::memset(room, 0, sizeof(room));
    std::memcpy(room, speaker, sizeof(speaker) - 1);
    for (size_t index = sizeof(speaker) - 1; index < sizeof(room) - 2; ++index) room[index] = 'g';
    room[sizeof(room) - 2] = '"';
    StripTellMarkup(room, nullptr);
    assert(std::strncmp(room, "[General] +Re says, \"ggg", 24) == 0);
    assert(std::strlen(room) == sizeof(room) - 1 - (sizeof(speaker) - 1 - std::strlen("[General] +Re says, \"")));

    // maxUnits bounds an unterminated source.
    Widen("abcdef", wide, 512);
    assert(CopyUtf16ToUtf8Trimmed(wide, 3, out, sizeof(out)));
    assert(std::strcmp(out, "abc") == 0);
    return 0;
}
