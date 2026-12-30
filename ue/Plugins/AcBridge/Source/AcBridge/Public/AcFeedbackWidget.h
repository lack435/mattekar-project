#pragma once

#include "AcHudPanel.h"
#include "Kit/AcUiKitTypes.h"
#include "AcFeedbackWidget.generated.h"

class UAcUiButton;
class UAcUiCheckBox;
class UAcUiTabStrip;
class UAcUiTextArea;
class UAcUiTextField;
class UAcUiWindowFrame;
class UImage;
class UMattekarFeedbackSubsystem;
class UScrollBox;
class USizeBox;
class UTextBlock;
class UTexture2D;
class UWidget;
enum class EAcFeedbackKind : uint8;
enum class EAcFeedbackSendResult : uint8;

/**
 * #7423: the feedback window on the kit (ADR 0046), centred on screen. The player picks Feedback or Bug report,
 * writes what they want to say, and chooses what goes with it: a screenshot of the game as it was when the window
 * opened, with its preview, and part of the game's log, redacted. Both start ticked in every window (#10299), and a box
 * the player unticked stays so when the kind changes. A bug report going without either shows a warning that it may not
 * be fixable without them. An optional field takes a way to reach the player (an e-mail address, a Discord or Reddit name), filled with the one
 * they last sent. A muted note says what is sent and what is removed. The footer holds Cancel and Send, Send off with
 * the reason on its tooltip while the message is too short or too long, a report is on its way, or the player must
 * wait; the frame's status line says why a send failed. A report sent closes the window and says so centre-screen.
 * One that was not (#7489) offers, below the note, to save it in a folder with its text copied, or to post it on the
 * public GitHub page, with what may be blocking the report service when it could not be reached.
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
	/** How the player may be reached, as typed (empty when they gave none). */
	FString GetContact() const;
	/** The warning that a bug report without its screenshot or log may not be fixable is on screen. */
	bool IsAttachWarningShown() const;
	FText GetAttachWarningText() const;
	UAcUiTabStrip* GetKindStrip() const { return KindStrip; }
	UAcUiTextField* GetContactField() const { return ContactField; }
	UAcUiTextArea* GetMessageArea() const { return MessageArea; }
	UAcUiCheckBox* GetScreenshotCheck() const { return ScreenshotCheck; }
	UAcUiCheckBox* GetLogCheck() const { return LogCheck; }
	UAcUiButton* GetSendButton() const { return SendButton; }
	UAcUiButton* GetCancelButton() const { return CancelButton; }
	FText GetStatusText() const;
	/** #7489: a report that could not be sent offers to be saved or posted on GitHub. */
	bool IsFallbackShown() const;
	FText GetFallbackText() const;
	UAcUiButton* GetSaveReportButton() const { return SaveReportButton; }
	UAcUiButton* GetPostIssueButton() const { return PostIssueButton; }

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeConstruct() override;
	void NativeDestruct() override;
	void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	void ApplyKind();
	void ApplyPreview();
	void ApplySendState();
	void ApplyAttachWarning();
	void ApplyFallback();
	void SetStatus(const FText& Text, EAcUiTone Tone);
	void HandleSaveReportClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandlePostIssueClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	UFUNCTION()
	void HandleKindSelected(int32 Index);
	UFUNCTION()
	void HandleMessageChanged(const FText& Text);
	void HandleScreenshotChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
	void HandleLogChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload);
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
	UPROPERTY(Transient) TObjectPtr<UTextBlock> AttachWarningText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> ContactLabel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiTextField> ContactField = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> PrivacyText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SendButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> CancelButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UScrollBox> Scroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UWidget> FallbackBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> FallbackText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> SaveReportButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> PostIssueButton = nullptr;
	EAcFeedbackKind Kind{};
	/** The last send failed with its report kept: the fallback is offered while the owner still holds it. */
	bool bFallbackOffered = false;
	EAcUiTone StatusTone = EAcUiTone::Warning;
	/** The wait the Send button last showed, so the tick repaints it only when it changes. */
	int64 ShownWaitSeconds = -1;
	bool bShownSending = false;
	FText Status;
};
