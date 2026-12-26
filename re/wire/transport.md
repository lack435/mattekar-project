# UDP transport

The transport receives and emits whole UDP datagrams. Its message boundary is
`PacketController::AddReceivedBlobToQueue` (VA `0x542070`) inbound and
`PacketController::SendBlob` (VA `0x5417D0`) outbound. At that boundary a message
has a queue ID and complete bytes. The bridge's message ring taps these routines
and cannot show packet headers, checksums, fragments or handshake traffic.
The core takes datagrams and caller-supplied time and produces datagrams,
messages and deadlines. The caller owns endpoint routing, credentials and I/O.

## Datagram framing

The 20-byte ProtoHeader is little-endian and has no padding. See
`SharedNet::SendPacket` (`0x542780`), `ReadNextPacket` (`0x543140`), and
`FlowQueue::TransmitNewPackets` (`0x548620`).

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | Packet sequence |
| 4 | u32 | Flags |
| 8 | u32 | Wire checksum |
| 12 | u16 | Sender's connection ID |
| 14 | u16 | Sender's local flow interval |
| 16 | u16 | Body length in bytes |
| 18 | u16 | Connection iteration |
| 20 | variable | Option payloads in ascending flag order, then fragments |

Flag `0x02` marks an ISAAC-keyed checksum and requires a nonzero sequence.
Flag `0x04` marks a fragment stream. The remaining low-byte bits do not select
payloads. The optional-header registry rejects unidentified bits in
`0xFFFFFF00` (`0x5AB820`, `0x5AB8C0`). Options carry neither a type word nor
padding between them. Their flags in the table below are metadata on retail
objects, distinct from the wire flags. Metadata bit 0 means disposable (does
not itself require a sequence or key). Bit 1 means the option travels alone.
Bit 2 permits the option before the sender has a connection.

| Flag | Body | Metadata | Retail factory VA |
|---:|---|---:|---|
| 0x00000100 | Server switch: u32 sequence, u32 switch type | 0x60 | 0x5AC0E0 |
| 0x00000200 | Socket address: 16 bytes, using network order for port and IPv4 | 0x07 | 0x5AC150 |
| 0x00000400 | Empty control | 0x07 | 0x5AC030 |
| 0x00000800 | Referral: u64 cookie, 16-byte socket address, u16 server ID, 6 padding bytes | 0x40000062 | 0x5AC1B0 |
| 0x00001000 | NAK: u32 count followed by that many u32 packet sequences | 0x21 | 0x5ABD60 |
| 0x00002000 | Empty ACKs: same sequence-list layout as NAK | 0x21 | 0x5ABEA0 |
| 0x00004000 | Positive ACK: u32 packet sequence | 0x01 | 0x5ABE40 |
| 0x00008000 | Client disconnect request, empty | 0x03 | 0x5ABFF0 |
| 0x00010000 | Logon: aligned legacy version string, u32 auth length, auth bytes | 0x07 | 0x5AC470 |
| 0x00020000 | Referred logon: u64 cookie | 0x07 | 0x5ABF80 |
| 0x00040000 | Connect request: 32 bytes, layout below | 0x20000007 | 0x5ABC40 |
| 0x00080000 | Connect response: u64 cookie | 0x20000007 | 0x5AC070 |
| 0x00100000 | Net error: u32 string ID, i32 table ID | 0x07 | 0x5ABD30 |
| 0x00200000 | Disconnect: same two words as Net error | 0x02 | 0x5AC2A0 |
| 0x00400000 | ICMD: u32 command, u32 parameter | 0x07 | 0x5AC230 |
| 0x01000000 | Time sync: f64 seconds | 0x18 | 0x5ABAB0 |
| 0x02000000 | Echo request: f32 origin time | 0x18 | 0x5ABB50 |
| 0x04000000 | Echo response: f32 origin time, f32 holding time | 0x18 | 0x5ABBB0 |
| 0x08000000 | Flow: u32 bytes received, u16 interval | 0x10 | 0x5ABCC0 |

Sequence lists allow 0 through 114 entries. The version string starts with a
u16 byte count (0xFFFF means a following u32 count), then the exact bytes
without a NUL, then enough padding to bring the packed string to a multiple of
four bytes. No alignment follows the auth bytes.

Retail sends at most 464 body bytes per ordinary flow-queue packet
(`FlowQueue::CoalesceData`, `0x548460`); direct logon can exceed this.
`ReadNextPacket` uses the actual datagram length for its body iterator. Retail's
early length check (`0x543FE0`) only checks a maximum and can skip even that
for an unknown sender with sequence zero. The core checks that the length field
matches the datagram and rejects any unclaimed bytes within the body. The
framing codec keeps option bytes, including wire padding, so callers can
decode fields separately without recomputing a checksum from normalized data.

## Checksums and ISAAC

`PortalChecksum::CalcChecksum32` (`0x660640`, disassembly `0x66064B..0x66069F`)
starts at `byteCount << 16`, adds each full little-endian u32, then adds up to
three tail bytes at shifts 24, 16 and 8, in that order. All additions wrap at
32 bits. There is no address alignment. An empty span contributes zero.

`SharedNet::ChecksumHeader` (`0x542570`) sums the 20 header bytes with the
checksum word replaced by `0xBADD70DD`. `NetPacket::ComputeChecksum`
(`0x549E10`) sums a checksum of **each option payload**, plus a checksum of
**each 16-byte fragment header** and a separate checksum of **each fragment's
data**. The body is therefore a sum of independent spans. The transmitted word is
`headerSum + (bodySum XOR key)`. For unkeyed packets use zero for the key. The
header sum is added after the XOR. Receive subtracts the header sum before
applying the key. Datagram bytes outside the checksum word are plain.

`CryptoSystem` (`0x660BB0`) puts the supplied 32-bit seed into all three
ISAAC accumulators A, B and C. It uses a 256-word result array initially filled
with zeros (`0x660790`). `randinit` (`0x660810`) initializes eight mixing
words to `0x9E3779B9` and applies the ISAAC initialization mix four times.
It fills memory eight words at a time, first mixing and writing each block,
then adding each memory block back into the mix and writing again. The standard
initialization XOR shifts are left 11, right 2, left 8, right 16, left 10,
right 4, left 8, right 9. The seeded path keeps A, B and C intact.

The generation pass at `0x660C00` increments C and adds it to B. At index
`i`, use old word `x = memory[i]`. XOR A with its shifted value (left 13,
right 6, left 2, right 16 in rotation) and add `memory[(i+128) % 256]`.
Set `y = memory[(x >> 2) & 255] + A + B`, store it at `memory[i]`, then set
`B = memory[(y >> 10) & 255] + x` and store B in result word i. The initialized
batch is consumed from index 255 down to 0 before generating another batch.

`GetNextCryptoSeed` (`0x660EA0`) takes one result. `EncryptData`
(`0x660EE0`, disassembly checked) accepts a sequence argument but does not read
it. It draws one result or uses the supplied cached key with no advance. The
caller owns the mapping between packet sequence and keystream position.
An incoming seed and an outgoing seed initialize independent streams
(`ReceiverData::InitCrypto`, `0x549900`).

## Fragment layout and message boundary

`BlobFrag` construction (`0x54A250`, `0x54A320`) uses this packed layout.

| Offset | Type | Field |
|---:|---|---|
| 0 | u64 | Blob ID |
| 8 | u16 | Total fragment count |
| 10 | u16 | This fragment's size, including its 16-byte header |
| 12 | u16 | Zero-based fragment index |
| 14 | u16 | Message queue ID |
| 16 | bytes | Fragment data |

There is no padding before the next fragment. The size limits in the receive
constructor are 16 through 464 inclusive. The actual data stride is 448
(`0x1C0`, `NetBlob::ReceiveAddFragment`, `0x54A580`), so all non-final fragments
from the sender carry 448 data bytes. The receive constructor reads the size
word at +10 before comparing the available bytes. The outer retail packet
decoder (`0x5439F0`) only enters its fragment loop with *more than* 16 bytes
remaining, so exactly 16 trailing bytes are rejected even when the size word
is 16. The core bounds the header read and requires nonempty fragment data.

Retail assembles by blob ID, writes data at `index * 448`, and learns the exact
size when the last-index fragment arrives. `ReceiveAddFragment` in disassembly
at `0x54A654..0x54A65E` increments the count even on a repeated index.
`Indicator::AcceptFrag` (`0x54B1A0`) publishes at count equality. Normally the
packet sequence gate filters retransmitted duplicates first. The core counts
distinct indices and requires full-size non-final fragments, so a duplicate
or short interior fragment cannot expose missing bytes as a complete message.
Messages can complete out of order. The first complete blob returns its own
queue ID and byte array at the same boundary as `Indicator::SendBlobToQueue`
(`0x54AD60`). The core bounds incomplete reassembly memory and discards it
when the connection is reset. The core admits at most 4 MiB of incomplete
payload buffers and 1024 incomplete identities per connection.

For ephemeral blob IDs, bit 63 is the flag, bits 56..60 are the ordering type,
bits 48..55 and 0..31 form the sequence key, and bits 32..47 are the ordering
stamp (`0x5AB3B0..0x5AB4B0`). Retail first rejects older arrivals in
`Indicator::FragIsObsoleteEmphemeral` (`0x54AFB0`), then uses the sequence key
for the waiting table. The waiting-table replacement comparison at
`0x54B20D..0x54B21B` uses the **saved** stamp as the left operand and replaces
only when it is newer. Together the two decisions can hold back a newer
fragment if an earlier ephemeral blob is still incomplete. The core uses the
newer arrival to replace the incomplete older blob. Retail sweeps ephemeral
arrival records at five-second intervals and expires records older than five
seconds (`0x54AF30`, `0x54BA40`). The core expires ephemeral state after five
seconds measured from the first fragment of that stamp. Completed stamps use
a separate cache of up to 4096 receipts, evicting the earliest expiry first
when full, so combat traffic can keep admitting new fragments.

## Retail local UDP port

Retail creates one IPv4 UDP socket for sending and receiving. The
`ComputeUniquePort` setting reaches the bind description in `Client::Connect`
(`0x413180`). With that setting enabled, the bind routine (`0x5458F6`)
uses the host-order IPv4 address selected from the local hostname's address
list, modulo 64007, as its starting value. It adds 256 modulo 65536 before
each candidate, skips ports below 1024, and stops if the candidate cycles
back to the starting value. A failed bind advances to the next candidate.
Without the setting, retail tries the configured local port once. The
bind address defaults to all interfaces. If the host has multiple
addresses and the configured interface matches one, retail uses it
for the bind and the port seed.

The two bind calls (`0x545A14`, `0x545AF1`) use the Winsock defaults for
address ownership. This path sets neither `SO_REUSEADDR` nor
`SO_EXCLUSIVEADDRUSE`. It adjusts the receive buffer and switches the socket
to nonblocking mode after the bind succeeds. An exited client releases its
port, so the next process can select that same port again. A starting
value of 10346 gives candidate ports 10602, 10858 and 11114.

## Login wire layouts

`ClientNet::SendLoginRequest` (`0x544B50`) sends a direct, unkeyed logon packet
with sequence, ID, interval and iteration zero. `CLogonHeader::CreateFromData`
(`0x5AC3A0`) uses the legacy version string `1802`, then the byte count of the
following authenticator, then the authenticator.

| Order | Type | Authenticator field |
|---:|---|---|
| 1 | u32 | Authentication type |
| 2 | u32 | Authentication flags |
| 3 | u32 | Connection sequence number |
| 4 | aligned legacy string | Account |
| 5 | aligned legacy string | Account to log on as, if flags & 0x02 |
| 6 | u32 count and bytes | Crypto buffer |
| 7 | u32 count and bytes | Extra authentication data |

`NetAuthenticator::StreamPack` (`0x5416C0`) serializes the above order. The
grow buffer (`0x541430`) writes exactly the declared bytes, with no alignment
after them. The extra data depends on the selected authentication mode and
is supplied by the caller. Password mode (type 2) serializes the password as
a compressed byte length followed by the bytes without a NUL or alignment.
The length encoding (`0x401A80`) is one byte through 0x7F, two bytes through
0x3FFF (high six bits of the length OR 0x80, then low byte), and four bytes
above that (highest six bits OR 0xC0, next byte, then low u16 little-endian).

Retail's `-a account:password` without `-v` is type 1: the whole string is the account
field and both buffers are empty. Classic Dereth 1.17 reads only that form and drops
type 2 without an answer; the later GDLE reads both and ACE is sent type 2. Native sends
type 1 to a server saved as GDLE, or type 2 when the account name holds a colon, since
the server splits at the first one.

The connect request layout is copied in full by `CConnectHeader::CreateFromStream`
(`0x5ABC40`).

| Offset | Type | Field |
|---:|---|---|
| 0 | f64 | Server time |
| 8 | u64 | Cookie |
| 16 | u32 | Net ID, low 16 bits become the client's outbound header ID |
| 20 | u32 | Seed for the server's outgoing stream (client receive) |
| 24 | u32 | Seed for the server's incoming stream (client send) |
| 28 | bytes[4] | Wire padding, included in the checksum |

`ClientNet` preserves the ServerTime field in the request layout.
Connection initialization (`0x546680`, disassembly checked) uses the seeds,
ID, iteration, interval and cookie. The initial request's ServerTime sample
does not set the clock.

`ClientNet::SendConnectResponse` (`0x544CB0`, disassembly checked) replies
with a direct, unkeyed response, echoing the cookie. It sends to the request's
source port plus one. It writes the assigned Net ID and connection iteration
and uses zero for sequence and interval. Retail marks the connection established
after accepting the first subsequent packet from that peer without a connect
request. The stock transition (`0x545D04` inside `0x545CC0`) also clears the
cookie. It does not check the sequence of that packet.

Retail retries an initial logon at two-second intervals using whole seconds
and stops after 20 requests (`ClientNet` login retry, `0x5455D0`). Once it
has a cookie, `0x546038` retries the response only after more than
0.333333333 seconds. Normal session traffic goes to the request's source port
(`RecipientData::RecipientData`, `0x547A40`, and `FlowQueue::FlowQueue`,
`0x548D40`). The core exposes destination addresses on each output datagram.
It keeps the login bytes for retries only until a connect request or failure,
and reports the two wire NetError fields if the login is refused.

What a server does with a repeated request, from their sources: ACE handles it in the
session it already has for that address; the later GDLE refuses it ("account online");
Classic Dereth 1.17 boots the account's first login with an empty boot message and
starts a second one, so a server that takes over two seconds to answer throws out its own
player, retail's client included. A server already known for a classic one gets 15 seconds
(`FClientRuleProfile::LogonRetryInterval`).

### Old GDL login refusal

Old GDL servers (Classic Dereth 1.17) refuse a login with flag `0x00800000` and one
u32: 0 for a refused login, 5 for a full server. The later GDLE sends the Net error
option instead. Retail registers no option for this flag (its registrations are at
`0x70EE60..0x70F0AA`), and the factory (`0x5AB8C0`) fails a packet with an unclaimed
flag, so the 2015 client drops it and keeps waiting. The core accepts it only while it
waits for the first answer, or as a status reply: sequence zero, that flag alone,
exactly four bytes, unkeyed checksum. The packet codec itself still rejects the flag.
This is from reading the server's source; no such server was run.

### Provisional acknowledgments during login

Fleet ACE can send a standalone PositiveAck with header sequence zero from
the login port while the cookie is still pending. Advancing to Connected on
that ACK ends cookie retries before ACE has started the world session. An
experiment that dropped only the early cookie responses reproduced the stall
even when the relay forwarded all other traffic.

Retail's receive path admits unkeyed sequence-zero packets for further checks
(`0x545395..0x5453C4`), and its generic confirmation rule is described above.
The Mattekar retail launchers patch the awaiting-cookie branch at
`0x545CE8`. Confirmation requires both a nonzero header sequence and the
stock exclusion of the ConnectRequest flag (`0x00040000`). The receive
path still handles unsequenced controls. The established-state branch
uses the common return and keeps the same conditional cookie clear.

In the live retail capture, every stalled launch received an unkeyed
sequence-zero PositiveAck from UDP 9000 acknowledging sequence 1. This
followed successful local sends of the matching connect cookie to UDP 9001.
Stock retail stopped sending the cookie after the ACK. In successful
launches, UDP 9001 sent time sync and the first application fragments.
With the guard in place, direct launches that saw the early ACK kept
sending the cookie and then received startup traffic from UDP 9001.

For ACE interoperability, the core accepts a valid standalone PositiveAck or
NegativeAck with header sequence zero while waiting for confirmation and
leaves the cookie retry schedule and flow state intact. Normal sequenced
traffic can still confirm immediately, including the first game fragment.

### Silent startup with cookie retries active

On both fleet and private ACE, header-only retail traces captured repeated matching
cookie responses to UDP 9001 after the sequence-zero ACK, with no sequenced startup
traffic received from UDP 9001. A private-server run with early bridge initialization
paused the retail receive pump for 11.8 seconds. ACE logged a bad handshake and
retail received a disconnect from UDP 9000. The developer launcher now attaches
the bridge after the native character roster is ready, as the packaged host does.

A private-server run without the bridge kept polling, sent 68 matching cookie
responses, and received no packets from UDP 9001. ACE logged a network timeout.
Success on other attempts with the same local port establishes that endpoint reuse
alone does not explain these outcomes. The developer launcher bounds the quiet
cookie exchange and retries once after graceful exit. See the
[native roster and transport checks](../offsets/pre-world-character-flow.md#host-startup-boundary).

## Sequence, ACKs and retransmission

`ReceiverData::SharedInit` (`0x549A50`) and `FlowQueue::FlowQueue`
(`0x548D40`) start the highest receive and send sequence at 1.
`FlowQueue::TransmitNewPackets` (`0x548620`) assigns the next nonzero
sequence to each reliable packet, starting at 2. An unkeyed control packet
repeats the last reliable sequence. This lets the peer learn about a missing
tail packet even when there is no further application traffic.

`SharedNet::ProcessNewestSeqNum` (`0x542510`), sequence admission
(`0x545250`, window check `0x5445E0`) and `ReceiverData::AddNakked`
(`0x549DA0`) have these rules:

- A new keyed sequence advances the high-water mark and consumes one incoming
  key for each intervening nonzero sequence. Cache the skipped keys as missing
  and use the last key for the packet.
- A new unkeyed sequence also advances the high-water mark. Cache a key for
  the sequence that the control packet repeats, as well as the gaps before it.
- An old keyed packet can only be accepted if its sequence is missing. Take
  its cached key and remove the missing entry on validation. Retail treats a
  cached word of zero as an absent key. The core keeps missingness separate
  from the word, so a valid zero word can be reused.
- A failed keyed body check adds its sequence to the missing list with the
  exact consumed or recovered key (`0x5453CA..0x545403`). A corrupt unkeyed
  packet is validated before changing the core's sequence state.
- Comparisons use 32-bit wrapping order, reversing numeric order at distances
  of half the range or more. Zero is skipped at wrap. The receive window is
  0x7FFF sequences ahead of the high-water mark, and the core caps the total
  outstanding missing set at 40000.

Receive maintenance uses one timestamp for both kinds of acknowledgment
(`0x546109..0x54612C`). With no gaps, send a PositiveAck naming the high-water
mark at elapsed time >= 2 seconds (`0x5446D0`). With gaps, send a NegativeAck
of the lowest 114 missing IDs at elapsed time > 0.6 seconds (`0x544790`,
`ReceiverData::GetNaks`, `0x549C20`). Both controls are unkeyed when alone.
The timestamp advances when either is sent, and switching between modes
preserves that timestamp.

`SharedNet::HandlePak` (`0x543240`), `RecipientData::QueueFlush`
(`0x547B90`) and `SentPacketStore::Flush` (`0x54B8E0`) free retained packets
strictly before the acknowledged sequence. The named sequence stays retained.
A NegativeAck requests retransmission of the named sequences and also flushes
strictly before the first listed ID (`0x543280`, `0x547BD0`).
`FlowQueue::TransmitAcks` (`0x549110`) marks retransmitted packets with
`0x01` and `0x02`; it preserves their old sequence and old key, and writes the
current interval. `SentPacketStore::AddSentPacket` (`0x54B710`) strips
disposable options from the retained packet. Time-sensitive options refresh
their data before retransmission. If the requested packet is unavailable,
send the sequence in an EmptyAcks list (`0x549440`, `0x5490A0`). Incoming
EmptyAcks remove missing entries (`0x5454B0`). Retail sends retransmissions in
response to NAKs, with no sender-side periodic retry for reliable data.

### Acknowledgment coalescing

`FlowQueue::CoalesceData` (`0x548460`) attaches due special options,
including the acknowledgment, to a reliable packet that is waiting to be sent.
It does this when the packet's body (options plus fragment headers and data)
stays within 0x1D0 bytes and the packet may carry them. A packet that must
travel alone, such as Disconnect, takes none. Only an acknowledgment with no
reliable packet to ride in goes out alone as an unkeyed control. Through the
impairment relay, retail sent 334 of its 402 acknowledgments inside keyed
packets.

The core does the same. A reliable packet sent while an acknowledgment is due
carries it and resets the acknowledgment timestamp. A coalesced NAK names as many
of the lowest missing IDs as fit; the rest stay owed. The retained copy drops what
was coalesced, as `AddSentPacket` does. A
due interval probe goes out before the standalone check in the same step, so
due controls ride in the probe. Its 12-byte body always leaves room, so full
fragments sent back to back cannot hold an acknowledgment back for longer than
one probe period.

Deliberate difference from retail: ACE stalls when an unkeyed control arrives
before the keyed packet whose sequence it repeats. ACE then treats that
sequence as received and rejects the keyed packet and every retransmission of
it. The server's ACK high-water stops, and later client messages and the logoff
are lost. Issue #5829 reproduced this through the relay at 25% reordering with
160 ms added delay. The trigger was a keyed Flow reply and a standalone
PositiveAck sent in the same step. So a standalone control (an acknowledgment
or EmptyAcks) also waits until the newest keyed packet is at least 0.3 seconds
old. The wait is longer than the relay's reorder delay. A retransmission of the
newest keyed packet restarts the wait, because the control repeats its sequence
too. If a keyed packet is sent during the wait, a due acknowledgment rides in
that packet instead.

Second deliberate difference: EmptyAcks never rides in a keyed packet, on any
server. Classic Dereth 1.17 requires its list to fill the rest of the packet and
ends the session otherwise, and it ignores whatever follows. The later GDLE and
ACE read it alone as well as combined, and retail sends it alone too when nothing
is waiting. While keyed packets keep leaving less than 0.3 seconds apart it stays
owed, and the peer asks for the sequence again.

Reliability here tracks packets and admits verified fragments immediately.
It does not add an in-order packet buffer ahead of `Indicator::CheckInPacket`
(`0x54B340`). Completed messages may arrive in a different order than they
were sent. For outgoing UI blobs, queues 4, 5 and 8 use ordering type 3 with
bit 61 set. Other queues use ordering type 3 with bit 61 clear.
`Proto_UI::SendBlob` (`0x547360`) increments a 16-bit ordering stamp for
every blob. The transport advances a non-ephemeral sequence for each message.

## Connection maintenance

Flow intervals are 0.5 seconds and start at 1. Advancing into a new remote
interval reports the previous interval and received byte count using a Flow
option; the count includes each 20-byte header (`0x544640`). The client does
not use incoming Flow to gate sends. Every six local intervals it sends a
time-sync sample and echo request (`0x548AD0`). Retail's test can miss a probe
if it starts on an interval divisible by six and advances by two to five
intervals. The core emits one probe whenever a step crosses a probe boundary.
An echo reply preserves the request float and supplies the time held before
sending (`0x543700`, `0x542F30`). The retail response dispatch
(`0x543CB7` to `0x543D0F`) returns success without using either float.
Time sync advances the retail external clock to a higher sample (`0x5448F0`).
The core uses seconds since logon began for outbound time and echo samples.
Only time-sync samples use the offset learned from incoming time sync, so
echo timing is independent of clock adjustment. The core measures a matching
reply against the latest probe's full-precision local send time, reports the
elapsed time once, and subtracts the peer's holding duration when valid. In
the first-light ACE session, the second float tracked the server clock
(about 310 million seconds). Subtracting it would yield a negative RTT.
Only the elapsed echo time is available for such replies.
All deadlines stay in caller time. The core omits retail's clock-abuse and periodic alternate-port
diagnostic traffic.

## Shutdown and reconnect

| Initiator | Wire form | Retail behavior |
|---|---|---|
| Client closes the connection | `0x00008000`, unkeyed, empty body, sequence and interval zero, live local ID and iteration | `Client::Disconnect` and the direct send path (`0x4115F0`, `0x544AB0`, `0x543D20`) send once to the session peer. Retail then disables sends and drops the connection without waiting for a reply. Character logoff is a separate game message. |
| Server closes the connection | `0x00200000`, with a string ID and table ID | The receive path marks disconnect-received (`0x543C8F`) and reports a nonzero reason for the active or previous peer (`0x545EFE`). |
| Client answers a server close | `0x00200002`, with both reason words zero | The flow queue first services pending sends. It queues the keyed answer when the waiting queue is empty or the disconnect-received state is older than ten seconds (`0x549580`). Sending the answer marks disconnect-sent (`0x548620`); the next connection pass removes that peer (`0x54612E`). |

With no reply to a local close there is no further transport traffic: retail has
already removed the session. The ten seconds above bound the queue drain after an
*inbound* close. The native core has no waiting send queue, so it emits the keyed
answer in the receive step and closes immediately. The step exposes the inbound
reason, including the zero pair. A local close sends the direct empty control even
while waiting for cookie confirmation, when the peer ID and iteration are known.
Before a connect request arrives, a local close only cancels the login retries.

During an orderly ACE restart, the active character can receive
`CharacterError` (`0xF659`) with error word `4` before the socket goes away.
Retail leaves the world in this case. The native session driver treats this
notice for its active character as a server-ended session and immediately
sends the direct transport close. It does not send a character logoff request
or wait for its confirmation. The caller reports a lost session and can log
in again on a fresh socket. The socket-free transport still delivers
`CharacterError` as a game message.

Retail checks for more than 140 seconds without validated inbound traffic, excluding
a transport-pump gap of 140 seconds or more (`0x545479`, `0x54613F`). It then enters
the disconnect-received state. Only an established connection that still carries a
referral cookie can enqueue a referred logon here (`0x546192..0x5461FB`). Ordinary
login confirmation clears the cookie (`0x545CC0`). **Native timeout decision:** the
single-peer core uses caller monotonic time, reports `TimedOut`, and clears state at
the receive threshold without attempting a referred logon or sending to the silent
peer. The caller can start a fresh login from any terminal state, with new keys,
sequences, timers and reassembly. A fresh UDP socket keeps delayed datagrams for the
previous login away when the server reuses its ID or iteration.

The retail player system polls link status more than four seconds apart and raises
its server-lost notice if the reported receive age exceeds 40 seconds or the link
is absent. It also raises the notice 110 seconds after an unanswered character
logon request (`0x563EB0`, `0x4116E0`). These are application timers. The
socket-free transport owns the 140-second receive timer.

On a native terminal session update, the lobby returns to its idle server/account
screen, keeps the failure reason visible, releases the Decal host and permits a
fresh login. The native session phase owns this decision: the reader's published
epoch may still describe the previous frame until the frame pump clears it later
in the same tick. Retail-backed logins instead wait for the old shared section to
close before allowing Play.

A connect request for an existing server ID uses wrap-aware iteration comparison
(`0x546680`). Equal and older iterations leave the current keys alone. Retail
removes the old receiver before installing a newer challenge and its two seeds.
The core accepts a newer challenge from the session endpoint during cookie
confirmation and resets the pending handshake. **Native established-session
replacement decision:** a newer valid challenge from the established peer ends
the old session as `PeerReplaced`. The caller can then log in again with fresh
application state. An unsolicited challenge cannot resume the old character session.

This core endpoint owns one active server connection. Multi-server referrals,
server-switch routing and retail UI notifications remain outside this
single-peer session API. The packet codec retains the wire bytes for those
options. To verify those transitions or transport behavior across actual
servers, capture whole UDP datagrams in both directions, with monotonic
timestamps and source and destination addresses. Start before the connect
request so the two seeds are available. Keep captures local and use synthetic
authentication data for offline fixtures. The message ring cannot provide
this evidence.
