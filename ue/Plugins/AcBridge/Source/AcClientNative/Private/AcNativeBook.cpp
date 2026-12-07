#include "AcNativeBook.h"

#include "AcCore/AcShadowState.h"
#include "Math/UnrealMathUtility.h"
#include "ac_bridge_protocol.h"

using AcCore::EBookActionType;

static constexpr double NativeBookReplySeconds = 6.0;

static bool IsBookTextBlank(std::string_view Text)
{
	return Text.find_first_not_of(" \n") == std::string_view::npos;
}

bool FAcNativeBook::IsWaitingForContents(uint32 BookId) const
{
	const FReply* Reply = Replies.Find(BookId);
	return Reply && Reply->Action == EBookActionType::Contents;
}

void FAcNativeBook::ExpectUse(uint32 BookId, double Deadline)
{
	ExpectedUse = BookId;
	UseDeadline = Deadline;
}

void FAcNativeBook::Request(EBookActionType Action, int32 Page)
{
	Requested = FReply{Action, Snapshot.OpenGeneration, Page, 0.0};
	Snapshot.bRequestPending = true;
}

void FAcNativeBook::Select(int32 Page)
{
	const int32 Count = static_cast<int32>(Snapshot.Contents.Pages.size());
	if (Page == Count && Count < Snapshot.Contents.PageLimit)
	{
		Request(EBookActionType::AddPage, Page);
		return;
	}
	Snapshot.CurrentPage = Count ? FMath::Clamp(Page, 0, Count - 1) : -1;
	if (Snapshot.CurrentPage >= 0 && !Snapshot.Contents.Pages[Snapshot.CurrentPage].TextIncluded)
	{
		Request(EBookActionType::PageData, Snapshot.CurrentPage);
	}
}

void FAcNativeBook::Open(const AcCore::FShadowState& World, const AcCore::FShadowBook& Wire)
{
	const uint32 Generation = Snapshot.OpenGeneration + 1;
	Snapshot = {};
	Requested.reset();
	Snapshot.bOpen = true;
	Snapshot.BookId = Wire.BookId;
	Snapshot.OpenGeneration = Generation;
	Snapshot.PlayerId = World.GetPlayerId();
	Snapshot.Title = World.GetBookTitle().value_or(std::string_view{});
	Snapshot.Contents = Wire.Contents;
	RangeCheck = {};
	ApproachRangeMeters.reset();
	// The stock library book closes on leaving range. Loose, pickupable books and letters stay open.
	constexpr uint32 CannotPickUp = 0x04u;
	if (const auto Found = World.GetObjects().find(Wire.BookId); Found != World.GetObjects().end() &&
		(Found->second.Description.Weenie.DescriptionFlags & CannotPickUp) && !World.IsItemOwned(Wire.BookId))
	{
		ApproachRangeMeters = Found->second.Description.Weenie.UseRadius;
	}
	const FReply* Previous = Replies.Find(Wire.BookId);
	if (Snapshot.Contents.Pages.empty() && Previous && Previous->Action == EBookActionType::AddPage)
	{
		// The earlier append may still change the book. Read it before offering another append.
		Request(EBookActionType::Contents, 0);
	}
	else
	{
		Select(0);
	}
	++Revision;
}

void FAcNativeBook::CheckRange(const AcCore::FShadowState& World, AcCore::FPlayerMovement& Player,
	const AcCore::FPlayerMovementSnapshot& Movement, double Now)
{
	if (Snapshot.bOpen && ApproachRangeMeters &&
		RangeCheck.HasLeft(Snapshot.BookId, *ApproachRangeMeters, World, Player, Movement, Now))
	{
		// The viewer owns the current draft. Ask it to close through the usual save-and-close command.
		Snapshot.bCloseForRange = true;
		++Revision;
	}
}

void FAcNativeBook::ObserveContents(const AcCore::FShadowState& World, const AcCore::FBookEvent& Event, double Now)
{
	const std::optional<AcCore::FShadowBook>& Wire = World.GetBook();
	if (!Wire || Wire->BookId != Event.BookId)
	{
		return;
	}
	if (const FReply* Found = Replies.Find(Event.BookId); Found && Found->Action == EBookActionType::Contents)
	{
		const FReply Reply = *Found;
		Replies.Remove(Event.BookId);
		if (Reply.Deadline && Snapshot.bOpen && Snapshot.BookId == Event.BookId &&
			Reply.Generation == Snapshot.OpenGeneration)
		{
			Snapshot.Contents = Wire->Contents;
			Snapshot.Title = World.GetBookTitle().value_or(std::string_view{});
			Snapshot.bRequestPending = false;
			if (Snapshot.Contents.Pages.empty())
			{
				Snapshot.CurrentPage = -1;
			}
			else
			{
				Select(FMath::Clamp(Reply.Page, 0, static_cast<int32>(Snapshot.Contents.Pages.size()) - 1));
			}
			++Revision;
		}
		return;
	}
	if (ExpectedUse == Event.BookId && Now <= UseDeadline)
	{
		ExpectedUse = 0;
		Open(World, *Wire);
	}
}

void FAcNativeBook::CompleteAdd(const AcCore::FShadowState& World, int32 Page)
{
	AcCore::FBookPage Blank;
	Blank.AuthorId = Snapshot.PlayerId;
	if (const std::optional<AcCore::FPlayerDescriptionQualities>& Qualities = World.GetQualities())
	{
		constexpr uint32 NameQuality = 1;
		const auto& Strings = Qualities->Properties.Strings.Entries;
		if (const auto Name = Strings.find(NameQuality); Name != Strings.end())
		{
			Blank.AuthorName = Name->second.Text;
		}
	}
	Snapshot.Contents.Pages.push_back(std::move(Blank));
	Snapshot.CurrentPage = Page;
}

void FAcNativeBook::ObservePageReply(const AcCore::FShadowState& World, const AcCore::FBookEvent& Event)
{
	const FReply* Found = Replies.Find(Event.BookId);
	if (!Found)
	{
		return;
	}
	const AcCore::FBookPageResponse* Data = std::get_if<AcCore::FBookPageResponse>(&Event.Payload);
	const AcCore::FBookPageMutation* Mutation = std::get_if<AcCore::FBookPageMutation>(&Event.Payload);
	const AcCore::EBookEventType Type = static_cast<AcCore::EBookEventType>(Event.Envelope.EventType);
	const bool bAdd = Found->Action == EBookActionType::AddPage && Mutation &&
		Type == AcCore::EBookEventType::AddPageResponse;
	const bool bDelete = Found->Action == EBookActionType::DeletePage && Mutation &&
		Type == AcCore::EBookEventType::DeletePageResponse && Mutation->PageIndex == Found->Page;
	const bool bFetch = Found->Action == EBookActionType::PageData && Data && Data->PageIndex == Found->Page;
	if (!bAdd && !bDelete && !bFetch)
	{
		return;
	}
	const FReply Reply = *Found;
	Replies.Remove(Event.BookId);
	if ((!Reply.Deadline && !bDelete) || !Snapshot.bOpen || Snapshot.BookId != Event.BookId ||
		Reply.Generation != Snapshot.OpenGeneration)
	{
		return;
	}
	Snapshot.bRequestPending = false;
	if (bAdd)
	{
		if (Mutation->Result && Mutation->PageIndex == Reply.Page &&
			Reply.Page == static_cast<int32>(Snapshot.Contents.Pages.size()))
		{
			CompleteAdd(World, Reply.Page);
		}
		else
		{
			Request(EBookActionType::Contents, Snapshot.CurrentPage);
		}
	}
	else if (bDelete)
	{
		if (!Mutation->Result)
		{
			Request(EBookActionType::Contents, Snapshot.CurrentPage);
		}
		else
		{
			Snapshot.Contents.Pages.erase(Snapshot.Contents.Pages.begin() + Reply.Page);
			Select(Reply.TargetPage - (Reply.TargetPage > Reply.Page ? 1 : 0));
		}
	}
	else if (Data && Reply.Page >= 0 &&
		static_cast<size_t>(Reply.Page) < Snapshot.Contents.Pages.size())
	{
		Snapshot.Contents.Pages[Reply.Page] = Data->Page;
	}
	++Revision;
}

void FAcNativeBook::Observe(const AcCore::FShadowState& World, const AcCore::FInboundMessage& Message, double Now)
{
	const AcCore::FBookEvent* Event = std::get_if<AcCore::FBookEvent>(&Message.Payload);
	if (!Event || !Event->BookId || !World.GetPlayerId() || Message.ObjectId != World.GetPlayerId())
	{
		return;
	}
	if (Event->Envelope.EventType == static_cast<uint32>(AcCore::EBookEventType::Contents))
	{
		ObserveContents(World, *Event, Now);
	}
	else
	{
		ObservePageReply(World, *Event);
	}
}

void FAcNativeBook::Tick(double Now, FSend Send)
{
	for (TPair<uint32, FReply>& Entry : Replies)
	{
		FReply& Reply = Entry.Value;
		if (Reply.Deadline && Now >= Reply.Deadline)
		{
			Reply.Deadline = 0.0;
			if (Snapshot.bOpen && Entry.Key == Snapshot.BookId && Reply.Generation == Snapshot.OpenGeneration)
			{
				Snapshot.bRequestPending = false;
				++Revision;
			}
		}
	}
	if (!Requested || !Snapshot.bOpen)
	{
		return;
	}
	const uint32 BookId = Snapshot.BookId;
	if (Requested->Action == EBookActionType::Contents && ExpectedUse == BookId && Now <= UseDeadline)
	{
		return;
	}
	if (Replies.Contains(BookId))
	{
		// Wait even after a timeout: an old untagged reply must drain before this request goes out.
		return;
	}
	FReply Reply = *Requested;
	Requested.reset();
	Reply.Deadline = Now + NativeBookReplySeconds;
	Replies.Add(BookId, Reply);
	if (!Send(Reply.Action, BookId, Reply.Page, {}))
	{
		Replies.Remove(BookId);
		Snapshot.bRequestPending = false;
		++Revision;
	}
}

bool FAcNativeBook::SavePage(const FAcNativeBookCommand& Command, FSend Send)
{
	if (!Command.bSave || Command.CurrentPage != Snapshot.CurrentPage ||
		Snapshot.bRequestPending || Snapshot.CurrentPage < 0)
	{
		return true;
	}
	const int32 Page = Snapshot.CurrentPage;
	const AcCore::FBookPage& Current = Snapshot.Contents.Pages[Page];
	const bool bOwn = Current.AuthorId == Snapshot.PlayerId;
	if (!Current.TextIncluded || (!bOwn && !Current.IgnoreAuthor))
	{
		return true;
	}
	const bool bDelete = bOwn && IsBookTextBlank(Command.Text);
	const EBookActionType Type = bDelete ? EBookActionType::DeletePage : EBookActionType::ModifyPage;
	if (bDelete && Replies.Contains(Command.BookId))
	{
		return false;
	}
	if (!Send(Type, Command.BookId, Page, Command.Text))
	{
		return false;
	}
	if (bDelete)
	{
		Replies.Add(Command.BookId, FReply{Type, Snapshot.OpenGeneration, Page, 0.0, Command.TargetPage});
		Snapshot.bRequestPending = true;
	}
	else
	{
		Snapshot.Contents.Pages[Page].Text = Command.Text;
	}
	return true;
}

void FAcNativeBook::Apply(const FAcNativeBookCommand& Command, FSend Send)
{
	if (!Snapshot.bOpen || Command.BookId != Snapshot.BookId || Command.OpenGeneration != Snapshot.OpenGeneration)
	{
		return;
	}
	Snapshot.LastRequest = Command.Request;
	Snapshot.LastRefusal = AC_BOOK_REFUSAL_NONE;
	if (Command.bClose)
	{
		Snapshot.bCloseForRange = false;
	}
	++Revision;
	const int32 Count = static_cast<int32>(Snapshot.Contents.Pages.size());
	if (Command.CurrentPage != Snapshot.CurrentPage && !Command.bClose)
	{
		Snapshot.LastRefusal = AC_BOOK_REFUSAL_NOT_SHOWN;
		return;
	}
	const int32 Target = Command.TargetPage;
	if (!Command.bClose && (Snapshot.bRequestPending || Target < 0 ||
		Target > Count || (Target == Count && Count >= Snapshot.Contents.PageLimit)))
	{
		Snapshot.LastRefusal = Snapshot.bRequestPending ? AC_BOOK_REFUSAL_PENDING : AC_BOOK_REFUSAL_NO_PAGE;
		return;
	}
	if (!Command.bClose && Target == Count && Snapshot.CurrentPage == Count - 1 && Count > 0)
	{
		const AcCore::FBookPage& Last = Snapshot.Contents.Pages.back();
		if (Last.AuthorId == Snapshot.PlayerId && IsBookTextBlank(Command.bSave ? Command.Text : Last.Text))
		{
			Snapshot.LastRefusal = AC_BOOK_REFUSAL_NO_PAGE;
			return;
		}
	}
	if (!SavePage(Command, Send))
	{
		Snapshot.LastRefusal = AC_BOOK_REFUSAL_UNAVAILABLE;
		return;
	}
	if (Command.bClose)
	{
		Snapshot.bOpen = false;
		Snapshot.bRequestPending = false;
		Requested.reset();
	}
	else if (!Snapshot.bRequestPending)
	{
		Select(Target);
	}
}
