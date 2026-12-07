// ac_message_ring.h -- the raw game-message ring (ADR 0059 stage 0, #5023).
//
// The bridge copies every complete game message the retail client receives (after fragment
// reassembly, PacketController::AddReceivedBlobToQueue) and every message it sends
// (PacketController::SendBlob) into this ring, so a native client core can decode the same
// stream in shadow (ADR 0059 stages 0-1). Nothing in the retail client changes: the hooks copy
// and call through.
//
// It is its own section, independently versioned like ADR 0022's legacy-frame section, so the
// main AcBridgeShared layout and AC_BRIDGE_PROTOCOL_VERSION are untouched. Instance n > 0 appends
// ".i<n>" with AcBridge_InstanceName, as every other section does.
//
// Layout: one AcMessageRingHeader followed by AC_MESSAGE_RING_DATA_BYTES of record bytes. A
// record is an AcMessageRecord followed by its payload, padded to 8 bytes, and never straddles
// the end of the data: when it would, the writer fills the tail with a PAD record (or leaves a
// tail shorter than a record header, which a reader skips) and starts again at offset 0.
//
// Cursors are byte counts since the writer's epoch began, modulo 2^32 (the data size is a power
// of two dividing 2^32, so offset = cursor & (size - 1) and unsigned differences stay exact).
// There is one writer. It first publishes reserve_cursor (the end of what it is about to
// overwrite), then writes, then publishes commit_cursor. A reader copies a record below
// commit_cursor and afterwards checks that reserve_cursor has not come within one ring of the
// record's start; if it has, the copy may be torn and the reader resynchronizes and counts a
// lap. Only 32-bit aligned stores are used, so the 32-bit writer needs no 64-bit atomics.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define AC_MESSAGE_RING_VERSION 1
#define AC_MESSAGE_RING_MAGIC 0x31524D41u /* 'AMR1' */
#define AC_MESSAGE_RING_SHMEM_NAME       "Global\\AC1Bridge.Messages.v1"
#define AC_MESSAGE_RING_SHMEM_NAME_LOCAL "Local\\AC1Bridge.Messages.v1"

// 4 MiB holds several seconds of login burst; a reader drains it every UE frame.
#define AC_MESSAGE_RING_DATA_BYTES (4u * 1024u * 1024u)
// A message larger than this is not copied; records_dropped counts it.
#define AC_MESSAGE_RING_MAX_PAYLOAD (256u * 1024u)

#define AC_MESSAGE_DIR_PAD      0u  /* filler to the end of the data; no payload */
#define AC_MESSAGE_DIR_INBOUND  1u  /* server to client, a complete reassembled message */
#define AC_MESSAGE_DIR_OUTBOUND 2u  /* client to server, as handed to the send path */

// Queue 10 dispatch rejects this observed shape before it reaches game state.
// Leave other shapes in the raw stream for diagnostics. See re/wire/physics-messages.md.
static inline int AcMessageRing_IsRejectedPhysicsRecord(uint8_t direction, uint16_t queue_id,
                                                         const void* payload, uint32_t payload_bytes) {
    if (direction != AC_MESSAGE_DIR_INBOUND || queue_id != 10u || payload_bytes != 28u || !payload) {
        return 0;
    }
    uint32_t opcode = 0;
    memcpy(&opcode, payload, sizeof(opcode));
    return opcode == 0;
}

typedef struct AcMessageRingHeader {
    uint32_t magic;               // AC_MESSAGE_RING_MAGIC once the writer has initialized
    uint32_t version;             // AC_MESSAGE_RING_VERSION
    uint32_t header_bytes;        // sizeof(AcMessageRingHeader)
    uint32_t data_bytes;          // AC_MESSAGE_RING_DATA_BYTES
    uint32_t writer_pid;          // the client process that writes
    volatile uint32_t epoch;      // bumped whenever the writer restarts the cursors at 0
    volatile uint32_t reserve_cursor;
    volatile uint32_t commit_cursor;
    volatile uint32_t records_committed;  // the last record's sequence
    volatile uint32_t records_dropped;    // messages over AC_MESSAGE_RING_MAX_PAYLOAD
    uint32_t max_payload_bytes;   // AC_MESSAGE_RING_MAX_PAYLOAD
    // The writer process's creation time (FILETIME), low and high words: with writer_pid it names
    // one process instance, since the OS reuses pids but never a creation time. A reader matches
    // it against the bridge writer it mirrors before it trusts the section.
    uint32_t writer_start_low;
    uint32_t writer_start_high;
    // Words 0 and 1 belong to the physics shadow ring's lease (ac_physics_shadow_ring.h).
    uint32_t reserved[2];
    // 1 once the ring has passed its size in this epoch: the cursors are 32-bit and roll over after
    // 4 GiB, so a small reserve_cursor alone cannot show a reader that early records are gone.
    // It was the last reserved word: writers before it leave it 0, and readers also compare
    // reserve_cursor with the size.
    volatile uint32_t wrapped;
} AcMessageRingHeader;

typedef struct AcMessageRecord {
    uint32_t record_bytes;   // this header + payload, rounded up to 8
    uint32_t payload_bytes;
    uint32_t sequence;       // 1-based within the epoch; 0 for PAD
    uint8_t  direction;      // AC_MESSAGE_DIR_*
    uint8_t  flags;          // reserved, 0
    uint16_t queue_id;       // the blob's retail queue (0-11)
    double   client_time;    // the client's Timer::cur_time when the bridge saw the message
} AcMessageRecord;

#define AC_MESSAGE_RING_SECTION_BYTES \
    ((uint32_t)sizeof(AcMessageRingHeader) + AC_MESSAGE_RING_DATA_BYTES)

#ifdef __cplusplus
static_assert(sizeof(AcMessageRingHeader) == 64, "AcMessageRingHeader must be 64 bytes");
static_assert(sizeof(AcMessageRecord) == 24, "AcMessageRecord must be 24 bytes");
static_assert(offsetof(AcMessageRecord, client_time) == 16, "client_time must be 8-aligned");
static_assert((AC_MESSAGE_RING_DATA_BYTES & (AC_MESSAGE_RING_DATA_BYTES - 1u)) == 0u,
              "the data size must be a power of two");
static_assert(AC_MESSAGE_RING_MAX_PAYLOAD + sizeof(AcMessageRecord) + 8u < AC_MESSAGE_RING_DATA_BYTES / 4u,
              "a maximal record must leave the ring room for several more");
#endif

#if defined(__cplusplus) && defined(_WIN32)
#include <intrin.h>

static inline uint32_t AcMessageRing_RecordBytes(uint32_t payload_bytes) {
    return ((uint32_t)sizeof(AcMessageRecord) + payload_bytes + 7u) & ~7u;
}

// The writer's process creation time as WriterInit stored it (0 before the first init).
static inline uint64_t AcMessageRing_WriterStartToken(const AcMessageRingHeader* h) {
    return ((uint64_t)h->writer_start_high << 32) | (uint64_t)h->writer_start_low;
}

// The *Sized functions take the ring's data size: a power of two no larger than 2^31 that holds
// several maximal records. The retail ring uses AC_MESSAGE_RING_DATA_BYTES through the wrappers
// below; a ring with its own layout (the native Decal section) passes its size.

// Writer: (re)initialize the header and start a new epoch. The data bytes need not be cleared.
static inline void AcMessageRing_WriterInitSized(AcMessageRingHeader* h, uint32_t writer_pid,
                                                 uint64_t writer_start_token, uint32_t data_bytes) {
    h->header_bytes = (uint32_t)sizeof(AcMessageRingHeader);
    h->data_bytes = data_bytes;
    h->max_payload_bytes = AC_MESSAGE_RING_MAX_PAYLOAD;
    h->version = AC_MESSAGE_RING_VERSION;
    _InterlockedExchange((long volatile*)&h->commit_cursor, 0);
    _InterlockedExchange((long volatile*)&h->reserve_cursor, 0);
    _InterlockedExchange((long volatile*)&h->records_committed, 0);
    _InterlockedExchange((long volatile*)&h->records_dropped, 0);
    _InterlockedExchange((long volatile*)&h->wrapped, 0);
    // The epoch moves after the cursors and before any new record, so a reader that copied
    // new-epoch bytes always sees the new epoch when it rechecks after the copy.
    _InterlockedIncrement((long volatile*)&h->epoch);
    // The writer's identity is published last: a reader that finds its writer's pid and start
    // token here knows the reset above is complete (a reused section still names the old writer
    // until then, so a reader looking for the new one keeps waiting).
    _InterlockedExchange((long volatile*)&h->writer_start_low, (long)(uint32_t)(writer_start_token & 0xFFFFFFFFu));
    _InterlockedExchange((long volatile*)&h->writer_start_high, (long)(uint32_t)(writer_start_token >> 32));
    _InterlockedExchange((long volatile*)&h->writer_pid, (long)writer_pid);
    _InterlockedExchange((long volatile*)&h->magic, (long)AC_MESSAGE_RING_MAGIC);
}

static inline void AcMessageRing_WriterInit(AcMessageRingHeader* h, uint32_t writer_pid,
                                            uint64_t writer_start_token) {
    AcMessageRing_WriterInitSized(h, writer_pid, writer_start_token, AC_MESSAGE_RING_DATA_BYTES);
}

// Writer: append one message. `data` is the `size` bytes after the header. Returns 1 when
// written, 0 when the payload was too large (counted in records_dropped). Single writer: the
// caller serializes calls.
static inline int AcMessageRing_WriteSized(AcMessageRingHeader* h, uint8_t* data, uint32_t size,
                                           uint8_t direction, uint16_t queue_id, double client_time,
                                           const void* payload, uint32_t payload_bytes) {
    if (payload_bytes > AC_MESSAGE_RING_MAX_PAYLOAD || (payload_bytes && !payload)) {
        _InterlockedIncrement((long volatile*)&h->records_dropped);
        return 0;
    }
    const uint32_t need = AcMessageRing_RecordBytes(payload_bytes);
    const uint32_t start = h->commit_cursor;  // the writer owns both cursors
    const uint32_t offset = start & (size - 1u);
    const uint32_t tail = size - offset;
    const uint32_t skip = (tail < need) ? tail : 0u;
    if (!h->wrapped && (start + skip + need > size || start + skip + need < start)) {
        _InterlockedExchange((long volatile*)&h->wrapped, 1);
    }
    _InterlockedExchange((long volatile*)&h->reserve_cursor, (long)(start + skip + need));
    if (skip >= (uint32_t)sizeof(AcMessageRecord)) {
        AcMessageRecord pad;
        memset(&pad, 0, sizeof(pad));
        pad.record_bytes = skip;
        pad.direction = (uint8_t)AC_MESSAGE_DIR_PAD;
        memcpy(data + offset, &pad, sizeof(pad));
    }
    const uint32_t at = (start + skip) & (size - 1u);
    AcMessageRecord record;
    memset(&record, 0, sizeof(record));
    record.record_bytes = need;
    record.payload_bytes = payload_bytes;
    record.sequence = h->records_committed + 1u;
    record.direction = direction;
    record.queue_id = queue_id;
    record.client_time = client_time;
    memcpy(data + at, &record, sizeof(record));
    if (payload_bytes) memcpy(data + at + sizeof(record), payload, payload_bytes);
    _ReadWriteBarrier();
    _InterlockedExchange((long volatile*)&h->records_committed, (long)record.sequence);
    _InterlockedExchange((long volatile*)&h->commit_cursor, (long)(start + skip + need));
    return 1;
}

static inline int AcMessageRing_Write(AcMessageRingHeader* h, uint8_t* data, uint8_t direction,
                                      uint16_t queue_id, double client_time,
                                      const void* payload, uint32_t payload_bytes) {
    return AcMessageRing_WriteSized(h, data, AC_MESSAGE_RING_DATA_BYTES, direction, queue_id, client_time,
                                    payload, payload_bytes);
}

// Reader state, one per consumer. Zero-initialize it; the first read attaches.
typedef struct AcMessageRingReader {
    uint32_t cursor;
    uint32_t epoch;
    uint32_t laps;       // times the reader fell a whole ring behind (records were lost)
    uint32_t attached;
} AcMessageRingReader;

#define AC_MESSAGE_READ_NONE      0   /* nothing new */
#define AC_MESSAGE_READ_RECORD    1   /* *out and payload filled */
#define AC_MESSAGE_READ_LAPPED   (-1) /* records were lost; the reader resynchronized */
#define AC_MESSAGE_READ_TOO_LARGE (-2) /* a record larger than `capacity` was skipped */
#define AC_MESSAGE_READ_NO_RING  (-3) /* the header is not an initialized v1 ring */

// Reader: the next record. On first attach (or a new epoch) the reader starts at offset 0 when
// the ring has not yet wrapped, so a reader that starts early sees the whole session, and at the
// commit cursor otherwise.
static inline int AcMessageRing_ReadNextSized(const AcMessageRingHeader* h, const uint8_t* data,
                                              uint32_t size, AcMessageRingReader* r, AcMessageRecord* out,
                                              uint8_t* payload, uint32_t capacity) {
    if (h->magic != AC_MESSAGE_RING_MAGIC || h->version != AC_MESSAGE_RING_VERSION ||
        h->data_bytes != size) {
        return AC_MESSAGE_READ_NO_RING;
    }
    const uint32_t epoch = h->epoch;
    _ReadWriteBarrier();
    if (!r->attached || r->epoch != epoch) {
        const uint32_t reserve = h->reserve_cursor;
        const uint32_t commit = h->commit_cursor;
        r->cursor = (reserve <= size && !h->wrapped) ? 0u : commit;
        r->epoch = epoch;
        r->attached = 1u;
    }
    for (;;) {
        const uint32_t commit = h->commit_cursor;
        _ReadWriteBarrier();
        const uint32_t available = commit - r->cursor;
        if (available == 0u) return AC_MESSAGE_READ_NONE;
        if (available > size) {
            r->cursor = commit;
            ++r->laps;
            return AC_MESSAGE_READ_LAPPED;
        }
        const uint32_t start = r->cursor;
        const uint32_t offset = start & (size - 1u);
        const uint32_t tail = size - offset;
        if (tail < (uint32_t)sizeof(AcMessageRecord)) {
            r->cursor = start + tail;
            continue;
        }
        AcMessageRecord record;
        memcpy(&record, data + offset, sizeof(record));
        int result = AC_MESSAGE_READ_RECORD;
        const int shaped = record.record_bytes >= (uint32_t)sizeof(AcMessageRecord) &&
                           (record.record_bytes & 7u) == 0u && record.record_bytes <= tail &&
                           record.record_bytes <= available &&
                           (record.direction == AC_MESSAGE_DIR_PAD ||
                            AcMessageRing_RecordBytes(record.payload_bytes) == record.record_bytes);
        if (shaped && record.direction != AC_MESSAGE_DIR_PAD) {
            if (record.payload_bytes > capacity || !payload) {
                result = AC_MESSAGE_READ_TOO_LARGE;
            } else if (record.payload_bytes) {
                memcpy(payload, data + offset + sizeof(record), record.payload_bytes);
            }
        }
        _ReadWriteBarrier();
        if (h->epoch != epoch) {
            // The writer restarted while we copied (a bridge reload): the bytes at our old cursor
            // may be the new epoch's. Drop the copy and reattach on the next call.
            r->attached = 0u;
            ++r->laps;
            return AC_MESSAGE_READ_LAPPED;
        }
        const uint32_t reserve = h->reserve_cursor;
        if (reserve - start > size || !shaped) {
            // Overwritten while we copied it (or garbage from a torn header): start over at the
            // writer's committed position.
            r->cursor = h->commit_cursor;
            ++r->laps;
            return AC_MESSAGE_READ_LAPPED;
        }
        r->cursor = start + record.record_bytes;
        if (record.direction == AC_MESSAGE_DIR_PAD) continue;
        if (out) *out = record;
        return result;
    }
}

static inline int AcMessageRing_ReadNext(const AcMessageRingHeader* h, const uint8_t* data,
                                         AcMessageRingReader* r, AcMessageRecord* out,
                                         uint8_t* payload, uint32_t capacity) {
    return AcMessageRing_ReadNextSized(h, data, AC_MESSAGE_RING_DATA_BYTES, r, out, payload, capacity);
}
#endif
