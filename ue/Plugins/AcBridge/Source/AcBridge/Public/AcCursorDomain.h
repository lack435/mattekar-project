#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"

#include "AcCursorDomain.generated.h"

class UAcBridgeSubsystem;
class UAcLegacyViewDomain;
class UMattekarCursorSubsystem;

/** Bridge adapter for ADR 0023's committed final-application cursor channel. */
UCLASS()
class ACBRIDGE_API UAcCursorDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;
	/** A usable world object is under the free pointer (the world hover's action cursor). */
	bool IsWorldHoverActive() const { return bWorldHoverActive; }
	/** The world object the hover found (0: none). */
	uint32 GetWorldHoverIid() const { return WorldHoverIid; }

private:
	void SetWorldHoverActive(bool bActive);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient)
	TObjectPtr<UAcLegacyViewDomain> LegacyView;
	UPROPERTY(Transient)
	TObjectPtr<UMattekarCursorSubsystem> CursorSubsystem;
	uint32 LastCursorSeq = 0u;
	uint32 AcceptedBridgeEpoch = 0u;
	double NextWorldHoverPickSeconds = 0.0;
	double NextStationaryWorldHoverPickSeconds = 0.0;
	FVector2D LastWorldHoverPointer = FVector2D::ZeroVector;
	bool bHaveWorldHoverPointer = false;
	bool bWorldHoverActive = false;
	uint32 WorldHoverIid = 0u;
};
