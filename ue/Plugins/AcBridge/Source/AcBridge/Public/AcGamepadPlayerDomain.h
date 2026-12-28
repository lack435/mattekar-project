#pragma once

#include "AcDomain.h"
#include "UObject/WeakObjectPtr.h"

#include "AcGamepadPlayerDomain.generated.h"

class SAcGamepadWheel;
class UAcBridgeInput;
class UAcBridgeSubsystem;
class UGameViewportClient;
class UTexture2D;

/**
 * #10119: runs the wheel of what can be done to another player (AcPlayerActions), which the gamepad's use button opens
 * held on one, and draws it. Before the domains that rest while it is open. Nothing exists while ac.Gamepad is off.
 */
UCLASS()
class ACBRIDGE_API UAcGamepadPlayerDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

private:
	void Show(const UAcBridgeInput& Input);
	void Hide();
	void Close();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	/** Each place's picture, loaded the first time the wheel opens. */
	UPROPERTY(Transient) TArray<TObjectPtr<UTexture2D>> Glyphs;

	TWeakObjectPtr<UGameViewportClient> OverlayViewport;
	TSharedPtr<SAcGamepadWheel> Overlay;
	bool bWasOpen = false;
};
