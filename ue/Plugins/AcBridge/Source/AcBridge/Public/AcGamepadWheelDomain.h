#pragma once

#include "AcDomain.h"
#include "Input/Events.h"
#include "Misc/Optional.h"
#include "UObject/WeakObjectPtr.h"

#include "AcGamepadWheelDomain.generated.h"

class SAcGamepadWheel;
class UAcBridgeInput;
class UAcBridgeSubsystem;
class UAcMenuBarDomain;
class UGameViewportClient;
class UTexture2D;

/**
 * #9506: runs the gamepad's wheel of windows (FAcGamepadWheel, the input source's) over the menu bar's entries, whose
 * states and toggles it shares, and draws it. Before the domains of the
 * triggers' sets and the cursor, which rest while it is open. Nothing exists while ac.Gamepad is off.
 */
UCLASS()
class ACBRIDGE_API UAcGamepadWheelDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

private:
	/** A tap goes to Slate as the player's own press, down on one frame and up on the next. */
	void SendTap(UAcBridgeInput& Input);
	/** Everything else lets go of the pad. */
	void TakePad(UAcBridgeInput& Input) const;
	/** Opens the entry's window, or goes back to it. */
	void Choose(UAcBridgeInput& Input, int32 Index);
	/** The cursor Edit HUD got from the wheel goes when it does. */
	void EndHudCursor(UAcBridgeInput& Input);
	void Show(const UAcBridgeInput& Input);
	void Hide();
	void Close();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcMenuBarDomain> MenuBar = nullptr;
	/** Each entry's picture, loaded the first time the wheel opens. */
	UPROPERTY(Transient) TArray<TObjectPtr<UTexture2D>> Glyphs;

	TWeakObjectPtr<UGameViewportClient> OverlayViewport;
	TSharedPtr<SAcGamepadWheel> Overlay;
	TOptional<FKeyEvent> Sent;
	bool bWasOpen = false;
	bool bCursorForHud = false;
};
