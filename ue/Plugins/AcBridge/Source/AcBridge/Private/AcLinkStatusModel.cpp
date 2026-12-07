#include "AcLinkStatusModel.h"

void UAcLinkStatusModel::Replace(bool bInConnected, bool bInHeartbeatValid,
	bool bInLatencyValid, bool bInPacketLossValid, bool bInPingPending,
	EAcLinkConnectionState InConnectionState, int32 InLatencyMs,
	float InPacketLossPercent, int32 InHeartbeatAgeMs, int32 InSampleAgeMs)
{
	bValid = true;
	bConnected = bInConnected;
	bHeartbeatValid = bInHeartbeatValid;
	bLatencyValid = bInLatencyValid;
	bPacketLossValid = bInPacketLossValid;
	bPingPending = bInPingPending;
	ConnectionState = InConnectionState;
	LatencyMs = InLatencyMs;
	PacketLossPercent = InPacketLossPercent;
	HeartbeatAgeMs = InHeartbeatAgeMs;
	SampleAgeMs = InSampleAgeMs;
	OnLinkStatusChanged.Broadcast();
}

void UAcLinkStatusModel::SetUnavailable()
{
	if (!bValid && ConnectionState == EAcLinkConnectionState::Unavailable) return;
	bValid = false;
	bConnected = false;
	bHeartbeatValid = false;
	bLatencyValid = false;
	bPacketLossValid = false;
	bPingPending = false;
	ConnectionState = EAcLinkConnectionState::Unavailable;
	LatencyMs = 0;
	PacketLossPercent = 0.0f;
	HeartbeatAgeMs = 0;
	SampleAgeMs = 0;
	OnLinkStatusChanged.Broadcast();
}
