// book_policy.h -- the pure rules of the v159 book and its v160 writing (#3987), kept apart from the client
// reads so a policy test runs them without a client (re/offsets/book.md).
#pragma once

#include <stdint.h>
#include <string.h>

#include "ac_bridge_protocol.h"

// A client string whose length (with its NUL) passes this is not believed: the bridge publishes it empty.
static const uint32_t AC_BOOK_PSTRING_LENGTH_LIMIT = 0x100000u;

// What the check reads of the window this tick: the book's generation, whether it is open, the client's own
// page count and limit, the page it shows, whether it waits on the server, and whether the shown page is one
// the player may edit (as published).
struct AcBookWindowState {
    uint32_t BookGeneration = 0u;
    bool bOpen = false;
    uint32_t SourcePageCount = 0u;
    uint32_t MaxPages = 0u;
    int32_t CurrentPage = -1;
    bool bRequestPending = false;
    bool bCurrentPageEditable = false;
};

// Whether a SET_PAGE_TEXT's text is believed: shorter than its buffer, with no NUL inside its length.
inline bool AcBook_TextValid(const AcBookText& Text) {
    return Text.text_length < AC_BOOK_PAGE_TEXT_MAX && memchr(Text.text, 0, Text.text_length) == nullptr;
}

// Whether a request may be applied: it is for this bridge, it names a known operation, a book is open and it is
// that book, and a page turn names one of the book's pages (the client's own count, not the published one) or,
// while the book has room, the page after its last (which adds one). A text edit names the page the window
// shows, while nothing is pending, a page the player may edit, and a text that fits. The order is what the
// refusal says: no book is NOT_OPEN, not STALE.
inline uint32_t AcBook_CheckRequest(const AcBookRequest& Request, const AcBookText& Text, uint32_t BridgeEpoch,
                                    const AcBookWindowState& Window) {
    if (Request.schema != AC_BOOK_SCHEMA || Request.bridge_epoch != BridgeEpoch) {
        return AC_BOOK_REFUSAL_STALE;
    }
    if (Request.operation != AC_BOOK_OP_SHOW_PAGE && Request.operation != AC_BOOK_OP_CLOSE &&
        Request.operation != AC_BOOK_OP_SET_PAGE_TEXT) {
        return AC_BOOK_REFUSAL_UNKNOWN_OP;
    }
    if (!Window.bOpen) {
        return AC_BOOK_REFUSAL_NOT_OPEN;
    }
    if (Window.BookGeneration == 0u || Request.book_generation != Window.BookGeneration) {
        return AC_BOOK_REFUSAL_STALE;
    }
    if (Request.operation == AC_BOOK_OP_SHOW_PAGE) {
        const bool bAddsPage = Request.page >= 0 && static_cast<uint32_t>(Request.page) == Window.SourcePageCount &&
                               Window.SourcePageCount < Window.MaxPages;
        if (!bAddsPage && (Request.page < 0 || static_cast<uint32_t>(Request.page) >= Window.SourcePageCount)) {
            return AC_BOOK_REFUSAL_NO_PAGE;
        }
    }
    if (Request.operation == AC_BOOK_OP_SET_PAGE_TEXT) {
        if (Request.page < 0 || Request.page != Window.CurrentPage) {
            return AC_BOOK_REFUSAL_NOT_SHOWN;
        }
        if (Window.bRequestPending) {
            return AC_BOOK_REFUSAL_PENDING;
        }
        if (!Window.bCurrentPageEditable) {
            return AC_BOOK_REFUSAL_NOT_EDITABLE;
        }
        if (!AcBook_TextValid(Text)) {
            return AC_BOOK_REFUSAL_BAD_TEXT;
        }
    }
    return AC_BOOK_REFUSAL_NONE;
}

// A book opens when the window takes a book: another book's id, or the same one again after it closed. It never
// wraps to 0 (0 is "no book yet").
inline uint32_t AcBook_NextGeneration(uint32_t Generation, uint32_t PreviousIid, bool bPreviousOpen, uint32_t Iid,
                                      bool bOpen) {
    if (!bOpen || Iid == 0u || (bPreviousOpen && Iid == PreviousIid)) {
        return Generation;
    }
    const uint32_t Next = Generation + 1u;
    return Next == 0u ? 1u : Next;
}

// The pages published of a book of SourcePageCount pages; the rest are cut (AC_BOOK_TRUNCATED).
inline uint32_t AcBook_PublishedPageCount(uint32_t SourcePageCount) {
    return SourcePageCount < AC_BOOK_MAX_PAGES ? SourcePageCount : AC_BOOK_MAX_PAGES;
}

// Retail's rule (gmBookUI::DisplayPageData): the player may edit their own page, or any page of a book that
// ignores its authors.
inline bool AcBook_PageEditable(uint32_t AuthorId, uint32_t PlayerId, uint32_t IgnoreAuthor) {
    return IgnoreAuthor != 0u || (PlayerId != 0u && AuthorId == PlayerId);
}

// Copies Length bytes of the client's text (its characters, without the NUL) into Out, NUL-terminated and zeroed
// to Capacity so a published copy compares byte for byte. Stops at an embedded NUL; a longer text is cut to
// Capacity - 1 bytes and *bOutTruncated set. Returns the bytes copied before the NUL.
inline uint32_t AcBook_CopyText(const char* Source, uint32_t Length, char* Out, uint32_t Capacity,
                                bool* bOutTruncated) {
    *bOutTruncated = false;
    if (Capacity == 0u) {
        return 0u;
    }
    uint32_t Copied = 0u;
    const uint32_t Limit = Capacity - 1u;
    if (Source) {
        while (Copied < Length && Copied < Limit && Source[Copied] != '\0') {
            Out[Copied] = Source[Copied];
            ++Copied;
        }
        *bOutTruncated = Copied == Limit && Length > Limit && Source[Copied] != '\0';
    }
    memset(Out + Copied, 0, Capacity - Copied);
    return Copied;
}
