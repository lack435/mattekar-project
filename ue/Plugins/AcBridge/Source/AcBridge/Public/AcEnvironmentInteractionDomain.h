#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcCharacterPresentationDomain.h"
#include "AcEnvironmentInteractionDomain.generated.h"

enum class EAcEnvironmentMoverClassV1 : uint8
{
	PlayerBody,
	CreatureBody,
};

enum class EAcEnvironmentContactConfidenceV1 : uint8
{
	LegacySourceBone,
	LegacyNominalFoot,
	BodySweep,
	Invalid,
};

struct FAcEnvironmentMoverContactV1
{
	uint32 SourceObjectId = 0;
	uint64 ObjectEpoch = 0;
	EAcEnvironmentMoverClassV1 MoverClass = EAcEnvironmentMoverClassV1::CreatureBody;
	FVector StartAbsoluteCm = FVector::ZeroVector;
	FVector EndAbsoluteCm = FVector::ZeroVector;
	FVector VelocityCmPerSecond = FVector::ZeroVector;
	float RadiusCm = 0.0f;
	EAcEnvironmentContactConfidenceV1 Confidence = EAcEnvironmentContactConfidenceV1::Invalid;
	bool bHasSweep = false;
	bool bSourceMoving = false;
};

struct FAcEnvironmentFootContactV1
{
	uint32 SourceObjectId = 0;
	uint64 ObjectEpoch = 0;
	FVector FootAbsoluteCm = FVector::ZeroVector;
	FVector KneeAbsoluteCm = FVector::ZeroVector;
	FVector SweepStartAbsoluteCm = FVector::ZeroVector;
	bool bRight = false;
	bool bHasSweep = false;
	EAcEnvironmentContactConfidenceV1 Confidence = EAcEnvironmentContactConfidenceV1::Invalid;
};

struct FAcEnvironmentContactFrame
{
	FPresentationSourceEpochV1 SourceEpoch;
	uint64 SourceFrameIndex = 0;
	uint64 ContactGeneration = 0;
	bool bValid = false;
	bool bDiscontinuity = false;
	bool bIncomplete = false;
	TArray<FAcEnvironmentFootContactV1> PlayerFeet;
	TArray<FAcEnvironmentMoverContactV1> Movers;
	uint32 RequestedCreatureCount = 0;
	uint32 GrantedCreatureCount = 0;
	/** Retained mover samples invalidated in this frame; unlike the counters below, not cumulative. */
	uint32 DroppedMoverCount = 0;
	uint64 CapDropCount = 0;
	uint64 ExpiredLeaseCount = 0;
};

struct FEnvironmentContactDemandV1
{
	bool bPrecisePlayerFeetKnees = false;
	bool bPlayerBodySweep = false;
	bool bCreatureBodySweeps = false;
	float CreatureRadiusCm = 0.0f;
	uint32 CreatureCount = 0;
};

struct FEnvironmentContactDemandLeaseV1
{
	FName OwnerId;
	uint64 LeaseSerial = 0;
	uint64 ContactGeneration = 0;

	bool IsValid() const { return !OwnerId.IsNone() && LeaseSerial != 0; }
};

/** ADR 0029 P1: demand-driven, deterministic mover observation shared by snow and later children. */
UCLASS()
class ACBRIDGE_API UAcEnvironmentInteractionDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	FEnvironmentContactDemandLeaseV1 AcquireDemand(
		FName OwnerId, const FEnvironmentContactDemandV1& Demand);
	bool RefreshDemand(const FEnvironmentContactDemandLeaseV1& Lease,
		const FEnvironmentContactDemandV1& Demand,
		FEnvironmentContactDemandLeaseV1& OutRefreshedLease);
	bool ReleaseDemand(const FEnvironmentContactDemandLeaseV1& Lease);
	const FAcEnvironmentContactFrame& GetContactFrame() const { return ContactFrame; }

private:
	struct FLeaseState
	{
		uint64 Serial = 0;
		uint64 LastRefreshGeneration = 0;
		FEnvironmentContactDemandV1 Demand;
	};
	struct FPreviousMover
	{
		uint64 ObjectEpoch = 0;
		uint64 SourceFrameIndex = 0;
		uint64 ContactGeneration = 0;
		double ObservationSeconds = 0.0;
		FVector AbsoluteCm = FVector::ZeroVector;
	};

	void PublishInvalid(const FAcCoherentPresentationFrameV1& Presentation, bool bIncomplete);
	uint64 AdvanceGeneration(const FPresentationSourceEpochV1& SourceEpoch);
	static FVector ObjectAbsoluteCm(const AcObject& Object);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient)
	TObjectPtr<UAcCharacterPresentationDomain> CharacterPresentation;
	TMap<FName, FLeaseState> Leases;
	TMap<uint32, FPreviousMover> PreviousMovers;
	TOptional<FPreviousMover> PreviousLeftFoot;
	TOptional<FPreviousMover> PreviousRightFoot;
	FAcEnvironmentContactFrame ContactFrame;
	FPresentationSourceEpochV1 ActiveSourceEpoch;
	uint64 NextContactGeneration = 1;
	uint64 NextLeaseSerial = 1;
	uint64 CapDropCount = 0;
	uint64 ExpiredLeaseCount = 0;
	uint64 SnowParityCheckedFrameCount = 0;
	uint64 SnowParityMismatchFrameCount = 0;
	uint64 LastSnowParityLogSourceFrame = 0;
	double ObservationClockSeconds = 0.0;
};
