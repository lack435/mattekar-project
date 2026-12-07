#pragma once

#include "AcBookSessionState.h"
#include "AcDomain.h"
#include "Kit/AcUiKitTypes.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "AcBookDomain.generated.h"

class UAcBookWidget;
class UAcRetailBookPage;
class UAcBridgeSubsystem;
class UAcNotificationsDomain;
class UAcUiWindowManager;

/**
 * #3987 (protocol v159): the book being read. Using a book, note, letter or journal opens retail's book window
 * (gmBookUI) with the whole book the server sent; the hidden client stays authoritative and the bridge publishes the
 * window (AcBookSession, re/offsets/book.md). This domain shows the Book window (UAcBookWidget) while retail's window
 * is shown with a book open in world, and sends the player's requests through the book request
 * (FAcBridgeInputWriter::SubmitBookRequest): a page turn (retail's own SetCurPage, which fetches a page whose text did
 * not come) and the window's close (the frame, Escape, ac_ui), which hides retail's window and so closes the book.
 *
 * The window shows the page retail's window shows (the session's current page), so both always agree: Previous and
 * Next ask for the page beside it, and the window turns when the client has. One request is in flight at a time; a
 * page turn not sent yet is replaced by the next one, the same page is never asked for twice, and a page turn waits
 * while retail's window waits on the server (its SetCurPage ignores one then). Each request carries the bridge epoch
 * and the book it was asked for; a new book drops what was waiting for the last one.
 *
 * v160 writing is retail's: a page the player may change keeps their draft here (one per book and page, reset to the
 * page's own text when another book or page shows), and a page turn, Add page or close first puts the draft into
 * retail's page field (SET_PAGE_TEXT) when it differs from the page, then turns or closes, so retail's own CloseCurPage
 * saves it (or deletes the player's own page left blank). Nothing saves on its own. A refused save keeps the draft
 * and drops the turn or close behind it. On the last page of a book with room, Next adds a page (a page turn past the
 * last, which retail sends to the server).
 *
 * Registered after Notifications (a line while its window is hidden) and the window manager; nothing reads it.
 */
UCLASS()
class ACBRIDGE_API UAcBookDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** The window's close, Escape and ac_ui all close it through here (the registry's Book row is close-only). */
	void RegisterWindowHooks(UAcUiWindowManager& WindowManager);

	/** The Book window shows: retail's window is shown with a book open, in world, and the player has not closed it. */
	bool IsWindowShown() const;
	/** Retail's window title (the inscription, else the book's name); empty for none. */
	const FString& GetTitle() const { return Session.Title; }
	/** The book's published pages. */
	int32 GetPageCount() const { return Session.Pages.Num(); }
	int32 GetMenuPageCount() const;
	const FAcBookPageState* FindPage(int32 Page) const;
	/** The page retail's window shows, or INDEX_NONE. */
	int32 GetCurrentPage() const { return Session.CurrentPage; }
	/** The page retail's window shows, or null when it shows none of the published pages. */
	const FAcBookPageState* FindCurrentPage() const;
	/** Bumps each time a book opens (the window shows a new book from its top). */
	uint32 GetBookGeneration() const { return Session.BookGeneration; }

	/** There is a page before (after) the one shown. */
	bool HasPreviousPage() const;
	bool HasNextPage() const;
	/** Turn to the page before (after) the one shown, through the client. False, sending nothing, when there is none. */
	bool ShowPreviousPage();
	bool ShowNextPage();
	/** The retail menu selects an existing page or the first available blank slot. */
	bool SelectPage(int32 Page);
	/** The player closes the window: it hides at once and retail's window is hidden, which closes the book. */
	bool Close();

	/**
	 * v160: the player may write on the page shown: it is theirs (or retail lets anyone write on it), its text has come
	 * and is whole, and retail's window is not waiting on the server.
	 */
	bool IsPageEditable() const;
	/** A save, page turn or close is on its way: the page's text holds still until the client has answered. */
	bool IsBusy() const;
	/** The player's text for the page shown: the page's own until they change it. */
	const FString& GetDraft() const { return Draft; }
	bool IsNativeBook() const { return Session.bNative; }
	bool IsPageRequestPending() const { return Session.bRequestPending; }
	/** The player changed the page's text: kept as Windows-1252 can carry it, within the page's limit. */
	void SetDraft(const FString& Typed);
	/** The most characters the page shown takes: the book's limit, never less than the page already holds. */
	int32 GetPageCharacterLimit() const;
	/** Next reads Add page: the window shows the book's last page (or it has none) and the book has room. */
	bool IsAddPageOffered() const;
	/** And retail would add one: never after the player's own blank last page. */
	bool CanAddPage() const;
	/** Add a page through the client (a page turn past the last), saving the page shown first. */
	bool AddPage();

	/** The footer's line: a refused request or one that went unanswered; empty for none. */
	const FText& GetStatus() const { return Status; }
	EAcUiTone GetStatusTone() const { return StatusTone; }

#if WITH_DEV_AUTOMATION_TESTS
	/** Tests: no bridge; requests go to RequestSink (false: the bridge is busy). Window and Notifications may be null. */
	void ConnectForTesting(UAcBookWidget* InWindow, UAcNotificationsDomain* InNotifications,
		TFunction<bool(uint32 BridgeEpoch, uint32 BookGeneration, uint32 Operation, int32 Page, const FString& Text,
			uint32& OutPublishSeq)> RequestSink);
	/** Tests: one tick as the bridge's publication would drive it (null: unchanged since the last read). */
	void ApplyForTesting(const FAcBookSessionState* InSession, bool bInWorldNow, float Dt = 0.0f);
	/** Tests: the player's id, as the frame context carries it. */
	void SetPlayerForTesting(uint32 InPlayerIid) { PlayerIid = InPlayerIid; }
#endif

private:
	struct FBookRequest
	{
		/** AcBookOperation, the page a SHOW_PAGE shows (or a SET_PAGE_TEXT writes), and a SET_PAGE_TEXT's text. */
		uint32 Operation = AC_BOOK_OP_NONE;
		int32 Page = 0;
		uint32 BookIid = 0;
		int32 CurrentPage = -1;
		bool bSave = false;
		FString Text;
		/** The book it was asked for: it is sent for that one, so the bridge refuses it for any other. */
		uint32 BridgeEpoch = 0;
		uint32 BookGeneration = 0;
		/** The request's publish_seq once sent, and seconds since. */
		uint32 Seq = 0;
		float Seconds = 0.0f;
		/** The player has been told it is slow to answer (once). */
		bool bSaidLate = false;
	};

	void Advance(const FAcBookSessionState* InSession, float Dt);
	void ApplySession(const FAcBookSessionState& InSession);
	/** Save the draft, then turn to Page. */
	bool TurnTo(int32 Page);
	/** Ask for Page: once, replacing a page turn not sent yet. */
	bool ShowPage(int32 Page);
	/** Put the draft into retail's page field when that field holds different text. */
	void QueueDraftSave();
	/** The draft is the shown page's and differs from its text. */
	bool IsDraftDirty() const;
	/** Follow the published page: another book or page starts from its own text; the player's draft is kept. */
	void SyncDraft();
	void Queue(uint32 Operation, int32 Page, const FString& Text = FString());
	/** Resolve the request in flight, send what is due. */
	void Pump(float Dt);
	bool Send(FBookRequest& Request);
	void Resolve(const FBookRequest& Request, uint32 Result, uint32 Refusal);
	/** The window's footer while it shows, else centre-screen (a warning). */
	void Say(const FText& Text, EAcUiTone Tone);
	void SetStatus(const FText& Text, EAcUiTone Tone);
	void RefreshWindow();
	void EnsureWindow();
	void TeardownWindow();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcNotificationsDomain> Notifications = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcBookWidget> Window = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcRetailBookPage> RetailPage = nullptr;

	FAcBookSessionState Session;
	bool bHaveSession = false;
	bool bInWorld = false;
	uint32 LastSessionSeq = 0u;
	/** Requests not yet sent, oldest first. */
	TArray<FBookRequest> Pending;
	/** The request the bridge has not answered yet. */
	TOptional<FBookRequest> InFlight;
	FText Status;
	EAcUiTone StatusTone = EAcUiTone::Normal;
	/** The player closed the window; it stays hidden until retail's window hides (or the close goes unanswered). */
	bool bPlayerClosing = false;
	/** Seconds since that close; past GAcBookCloseWaitSeconds with retail's window still shown, it comes back. */
	float PlayerClosingSeconds = 0.0f;

	/** The player's id (the frame context's), to tell their own pages from ones retail lets anyone write on. */
	uint32 PlayerIid = 0u;
	/**
	 * The player's text for one page of one book (DraftEpoch, DraftGeneration, DraftPage), and the page's own text it
	 * started from.
	 */
	FString Draft;
	FString DraftBase;
	/** Text retail accepted into the bound draft's field. The page still holds the old text until a turn or close. */
	TOptional<FString> RetailFieldText;
	uint32 DraftEpoch = 0u;
	uint32 DraftGeneration = 0u;
	int32 DraftPage = INDEX_NONE;
	bool bDraftBound = false;

	/** Tests own the window: the domain neither creates nor removes it. */
	bool bWindowInjected = false;
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<bool(uint32, uint32, uint32, int32, const FString&, uint32&)> RequestSinkForTesting;
#endif
};
