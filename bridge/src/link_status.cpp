// link_status.cpp -- ADR 0039 native connection, loss, and ping telemetry.

#include <windows.h>
#include "client_module.h"
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "MinHook.h"
#include "link_status.h"
#include "link_status_policy.h"

namespace {
    const uint32_t CLIENT_GET_INSTANCE_RVA = 0x0114C0;
    const uint32_t LINK_GET_LOSS_RVA = 0x0116D0;
    const uint32_t LINK_GET_CONNECTION_RVA = 0x0116E0;
    const uint32_t RETURN_PING_RVA = 0x164E30;
    const uint32_t REQUEST_PING_RVA = 0x2A27C0;
    const uint32_t CLIENT_LINK_HOLDER_OFFSET = 0x28;
    const uint32_t LINK_STATE_OFFSET = 0x08;
    const uint64_t PING_INTERVAL_MS = 30000u;
    const uint64_t PING_TIMEOUT_MS = 5000u;
    const uint64_t PUBLISH_INTERVAL_MS = 1000u;

    typedef void* (__cdecl* ClientGetInstanceFn)();
    typedef float (__thiscall* LinkGetLossFn)(void* holder);
    typedef double (__thiscall* LinkGetConnectionFn)(void* holder, uint32_t* connected);
    typedef bool (__cdecl* RequestPingFn)();
    // Live disassembly ends in a bare ret, so the handler has no stack args.
    typedef uint32_t (__thiscall* ReturnPingFn)(void* self);

    AcBridgeShared* g_shared = nullptr;
    uint32_t g_bridge_epoch = 0u;
    uint32_t g_generation = 0u;
    uint64_t g_next_publish_ms = 0u;
    int64_t g_qpc_frequency = 0;
    AcLinkStatusSessionTiming g_session_timing{};
    AcLinkStatusSnapshot g_last{};
    bool g_ever_published = false;
    ReturnPingFn g_original_return_ping = nullptr;
    void* g_return_ping_target = nullptr;

    uint32_t NextNonzero(uint32_t value) {
        ++value;
        return value ? value : 1u;
    }

    void Split64(uint64_t value, uint32_t* low, uint32_t* high) {
        *low = static_cast<uint32_t>(value);
        *high = static_cast<uint32_t>(value >> 32);
    }

    uint32_t SaturatingMs(double seconds) {
        if (!_finite(seconds) || seconds <= 0.0) return 0u;
        const double milliseconds = seconds * 1000.0;
        return milliseconds >= 4294967295.0
            ? 0xffffffffu : static_cast<uint32_t>(milliseconds + 0.5);
    }

    void ResetSessionTelemetry() {
        AcLinkStatus_ResetSessionTiming(&g_session_timing);
    }

    uint32_t __fastcall HookedReturnPing(void* self, void*) {
        const uint64_t now = GetTickCount64();
        if (g_session_timing.ping_pending &&
                now >= g_session_timing.ping_requested_ms) {
            const uint64_t elapsed = now - g_session_timing.ping_requested_ms;
            if (elapsed <= PING_TIMEOUT_MS) {
                LARGE_INTEGER counter{};
                QueryPerformanceCounter(&counter);
                const int64_t qpc_elapsed =
                    counter.QuadPart - g_session_timing.ping_requested_qpc;
                const uint64_t precise_ms = g_qpc_frequency > 0 && qpc_elapsed > 0
                    ? static_cast<uint64_t>((qpc_elapsed * 1000 + g_qpc_frequency - 1) /
                        g_qpc_frequency)
                    : elapsed;
                g_session_timing.latency_ms = precise_ms > 0xffffffffu
                    ? 0xffffffffu : static_cast<uint32_t>(precise_ms);
                g_session_timing.latency_sample_ms = now;
            }
            g_session_timing.ping_pending = false;
            g_session_timing.ping_requested_ms = 0u;
            g_session_timing.ping_requested_qpc = 0;
            g_session_timing.next_ping_ms = now + PING_INTERVAL_MS;
        }
        return g_original_return_ping ? g_original_return_ping(self) : 0u;
    }

    bool Equivalent(const AcLinkStatusSnapshot& a, const AcLinkStatusSnapshot& b) {
        return a.flags == b.flags &&
            a.connection_state == b.connection_state &&
            a.latency_ms == b.latency_ms &&
            a.packet_loss_ppm == b.packet_loss_ppm &&
            a.heartbeat_age_ms == b.heartbeat_age_ms &&
            a.sample_age_ms == b.sample_age_ms &&
            a.observed_frame_lo == b.observed_frame_lo &&
            a.observed_frame_hi == b.observed_frame_hi;
    }

    void Publish(AcBridgeShared* shared, AcLinkStatusSnapshot* value) {
        if (g_ever_published && Equivalent(*value, g_last)) return;
        g_generation = NextNonzero(g_generation);
        value->generation = g_generation;
        AcLinkStatusSnapshot& destination = shared->link_status;
        AcBridge_LinkStatusBegin(&destination);
        memcpy(reinterpret_cast<uint8_t*>(&destination) + sizeof(uint32_t),
            reinterpret_cast<const uint8_t*>(value) + sizeof(uint32_t),
            sizeof(*value) - sizeof(uint32_t));
        AcBridge_LinkStatusEnd(&destination);
        g_last = *value;
        g_ever_published = true;
    }
}

void AcBridge_LinkStatusInitialize(AcBridgeShared* shared) {
    g_shared = shared;
    g_bridge_epoch = shared ? NextNonzero(shared->link_status.bridge_epoch) : 1u;
    g_generation = 0u;
    g_next_publish_ms = 0u;
    ResetSessionTelemetry();
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    g_qpc_frequency = frequency.QuadPart;
    g_last = AcLinkStatusSnapshot{};
    g_ever_published = false;
    if (shared) {
        // A same-version hot reload can inherit a stale odd value if an earlier
        // writer stopped mid-publication. Normalize before the new writer begins.
        const uint32_t sequence = shared->link_status.seq & ~1u;
        memset(&shared->link_status, 0, sizeof(shared->link_status));
        shared->link_status.seq = sequence;
        AcBridge_LinkStatusBegin(&shared->link_status);
        shared->link_status.schema = AC_LINK_STATUS_SCHEMA;
        shared->link_status.byte_size = sizeof(AcLinkStatusSnapshot);
        shared->link_status.bridge_epoch = g_bridge_epoch;
        AcBridge_LinkStatusEnd(&shared->link_status);
    }
}

void AcBridge_LinkStatusShutdown() {
    g_shared = nullptr;
    ResetSessionTelemetry();
}

bool AcBridge_InstallLinkStatusHook() {
    HMODULE module = AcClientModule();
    if (!module || g_original_return_ping) {
        return module != nullptr && g_original_return_ping != nullptr;
    }
    g_return_ping_target = reinterpret_cast<uint8_t*>(module) + RETURN_PING_RVA;
    if (MH_CreateHook(g_return_ping_target, &HookedReturnPing,
            reinterpret_cast<LPVOID*>(&g_original_return_ping)) != MH_OK ||
        MH_EnableHook(g_return_ping_target) != MH_OK) {
        AcBridge_RemoveLinkStatusHook();
        return false;
    }
    return true;
}

void AcBridge_RemoveLinkStatusHook() {
    if (!g_return_ping_target) return;
    MH_DisableHook(g_return_ping_target);
    MH_RemoveHook(g_return_ping_target);
    g_return_ping_target = nullptr;
    g_original_return_ping = nullptr;
}

void AcBridge_UpdateLinkStatus(
        AcBridgeShared* shared, uint32_t player_iid, uint64_t observed_frame) {
    if (!shared || shared != g_shared) return;
    const uint64_t now = GetTickCount64();
    if (now < g_next_publish_ms && player_iid != 0u) return;
    g_next_publish_ms = now + PUBLISH_INTERVAL_MS;

    AcLinkStatusSnapshot value{};
    value.schema = AC_LINK_STATUS_SCHEMA;
    value.byte_size = sizeof(AcLinkStatusSnapshot);
    value.bridge_epoch = g_bridge_epoch;
    Split64(observed_frame, &value.observed_frame_lo, &value.observed_frame_hi);
    if (player_iid == 0u) {
        ResetSessionTelemetry();
        Publish(shared, &value);
        return;
    }

    HMODULE module = AcClientModule();
    if (!module) {
        ResetSessionTelemetry();
        Publish(shared, &value);
        return;
    }
    const uintptr_t base = reinterpret_cast<uintptr_t>(module);
    ClientGetInstanceFn get_client = reinterpret_cast<ClientGetInstanceFn>(
        base + CLIENT_GET_INSTANCE_RVA);
    LinkGetLossFn get_loss = reinterpret_cast<LinkGetLossFn>(base + LINK_GET_LOSS_RVA);
    LinkGetConnectionFn get_connection = reinterpret_cast<LinkGetConnectionFn>(
        base + LINK_GET_CONNECTION_RVA);
    RequestPingFn request_ping = reinterpret_cast<RequestPingFn>(base + REQUEST_PING_RVA);

    __try {
        uint8_t* client = reinterpret_cast<uint8_t*>(get_client());
        if (!client) {
            ResetSessionTelemetry();
            Publish(shared, &value);
            return;
        }
        void* holder = client + CLIENT_LINK_HOLDER_OFFSET;
        const uint32_t state = *reinterpret_cast<uint32_t*>(
            client + CLIENT_LINK_HOLDER_OFFSET + LINK_STATE_OFFSET);
        if (state > AC_LINK_CONNECTION_DISCONNECTED) {
            ResetSessionTelemetry();
            Publish(shared, &value);
            return;
        }
        uint32_t connected = 0u;
        const double heartbeat_age = get_connection(holder, &connected);
        const float loss = get_loss(holder);
        value.flags = AC_LINK_STATUS_VALID;
        // GetConnectionStatus is the later observation, so make the published
        // state agree with its connected result if the native state changes
        // between the direct field read and the call.
        value.connection_state = connected != 0u
            ? AC_LINK_CONNECTION_CONNECTED
            : (state == AC_LINK_CONNECTION_CONNECTED
                ? AC_LINK_CONNECTION_DISCONNECTED : state);
        if (connected != 0u) {
            value.flags |= AC_LINK_STATUS_CONNECTED;
            if (_finite(heartbeat_age) && heartbeat_age >= 0.0) {
                value.flags |= AC_LINK_STATUS_HEARTBEAT_VALID;
                value.heartbeat_age_ms = SaturatingMs(heartbeat_age);
            }
            // GetAveragePacketLoss returns a normalized ratio:
            // 2 * (NAKs + retransmits) / (received + sent).
            if (_finite(loss) && loss >= 0.0f && loss <= 1.0f) {
                value.flags |= AC_LINK_STATUS_PACKET_LOSS_VALID;
                value.packet_loss_ppm = static_cast<uint32_t>(loss * 1000000.0f + 0.5f);
            }
            if (g_session_timing.ping_pending &&
                    now - g_session_timing.ping_requested_ms > PING_TIMEOUT_MS) {
                g_session_timing.ping_pending = false;
                g_session_timing.ping_requested_ms = 0u;
                g_session_timing.ping_requested_qpc = 0;
                g_session_timing.next_ping_ms = now + PING_INTERVAL_MS;
            }
            if (!g_session_timing.ping_pending &&
                    now >= g_session_timing.next_ping_ms) {
                g_session_timing.ping_requested_ms = now;
                LARGE_INTEGER counter{};
                QueryPerformanceCounter(&counter);
                g_session_timing.ping_requested_qpc = counter.QuadPart;
                if (request_ping()) {
                    g_session_timing.ping_pending = true;
                } else {
                    g_session_timing.ping_requested_ms = 0u;
                    g_session_timing.ping_requested_qpc = 0;
                    g_session_timing.next_ping_ms = now + PING_INTERVAL_MS;
                }
            }
            if (g_session_timing.ping_pending) {
                value.flags |= AC_LINK_STATUS_PING_PENDING;
            }
            if (AcLinkStatus_HasFreshLatency(g_session_timing, now)) {
                value.flags |= AC_LINK_STATUS_LATENCY_VALID;
                value.latency_ms = g_session_timing.latency_ms;
                value.sample_age_ms = static_cast<uint32_t>(
                    now - g_session_timing.latency_sample_ms);
            }
        } else {
            ResetSessionTelemetry();
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ResetSessionTelemetry();
        value = AcLinkStatusSnapshot{};
        value.schema = AC_LINK_STATUS_SCHEMA;
        value.byte_size = sizeof(AcLinkStatusSnapshot);
        value.bridge_epoch = g_bridge_epoch;
        Split64(observed_frame, &value.observed_frame_lo, &value.observed_frame_hi);
    }
    Publish(shared, &value);
}
