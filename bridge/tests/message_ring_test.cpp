// message_ring_test.cpp -- the raw game-message ring's sequencing rules (#5023): ordered reads,
// the wrap (PAD records and short tails), laps, size limits, epochs and late attachment. Built
// for x86 (the bridge writes) and x64 (UE reads) by run_policy_tests.py.
#include <windows.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ac_message_ring.h"

static unsigned char g_section[AC_MESSAGE_RING_SECTION_BYTES];
static unsigned char g_payload[AC_MESSAGE_RING_MAX_PAYLOAD];

static AcMessageRingHeader* Header() { return reinterpret_cast<AcMessageRingHeader*>(g_section); }
static uint8_t* Data() { return g_section + sizeof(AcMessageRingHeader); }

static void Fill(unsigned char* bytes, uint32_t count, uint32_t seed) {
    for (uint32_t i = 0; i < count; ++i) bytes[i] = (unsigned char)((seed * 131u + i * 7u) & 0xFFu);
}

static bool Matches(const unsigned char* bytes, uint32_t count, uint32_t seed) {
    for (uint32_t i = 0; i < count; ++i) {
        if (bytes[i] != (unsigned char)((seed * 131u + i * 7u) & 0xFFu)) return false;
    }
    return true;
}

static int WriteSeeded(uint32_t seed, uint32_t bytes, uint8_t direction = AC_MESSAGE_DIR_INBOUND) {
    static unsigned char message[AC_MESSAGE_RING_MAX_PAYLOAD + 64];
    Fill(message, bytes, seed);
    return AcMessageRing_Write(Header(), Data(), direction, (uint16_t)(seed % 12u), seed * 0.5,
                               message, bytes);
}

static void Reset() {
    memset(g_section, 0, sizeof(g_section));
    AcMessageRing_WriterInit(Header(), 1234u, 0x0123456789ull);
}

static void TestRejectedPhysicsRecord() {
    uint8_t bytes[29]{};
    bytes[4] = 0xA5;
    assert(AcMessageRing_IsRejectedPhysicsRecord(AC_MESSAGE_DIR_INBOUND, 10, bytes, 28));
    assert(!AcMessageRing_IsRejectedPhysicsRecord(AC_MESSAGE_DIR_OUTBOUND, 10, bytes, 28));
    assert(!AcMessageRing_IsRejectedPhysicsRecord(AC_MESSAGE_DIR_INBOUND, 9, bytes, 28));
    assert(!AcMessageRing_IsRejectedPhysicsRecord(AC_MESSAGE_DIR_INBOUND, 10, nullptr, 28));
    for (uint32_t size = 0; size < 28; ++size) {
        assert(!AcMessageRing_IsRejectedPhysicsRecord(AC_MESSAGE_DIR_INBOUND, 10, bytes, size));
    }
    assert(!AcMessageRing_IsRejectedPhysicsRecord(AC_MESSAGE_DIR_INBOUND, 10, bytes, 29));
    bytes[0] = 0x4C;
    bytes[1] = 0xF7;
    assert(!AcMessageRing_IsRejectedPhysicsRecord(AC_MESSAGE_DIR_INBOUND, 10, bytes, 28));
}

static void TestOrderedReads() {
    Reset();
    AcMessageRingReader reader{};
    AcMessageRecord record{};
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
           AC_MESSAGE_READ_NONE);
    for (uint32_t i = 1; i <= 50; ++i) assert(WriteSeeded(i, i * 13u) == 1);
    for (uint32_t i = 1; i <= 50; ++i) {
        assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
               AC_MESSAGE_READ_RECORD);
        assert(record.sequence == i && record.payload_bytes == i * 13u);
        assert(record.queue_id == i % 12u && record.client_time == i * 0.5);
        assert(Matches(g_payload, record.payload_bytes, i));
    }
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
           AC_MESSAGE_READ_NONE);
    assert(reader.laps == 0u);
}

// A reader that keeps up sees every record across many wraps, whatever the record sizes,
// including tails too short for a PAD header.
static void TestWrapKeepingUp() {
    Reset();
    AcMessageRingReader reader{};
    AcMessageRecord record{};
    uint32_t next = 1;
    for (uint32_t i = 1; i <= 4000; ++i) {
        const uint32_t bytes = (i * 7919u) % 9000u;  // 0 .. 8999, so every alignment occurs
        assert(WriteSeeded(i, bytes) == 1);
        if (i % 7u == 0u) {
            int result;
            while ((result = AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload,
                                                    sizeof(g_payload))) == AC_MESSAGE_READ_RECORD) {
                assert(record.sequence == next);
                assert(record.payload_bytes == (next * 7919u) % 9000u);
                assert(Matches(g_payload, record.payload_bytes, next));
                ++next;
            }
            assert(result == AC_MESSAGE_READ_NONE);
        }
    }
    assert(Header()->commit_cursor > AC_MESSAGE_RING_DATA_BYTES * 3u);  // wrapped several times
    assert(reader.laps == 0u);
}

// A reader that falls a whole ring behind reports one lap, resumes at the writer's position and
// then sees only new records.
static void TestLap() {
    Reset();
    AcMessageRingReader reader{};
    AcMessageRecord record{};
    assert(WriteSeeded(1, 100) == 1);
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
           AC_MESSAGE_READ_RECORD);
    for (uint32_t i = 2; i < 2000; ++i) assert(WriteSeeded(i, 4000) == 1);
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
           AC_MESSAGE_READ_LAPPED);
    assert(reader.laps == 1u);
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
           AC_MESSAGE_READ_NONE);
    assert(WriteSeeded(5000, 64) == 1);
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
           AC_MESSAGE_READ_RECORD);
    assert(record.payload_bytes == 64u && Matches(g_payload, 64u, 5000u));
}

// A copy the writer overtook while the reader held it is discarded as a lap, never returned.
static void TestTornCopyIsRejected() {
    Reset();
    AcMessageRingReader reader{};
    AcMessageRecord record{};
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
           AC_MESSAGE_READ_NONE);  // attached at the start
    assert(WriteSeeded(1, 100) == 1);
    // Pretend the writer has reserved a whole ring past this record but not committed it yet.
    Header()->reserve_cursor = Header()->commit_cursor + AC_MESSAGE_RING_DATA_BYTES;
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
           AC_MESSAGE_READ_LAPPED);
}

static void TestLimits() {
    Reset();
    AcMessageRingReader reader{};
    AcMessageRecord record{};
    assert(WriteSeeded(1, AC_MESSAGE_RING_MAX_PAYLOAD + 1u) == 0);
    assert(Header()->records_dropped == 1u && Header()->commit_cursor == 0u);
    assert(WriteSeeded(2, AC_MESSAGE_RING_MAX_PAYLOAD) == 1);
    assert(WriteSeeded(3, 10) == 1);
    unsigned char smallBuffer[64];
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, smallBuffer, sizeof(smallBuffer)) ==
           AC_MESSAGE_READ_TOO_LARGE);
    assert(record.sequence == 1u);
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, smallBuffer, sizeof(smallBuffer)) ==
           AC_MESSAGE_READ_RECORD);
    assert(record.payload_bytes == 10u && Matches(smallBuffer, 10u, 3u));
    assert(WriteSeeded(4, 0, AC_MESSAGE_DIR_OUTBOUND) == 1);
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, smallBuffer, sizeof(smallBuffer)) ==
           AC_MESSAGE_READ_RECORD);
    assert(record.payload_bytes == 0u && record.direction == AC_MESSAGE_DIR_OUTBOUND);
}

static void TestAttachAndEpoch() {
    // Not initialized: no ring.
    memset(g_section, 0, sizeof(g_section));
    AcMessageRingReader reader{};
    AcMessageRecord record{};
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
           AC_MESSAGE_READ_NO_RING);

    // A reader attaching before the ring wraps sees everything since the epoch began.
    Reset();
    for (uint32_t i = 1; i <= 5; ++i) assert(WriteSeeded(i, 32) == 1);
    reader = AcMessageRingReader{};
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
           AC_MESSAGE_READ_RECORD);
    assert(record.sequence == 1u);

    // A new epoch (the writer restarted) moves the reader back to the start.
    AcMessageRing_WriterInit(Header(), 1234u, 0x0123456789ull);
    assert(WriteSeeded(77, 16) == 1);
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
           AC_MESSAGE_READ_RECORD);
    assert(record.sequence == 1u && Matches(g_payload, 16u, 77u));

    // A reader attaching after the ring wrapped starts at the commit cursor.
    for (uint32_t i = 1; i < 2000; ++i) assert(WriteSeeded(i, 4000) == 1);
    reader = AcMessageRingReader{};
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
           AC_MESSAGE_READ_NONE);
    assert(WriteSeeded(9, 8) == 1);
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
           AC_MESSAGE_READ_RECORD);
    assert(record.payload_bytes == 8u && Matches(g_payload, 8u, 9u));

    // After 4 GiB the 32-bit cursors roll over below the ring size; the sticky wrapped flag still
    // starts a late reader at the commit cursor, not at offset 0 among overwritten records (#5578).
    Reset();
    assert(!Header()->wrapped);
    Header()->commit_cursor = Header()->reserve_cursor = 0xFFFFF000u;
    for (uint32_t i = 1; i <= 200; ++i) assert(WriteSeeded(i, 32) == 1);
    assert(Header()->reserve_cursor < AC_MESSAGE_RING_DATA_BYTES && Header()->wrapped);
    reader = AcMessageRingReader{};
    assert(AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload, sizeof(g_payload)) ==
           AC_MESSAGE_READ_NONE);
    assert(reader.cursor == Header()->commit_cursor);
    AcMessageRing_WriterInit(Header(), 1234u, 0x0123456789ull);
    assert(!Header()->wrapped);
}

// A writer thread restarts the ring (as a bridge reload does) while a reader thread drains it.
// Every record carries its own epoch and sequence and bytes seeded from them, so any record the
// reader returns that is torn, from a mix of epochs, or a repeat shows up.
static volatile LONG g_writerDone = 0;

static DWORD WINAPI StressWriter(LPVOID) {
    unsigned char message[2048];
    uint32_t epoch = Header()->epoch;
    for (uint32_t i = 1; i <= 400000u; ++i) {
        // Frequent restarts with equal-sized records: a reader's old cursor then lands exactly on
        // a new epoch's record boundary, the case a missing post-copy epoch check accepts.
        if (i % 64u == 0u) {
            AcMessageRing_WriterInit(Header(), 1234u, 0x0123456789ull);
            epoch = Header()->epoch;
        }
        const uint32_t sequence = Header()->records_committed + 1u;
        const uint32_t bytes = 40u;
        memcpy(message, &epoch, 4);
        memcpy(message + 4, &sequence, 4);
        Fill(message + 8, bytes - 8u, epoch * 7919u + sequence);
        assert(AcMessageRing_Write(Header(), Data(), AC_MESSAGE_DIR_INBOUND, 0, 0.0, message, bytes) == 1);
    }
    InterlockedExchange(&g_writerDone, 1);
    return 0;
}

static void TestConcurrentEpochRestarts() {
    Reset();
    g_writerDone = 0;
    HANDLE writer = CreateThread(nullptr, 0, &StressWriter, nullptr, 0, nullptr);
    assert(writer);
    AcMessageRingReader reader{};
    AcMessageRecord record{};
    uint32_t lastEpoch = 0, lastSequence = 0, records = 0;
    for (;;) {
        const LONG done = InterlockedCompareExchange(&g_writerDone, 0, 0);
        const int result = AcMessageRing_ReadNext(Header(), Data(), &reader, &record, g_payload,
                                                  sizeof(g_payload));
        if (result == AC_MESSAGE_READ_RECORD) {
            uint32_t epoch = 0, sequence = 0;
            assert(record.payload_bytes >= 8u);
            memcpy(&epoch, g_payload, 4);
            memcpy(&sequence, g_payload + 4, 4);
            assert(sequence == record.sequence);
            assert(Matches(g_payload + 8, record.payload_bytes - 8u, epoch * 7919u + sequence));
            assert(epoch > lastEpoch || (epoch == lastEpoch && sequence > lastSequence));
            lastEpoch = epoch;
            lastSequence = sequence;
            ++records;
        } else if (result == AC_MESSAGE_READ_NONE && done) {
            break;
        }
    }
    WaitForSingleObject(writer, INFINITE);
    CloseHandle(writer);
    assert(records > 0u);
}

int main() {
    TestRejectedPhysicsRecord();
    TestOrderedReads();
    TestWrapKeepingUp();
    TestLap();
    TestTornCopyIsRejected();
    TestLimits();
    TestAttachAndEpoch();
    TestConcurrentEpochRestarts();
    printf("message_ring_test: OK\n");
    return 0;
}
