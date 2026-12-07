#pragma once

#include "AcFeedback.h"
#include "Interfaces/IHttpRequest.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "MattekarFeedbackSubsystem.generated.h"

class UAcFeedbackWidget;
class UAcUiWindowManager;
class UWorld;

/** How a feedback send ended (#7423). */
enum class EAcFeedbackSendResult : uint8
{
	Sent,
	/** No feedback key in this build, or a session that must not send (an unattended or developer run). */
	Unavailable,
	InvalidMessage,
	/** A report went less than a minute ago, or today's reports are spent. */
	TooSoon,
	TooLarge,
	/** A report is already on its way. */
	Busy,
	/** Sentry answered, but not with success (a 429 is its own rate limit). */
	Refused,
	/** Sentry could not be reached. */
	NetworkError,
};

DECLARE_DELEGATE_OneParam(FAcFeedbackSendDone, EAcFeedbackSendResult);

/** What the player wrote and chose to attach. */
struct FAcFeedbackDraft
{
	EAcFeedbackKind Kind = EAcFeedbackKind::Feedback;
	FString Message;
	bool bIncludeLog = false;
	/** A JPEG the player chose to attach; empty for none. */
	TArray<uint8> ScreenshotJpeg;
};

/**
 * #7423: sends the player's feedback and bug reports to the project's Sentry as User Feedback, with no
 * login. The key is [Mattekar.Feedback] Dsn in DefaultEngine.ini; while it is empty the feature is
 * unavailable. A developer build sends only to ac.Feedback.DevDsn, so a dev or agent run never reaches the
 * real project. See docs/packaging.md "Player feedback".
 */
UCLASS()
class ACBRIDGE_API UMattekarFeedbackSubsystem final : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	void Initialize(FSubsystemCollectionBase& Collection) override;
	void Deinitialize() override;

	/** A report can be sent in this session (a key is set and the session may send). */
	bool IsAvailable() const;
	/** Seconds before the next report may go; 0 for now. bOutDailyLimit when today's are spent. */
	int64 GetSecondsUntilAllowed(bool& bOutDailyLimit) const;
	bool IsSending() const { return bSending; }

	/** The log excerpt a report would carry, redacted, for the player to read first. Game thread. */
	TArray<FString> BuildLogExcerpt() const;

	/** Send Draft; OnDone runs on the game thread, once, unless the game shuts down first. */
	void Send(const FAcFeedbackDraft& Draft, FAcFeedbackSendDone OnDone);

	/** Forget the send history (developer builds' ac.Feedback.ResetLimits). */
	void ResetLimitsForDevelopment();

	/** The feedback window can open in World: in the game world, with a key. Else false with OutWhyNot. */
	bool CanOpenWindow(const UWorld* World, FText& OutWhyNot) const;
	/**
	 * Open the feedback window (the System Menu's Feedback, /feedback, /bug): Kind chosen and Message, when not
	 * empty, in its text area. A screenshot of the game as it is now is taken first, for the player to attach.
	 * Already open, it comes to the front with Kind and Message. False with OutWhyNot when it cannot open.
	 */
	bool OpenWindow(UWorld& World, EAcFeedbackKind Kind, const FString& Message, FText& OutWhyNot);
	void CloseWindow();
	bool IsWindowOpen() const;
	UAcFeedbackWidget* GetWindow() const { return Window.Get(); }
	/** The screenshot taken when the window opened, or null (none could be taken). */
	const AcFeedback::FScreenshot* GetScreenshot() const { return Screenshot.IsSet() ? &Screenshot.GetValue() : nullptr; }
	/** Whether the player last chose to attach a screenshot (off until they do). */
	bool WantsScreenshot() const { return bAttachScreenshot; }
	void RememberScreenshotChoice(bool bAttach);
	/** The window's Send: the window shows how it ended; a report sent closes it and says so. */
	void SendFromWindow(EAcFeedbackKind Kind, const FString& Message, bool bAttachScreenshotNow, bool bIncludeLog);
	/** The window's Close hook (OpenWindow registers it on the world's window manager). */
	void RegisterWindowHooks(UAcUiWindowManager& WindowManager);

#if WITH_DEV_AUTOMATION_TESTS
	/** A subsystem a test made: it reads and writes no settings file. */
	void DetachSettingsForTesting() { bSettingsDetached = true; }
	void SetScreenshotForTesting(const AcFeedback::FScreenshot* Shot);
	void SetHistoryForTesting(const AcFeedback::FSendHistory& InHistory) { History = InHistory; }
#endif

private:
	bool ResolveDsn(AcFeedback::FDsn& OutDsn) const;
	AcFeedback::FRedactor MakeRedactor() const;
	void FillReport(AcFeedback::FReport& Report) const;
	void Finish(EAcFeedbackSendResult Result, bool bReachedServer);
	void LoadHistory();
	void SaveHistory() const;
	void TakeScreenshot(UWorld& World);
	/** A world torn down takes the window shown in it along (PIE's end, a travel). */
	void HandleWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);

	AcFeedback::FSendHistory History;
	bool bSending = false;
	FAcFeedbackSendDone PendingDone;
	/** The Sentry event id of the report on its way, logged with its result (#7455). */
	FString PendingEventId;
	TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> Request;
	/** The window lives in its world's viewport; a world torn down takes it along. */
	TWeakObjectPtr<UAcFeedbackWidget> Window;
	TWeakObjectPtr<UAcUiWindowManager> HookedWindowManager;
	TOptional<AcFeedback::FScreenshot> Screenshot;
	bool bAttachScreenshot = false;
	bool bSettingsDetached = false;
	FDelegateHandle WorldCleanupHandle;
};
