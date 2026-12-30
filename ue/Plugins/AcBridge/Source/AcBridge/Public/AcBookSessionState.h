#pragma once

#include "CoreTypes.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h" // the IPC contract (shared/include)
THIRD_PARTY_INCLUDES_END

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

/** v159 (#3987): one page of the book being read (AcBookPage), decoded. */
struct FAcBookPageState
{
	/** PageData.authorName; empty for none. */
	FString Author;
	/** PageData.pageText; empty until it has come (bTextIncluded). */
	FString Text;
	/** PageData.authorID (0xFFFFFFFF for a prewritten page). */
	uint32 AuthorId = 0;
	/** The page's text has come. */
	bool bTextIncluded = false;
	/** The player may edit it, as retail decides (their own page, or one retail lets anyone write on). */
	bool bEditable = false;
	/** The bridge cut the page's text (or its author's name) to its buffer. */
	bool bTextTruncated = false;
	bool bAuthorTruncated = false;
};

/** The book viewer state, from the retail bridge or the native session. */
struct FAcBookSessionState
{
	/** The native session supplies this publication and accepts its actions. */
	bool bNative = false;
	/** The bridge found retail's book window (its calls passed their checks). */
	bool bValid = false;
	/** A book is open. */
	bool bOpen = false;
	/** Retail's window is shown. */
	bool bShown = false;
	/** The book has more pages than the protocol carries; Pages holds the first. */
	bool bTruncated = false;
	/** Retail's window waits on the server (a page's text on its way). */
	bool bRequestPending = false;
	/** Native range exit asks the viewer to close the book with its current draft. */
	bool bCloseForRange = false;
	uint32 BridgeEpoch = 0;
	/** The book's object id; 0 = none. */
	uint32 BookIid = 0;
	/** Bumps each time a book opens; requests name it. */
	uint32 BookGeneration = 0;
	uint32 MaxPages = 0;
	uint32 MaxCharsPerPage = 0;
	/** The pages the book has (Pages may hold fewer: bTruncated). */
	uint32 SourcePageCount = 0;
	/** The page retail's window shows; -1 = none. */
	int32 CurrentPage = -1;
	uint32 ScribeId = 0;
	/** The request publish_seq the bridge last took, its AcBookResult and, when refused, its AcBookRefusal. */
	uint32 LastRequestSeq = 0;
	uint32 LastResult = AC_BOOK_RESULT_NONE;
	uint32 LastRefusal = AC_BOOK_REFUSAL_NONE;
	/** Retail's window title: the inscription when inscribed, else the book's name. */
	FString Title;
	FString ScribeName;
	/** The published pages, in book order. */
	TArray<FAcBookPageState> Pages;
};
