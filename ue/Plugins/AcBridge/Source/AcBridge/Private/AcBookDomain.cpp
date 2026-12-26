#include "AcBookDomain.h"

#include "AcBookCodePage.h"
#include "AcBookWidget.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcNativeBookSnapshot.h"
#include "AcNotificationsDomain.h"
#include "AcRetailBookPage.h"
#include "AcRetailUiDomain.h"
#include "AcServerFeatures.h"
#include "AcUiWindowManager.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"

#define LOCTEXT_NAMESPACE "MattekarBook"

/** The registry's id for the Book window. */
static const FName GAcBookPanelId(TEXT("Book"));
/** A request the bridge has not answered in this long is said to be slow (it stays in flight). */
static constexpr float GAcBookInFlightTimeoutSeconds = 3.0f;
/** The player's close hides the window this long at most, waiting for retail's window to hide. */
static constexpr float GAcBookCloseWaitSeconds = 5.0f;
/** A page's limit when the book gives none (the ACE world data's books take 1,000 characters a page but six). */
static constexpr int32 GAcBookFallbackCharsPerPage = 1000;

void UAcBookDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// Registered before this domain (AcBridgeSubsystem.cpp).
	Notifications = Owner.GetDomain<UAcNotificationsDomain>();
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		RegisterWindowHooks(*WindowManager);
	}
}

void UAcBookDomain::Deinitialize()
{
	OnBridgeLost();
	TeardownWindow();
	Notifications = nullptr;
	Subsystem = nullptr;
}

void UAcBookDomain::OnBridgeLost()
{
	// A new bridge publishes its own session; this one's book went with it.
	Session = FAcBookSessionState();
	bHaveSession = false;
	LastSessionSeq = 0u;
	Pending.Reset();
	InFlight.Reset();
	bPlayerClosing = false;
	bDraftBound = false;
	Draft.Reset();
	DraftBase.Reset();
	RetailFieldText.Reset();
	SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
	RefreshWindow();
}

void UAcBookDomain::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	// Opened only by the game; the frame's close, Escape and ac_ui all close it here, at once (ac_ui: closed).
	const TWeakObjectPtr<UAcBookDomain> Weak(this);
	FAcUiWindowHooks Hooks;
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcBookDomain* Domain = Weak.Get();
		if (!Domain || !Domain->Close())
		{
			return false;
		}
		Outcome.Via = TEXT("UAcBookDomain::Close");
		return true;
	};
	WindowManager.RegisterWindowHooks(GAcBookPanelId, MoveTemp(Hooks));
}

void UAcBookDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!Subsystem)
	{
		return;
	}
	bInWorld = Ctx.bInWorld;
	PlayerIid = Ctx.PlayerGuid;
	if (bHaveSession && Session.bNative && (!bInWorld || Ctx.BridgeEpoch != Session.BridgeEpoch))
	{
		OnBridgeLost();
	}
	// Read through the frame reader, which also maps the gallery's synthetic section; requests go through the input
	// writer, which never opens one (#2110).
	FAcBookSessionState NewSession;
	const FAcBridgeReader* Reader = Subsystem->GetReader();
	const bool bRead = Reader && Reader->ReadBookSession(LastSessionSeq, NewSession);
	Advance(bRead ? &NewSession : nullptr, Dt);
}

void UAcBookDomain::Advance(const FAcBookSessionState* InSession, float Dt)
{
	if (InSession)
	{
		ApplySession(*InSession);
	}
	Pump(Dt);
	if (Session.bCloseForRange && (!IsDraftDirty() || !IsBusy()))
	{
		Close();
	}
	if (bPlayerClosing)
	{
		if (!bHaveSession || !Session.bValid || !Session.bOpen || !Session.bShown)
		{
			// Retail's window hid (which closes the book): what the player asked for.
			bPlayerClosing = false;
		}
		else
		{
			PlayerClosingSeconds += Dt;
			if (PlayerClosingSeconds >= GAcBookCloseWaitSeconds)
			{
				// Retail's window never hid: the window comes back to say so, and a close still waiting for the
				// bridge never goes after it.
				Pending.RemoveAll([](const FBookRequest& Request)
				{
					return Request.Operation == AC_BOOK_OP_CLOSE;
				});
				bPlayerClosing = false;
				Say(LOCTEXT("CloseNoAnswer", "The book didn't close. Try again."), EAcUiTone::Warning);
			}
		}
	}
	RefreshWindow();
}

void UAcBookDomain::ApplySession(const FAcBookSessionState& InSession)
{
	const bool bHadSession = bHaveSession;
	const bool bBookChanged = !bHadSession || InSession.BridgeEpoch != Session.BridgeEpoch ||
		InSession.BookGeneration != Session.BookGeneration || InSession.bNative != Session.bNative;
	if (!bBookChanged && InSession.bNative && InSession.SourcePageCount < Session.SourcePageCount)
	{
		// A confirmed delete can move the next page into the same index. Its draft starts from its own text.
		bDraftBound = false;
	}
	Session = InSession;
	bHaveSession = true;
	SyncDraft();
	if (!bBookChanged)
	{
		return;
	}
	// Another book (or the same one opened again) replaces the one shown. Nothing asked for the last one goes to it:
	// the bridge would refuse it as stale, a close included, so a close the player made of the last book is over.
	const uint32 Epoch = Session.BridgeEpoch;
	const uint32 Generation = Session.BookGeneration;
	if (Session.bNative)
	{
		InFlight.Reset();
	}
	Pending.RemoveAll([Epoch, Generation](const FBookRequest& Request)
	{
		return Request.BridgeEpoch != Epoch || Request.BookGeneration != Generation;
	});
	bPlayerClosing = false;
	SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
}

bool UAcBookDomain::IsWindowShown() const
{
	return bInWorld && bHaveSession && Session.bValid && Session.bOpen && Session.bShown && !bPlayerClosing;
}

const FAcBookPageState* UAcBookDomain::FindCurrentPage() const
{
	return FindPage(Session.CurrentPage);
}

int32 UAcBookDomain::GetMenuPageCount() const
{
	return static_cast<int32>(FMath::Min(FMath::Max(Session.SourcePageCount, Session.MaxPages), AC_BOOK_MAX_PAGES));
}

const FAcBookPageState* UAcBookDomain::FindPage(int32 Page) const
{
	return Session.Pages.IsValidIndex(Page) ? &Session.Pages[Page] : nullptr;
}

bool UAcBookDomain::HasPreviousPage() const
{
	const int32 Target = Session.CurrentPage - 1;
	return IsWindowShown() && (!Session.bNative || !IsBusy()) && Session.Pages.IsValidIndex(Target);
}

bool UAcBookDomain::HasNextPage() const
{
	const int32 Target = Session.CurrentPage + 1;
	return IsWindowShown() && (!Session.bNative || !IsBusy()) && Session.Pages.IsValidIndex(Target);
}

bool UAcBookDomain::ShowPreviousPage()
{
	return HasPreviousPage() && TurnTo(Session.CurrentPage - 1);
}

bool UAcBookDomain::ShowNextPage()
{
	return HasNextPage() && TurnTo(Session.CurrentPage + 1);
}

bool UAcBookDomain::SelectPage(int32 Page)
{
	if (!IsWindowShown() || Page < 0 || Page == Session.CurrentPage || Session.bRequestPending)
	{
		return false;
	}
	if (FindPage(Page))
	{
		return TurnTo(Page);
	}
	const uint32 Entry = static_cast<uint32>(Page);
	if (Entry != Session.SourcePageCount || Entry >= Session.MaxPages)
	{
		return false;
	}
	return IsAddPageOffered() ? AddPage() : TurnTo(Page);
}

bool UAcBookDomain::IsAddPageOffered() const
{
	// Retail adds a page on a turn to numPages while the book has room (gmBookUI::SetCurPage); the window offers it
	// from the last page, or from a book with none.
	const int32 Count = static_cast<int32>(Session.SourcePageCount);
	return IsWindowShown() && Session.SourcePageCount < Session.MaxPages && Session.CurrentPage == Count - 1 &&
		AcServerFeatures::IsSupported(Subsystem, AcCore::EServerFeature::BookWriting);
}

bool UAcBookDomain::CanAddPage() const
{
	if (!IsAddPageOffered() || (Session.bNative && IsBusy()))
	{
		return false;
	}
	const FAcBookPageState* Last = FindCurrentPage();
	if (!Last)
	{
		return true;
	}
	// Retail refuses to add after the player's own page while its field is blank: the field holds the page's text, or
	// the draft once the save before the turn has put it there.
	const bool bOwn = PlayerIid != 0u ? Last->AuthorId == PlayerIid : Last->bEditable;
	return !bOwn || !AcBookCodePage::IsBlank(IsDraftDirty() ? Draft : Last->Text);
}

bool UAcBookDomain::AddPage()
{
	return CanAddPage() && TurnTo(static_cast<int32>(Session.SourcePageCount));
}

bool UAcBookDomain::IsPageEditable() const
{
	const FAcBookPageState* Page = FindCurrentPage();
	// A page the bridge cut short stays as it is: a save would put the cut text in place of the whole.
	return IsWindowShown() && Page && Page->bEditable && Page->bTextIncluded && !Page->bTextTruncated &&
		!Session.bRequestPending && AcServerFeatures::IsSupported(Subsystem, AcCore::EServerFeature::BookWriting);
}

bool UAcBookDomain::IsBusy() const
{
	return InFlight.IsSet() || !Pending.IsEmpty() || (Session.bNative && Session.bRequestPending);
}

void UAcBookDomain::SetDraft(const FString& Typed)
{
	if (!IsPageEditable() || IsBusy())
	{
		return;
	}
	SyncDraft();
	Draft = AcBookCodePage::FilterPageText(Typed, GetPageCharacterLimit());
}

int32 UAcBookDomain::GetPageCharacterLimit() const
{
	// The writer's buffer holds AC_BOOK_PAGE_TEXT_MAX bytes with no NUL; one byte a character (Windows-1252).
	constexpr int32 Most = static_cast<int32>(AC_BOOK_PAGE_TEXT_MAX) - 1;
	int32 Limit = Session.MaxCharsPerPage > 0u
		? static_cast<int32>(FMath::Min<uint32>(Session.MaxCharsPerPage, static_cast<uint32>(Most)))
		: GAcBookFallbackCharsPerPage;
	if (const FAcBookPageState* Page = FindCurrentPage())
	{
		// Neither the client nor the server caps a page, so one may hold more than its book's limit: an edit never
		// cuts what is already written.
		Limit = FMath::Max(Limit, FMath::Min(Page->Text.Len(), Most));
	}
	return Limit;
}

bool UAcBookDomain::IsDraftDirty() const
{
	const FAcBookPageState* Page = FindCurrentPage();
	return bDraftBound && Page && Page->bEditable && Page->bTextIncluded && !Page->bTextTruncated &&
		DraftEpoch == Session.BridgeEpoch && DraftGeneration == Session.BookGeneration &&
		DraftPage == Session.CurrentPage && !Draft.Equals(Page->Text, ESearchCase::CaseSensitive);
}

void UAcBookDomain::SyncDraft()
{
	const FAcBookPageState* Page = FindCurrentPage();
	const FString Published = Page ? Page->Text : FString();
	if (bDraftBound && DraftEpoch == Session.BridgeEpoch && DraftGeneration == Session.BookGeneration &&
		DraftPage == Session.CurrentPage)
	{
		if (Published.Equals(DraftBase, ESearchCase::CaseSensitive))
		{
			// The page is as it was: the player's draft stays. A save the client took leaves the page's own text as it
			// was until retail saves it on the turn, which shows another page.
			return;
		}
		// The page changed under the draft (its text came): an untouched draft follows it, the player's own stays.
		const bool bUntouched = Draft.Equals(DraftBase, ESearchCase::CaseSensitive);
		DraftBase = Published;
		RetailFieldText.Reset();
		if (bUntouched)
		{
			Draft = Published;
		}
		return;
	}
	// Another book or page: it starts from its own text.
	bDraftBound = true;
	DraftEpoch = Session.BridgeEpoch;
	DraftGeneration = Session.BookGeneration;
	DraftPage = Session.CurrentPage;
	DraftBase = Published;
	Draft = Published;
	RetailFieldText.Reset();
}

bool UAcBookDomain::TurnTo(int32 Page)
{
	if (Session.bNative)
	{
		if (IsBusy())
		{
			return false;
		}
		Queue(AC_BOOK_OP_SHOW_PAGE, Page, Draft);
		return true;
	}
	// The page's text goes into retail's field first, so retail's own turn saves it.
	QueueDraftSave();
	return ShowPage(Page);
}

void UAcBookDomain::QueueDraftSave()
{
	if (RetailFieldText ? !IsPageEditable() || RetailFieldText->Equals(Draft, ESearchCase::CaseSensitive)
		: !IsDraftDirty())
	{
		return;
	}
	const int32 Page = Session.CurrentPage;
	const uint32 Epoch = Session.BridgeEpoch;
	const uint32 Generation = Session.BookGeneration;
	const FString& Text = Draft;
	const auto IsSameSave = [Page, Epoch, Generation, &Text](const FBookRequest& Request)
	{
		return Request.Operation == AC_BOOK_OP_SET_PAGE_TEXT && Request.Page == Page && Request.BridgeEpoch == Epoch &&
			Request.BookGeneration == Generation && Request.Text.Equals(Text, ESearchCase::CaseSensitive);
	};
	if ((InFlight.IsSet() && IsSameSave(InFlight.GetValue())) || Pending.ContainsByPredicate(IsSameSave))
	{
		// On its way already: the turn or close goes behind it.
		return;
	}
	Queue(AC_BOOK_OP_SET_PAGE_TEXT, Page, Draft);
}

bool UAcBookDomain::ShowPage(int32 Page)
{
	const uint32 Epoch = Session.BridgeEpoch;
	const uint32 Generation = Session.BookGeneration;
	const auto IsSamePage = [Page, Epoch, Generation](const FBookRequest& Request)
	{
		return Request.Operation == AC_BOOK_OP_SHOW_PAGE && Request.Page == Page && Request.BridgeEpoch == Epoch &&
			Request.BookGeneration == Generation;
	};
	if (InFlight.IsSet() && IsSamePage(InFlight.GetValue()))
	{
		// Asked already: the window turns when the client has.
		Pending.RemoveAll([](const FBookRequest& Request) { return Request.Operation == AC_BOOK_OP_SHOW_PAGE; });
		RefreshWindow();
		return true;
	}
	if (Pending.ContainsByPredicate(IsSamePage))
	{
		return true;
	}
	// A page turn not sent yet is replaced by this one: only the page asked for last goes.
	Pending.RemoveAll([](const FBookRequest& Request) { return Request.Operation == AC_BOOK_OP_SHOW_PAGE; });
	if (Page == Session.CurrentPage && !InFlight.IsSet())
	{
		// Back to the page shown before anything was sent: nothing to ask.
		RefreshWindow();
		return true;
	}
	Queue(AC_BOOK_OP_SHOW_PAGE, Page);
	return true;
}

bool UAcBookDomain::Close()
{
	if (!IsWindowShown())
	{
		return false;
	}
	if (Session.bNative)
	{
		Queue(AC_BOOK_OP_CLOSE, 0, Draft);
		bPlayerClosing = true;
		PlayerClosingSeconds = 0.0f;
		RefreshWindow();
		return true;
	}
	// The window goes at once; retail's is hidden too, and its own visibility handler closes the book, saving the page
	// shown with the text its field holds: the draft goes there first.
	Pending.RemoveAll([](const FBookRequest& Request) { return Request.Operation == AC_BOOK_OP_SHOW_PAGE; });
	QueueDraftSave();
	bPlayerClosing = true;
	PlayerClosingSeconds = 0.0f;
	Queue(AC_BOOK_OP_CLOSE, 0);
	return true;
}

void UAcBookDomain::Queue(uint32 Operation, int32 Page, const FString& Text)
{
	// A new request: the footer's last line has been read.
	SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
	const bool bSave = Session.bNative && IsPageEditable() && !IsBusy();
	FBookRequest& Queued = Pending.AddDefaulted_GetRef();
	Queued.Operation = Operation;
	Queued.Page = Page;
	Queued.Text = Text;
	Queued.BookIid = Session.BookIid;
	Queued.CurrentPage = Session.CurrentPage;
	Queued.bSave = bSave;
	Queued.BridgeEpoch = Session.BridgeEpoch;
	Queued.BookGeneration = Session.BookGeneration;
	Pump(0.0f);
	RefreshWindow();
}

void UAcBookDomain::Pump(float Dt)
{
	if (InFlight.IsSet())
	{
		InFlight->Seconds += Dt;
		if (bHaveSession && Session.LastRequestSeq == InFlight->Seq)
		{
			const FBookRequest Answered = InFlight.GetValue();
			InFlight.Reset();
			Resolve(Answered, Session.LastResult, Session.LastRefusal);
		}
		else if (InFlight->Seconds >= GAcBookInFlightTimeoutSeconds && !InFlight->bSaidLate)
		{
			// Published, so the bridge may still apply it: it stays in flight (nothing else is sent behind it) until the
			// bridge answers or goes away (OnBridgeLost), and the player is told it is slow.
			InFlight->bSaidLate = true;
			Say(LOCTEXT("NoAnswer", "The book hasn't answered yet."), EAcUiTone::Warning);
		}
	}
	while (!InFlight.IsSet() && !Pending.IsEmpty())
	{
		FBookRequest Next = Pending[0];
		if ((Next.Operation == AC_BOOK_OP_SHOW_PAGE || Next.Operation == AC_BOOK_OP_SET_PAGE_TEXT) &&
			Session.bRequestPending)
		{
			// Retail's window waits on the server (a page's text, an added page): its SetCurPage would ignore a turn
			// now, and the bridge refuses a page's text.
			break;
		}
		if (!Send(Next))
		{
			// The bridge has not taken the last request yet (or is gone): try again next tick.
			break;
		}
		Pending.RemoveAt(0);
		InFlight = Next;
	}
}

bool UAcBookDomain::Send(FBookRequest& Request)
{
	// Sent for the book it was asked for, never the current one: the bridge refuses it as stale for any other.
#if WITH_DEV_AUTOMATION_TESTS
	if (RequestSinkForTesting)
	{
		return RequestSinkForTesting(Request.BridgeEpoch, Request.BookGeneration, Request.Operation, Request.Page,
			Request.Text, Request.Seq);
	}
#endif
	if (Session.bNative)
	{
		UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		if (!Lobby)
		{
			return false;
		}
		FAcNativeBookCommand Command;
		Command.BookId = Request.BookIid;
		Command.OpenGeneration = Request.BookGeneration;
		Command.CurrentPage = Request.CurrentPage;
		Command.TargetPage = Request.Page;
		Command.bClose = Request.Operation == AC_BOOK_OP_CLOSE;
		Command.bSave = Request.bSave;
		if (Command.bSave)
		{
			char Bytes[AC_BOOK_PAGE_TEXT_MAX];
			int32 Length = 0;
			if (!AcBookCodePage::Encode(Request.Text, Bytes, UE_ARRAY_COUNT(Bytes), Length))
			{
				return false;
			}
			Command.Text.assign(Bytes, Length);
		}
		return Lobby->RequestNativeBook(Request.BridgeEpoch, MoveTemp(Command), Request.Seq);
	}
	FAcBridgeInputWriter* Writer = Subsystem ? Subsystem->GetInputWriter() : nullptr;
	if (!Writer || !Writer->EnsureOpen())
	{
		return false;
	}
	if (Request.Operation == AC_BOOK_OP_SET_PAGE_TEXT)
	{
		return Writer->SubmitBookPageText(Request.BridgeEpoch, Request.BookGeneration, Request.Page, Request.Text,
			Request.Seq);
	}
	return Writer->SubmitBookRequest(Request.BridgeEpoch, Request.BookGeneration, Request.Operation, Request.Page,
		Request.Seq);
}

void UAcBookDomain::Resolve(const FBookRequest& Request, uint32 Result, uint32 Refusal)
{
	if (Result == AC_BOOK_RESULT_DONE && Request.Operation == AC_BOOK_OP_SET_PAGE_TEXT && bDraftBound &&
		Request.BridgeEpoch == DraftEpoch && Request.BookGeneration == DraftGeneration && Request.Page == DraftPage)
	{
		RetailFieldText = Request.Text;
	}
	if (Result != AC_BOOK_RESULT_REFUSED || Refusal == AC_BOOK_REFUSAL_STALE)
	{
		// Done, or asked of a book that has gone: the session shows what is.
		return;
	}
	if (Request.Operation == AC_BOOK_OP_SET_PAGE_TEXT)
	{
		// The page's text did not go into retail's field, so a turn or close now would leave the page as it was: what
		// waited behind it does not go, the window stays (or comes back), and the draft stays to try again.
		const uint32 Epoch = Request.BridgeEpoch;
		const uint32 Generation = Request.BookGeneration;
		Pending.RemoveAll([Epoch, Generation](const FBookRequest& Queued)
		{
			return Queued.BridgeEpoch == Epoch && Queued.BookGeneration == Generation;
		});
		bPlayerClosing = false;
		Say(LOCTEXT("SaveRefused", "Your page couldn't be saved. Try again."), EAcUiTone::Warning);
		return;
	}
	if (Request.Operation == AC_BOOK_OP_CLOSE)
	{
		if (!Session.bValid || !Session.bOpen || !Session.bShown)
		{
			// Hidden already: what the player asked for.
			return;
		}
		// Retail's window is still up: this one comes back to say so.
		bPlayerClosing = false;
		Say(LOCTEXT("CloseNoAnswer", "The book didn't close. Try again."), EAcUiTone::Warning);
		return;
	}
	Say(LOCTEXT("PageRefused", "The page didn't turn. Try again."), EAcUiTone::Warning);
}

void UAcBookDomain::Say(const FText& Text, EAcUiTone Tone)
{
	if (IsWindowShown())
	{
		SetStatus(Text, Tone);
		RefreshWindow();
	}
	else if (Notifications)
	{
		Notifications->Post(Text, EAcNotificationSeverity::Warning);
	}
}

void UAcBookDomain::SetStatus(const FText& Text, EAcUiTone Tone)
{
	Status = Text;
	StatusTone = Tone;
}

void UAcBookDomain::RefreshWindow()
{
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	const bool bOriginal = Legacy && Legacy->GetHudPresentationMode() != EAcLegacyViewMode::Remastered;
	if (bOriginal)
	{
		TeardownWindow();
		UWorld* World = Subsystem->GetWorld();
		UAcRetailUiDomain* Host = Subsystem->GetDomain<UAcRetailUiDomain>();
		if (Legacy->IsRetailUiHosted() && IsWindowShown() && World && Host)
		{
			if (!RetailPage)
			{
				RetailPage = NewObject<UAcRetailBookPage>(this);
			}
			RetailPage->Sync(*World, *this, *Host, Legacy->GetNativeUiPreviewAppearance());
			return;
		}
	}
	if (RetailPage)
	{
		RetailPage->Release();
		RetailPage = nullptr;
	}
	if (bOriginal)
	{
		return;
	}
	if (IsWindowShown())
	{
		EnsureWindow();
	}
	if (Window)
	{
		Window->Refresh();
	}
	if (!IsWindowShown())
	{
		TeardownWindow();
	}
}

void UAcBookDomain::EnsureWindow()
{
	if (Window)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	Window = CreateWidget<UAcBookWidget>(World, UAcBookWidget::StaticClass());
	if (Window)
	{
		Window->SetBookDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, Window);
	}
}

void UAcBookDomain::TeardownWindow()
{
	if (Window && !bWindowInjected)
	{
		Window->RemoveFromParent();
		Window->SetBookDomain(nullptr);
		Window = nullptr;
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcBookDomain::ConnectForTesting(UAcBookWidget* InWindow, UAcNotificationsDomain* InNotifications,
	TFunction<bool(uint32 BridgeEpoch, uint32 BookGeneration, uint32 Operation, int32 Page, const FString& Text,
		uint32& OutPublishSeq)> RequestSink)
{
	Window = InWindow;
	bWindowInjected = InWindow != nullptr;
	if (Window)
	{
		Window->SetBookDomain(this);
	}
	Notifications = InNotifications;
	RequestSinkForTesting = MoveTemp(RequestSink);
}

void UAcBookDomain::ApplyForTesting(const FAcBookSessionState* InSession, bool bInWorldNow, float Dt)
{
	bInWorld = bInWorldNow;
	Advance(InSession, Dt);
}
#endif

#undef LOCTEXT_NAMESPACE
