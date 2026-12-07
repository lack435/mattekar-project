#include <cassert>
#include <cstdint>
#include <cstring>

#include "ac_bridge_protocol.h"
#include "book_policy.h"

// The window as the check sees it: a book of that generation, open or not, with Pages of the client's own pages
// and room for Max; no page shown, nothing pending.
static AcBookWindowState Window(uint32_t Generation, bool bOpen, uint32_t Pages, uint32_t Max = 200u) {
    AcBookWindowState Value{};
    Value.BookGeneration = Generation;
    Value.bOpen = bOpen;
    Value.SourcePageCount = Pages;
    Value.MaxPages = Max;
    return Value;
}

static AcBookText g_text{};

static uint32_t Check(const AcBookRequest& Request, uint32_t BridgeEpoch, const AcBookWindowState& State) {
    return AcBook_CheckRequest(Request, g_text, BridgeEpoch, State);
}

int main() {
    // A request counts only for this bridge and the open book; with no book the refusal says so rather than
    // calling the request stale, and a page turn names one of the client's pages.
    AcBookRequest request{};
    request.schema = AC_BOOK_SCHEMA;
    request.bridge_epoch = 2u;
    request.book_generation = 5u;
    request.operation = AC_BOOK_OP_SHOW_PAGE;
    request.page = 3;
    assert(Check(request, 2u, Window(5u, true, 4u)) == AC_BOOK_REFUSAL_NONE);
    assert(Check(request, 3u, Window(5u, true, 4u)) == AC_BOOK_REFUSAL_STALE);
    assert(Check(request, 2u, Window(6u, true, 4u)) == AC_BOOK_REFUSAL_STALE);
    assert(Check(request, 2u, Window(5u, false, 4u)) == AC_BOOK_REFUSAL_NOT_OPEN);
    request.page = 4;
    assert(Check(request, 2u, Window(5u, true, 3u, 3u)) == AC_BOOK_REFUSAL_NO_PAGE);
    request.page = -1;
    assert(Check(request, 2u, Window(5u, true, 4u)) == AC_BOOK_REFUSAL_NO_PAGE);
    request.page = 1;
    assert(Check(request, 2u, Window(5u, true, 0u, 0u)) == AC_BOOK_REFUSAL_NO_PAGE);
    // A book beyond the published pages still turns to any of its own.
    request.page = 140;
    assert(Check(request, 2u, Window(5u, true, 141u)) == AC_BOOK_REFUSAL_NONE);
    // The page after the last adds a page while the book has room, and only then; two past it never does.
    request.page = 4;
    assert(Check(request, 2u, Window(5u, true, 4u, 5u)) == AC_BOOK_REFUSAL_NONE);
    assert(Check(request, 2u, Window(5u, true, 4u, 4u)) == AC_BOOK_REFUSAL_NO_PAGE);
    assert(Check(request, 2u, Window(5u, true, 4u, 0u)) == AC_BOOK_REFUSAL_NO_PAGE);
    request.page = 5;
    assert(Check(request, 2u, Window(5u, true, 4u, 10u)) == AC_BOOK_REFUSAL_NO_PAGE);
    // A blank book with room takes its first page.
    request.page = 0;
    assert(Check(request, 2u, Window(5u, true, 0u, 100u)) == AC_BOOK_REFUSAL_NONE);
    assert(Check(request, 2u, Window(5u, true, 0u, 0u)) == AC_BOOK_REFUSAL_NO_PAGE);
    request.operation = 99u;
    assert(Check(request, 2u, Window(5u, true, 141u)) == AC_BOOK_REFUSAL_UNKNOWN_OP);
    request.operation = AC_BOOK_OP_NONE;
    assert(Check(request, 2u, Window(5u, true, 141u)) == AC_BOOK_REFUSAL_UNKNOWN_OP);
    // CLOSE ignores the page but not the book.
    request.operation = AC_BOOK_OP_CLOSE;
    request.page = -7;
    assert(Check(request, 2u, Window(5u, true, 1u)) == AC_BOOK_REFUSAL_NONE);
    assert(Check(request, 2u, Window(5u, false, 0u)) == AC_BOOK_REFUSAL_NOT_OPEN);
    assert(Check(request, 2u, Window(4u, true, 1u)) == AC_BOOK_REFUSAL_STALE);
    request.book_generation = 0u;
    assert(Check(request, 2u, Window(0u, true, 1u)) == AC_BOOK_REFUSAL_STALE);
    request.schema = 0u;
    assert(Check(request, 2u, Window(5u, false, 0u)) == AC_BOOK_REFUSAL_STALE);

    // A text edit names the page the window shows, while nothing is pending, a page the player may edit, and a
    // text that fits with no NUL inside it; the book checks come first.
    AcBookRequest edit{};
    edit.schema = AC_BOOK_SCHEMA;
    edit.bridge_epoch = 2u;
    edit.book_generation = 5u;
    edit.operation = AC_BOOK_OP_SET_PAGE_TEXT;
    edit.page = 2;
    AcBookWindowState shown = Window(5u, true, 4u);
    shown.CurrentPage = 2;
    shown.bCurrentPageEditable = true;
    memcpy(g_text.text, "two\nlines", 9u);
    g_text.text_length = 9u;
    assert(Check(edit, 2u, shown) == AC_BOOK_REFUSAL_NONE);
    assert(Check(edit, 3u, shown) == AC_BOOK_REFUSAL_STALE);
    AcBookWindowState closed = shown;
    closed.bOpen = false;
    assert(Check(edit, 2u, closed) == AC_BOOK_REFUSAL_NOT_OPEN);
    AcBookWindowState other = shown;
    other.BookGeneration = 6u;
    assert(Check(edit, 2u, other) == AC_BOOK_REFUSAL_STALE);
    // Another page than the one shown, or a window showing none.
    edit.page = 1;
    assert(Check(edit, 2u, shown) == AC_BOOK_REFUSAL_NOT_SHOWN);
    edit.page = -1;
    AcBookWindowState none = shown;
    none.CurrentPage = -1;
    assert(Check(edit, 2u, none) == AC_BOOK_REFUSAL_NOT_SHOWN);
    edit.page = 2;
    // Pending outranks not editable; not editable outranks a bad text.
    AcBookWindowState pending = shown;
    pending.bRequestPending = true;
    pending.bCurrentPageEditable = false;
    assert(Check(edit, 2u, pending) == AC_BOOK_REFUSAL_PENDING);
    AcBookWindowState prewritten = shown;
    prewritten.bCurrentPageEditable = false;
    g_text.text_length = AC_BOOK_PAGE_TEXT_MAX;
    assert(Check(edit, 2u, prewritten) == AC_BOOK_REFUSAL_NOT_EDITABLE);
    // The text: its whole buffer is too long, one less fits, an empty text clears the page, a NUL inside its
    // length is refused and one past it is not looked at.
    assert(Check(edit, 2u, shown) == AC_BOOK_REFUSAL_BAD_TEXT);
    g_text.text_length = 0xFFFFFFFFu;
    assert(Check(edit, 2u, shown) == AC_BOOK_REFUSAL_BAD_TEXT);
    memset(g_text.text, 'a', sizeof(g_text.text));
    g_text.text_length = AC_BOOK_PAGE_TEXT_MAX - 1u;
    assert(Check(edit, 2u, shown) == AC_BOOK_REFUSAL_NONE);
    g_text.text_length = 0u;
    assert(Check(edit, 2u, shown) == AC_BOOK_REFUSAL_NONE);
    g_text.text[4] = '\0';
    g_text.text_length = 5u;
    assert(Check(edit, 2u, shown) == AC_BOOK_REFUSAL_BAD_TEXT);
    g_text.text_length = 4u;
    assert(Check(edit, 2u, shown) == AC_BOOK_REFUSAL_NONE);
    // High bytes are text (the client's Windows-1252).
    g_text.text[0] = static_cast<char>(0xE9);
    assert(Check(edit, 2u, shown) == AC_BOOK_REFUSAL_NONE);

    // A book opens with another id, or with the same one after it closed; staying open or closed keeps it, and
    // it never wraps to 0.
    const uint32_t book = 0x8000123Au;
    assert(AcBook_NextGeneration(0u, 0u, false, book, true) == 1u);
    assert(AcBook_NextGeneration(1u, book, true, book, true) == 1u);
    assert(AcBook_NextGeneration(1u, book, true, 0u, false) == 1u);
    assert(AcBook_NextGeneration(1u, book, false, book, true) == 2u);
    assert(AcBook_NextGeneration(1u, book, true, book + 1u, true) == 2u);
    assert(AcBook_NextGeneration(1u, book, true, book + 1u, false) == 1u);
    assert(AcBook_NextGeneration(0xFFFFFFFFu, 0u, false, book, true) == 1u);

    assert(AcBook_PublishedPageCount(0u) == 0u);
    assert(AcBook_PublishedPageCount(44u) == 44u);
    assert(AcBook_PublishedPageCount(AC_BOOK_MAX_PAGES) == AC_BOOK_MAX_PAGES);
    assert(AcBook_PublishedPageCount(AC_BOOK_MAX_PAGES + 1u) == AC_BOOK_MAX_PAGES);
    assert(AcBook_PublishedPageCount(0xFFFFFFFFu) == AC_BOOK_MAX_PAGES);

    // Editable: the player's own page, or any page of a book that ignores its authors; a prewritten page is not.
    assert(AcBook_PageEditable(0x50000001u, 0x50000001u, 0u));
    assert(!AcBook_PageEditable(0xFFFFFFFFu, 0x50000001u, 0u));
    assert(AcBook_PageEditable(0xFFFFFFFFu, 0x50000001u, 1u));
    assert(!AcBook_PageEditable(0u, 0u, 0u));

    // Text: copied as the client's bytes, NUL-terminated, zeroed to the end, cut and flagged when too long.
    char out[8];
    bool bTruncated = true;
    memset(out, 'x', sizeof(out));
    assert(AcBook_CopyText("abc", 3u, out, sizeof(out), &bTruncated) == 3u);
    assert(!bTruncated && strcmp(out, "abc") == 0 && out[7] == '\0');
    memset(out, 'x', sizeof(out));
    assert(AcBook_CopyText("abcdefghij", 10u, out, sizeof(out), &bTruncated) == 7u);
    assert(bTruncated && strcmp(out, "abcdefg") == 0);
    // Exactly the room it has is not cut.
    assert(AcBook_CopyText("abcdefg", 7u, out, sizeof(out), &bTruncated) == 7u);
    assert(!bTruncated && strcmp(out, "abcdefg") == 0);
    // A length that runs past an embedded NUL stops at it.
    assert(AcBook_CopyText("ab\0cdefghij", 11u, out, sizeof(out), &bTruncated) == 2u);
    assert(!bTruncated && out[2] == '\0' && out[3] == '\0');
    // High bytes pass through untouched (the client's single-byte text).
    const char high[] = { 'e', static_cast<char>(0xE9), '\0' };
    assert(AcBook_CopyText(high, 2u, out, sizeof(out), &bTruncated) == 2u);
    assert(static_cast<unsigned char>(out[1]) == 0xE9u);
    memset(out, 'x', sizeof(out));
    assert(AcBook_CopyText(nullptr, 5u, out, sizeof(out), &bTruncated) == 0u);
    assert(!bTruncated && out[0] == '\0' && out[7] == '\0');
    assert(AcBook_CopyText("abc", 0u, out, sizeof(out), &bTruncated) == 0u && out[0] == '\0');
    return 0;
}
