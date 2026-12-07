#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcTargetHud.h"
#include "AcJumpBarDomain.h"
#include "AcJumpBar.generated.h"

class UAcBridgeSubsystem;
class UProgressBar;

namespace AcJumpBar
{
	ACBRIDGE_API bool IsClientJumpPowerBar(uint32 PowerBarMode);
	ACBRIDGE_API float ClientChargePercent(float ChargePower);
}

/** Small jump-charge HUD. It is collapsed unless jump is held or HUD layout editing is active. */
UCLASS(Blueprintable)
class ACBRIDGE_API UAcJumpBarWidget : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcJumpBarWidget(const FObjectInitializer& ObjectInitializer);
	void SetChargeState(bool bHeld, float ChargePercent);
	float GetChargePercentForDiagnostics() const { return DisplayedChargePercent; }

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	UPROPERTY(meta = (BindWidgetOptional))
	TObjectPtr<UProgressBar> ChargeBar;
	float DisplayedChargePercent = 0.0f;
};
