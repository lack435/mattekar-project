#pragma once

#include "AcDomain.h"

#include "AcGamepadLockOnDomain.generated.h"

class AActor;
class UAcBridgeSubsystem;
class UAcObjectMirror;
class UAcSelectionIndicatorDomain;
class UAcTargetHudDomain;
class UAcTeleportGate;
class UAcUiModel;
struct FAcNameplate;

/**
 * #9506: tells the gamepad's lock (FAcGamepadLockOn, which the input source owns) about the selected target each frame:
 * whether it may be locked on, where it is and whether it is in sight. The input source turns that into movement and
 * camera next frame. Nothing is looked up while ac.Gamepad is off.
 */
UCLASS()
class ACBRIDGE_API UAcGamepadLockOnDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	/** Anything that can be attacked while fighting; in peace any creature, so walking around someone works, but no player. */
	static bool MayLockOn(const FAcNameplate& Plate, bool bInCombat);

private:
	bool IsInSight(const FAcFrameContextV2& Ctx, const AActor& Player, const AActor& Target) const;

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiModel> UiModel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcObjectMirror> Mirror = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcTargetHudDomain> TargetHud = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcSelectionIndicatorDomain> Markers = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcTeleportGate> TeleportGate = nullptr;
};
