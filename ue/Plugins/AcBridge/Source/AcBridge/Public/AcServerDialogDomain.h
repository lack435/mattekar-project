#pragma once

#include "AcDomain.h"
#include "AcEscapeDismissable.h"
#include "Templates/Function.h"
#include "AcServerDialogDomain.generated.h"

class UAcBridgeSubsystem;
class UAcNotificationsDomain;
class UAcServerDialogWidget;
class UMattekarSettingsSubsystem;
struct FAcServerDialogSnapshotState;

/**
 * #2902 (protocol v138): the server's dialogs, which retail opens in its own (hidden) window -- its OK popups
 * (Communication_PopUpString: a new character's welcome, the Training Academy's hints) and its yes/no questions
 * (Character_ConfirmationRequest type 7: a barber's "no refund" offer). The HUD prompt (UAcServerDialogWidget) shows
 * the newest, in world: retail keeps one popup and one question, so a new popup replaces the popup up and a new
 * question the question (the bridge closes the older), and a question still open shows again once a newer popup
 * over it is dismissed. OK
 * dismisses a popup (nothing goes back); Yes or No goes back to the server through the client's own
 * ConfirmationResponse. A question the server withdraws (its expiry), answers elsewhere or forgets (logout) leaves
 * the queue; one whose answer the client refused to send (the bridge's count rises) is asked again. Escape answers
 * the dialog showing: OK for a popup, No for a question.
 *
 * Popups the bridge published before this domain first read it (or a reinjected bridge's) are not shown; a question
 * still open then is. Registered after Notifications, which a refused answer is said through.
 */
UCLASS()
class ACBRIDGE_API UAcServerDialogDomain final : public UAcDomain, public IAcEscapeDismissable
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;
	/** Escape answers the dialog showing (OK, or No); false when none shows. */
	bool DismissForEscape() override;

	/** The prompt's answer to the dialog it shows: OK or Yes (bAccept), or No. */
	void Answer(bool bAccept);
	/** A dialog shows now. */
	bool IsShowingDialog() const;

#if WITH_DEV_AUTOMATION_TESTS
	/** Tests: no bridge; Prompt shows the dialogs, Notifications takes a refusal and answers go to AnswerSink. */
	void ConnectForTesting(UAcServerDialogWidget& InPrompt, UAcNotificationsDomain* InNotifications,
		TFunction<bool(uint32 BridgeEpoch, uint32 Serial, bool bYes)> AnswerSink);
	/** Tests: Snapshot as the bridge would publish it, with the player in world or not. */
	void ApplySnapshotForTesting(const FAcServerDialogSnapshotState& Snapshot, bool bInWorld);
#endif

private:
	struct FQueuedDialog
	{
		uint32 Serial = 0;
		bool bQuestion = false;
		/** The bridge's count of refused answers for it, as last read. */
		uint32 AnswerRefusals = 0;
		FString Text;
	};

	void ApplySnapshot(const FAcServerDialogSnapshotState& Snapshot);
	/** Show the newest dialog while in world (else nothing), and hold Escape while it shows. */
	void RefreshPrompt();
	/** Hosts the prompt as retail's own dialog while Original View hosts retail's UI. */
	void SyncRetailPrompt();
	void EnsurePrompt();
	void TeardownPrompt();
	void SetEscapeRegistered(bool bRegister);
	bool SendAnswer(uint32 Serial, bool bYes);

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcNotificationsDomain> Notifications = nullptr;
	UPROPERTY(Transient) TObjectPtr<UMattekarSettingsSubsystem> SettingsSubsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcServerDialogWidget> Prompt = nullptr;

	/** At most one popup and one open question, oldest first; the last is the one showing. */
	TArray<FQueuedDialog> Queue;
	/** Questions answered and handed to the bridge, until it closes them or the client refuses the answer. */
	TArray<FQueuedDialog> Answered;
	uint32 LastSnapshotSeq = 0u;
	/** The bridge the queue was read from, and the newest serial seen from it. */
	uint32 BridgeEpoch = 0u;
	uint32 LastSerial = 0u;
	bool bBaselined = false;
	bool bInWorld = false;
	bool bEscapeRegistered = false;
	/** Tests own the prompt: the domain neither creates nor removes it. */
	bool bPromptInjected = false;
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<bool(uint32, uint32, bool)> AnswerSinkForTesting;
#endif
};
