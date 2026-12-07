#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcJumpBarDomain.generated.h"

class UAcBridgeSubsystem;
class UAcJumpBarWidget;

/** Presentation lifecycle for the client-authored retail jump power bar. */
UCLASS()
class ACBRIDGE_API UAcJumpBarDomain : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	bool IsBarVisible() const;
	float GetChargePercentForDiagnostics() const;

private:
	void EnsureWidget();
	void TeardownWidget();
	void ResetClientState();

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient)
	TObjectPtr<UAcJumpBarWidget> Widget;

	uint32 LastActionBarSeq = 0u;
	float ClientChargePower = 0.0f;
	bool bClientJumpPowerBar = false;
};
