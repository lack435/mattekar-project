#include "AcNativeLinkStatus.h"

#include "Math/NumericLimits.h"

#include <cmath>

// The native session has no bridge epoch; the contract needs a nonzero one with VALID.
static constexpr uint32 NativeLinkEpoch = 1u;

static uint32 SaturatingMilliseconds(double Seconds)
{
	if (!std::isfinite(Seconds) || Seconds <= 0.0)
	{
		return 0u;
	}
	const double Milliseconds = Seconds * 1000.0 + 0.5;
	return Milliseconds >= static_cast<double>(MAX_uint32) ? MAX_uint32 : static_cast<uint32>(Milliseconds);
}

static uint32 ToLinkConnectionState(AcCore::ETransportState State)
{
	switch (State)
	{
	case AcCore::ETransportState::Idle:
		return AC_LINK_CONNECTION_CREATED;
	case AcCore::ETransportState::AwaitingConnect:
	case AcCore::ETransportState::AwaitingConfirmation:
		return AC_LINK_CONNECTION_CONNECTING;
	case AcCore::ETransportState::Connected:
		return AC_LINK_CONNECTION_CONNECTED;
	case AcCore::ETransportState::Closed:
	case AcCore::ETransportState::TimedOut:
	case AcCore::ETransportState::Refused:
	case AcCore::ETransportState::PeerReplaced:
		break;
	}
	return AC_LINK_CONNECTION_DISCONNECTED;
}

void FAcNativeLinkStatusTracker::Observe(const AcCore::FTransportStep& Step, double Now)
{
	State = Step.State;
	if (State != AcCore::ETransportState::Connected)
	{
		LastHeard.reset();
		LatencySampleTime.reset();
		LatencyMs = 0;
		return;
	}
	if (Step.ReceiveObservation && (Step.ReceiveObservation->Result == AcCore::ETransportReceiveResult::Accepted ||
		Step.ReceiveObservation->Result == AcCore::ETransportReceiveResult::Confirmed))
	{
		LastHeard = Now;
	}
	// The round trip less the server's holding time; the raw elapsed time when the holding time was not valid.
	if (const std::optional<double>& RoundTrip = Step.RoundTripTime ? Step.RoundTripTime : Step.EchoElapsed)
	{
		LatencyMs = SaturatingMilliseconds(*RoundTrip);
		LatencySampleTime = Now;
	}
}

AcLinkStatusSnapshot FAcNativeLinkStatusTracker::Build(double Now) const
{
	AcLinkStatusSnapshot Out{};
	Out.schema = AC_LINK_STATUS_SCHEMA;
	Out.byte_size = sizeof(AcLinkStatusSnapshot);
	Out.bridge_epoch = NativeLinkEpoch;
	Out.flags = AC_LINK_STATUS_VALID;
	Out.connection_state = ToLinkConnectionState(State);
	if (State != AcCore::ETransportState::Connected)
	{
		return Out;
	}
	Out.flags |= AC_LINK_STATUS_CONNECTED;
	if (LastHeard)
	{
		Out.flags |= AC_LINK_STATUS_HEARTBEAT_VALID;
		Out.heartbeat_age_ms = SaturatingMilliseconds(Now - *LastHeard);
	}
	if (LatencySampleTime && Now - *LatencySampleTime <= LatencyStaleSeconds)
	{
		Out.flags |= AC_LINK_STATUS_LATENCY_VALID;
		Out.latency_ms = LatencyMs;
		Out.sample_age_ms = SaturatingMilliseconds(Now - *LatencySampleTime);
	}
	return Out;
}

bool FAcNativeLinkStatusTracker::TakeSample(double Now, AcLinkStatusSnapshot& OutSample)
{
	const AcLinkStatusSnapshot Next = Build(Now);
	if (LastPublished && Now - *LastPublished < PublishIntervalSeconds && Next.flags == PublishedFlags &&
		Next.connection_state == PublishedConnectionState)
	{
		return false;
	}
	LastPublished = Now;
	PublishedFlags = Next.flags;
	PublishedConnectionState = Next.connection_state;
	OutSample = Next;
	return true;
}
