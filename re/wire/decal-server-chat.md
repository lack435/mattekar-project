# Decal server chat interception

## Observed boundary

With real Decal and the same source-only observer on stock and native in Arwic,
`@echo MATAPI_EAT` reaches Adapter `ChatBoxMessage`. The observer sets `Eat=true`.
Stock suppresses the line; native previously displayed it anyway. The control
`@echo MATAPI_ALLOW` is visible on stock. Typed command interception is a separate
event and already honors `Eat` on both backends.

Callbacks carry the printed line, including its terminating newline: textbox
strings as sent and speech with its speaker label and quotation marks. Player
tells carry the sender link documented below. Plugin-authored chat does not
recursively raise this callback. `InvokeChatParser` inside that observer's command handler did
not raise another interception on either backend; it must not be used as a
substitute for a player's typed line.

## Native publication

Network records still reach Decal's network filters once. For the supported
server text forms (textbox, normal, ranged and direct speech, and the combat
text below), a separate private notice offers the line only when native is ready to
publish it. The notice carries its offer sequence followed by the original
application message, so the host uses the same text formatter as before. It is
not another network dispatch. Offers made before a host attaches are not replayed.

The worker queues the UI event before publishing the notice. It never pauses the
transport or waits synchronously on the host. `Eat` drops that UI event; an
uneaten result releases it. A combat event (a hit, an evasion, victim or killer
prose, a magic hit) is the exception: `Eat` releases it with its chat line hidden,
so floating combat text and the kill skull still see it. Virindi Chat System eats
every line it re-routes into its own windows. Ordered pending server lines retain their order.
Both views consume the same resulting UI events. Entry text follows the same
decision before joining the existing entry replay.

The private action protocol is v11; the ring layout stays v7. Notice kind 4 is
`ServerChat` and action kind 17 is `ServerChatResult`. `First` is the offer
sequence. `Second` is 0 for release, 1 for eaten, or 2 for pickup acknowledgment;
all remaining arguments are zero. The host acknowledges before running handlers,
then returns the final decision on the same ordinary action pipe. This answer is
independent of a typed command's acknowledgment.

Without an active host, publication is immediate. Otherwise an offer has the
existing 300 ms pickup window; acknowledgment extends it to the existing 17 s
action timeout. Missing or stalled answers release the line. The pending queue
is bounded to 128 offers; pressure releases its oldest line. Late, duplicate,
unknown or previous-character answers cannot retract or hide a published line.
Closing or changing the character clears pending server offers.

A missed pickup still delivers the informational callback once when the host
reaches its notice; only its ability to suppress the already released line has
expired. Dropping that callback loses startup replies used by plugins such as
UtilityBelt's quest tracker. The host sends a final decision only after a
successful pickup acknowledgment.

## Server-supplied combat text

Rendered stock Flame Bolt I at a generated Drudge Skulker produced a
KillerNotification (`0x01AD`) containing `Drudge Skulker is incinerated by your
assault!`. Adapter ChatBoxMessage received that same text once, with color 0 and
a terminating newline. Other stock kills supplied different sentences; retain
the server's sentence rather than inventing a kill formatter.

The failure control was the generated player's death. VictimNotification
(`0x01AC`) supplied `The force of Drudge Skulker's assault flattens you!`, and
ChatBoxMessage received it once as color 0 plus newline. The accompanying
PlayerDeath (`0x019E`) is not a second copy of that chat callback.

Native routes the existing local-player combat feedback UI event through the
same offer/answer path for these two messages. Its combat flags and supplied
sentence remain intact. The host projects them from the private notice, not
again from the raw network record. `Eat` therefore suppresses the combat line
in either view without losing the underlying gameplay/network event.

## Decal typed KillerNotification

The installed Decal 2.9.8.3 `messages.xml` declares inbound `F7B0/01AD` with
one String field, `text`, after `character`, `sequence`, and `event`; the root
has four fields. `text` starts at offset 16 as a packed narrow string: a u16
byte count (`0xFFFF` escapes to a following u32 count), that many bytes, then
zero padding to a four-byte boundary.

`text` returns `VT_BSTR` (a managed `string` through the Adapter). Each byte
widens through Windows-1252, so `0xE9` and `0x80` become U+00E9 and U+20AC.
Every byte is kept: a trailing newline, an embedded NUL, and a trailing NUL
all remain in the value. An empty string returns an empty `VT_BSTR`.
`RawValue("text")` spans the count, the bytes, and the padding (four bytes for
the empty string, eight for the escaped two-byte form). Bytes after the padding
leave the field unchanged.

An offline x86 replay through the installed Adapter and its public message
interfaces confirmed these values over generated packets. It rejected a packet
ending inside the count or the text. A packet ending before the final padding
still returned the value, but its `RawValue` threw. Native keeps every packet
without its whole packed text, padding included, raw-only.

UtilityBelt [ChatHandler](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/ChatHandler.cs#L198-220)
reads `event` and `Value<string>("text").Trim()` to collect the kill
sentence. The typed projection exposes the sentence the server supplied,
independent of the chat offer above.

## Decal typed direct speech

The installed schema declares inbound `F7B0/02BD`, the
[HearDirectSpeech](communication-events.md) tell, with five fields after
`event`; the root has eight. `text` and `senderName` are packed strings of
the KillerNotification form, each padded to four bytes, so `text` starts at
offset 16 and `senderName` at the next boundary. DWORDs `sender`, `target`,
and `type` follow. The trailing u32 secret-flags word on the wire is not a
schema field; bytes after `type` leave every field unchanged.

Both strings return `VT_BSTR` with Windows-1252 widening and every byte kept,
as above. The three DWORDs return `VT_I4` with all 32 bits preserved. Each
`RawValue` spans its own field: count, bytes, and padding for a string, four
bytes for a DWORD.

An offline x86 replay through the installed Adapter confirmed the names, order,
types, and slices over generated packets, including empty strings and high-bit
IDs. It rejected a packet ending inside either string or before `type` ends;
native keeps any such packet raw-only. Both always skip the padding after
`text`: in the replayed packet that omitted it, `senderName` was misaligned
and the Adapter rejected the packet.

UtilityBelt [ChatHandler](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/ChatHandler.cs#L198-214)
reads `sender` to find the speaking object and `text` to record what an NPC
or vendor said. The chat offer above is unchanged.

### Direct speech received by VTank

The installed Fellowship Manager listens to Adapter `ChatBoxMessage` and
checks the color and text before processing an `xp` request. Its text parser
accepts a player sender link of the form
`<Tell:IIDString:1342177408:Example>Example<\Tell> tells you, "xp"`, with a
decimal sender ID. The installed parser rejects the same sentence with a
plain sender or a hex ID.

The stock Adapter witness received this exact UTF-16 text, followed by one
LF, with color 3 and callback target 0:

```text
<Tell:IIDString:1342177408:+Bofeveti>+Bofeveti<\Tell> tells you, "xp"
```

The ID is the wire speaker ID rendered in unsigned decimal. The sender
name appears both as link data and as the visible label. The close tag
contains one literal backslash. The callback color is the wire chat type.
Its target is the chat target 0, independent of the direct-speech packet's
recipient IID. The callback uses the ordinary server chat offer and its
existing Eat decision.

The stock manager used one tell to recruit a nearby peer into an existing
open fellowship. Native displayed the tell, and the sidecar built the chat
callback with a plain sender. The Native leader stayed solo, and the peer
had no invitation. The chat callback and typed direct-speech message are
separate inputs. Preserve the server's typed message when matching the
stock callback.

## Incoming evasion

Rendered stock with the same Adapter observer in Arwic receives
EvasionDefenderNotification (`0x01B4`) naming `Drudge Skulker` and raises
ChatBoxMessage once as `You evaded Drudge Skulker!` plus a terminating newline,
with color 21. Native already displays that locally formatted sentence in both
views, but previously omitted its plugin callback.

The local-player incoming evasion UI event uses the same offer/answer path.
Its evasion flag and supplied creature name remain intact; the host constructs
the observed line only from the private notice. An eaten line is suppressed in
either view, while the raw network event is still delivered once.

## Printed chat lines

Retail Decal's chat box hook sees every line the client prints, so plugins
such as Virindi Chat System 5 read (and eat) channel speech, chat rooms,
emotes and error sentences too (#7502). For a gameplay text event the session
prints whole that has no server message above in Decal's form, the session
offers the finished line instead: notice kind 5, `ServerChatLine`, carries the
offer sequence in `ObjectId`, then the retail chat type as a u32, then the
line as UTF-16LE (1 to 1,024 characters, without its final line break; a
multi-line text such as a channel list keeps its inner ones). The host raises
`ChatBoxMessage` with that line plus a terminating newline, the chat type as
its color and target 0, and answers with the same `ServerChatResult`
decisions and timeouts. The private action protocol is v26.

Offered this way: emotes and soul emotes, legacy channel broadcasts
(fellowship, allegiance, patron and vassal, named channels), Turbine chat
room speech (General, Trade, LFG, Roleplay, Society, Allegiance), WeenieError
sentences, channel lists, age replies and the portal storm chat lines. Speech
the chat formats itself still uses the raw ServerChat offer above, and
centre-screen text is not offered. The texts are the native chat's own
(retail's formats, `AcNativeGameplayText.cpp`, `AcNativeChatRooms.cpp`);
matching each against a stock callback is still open.

Weapon hits and outgoing evasion also use the line notice. The session and
chat log use the same formatter for the sentence. The stock callback color is
22 for outgoing weapon hits and evasion and 21 for incoming weapon hits.
Eating one of these lines hides it from both chat views and still delivers the
combat feedback to the other UI listeners.

Spell damage, drains and spell resistance carried by `TextboxString` use the
raw offer. Decal receives the full server sentence, including the spell name,
with Magic color 7.

This specification uses observed installed Decal behavior and the native
client's own publication boundary, without server implementation material.
