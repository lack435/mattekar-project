// #3987 (v159): the book being read, from retail's book window; requests go through FAcBridgeInputWriter::SubmitBookRequest
// (and v160's page text through SubmitBookPageText). Its words are Windows-1252, decoded by AcBookCodePage.

#include "AcBookSessionState.h"
#include "AcBookCodePage.h"
#include "AcBridgeReader.h"
#include "AcBridgeReaderScratch.h"
#include "HAL/PlatformMisc.h"

/** The bytes before Buffer's first NUL, or INDEX_NONE when it has none inside Capacity. */
static int32 AcBookTerminatedLength(const char* Buffer, int32 Capacity)
{
	for (int32 Index = 0; Index < Capacity; ++Index)
	{
		if (Buffer[Index] == '\0')
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

bool FAcBridgeReader::ReadBridgeBookSession(uint32& InOutLastSeq, FAcBookSessionState& Out) const
{
	if (!Shared || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const AcBookSession& Live = Shared->book.session;
	// The session is 213 KB: copied whole into the reader's scratch before any count is trusted, so a publish that
	// starts under the copy can never steer a read past a buffer (the seqlock is the memory-safety boundary).
	AcBookSession* Copy = GetScratch().GetBook();
	for (int32 Attempt = 0; Attempt < 4; ++Attempt)
	{
		const uint32 Seq = Live.seq;
		if (Seq == 0u || (Seq & 1u) != 0u)
		{
			continue;
		}
		if (Seq == InOutLastSeq)
		{
			return false;
		}
		FPlatformMisc::MemoryBarrier();
		FMemory::Memcpy(Copy, &Live, sizeof(AcBookSession));
		FPlatformMisc::MemoryBarrier();
		if (Live.seq != Seq || Copy->seq != Seq)
		{
			continue;
		}
		InOutLastSeq = Seq;
		const AcBookSession& Session = *Copy;
		// A malformed publish is consumed and reads as no window: nothing to show and nothing to ask of it.
		Out = FAcBookSessionState();
		Out.BridgeEpoch = Session.bridge_epoch;
		constexpr uint32 KnownFlags = AC_BOOK_VALID | AC_BOOK_OPEN | AC_BOOK_SHOWN | AC_BOOK_TRUNCATED |
			AC_BOOK_REQUEST_PENDING;
		constexpr uint32 KnownPageFlags = AC_BOOK_PAGE_TEXT_INCLUDED | AC_BOOK_PAGE_EDITABLE |
			AC_BOOK_PAGE_TEXT_TRUNCATED | AC_BOOK_PAGE_AUTHOR_TRUNCATED;
		if (Session.schema != AC_BOOK_SCHEMA || (Session.flags & ~KnownFlags) != 0u ||
			(Session.flags & AC_BOOK_VALID) == 0u || Session.page_count > AC_BOOK_MAX_PAGES ||
			Session.current_page < -1)
		{
			return true;
		}
		const int32 TitleLength = AcBookTerminatedLength(Session.title, AC_BOOK_TITLE_MAX);
		const int32 ScribeLength = AcBookTerminatedLength(Session.scribe_name, AC_BOOK_AUTHOR_MAX);
		if (TitleLength == INDEX_NONE || ScribeLength == INDEX_NONE)
		{
			return true;
		}
		FAcBookSessionState Tmp;
		Tmp.Pages.Reserve(static_cast<int32>(Session.page_count));
		for (uint32 Index = 0u; Index < Session.page_count; ++Index)
		{
			const AcBookPage& Page = Session.pages[Index];
			const int32 AuthorLength = AcBookTerminatedLength(Page.author, AC_BOOK_AUTHOR_MAX);
			if ((Page.flags & ~KnownPageFlags) != 0u || Page.text_length >= AC_BOOK_PAGE_TEXT_MAX ||
				Page.text[Page.text_length] != '\0' || AuthorLength == INDEX_NONE)
			{
				return true;
			}
			FAcBookPageState& State = Tmp.Pages.AddDefaulted_GetRef();
			State.AuthorId = Page.author_id;
			State.bTextIncluded = (Page.flags & AC_BOOK_PAGE_TEXT_INCLUDED) != 0u;
			State.bEditable = (Page.flags & AC_BOOK_PAGE_EDITABLE) != 0u;
			State.bTextTruncated = (Page.flags & AC_BOOK_PAGE_TEXT_TRUNCATED) != 0u;
			State.bAuthorTruncated = (Page.flags & AC_BOOK_PAGE_AUTHOR_TRUNCATED) != 0u;
			State.Author = AcBookCodePage::Decode(Page.author, AuthorLength);
			// Bounded by text_length (its NUL checked above); a page whose text has not come has none.
			if (State.bTextIncluded)
			{
				State.Text = AcBookCodePage::Decode(Page.text, static_cast<int32>(Page.text_length));
			}
		}
		Tmp.bValid = true;
		Tmp.bOpen = (Session.flags & AC_BOOK_OPEN) != 0u && Session.book_iid != 0u;
		Tmp.bShown = (Session.flags & AC_BOOK_SHOWN) != 0u;
		Tmp.bTruncated = (Session.flags & AC_BOOK_TRUNCATED) != 0u;
		Tmp.bRequestPending = (Session.flags & AC_BOOK_REQUEST_PENDING) != 0u;
		Tmp.BridgeEpoch = Session.bridge_epoch;
		Tmp.BookIid = Session.book_iid;
		Tmp.BookGeneration = Session.book_generation;
		Tmp.MaxPages = Session.max_pages;
		Tmp.MaxCharsPerPage = Session.max_chars_per_page;
		Tmp.SourcePageCount = Session.source_page_count;
		Tmp.CurrentPage = Session.current_page;
		Tmp.ScribeId = Session.scribe_id;
		Tmp.LastRequestSeq = Session.last_request_seq;
		Tmp.LastResult = Session.last_result;
		Tmp.LastRefusal = Session.last_refusal;
		Tmp.Title = AcBookCodePage::Decode(Session.title, TitleLength);
		Tmp.ScribeName = AcBookCodePage::Decode(Session.scribe_name, ScribeLength);
		Out = MoveTemp(Tmp);
		return true;
	}
	return false;
}
