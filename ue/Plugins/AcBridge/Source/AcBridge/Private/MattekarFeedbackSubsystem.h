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
	/** How the player may be reached (optional): an e-mail address, a Discord or Reddit name. */
	FString Contact;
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
	/** The contact the player last sent with a report (empty until they give one), for the next window. */
	const FString& GetRememberedContact() const { return RememberedContact; }
	/** The window's Send: the window shows how it ended; a report sent closes it, says so and remembers Contact. */
	void SendFromWindow(EAcFeedbackKind Kind, const FString& Message, const FString& Contact, bool bAttachScreenshotNow,
		bool bIncludeLog);
	/** The window's Close hook (OpenWindow registers it on the world's window manager). */
	void RegisterWindowHooks(UAcUiWindowManager& WindowManager);

	/**
	 * #7489: the last report did not reach Sentry (it could not be reached, or refused or was too large) and is still
	 * held, attachments and all, for the player to keep or post another way. The next send or the window closing
	 * forgets it.
	 */
	bool HasUnsentReport() const { return UnsentReport.IsSet() && !bSending; }
	/**
	 * Save the unsent report in a folder of its own under the game's Saved/Feedback (report.txt and its attachments),
	 * put report.txt's text on the clipboard and open the folder. Saved once: a second call opens the same folder.
	 * False when there is nothing to save or it could not be written.
	 */
	bool SaveUnsentReport(FString& OutFolder);
	/** A public issue page is configured ([Mattekar.Feedback] IssueUrl) for an unsent report to go to. */
	bool CanOpenIssue() const;
	/**
	 * Save the unsent report (so its screenshot and log are at hand), then open a new issue with its text filled in.
	 * False when the page could not be opened; bOutSaved says whether the files were written.
	 */
	bool OpenIssueForUnsentReport(bool& bOutSaved);
	/** Write the unsent report's files into Folder; OutText is report.txt's text. */
	bool WriteUnsentReport(const FString& Folder, FString& OutText) const;

#if WITH_DEV_AUTOMATION_TESTS
	/** A subsystem a test made: it reads and writes no settings file. */
	void DetachSettingsForTesting() { bSettingsDetached = true; }
	void SetScreenshotForTesting(const AcFeedback::FScreenshot* Shot);
	void SetHistoryForTesting(const AcFeedback::FSendHistory& InHistory) { History = InHistory; }
	void SetUnsentReportForTesting(const AcFeedback::FReport& Report, const FString& EventId);
	void SetIssueUrlForTesting(const FString& Url) { IssueUrlOverride = Url; }
#endif

private:
	bool ResolveDsn(AcFeedback::FDsn& OutDsn) const;
	FString GetIssueUrl() const;
	void ForgetUnsentReport();
	AcFeedback::FRedactor MakeRedactor() const;
	void FillReport(AcFeedback::FReport& Report) const;
	void Finish(EAcFeedbackSendResult Result, bool bReachedServer);
	void LoadHistory();
	void SaveHistory() const;
	void RememberContact(const FString& Contact);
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
	FString RememberedContact;
	/** #7489: the report on its way, kept until it is sent; then the one that was not. */
	TOptional<AcFeedback::FReport> UnsentReport;
	FString UnsentEventId;
	/** Where the unsent report was saved, once it was. */
	FString UnsentFolder;
	/** A test's issue page instead of the configured one. */
	FString IssueUrlOverride;
	bool bSettingsDetached = false;
	FDelegateHandle WorldCleanupHandle;
};
