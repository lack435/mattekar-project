#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "AcLinkStatusModel.generated.h"

class UAcLinkStatusDomain;

UENUM(BlueprintType)
enum class EAcLinkConnectionState : uint8
{
	Unavailable,
	Created,
	Initialized,
	Connecting,
	Connected,
	Disconnected,
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnAcLinkStatusChanged);

/** Immutable ADR 0039 player-facing server-link telemetry. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcLinkStatusModel : public UObject
{
	GENERATED_BODY()
public:
	UFUNCTION(BlueprintPure, Category = "Mattekar|Link Status")
	int32 GetLinkStatusModelVersion() const { return 1; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Link Status")
	bool IsValid() const { return bValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Link Status")
	bool IsConnected() const { return bConnected; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Link Status")
	bool HasLatency() const { return bLatencyValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Link Status")
	bool HasPacketLoss() const { return bPacketLossValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Link Status")
	bool HasHeartbeat() const { return bHeartbeatValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Link Status")
	EAcLinkConnectionState GetConnectionState() const { return ConnectionState; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Link Status")
	int32 GetLatencyMs() const { return LatencyMs; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Link Status")
	float GetPacketLossPercent() const { return PacketLossPercent; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Link Status")
	int32 GetHeartbeatAgeMs() const { return HeartbeatAgeMs; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Link Status")
	int32 GetSampleAgeMs() const { return SampleAgeMs; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Link Status")
	bool IsPingPending() const { return bPingPending; }

	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Link Status")
	FOnAcLinkStatusChanged OnLinkStatusChanged;

private:
	friend class UAcLinkStatusDomain;
	void Replace(bool bInConnected, bool bInHeartbeatValid,
		bool bInLatencyValid, bool bInPacketLossValid, bool bInPingPending,
		EAcLinkConnectionState InConnectionState, int32 InLatencyMs,
		float InPacketLossPercent, int32 InHeartbeatAgeMs, int32 InSampleAgeMs);
	void SetUnavailable();

	UPROPERTY(Transient) bool bValid = false;
	UPROPERTY(Transient) bool bConnected = false;
	UPROPERTY(Transient) bool bHeartbeatValid = false;
	UPROPERTY(Transient) bool bLatencyValid = false;
	UPROPERTY(Transient) bool bPacketLossValid = false;
	UPROPERTY(Transient) bool bPingPending = false;
	UPROPERTY(Transient) EAcLinkConnectionState ConnectionState = EAcLinkConnectionState::Unavailable;
	UPROPERTY(Transient) int32 LatencyMs = 0;
	UPROPERTY(Transient) float PacketLossPercent = 0.0f;
	UPROPERTY(Transient) int32 HeartbeatAgeMs = 0;
	UPROPERTY(Transient) int32 SampleAgeMs = 0;
};
