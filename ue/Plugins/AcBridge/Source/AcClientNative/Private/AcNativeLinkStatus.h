#pragma once

#include "AcCore/AcTransportConnection.h"
#include "HAL/Platform.h"

#include <optional>

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

/** The native session's ADR 0039 link sample (#5677), in the bridge's AcLinkStatusSnapshot shape so
 *  AcLinkStatusDomain reads it unchanged. Built only from counters the native transport keeps:
 *  - connection state from the transport state;
 *  - heartbeat age = time since the last accepted packet (retail stamps its heartbeat at most every 2 s
 *    while packets flow; the native age is the same measurement without the 2 s grid);
 *  - latency = the transport's echo round trip (about every 3 s), valid while the last echo is at most
 *    LatencyStaleSeconds old;
 *  - packet loss and the game-level ping are not kept by the native transport: always invalid.
 *  Lives on the transport thread; the session publishes TakeSample's result under its own lock. */
class FAcNativeLinkStatusTracker final
{
public:
	/** Three missed echo probes (the transport sends one about every 3 s). */
	static constexpr double LatencyStaleSeconds = 10.0;
	/** The bridge's publication rate: a new sample at most this often unless the flags or state change. */
	static constexpr double PublishIntervalSeconds = 1.0;

	/** Folds one transport step in. Leaving the connected state forgets the heartbeat and the latency. */
	void Observe(const AcCore::FTransportStep& Step, double Now);
	/** The sample at Now; seq and generation are left zero for the publisher. */
	AcLinkStatusSnapshot Build(double Now) const;
	/** Builds the sample when one is due: the first, PublishIntervalSeconds after the last, or at once when
	 *  the flags or the connection state change. */
	bool TakeSample(double Now, AcLinkStatusSnapshot& OutSample);

private:
	AcCore::ETransportState State = AcCore::ETransportState::Idle;
	std::optional<double> LastHeard;
	std::optional<double> LatencySampleTime;
	uint32 LatencyMs = 0;
	std::optional<double> LastPublished;
	uint32 PublishedFlags = 0;
	uint32 PublishedConnectionState = 0;
};
