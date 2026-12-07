#pragma once

#include "AcHudPanel.h"
#include "Kit/AcUiKitTypes.h"
#include "AcFeedbackWidget.generated.h"

class UAcUiButton;
class UAcUiCheckBox;
class UAcUiTabStrip;
class UAcUiTextArea;
class UAcUiWindowFrame;
class UImage;
class UMattekarFeedbackSubsystem;
class USizeBox;
class UTextBlock;
class UTexture2D;
enum class EAcFeedbackKind : uint8;
enum class EAcFeedbackSendResult : uint8;

/**
 * #7423: the feedback window on the kit (ADR 0046), centred on screen. The player picks Feedback or Bug report,
 * writes what they want to say, and chooses what goes with it: a screenshot of the game as it was when the window
 * opened (off unless they tick it; the choice is remembered) with its preview, and part of the game's log, redacted
 * (on for a bug). A muted note says what is sent and what is removed. The footer holds Cancel and Send, Send off with
 * the reason on its tooltip while the message is too short or too long, a report is on its way, or the player must
 * wait; the frame's status line says why a send failed. A report sent closes the window and says so centre-screen.
 *
 * It holds no authority: UMattekarFeedbackSubsystem opens it (the System Menu's Feedback, /feedback and /bug), owns
 * the screenshot and sends.
 */
UCLASS()
class ACBRIDGE_API UAcFeedbackWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcFeedbackWidget(const FObjectInitializer& ObjectInitializer);

	/** The owner that sends (null detaches). */
	void SetFeedback(UMattekarFeedbackSubsystem* InFeedback) { Feedback = InFeedback; }
	/** Start over: Kind chosen, Message in the text area (kept when empty and the window is already showing). */
	void Begin(EAcFeedbackKind Kind, const FString& Message);
	/** Bring the controls in line with the owner (the wait, a send in flight, the screenshot). */
	void Refresh();
	/** What a send ended with: the status line says why it failed. */
	void ShowSendResult(EAcFeedbackSendResult Result);

	EAcFeedbackKind GetKind() const { return Kind; }
	FString GetMessage() const;
	bool IsScreenshotAttached() const;
	bool IsLogAttached() const;
	UAcUiTabStrip* GetKindStrip() const { return KindStrip; }
	UAcUiTextArea* GetMessageArea() const { return MessageArea; }
	UAcUiCheckBox* GetScreenshotCheck() const { return ScreenshotCheck; }
	UAcUiCheckBox* GetLogCheck() const { return LogCheck; }
	UAcUiButton* GetSendButton() const { return SendButton; }
	UAcUiButton* GetCancelButton() const { return CancelButton; }
	FText GetStatusText() const;

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeConstruct() override;
	void NativeDestruct() override;
	void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	void ApplyKind();
	void ApplyPreview();
	void ApplySendState();
	void SetStatus(const FText& Text, EAcUiTone Tone);
	UFUNCTION()
	void HandleKindSelected(int32 Index);
	UFUNCTION()
	void HandleMessageChanged(const FText& Text);
	void HandleScreenshotChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	void HandleSendClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleCancelClicked(UAcUiButton& Button, const FAcUiPayload& Payload);

	UPROPERTY(Transient) TObjectPtr<UMattekarFeedbackSubsystem> Feedback = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> Frame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTabStrip> KindStrip = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PromptText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextArea> MessageArea = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> CountText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> ScreenshotCheck = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> PreviewBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UImage> PreviewImage = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTexture2D> PreviewTexture = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiCheckBox> LogCheck = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PrivacyText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SendButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CancelButton = nullptr;
	EAcFeedbackKind Kind{};
	/** The wait the Send button last showed, so the tick repaints it only when it changes. */
	int64 ShownWaitSeconds = -1;
	bool bShownSending = false;
	FText Status;
};
