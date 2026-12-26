#pragma once

#include "AcDomain.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

#include "AcGamepadTypingDomain.generated.h"

class SWidget;
class UAcBridgeInput;
class UAcBridgeSubsystem;
class UAcChatDomain;
class UAcChatWidget;
class UGameViewportClient;

/**
 * #9506: typing by gamepad in the world. It opens the on-screen keyboard on the chat entry when chat is opened, and on any
 * text field the window cursor clicks, and gives the keyboard focus back to the game when it closes. Nothing happens while
 * ac.Gamepad is off.
 */
UCLASS()
class ACBRIDGE_API UAcGamepadTypingDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

private:
	/** The text field in the game that has the keyboard while a pad is in use, if any. */
	TSharedPtr<SWidget> FindField(const UAcBridgeInput& Input, UGameViewportClient& Viewport) const;
	void Open(const TSharedRef<SWidget>& Field, UGameViewportClient& Viewport, UAcChatWidget* ChatWindow);
	void ReturnFocus(const TSharedRef<SWidget>& Field) const;
	void Close();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcChatDomain> Chat = nullptr;

	/** The field that had the keyboard last frame, and the one being typed into. */
	TWeakPtr<SWidget> LastField;
	TWeakPtr<SWidget> TypedField;
	bool bTyping = false;
};
