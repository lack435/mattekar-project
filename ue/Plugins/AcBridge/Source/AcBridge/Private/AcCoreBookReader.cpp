#include "AcBookCodePage.h"
#include "AcBookSessionState.h"
#include "AcBridgeReader.h"
#include "AcCore/AcShadowState.h"
#include "AcDomainSources.h"

static bool ProjectCoreBookPage(const AcCore::FBookPage& Wire, FAcBookPageState& InOutPage)
{
	const bool bTextIncluded = Wire.TextIncluded != 0;
	if (Wire.AuthorId != InOutPage.AuthorId || bTextIncluded != InOutPage.bTextIncluded ||
		InOutPage.bAuthorTruncated || InOutPage.bTextTruncated ||
		Wire.AuthorName.size() >= AC_BOOK_AUTHOR_MAX ||
		Wire.Text.size() >= AC_BOOK_PAGE_TEXT_MAX)
	{
		return false;
	}
	FString Author = AcBookCodePage::Decode(Wire.AuthorName.data(), static_cast<int32>(Wire.AuthorName.size()));
	FString Text;
	if (bTextIncluded)
	{
		Text = AcBookCodePage::Decode(Wire.Text.data(), static_cast<int32>(Wire.Text.size()));
	}
	if (Author != InOutPage.Author || Text != InOutPage.Text)
	{
		return false;
	}
	InOutPage.AuthorId = Wire.AuthorId;
	InOutPage.bTextIncluded = bTextIncluded;
	InOutPage.Author = MoveTemp(Author);
	InOutPage.Text = MoveTemp(Text);
	return true;
}

static bool ProjectCoreBookContents(const AcCore::FShadowBook& Wire, FAcBookSessionState& InOutBook)
{
	const AcCore::FBookContents& Contents = Wire.Contents;
	const uint32 PageLimit = static_cast<uint32>(Contents.PageLimit);
	const uint32 CharacterLimit = static_cast<uint32>(Contents.CharactersPerPage);
	if (!InOutBook.bValid || !InOutBook.bOpen || !InOutBook.bShown || InOutBook.bTruncated ||
		!InOutBook.BookGeneration || Wire.BookId != InOutBook.BookIid ||
		PageLimit != InOutBook.MaxPages || CharacterLimit != InOutBook.MaxCharsPerPage ||
		Contents.ScribeId != InOutBook.ScribeId || Contents.Pages.size() != InOutBook.SourcePageCount ||
		Contents.Pages.size() != static_cast<size_t>(InOutBook.Pages.Num()) ||
		Contents.ScribeName.size() >= AC_BOOK_AUTHOR_MAX ||
		(Contents.ScribeId && Contents.Inscription.size() >= AC_BOOK_TITLE_MAX))
	{
		return false;
	}
	FString Scribe = AcBookCodePage::Decode(Contents.ScribeName.data(),
		static_cast<int32>(Contents.ScribeName.size()));
	if (Scribe != InOutBook.ScribeName)
	{
		return false;
	}
	if (Contents.ScribeId)
	{
		FString Title = AcBookCodePage::Decode(Contents.Inscription.data(),
			static_cast<int32>(Contents.Inscription.size()));
		if (Title != InOutBook.Title)
		{
			return false;
		}
		InOutBook.Title = MoveTemp(Title);
	}
	for (int32 Index = 0; Index < InOutBook.Pages.Num(); ++Index)
	{
		if (!ProjectCoreBookPage(Contents.Pages[Index], InOutBook.Pages[Index]))
		{
			return false;
		}
	}
	InOutBook.MaxPages = PageLimit;
	InOutBook.BookIid = Wire.BookId;
	InOutBook.MaxCharsPerPage = CharacterLimit;
	InOutBook.ScribeId = Contents.ScribeId;
	InOutBook.ScribeName = MoveTemp(Scribe);
	InOutBook.SourcePageCount = static_cast<uint32>(Contents.Pages.size());
	return true;
}

void FAcBridgeReader::ClearCoreBook()
{
	CoreBookSequence = 0;
	SampledBookSequence = 0;
	SampledBookRevision = 0;
	BookBridgeEpoch = 0;
}

uint32 FAcBridgeReader::GetCoreBookSequence() const
{
	return Shared && Shared->book.session.seq == CoreBookSequence ? CoreBookSequence : 0;
}

bool FAcBridgeReader::HasCoreBook() const
{
	return GetCoreBookSequence() != 0u;
}

void FAcBridgeReader::PublishCoreBook(const AcCore::FShadowState& State, uint32 BridgeEpoch)
{
	const std::optional<AcCore::FShadowBook>& Wire = State.GetBook();
	if (!AcDomainSources::UsesCore(EAcStoredDomain::Books) || !Shared || !Wire)
	{
		ClearCoreBook();
		return;
	}
	if (BookBridgeEpoch != BridgeEpoch)
	{
		ClearCoreBook();
		BookBridgeEpoch = BridgeEpoch;
	}
	const uint32 LiveSequence = Shared->book.session.seq;
	// A wire page can arrive before retail publishes it. Keep the matching view
	// and retry an unpaired publication only when the book or the bridge changes.
	if (!LiveSequence || (LiveSequence & 1u) || GetCoreBookSequence() ||
		(LiveSequence == SampledBookSequence && Wire->Revision == SampledBookRevision))
	{
		return;
	}
	FAcBookSessionState Retail;
	uint32 Sequence = 0;
	if (!ReadBridgeBookSession(Sequence, Retail))
	{
		return;
	}
	SampledBookSequence = Sequence;
	SampledBookRevision = Wire->Revision;
	CoreBookSequence = 0;
	if (Retail.BridgeEpoch == BridgeEpoch && ProjectCoreBookContents(*Wire, Retail))
	{
		if (!CoreBook)
		{
			CoreBook = MakeUnique<FAcBookSessionState>();
		}
		*CoreBook = MoveTemp(Retail);
		CoreBookSequence = Sequence;
	}
}
