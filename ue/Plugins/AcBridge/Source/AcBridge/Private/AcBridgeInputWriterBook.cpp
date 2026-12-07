// #3987 (v159): the book window's request; the session is read by FAcBridgeReader::ReadBookSession. v160: a page's
// text goes with its SET_PAGE_TEXT request, written before the request under the same input-mutex hold.

#include "AcBookCodePage.h"
#include "AcBridgeInputWriter.h"
#include "HAL/PlatformMisc.h"

/** Publish the request (and, with PageText, the text it carries), under one input-mutex hold. */
static bool AcBookPublishRequest(AcBridgeShared* Shared, uint32 BridgeEpoch, uint32 BookGeneration, uint32 Operation,
	int32 Page, const FString* PageText, uint32& OutPublishSeq)
{
	AcBookRequest& Mailbox = Shared->book.request;
	const bool bReady = Shared->control.magic == AC_BRIDGE_MAGIC &&
		Shared->control.version == AC_BRIDGE_PROTOCOL_VERSION &&
		Mailbox.schema == AC_BOOK_SCHEMA && Mailbox.publish_seq == Mailbox.accepted_seq;
	if (!bReady)
	{
		return false;
	}
	if (PageText)
	{
		AcBookText& Text = Shared->book_text;
		int32 Length = 0;
		if (!AcBookCodePage::Encode(*PageText, Text.text, static_cast<int32>(AC_BOOK_PAGE_TEXT_MAX), Length))
		{
			return false;
		}
		Text.text_length = static_cast<uint32>(Length);
	}
	Mailbox.bridge_epoch = BridgeEpoch;
	Mailbox.book_generation = BookGeneration;
	Mailbox.operation = Operation;
	Mailbox.page = Page;
	FPlatformMisc::MemoryBarrier();
	Mailbox.publish_seq = AcBridge_CraftingSeqNext(Mailbox.publish_seq);
	OutPublishSeq = Mailbox.publish_seq;
	return true;
}

bool FAcBridgeInputWriter::SubmitBookRequest(uint32 BridgeEpoch, uint32 BookGeneration, uint32 Operation, int32 Page,
	uint32& OutPublishSeq)
{
	OutPublishSeq = 0u;
	if (!Shared || Operation == AC_BOOK_OP_NONE || Operation == AC_BOOK_OP_SET_PAGE_TEXT || !TryLockInput())
	{
		return false;
	}
	const bool bSent = AcBookPublishRequest(Shared, BridgeEpoch, BookGeneration, Operation, Page, nullptr,
		OutPublishSeq);
	UnlockInput();
	return bSent;
}

bool FAcBridgeInputWriter::SubmitBookPageText(uint32 BridgeEpoch, uint32 BookGeneration, int32 Page,
	const FString& Text, uint32& OutPublishSeq)
{
	OutPublishSeq = 0u;
	if (!Shared || !TryLockInput())
	{
		return false;
	}
	const bool bSent = AcBookPublishRequest(Shared, BridgeEpoch, BookGeneration, AC_BOOK_OP_SET_PAGE_TEXT, Page, &Text,
		OutPublishSeq);
	UnlockInput();
	return bSent;
}
