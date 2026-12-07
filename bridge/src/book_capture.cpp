// book_capture.cpp -- v159 (#3987): the book being read (re/offsets/book.md). Using a book, note, letter or journal
// makes the server send it whole; retail's book window (gmBookUI) keeps the book's iid, its PageDataList and the
// page it shows, and shows itself. Between frames the bridge finds that window among the global event handler's
// OpenBook listeners (no detour), publishes the book, and applies UE's request through the window's own calls: a
// page turn is gmBookUI::SetCurPage (which fetches a page whose text did not come, or past the last page adds
// one), a close hides the window, whose own visibility handler closes the book. v160 writing: a text edit sets the
// window's page field (UIElement_Text::SetText), as typing does; retail's own page turn or close saves it.

#include <windows.h>
#include "client_module.h"
#include <intrin.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "book_capture.h"
#include "book_policy.h"
#include "object_walk.h"

// VAs - 0x400000; read and called live on the 2015 client (re/offsets/book.md).
// gmGlobalEventHandler: the global its getter (0x43C680) returns; FindListeners(notice) is its vtable slot 0x10 and
// returns the listener collection, {?, head} with nodes {listener, next}.
static const uint32_t EVENT_HANDLER_GLOBAL_RVA = 0x438374u;
static const uint32_t GET_EVENT_HANDLER_RVA = 0x03C680u;
static const uint8_t GET_EVENT_HANDLER_PROLOGUE[] = { 0xA1, 0x74, 0x83, 0x83, 0x00, 0xC3 };
static const uint32_t FIND_LISTENERS_SLOT = 0x10u;
static const uint32_t COLLECTION_HEAD = 0x04u;
static const uint32_t NODE_NEXT = 0x04u;
static const uint32_t LISTENER_WALK_LIMIT = 64u;
static const uint32_t OPEN_BOOK_NOTICE = 0x4DD1E9u;
// gmBookUI (0x638 bytes): its vtable, and its gmNoticeHandler subobject's, which is the listener.
static const uint32_t UI_VTABLE_RVA = 0x3B4318u;
static const uint32_t UI_NOTICE_VTABLE_RVA = 0x3B4070u;
static const uint32_t UI_NOTICE_SUBOBJECT = 0x5F8u;
static const uint32_t UI_PAGE_TEXT = 0x60Cu;        // m_pageText, the page field (UIElement_Text*)
static const uint32_t UI_BOOK_ID = 0x618u;          // bookID (0 = no book)
static const uint32_t UI_MAX_PAGES = 0x61Cu;        // maxNumPages
static const uint32_t UI_PAGE_LIST = 0x620u;        // PageDataList* (null = no book)
static const uint32_t UI_CURRENT_PAGE = 0x624u;     // curPage (-1 = none)
static const uint32_t UI_REQUEST_PENDING = 0x628u;  // requestPending
static const uint32_t UI_INSCRIPTION = 0x62Cu;      // AC1Legacy::PStringBase<char>
static const uint32_t UI_SCRIBE_ID = 0x630u;
static const uint32_t UI_SCRIBE_NAME = 0x634u;      // AC1Legacy::PStringBase<char>
static const uint32_t UI_SET_VISIBLE_SLOT = 0x18u;
// PageDataList (0x1C) and PageData (0x24).
static const uint32_t LIST_FIRST = 0x04u;
static const uint32_t LIST_NUM_PAGES = 0x0Cu;
static const uint32_t LIST_MAX_CHARS = 0x14u;
static const uint32_t PAGE_AUTHOR_ID = 0x04u;
static const uint32_t PAGE_AUTHOR_NAME = 0x08u;
static const uint32_t PAGE_TEXT_INCLUDED = 0x10u;
static const uint32_t PAGE_IGNORE_AUTHOR = 0x14u;
static const uint32_t PAGE_TEXT = 0x18u;
static const uint32_t PAGE_NEXT = 0x20u;
// AC1Legacy::PStringBase<char>: one word, the ref buffer {vtable, refcount, length (with the NUL), ..., text}.
static const uint32_t PSTRING_LENGTH = 0x08u;
static const uint32_t PSTRING_TEXT = 0x14u;
// SmartBox: the player's iid (gmBookUI::DisplayPageData compares a page's author with it).
static const uint32_t SMARTBOX_RVA = 0x43DA58u;
static const uint32_t SMARTBOX_PLAYER_ID = 0xF4u;
// ACCWeenieObject::GetObjectName NameType retail's window title asks for (gmBookUI::OpenBook).
static const uint32_t NAME_APPROPRIATE = 2u;

// The window's calls. thiscall, callee cleans.
static const uint32_t SET_CUR_PAGE_RVA = 0x0BC200u;  // gmBookUI::SetCurPage(int page), ret 4
static const uint8_t SET_CUR_PAGE_PROLOGUE[] = { 0x81, 0xEC, 0x98, 0x00, 0x00, 0x00, 0x56, 0x8B };
static const uint32_t IS_VISIBLE_RVA = 0x0603A0u;    // UIElement::IsVisible() -> bool
static const uint8_t IS_VISIBLE_PROLOGUE[] = { 0xA1, 0x3C, 0xE0, 0x83, 0x00, 0x85, 0xC0, 0x56 };
static const uint32_t SET_VISIBLE_RVA = 0x062390u;   // UIElement::SetVisible(bool), ret 4 (the window's vtable 0x18)
static const uint8_t SET_VISIBLE_PROLOGUE[] = { 0x51, 0x53, 0x56, 0x57, 0x8B, 0x3D, 0x3C, 0xE0 };
// v160 writing: the page field's text. SetText copies the string, so the bridge releases its own reference.
static const uint32_t PSTRING_WIDE_CTOR_RVA = 0x002730u;  // PStringBase<unsigned short>(const wchar_t*), 4-byte slot
static const uint8_t PSTRING_WIDE_CTOR_PROLOGUE[] = { 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x0C, 0x85, 0xFF };
static const uint32_t PSTRING_WIDE_DTOR_RVA = 0x0011B0u;  // ~PStringBase<unsigned short>()
static const uint8_t PSTRING_WIDE_DTOR_PROLOGUE[] = { 0x56, 0x8B, 0x31, 0x83, 0xEE, 0x14 };
static const uint32_t SET_TEXT_RVA = 0x06A740u;           // UIElement_Text::SetText(PStringBase<unsigned short>*)
static const uint8_t SET_TEXT_PROLOGUE[] = { 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00, 0x56, 0x8B };
// Windows-1252, the client's single-byte text.
static const UINT TEXT_CODE_PAGE = 1252u;

using FindListenersFn = void* (__thiscall*)(void* handler, uint32_t notice);
using SetCurPageFn = void (__thiscall*)(void* ui, int32_t page);
using IsVisibleFn = bool (__thiscall*)(void* element);
using SetVisibleFn = void (__thiscall*)(void* element, bool visible);
using PStringWideCtorFn = void (__thiscall*)(void* slot, const wchar_t* text);
using PStringWideDtorFn = void (__thiscall*)(void* slot);
using SetTextFn = void (__thiscall*)(void* field, void* text);

static const size_t BOOK_SESSION_HEADER_BYTES = offsetof(AcBookSession, pages);

static AcBridgeShared* g_shared = nullptr;
static HANDLE g_input_mutex = nullptr;
static uintptr_t g_base = 0u;
static bool g_calls_ok = false;
// The session is 213 KB: the copy being built and the copy last published live here, never on the stack. Pages at
// or past g_scratch_pages are zero in the scratch copy; pages at or past g_last_pages are zero in the published one.
static AcBookSession g_scratch{};
static AcBookSession g_last{};
static uint32_t g_scratch_pages = 0u;
static uint32_t g_last_pages = 0u;
static bool g_published = false;
static uintptr_t g_visited[AC_BOOK_MAX_PAGES] = {};
// What the session carries from one tick to the next.
static uint32_t g_generation = 0u;
static uint32_t g_previous_iid = 0u;
static bool g_previous_open = false;
static uint32_t g_last_request_seq = 0u;
static uint32_t g_last_result = AC_BOOK_RESULT_NONE;
static uint32_t g_last_refusal = AC_BOOK_REFUSAL_NONE;
// The book object's name for the title, read once per book (the weenie lookup and GetObjectName every frame are
// needless); an empty read is retried.
static uint32_t g_title_generation = 0u;
static char g_object_name[AC_BOOK_TITLE_MAX] = {};
// The text a SET_PAGE_TEXT carries, copied as the request is taken, and its UTF-16 for retail's field (1252 is one
// UTF-16 unit a byte). Off the stack, like the session.
static AcBookText g_text{};
static wchar_t g_wide_text[AC_BOOK_PAGE_TEXT_MAX] = {};

static bool PrologueMatches(uintptr_t at, const uint8_t* signature, size_t length) {
    __try {
        return memcmp(reinterpret_cast<const void*>(at), signature, length) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static uint32_t U32(uintptr_t at) { return *reinterpret_cast<const uint32_t*>(at); }

static uint32_t BridgeEpoch() {
    return g_shared ? g_shared->inventory_extension.header.bridge_epoch : 0u;
}

// Retail's book window: the gmBookUI whose notice subobject listens for OpenBook. 0 before the in-world UI exists.
static uintptr_t FindBookWindow() {
    const uintptr_t handler = U32(g_base + EVENT_HANDLER_GLOBAL_RVA);
    if (!handler) {
        return 0u;
    }
    const FindListenersFn find = reinterpret_cast<FindListenersFn>(U32(U32(handler) + FIND_LISTENERS_SLOT));
    const uintptr_t collection = reinterpret_cast<uintptr_t>(find(reinterpret_cast<void*>(handler), OPEN_BOOK_NOTICE));
    if (!collection) {
        return 0u;
    }
    uint32_t walked = 0u;
    for (uintptr_t node = U32(collection + COLLECTION_HEAD); node && walked < LISTENER_WALK_LIMIT;
         node = U32(node + NODE_NEXT), ++walked) {
        const uintptr_t listener = U32(node);
        if (listener && U32(listener) == g_base + UI_NOTICE_VTABLE_RVA) {
            const uintptr_t ui = listener - UI_NOTICE_SUBOBJECT;
            if (U32(ui) == g_base + UI_VTABLE_RVA) {
                return ui;
            }
        }
    }
    return 0u;
}

// One AC1Legacy::PStringBase<char> (its buffer word) into Out, bounded and zeroed to Capacity. A null buffer, an
// unbelievable length or an unreadable one publishes empty.
static uint32_t CopyPString(uintptr_t buffer, char* out, uint32_t capacity, bool* bOutTruncated) {
    *bOutTruncated = false;
    __try {
        if (buffer) {
            const uint32_t length = U32(buffer + PSTRING_LENGTH);
            if (length != 0u && length <= AC_BOOK_PSTRING_LENGTH_LIMIT) {
                return AcBook_CopyText(reinterpret_cast<const char*>(buffer + PSTRING_TEXT), length - 1u, out,
                                       capacity, bOutTruncated);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *bOutTruncated = false;
    }
    memset(out, 0, capacity);
    return 0u;
}

static uint32_t PlayerId() {
    const uintptr_t smartBox = U32(g_base + SMARTBOX_RVA);
    return smartBox ? U32(smartBox + SMARTBOX_PLAYER_ID) : 0u;
}

// Whether the page the window shows is published editable (a page past the published ones is not).
static bool CurrentPageEditable(const AcBookSession& value) {
    return value.current_page >= 0 && static_cast<uint32_t>(value.current_page) < value.page_count &&
           (value.pages[value.current_page].flags & AC_BOOK_PAGE_EDITABLE) != 0u;
}

// g_text into g_wide_text, NUL-terminated. False when it does not convert (never, for 1252 without
// MB_ERR_INVALID_CHARS; the check already bounded it).
static bool WidenText() {
    const int length = static_cast<int>(g_text.text_length);
    if (length == 0) {
        g_wide_text[0] = L'\0';
        return true;
    }
    const int written = MultiByteToWideChar(TEXT_CODE_PAGE, 0, g_text.text, length, g_wide_text,
                                            static_cast<int>(AC_BOOK_PAGE_TEXT_MAX) - 1);
    if (written != length) {
        g_wide_text[0] = L'\0';
        return false;
    }
    g_wide_text[written] = L'\0';
    return true;
}

// The window's page field takes g_wide_text, as typing sets it. False when the window has no field. A fault in
// retail's calls passes to the caller (the request is answered UNAVAILABLE) after the string is released.
static bool SetPageText(uintptr_t ui) {
    void* const field = reinterpret_cast<void*>(static_cast<uintptr_t>(U32(ui + UI_PAGE_TEXT)));
    if (!field) {
        return false;
    }
    uint32_t pstring = 0u;
    bool bConstructed = false;
    __try {
        reinterpret_cast<PStringWideCtorFn>(g_base + PSTRING_WIDE_CTOR_RVA)(&pstring, g_wide_text);
        bConstructed = true;
        reinterpret_cast<SetTextFn>(g_base + SET_TEXT_RVA)(field, &pstring);
    } __finally {
        if (bConstructed) {
            reinterpret_cast<PStringWideDtorFn>(g_base + PSTRING_WIDE_DTOR_RVA)(&pstring);
        }
    }
    return true;
}

// The title retail's window shows: the inscription when the book is inscribed, else the book object's name.
static void ReadTitle(uintptr_t ui, AcBookSession& value) {
    bool bTruncated = false;
    if (value.scribe_id != 0u) {
        CopyPString(U32(ui + UI_INSCRIPTION), value.title, AC_BOOK_TITLE_MAX, &bTruncated);
        return;
    }
    if (g_title_generation != value.book_generation || g_object_name[0] == '\0') {
        memset(g_object_name, 0, sizeof(g_object_name));
        AcBridge_ReadWeenieName(value.book_iid, NAME_APPROPRIATE, nullptr, g_object_name, AC_BOOK_TITLE_MAX);
        g_title_generation = value.book_generation;
    }
    memcpy(value.title, g_object_name, AC_BOOK_TITLE_MAX);
}

// The book's pages in book order, at most page_count of them: the walk stops at the list's end or a page it has
// already seen. Every page it writes counts in g_scratch_pages first, so a fault mid-walk leaves nothing behind.
static uint32_t ReadPages(uintptr_t list, uint32_t limit, AcBookSession& value) {
    const uint32_t playerId = PlayerId();
    uint32_t count = 0u;
    for (uintptr_t node = U32(list + LIST_FIRST); node && count < limit; node = U32(node + PAGE_NEXT)) {
        bool bSeen = false;
        for (uint32_t index = 0u; index < count && !bSeen; ++index) {
            bSeen = g_visited[index] == node;
        }
        if (bSeen) {
            break;
        }
        g_visited[count] = node;
        if (g_scratch_pages < count + 1u) {
            g_scratch_pages = count + 1u;
        }
        AcBookPage& page = value.pages[count];
        page.flags = AC_BOOK_PAGE_NONE;
        page.author_id = U32(node + PAGE_AUTHOR_ID);
        page._reserved = 0u;
        bool bTruncated = false;
        CopyPString(U32(node + PAGE_AUTHOR_NAME), page.author, AC_BOOK_AUTHOR_MAX, &bTruncated);
        if (bTruncated) {
            page.flags |= AC_BOOK_PAGE_AUTHOR_TRUNCATED;
        }
        if (U32(node + PAGE_TEXT_INCLUDED) != 0u) {
            page.flags |= AC_BOOK_PAGE_TEXT_INCLUDED;
            page.text_length = CopyPString(U32(node + PAGE_TEXT), page.text, AC_BOOK_PAGE_TEXT_MAX, &bTruncated);
            if (bTruncated) {
                page.flags |= AC_BOOK_PAGE_TEXT_TRUNCATED;
            }
        } else {
            page.text_length = 0u;
            memset(page.text, 0, sizeof(page.text));
        }
        if (AcBook_PageEditable(page.author_id, playerId, U32(node + PAGE_IGNORE_AUTHOR))) {
            page.flags |= AC_BOOK_PAGE_EDITABLE;
        }
        ++count;
    }
    return count;
}

// Zeroes the scratch pages from page_count on, so the scratch copy holds exactly the pages it publishes.
static void TrimScratchPages(AcBookSession& value) {
    if (g_scratch_pages > value.page_count) {
        memset(&value.pages[value.page_count], 0, (g_scratch_pages - value.page_count) * sizeof(AcBookPage));
    }
    g_scratch_pages = value.page_count;
}

// The session as the window holds it now (ui 0: no window), with what the session carries between ticks.
static void BuildSession(uintptr_t ui, AcBookSession& value) {
    memset(&value, 0, BOOK_SESSION_HEADER_BYTES);
    value.schema = AC_BOOK_SCHEMA;
    value.bridge_epoch = BridgeEpoch();
    value.current_page = -1;
    value.last_request_seq = g_last_request_seq;
    value.last_result = g_last_result;
    value.last_refusal = g_last_refusal;
    bool bOpen = false;
    uint32_t iid = 0u;
    uintptr_t list = 0u;
    if (ui) {
        value.flags = AC_BOOK_VALID;
        if (reinterpret_cast<IsVisibleFn>(g_base + IS_VISIBLE_RVA)(reinterpret_cast<void*>(ui))) {
            value.flags |= AC_BOOK_SHOWN;
        }
        if (U32(ui + UI_REQUEST_PENDING) != 0u) {
            value.flags |= AC_BOOK_REQUEST_PENDING;
        }
        iid = U32(ui + UI_BOOK_ID);
        list = U32(ui + UI_PAGE_LIST);
        bOpen = iid != 0u && list != 0u;
    }
    g_generation = AcBook_NextGeneration(g_generation, g_previous_iid, g_previous_open, iid, bOpen);
    g_previous_iid = iid;
    g_previous_open = bOpen;
    value.book_generation = g_generation;
    if (bOpen) {
        value.flags |= AC_BOOK_OPEN;
        value.book_iid = iid;
        value.max_pages = U32(ui + UI_MAX_PAGES);
        value.max_chars_per_page = U32(list + LIST_MAX_CHARS);
        value.source_page_count = U32(list + LIST_NUM_PAGES);
        value.current_page = static_cast<int32_t>(U32(ui + UI_CURRENT_PAGE));
        value.scribe_id = U32(ui + UI_SCRIBE_ID);
        bool bTruncated = false;
        CopyPString(U32(ui + UI_SCRIBE_NAME), value.scribe_name, AC_BOOK_AUTHOR_MAX, &bTruncated);
        ReadTitle(ui, value);
        const uint32_t limit = AcBook_PublishedPageCount(value.source_page_count);
        if (value.source_page_count > limit) {
            value.flags |= AC_BOOK_TRUNCATED;
        }
        value.page_count = ReadPages(list, limit, value);
    }
    TrimScratchPages(value);
}

// Seqlocked, and only when something changed: the header and the pages either copy holds.
static void Publish(const AcBookSession& value) {
    AcBookSession& session = g_shared->book.session;
    const uint32_t pages = g_published ? (value.page_count > g_last_pages ? value.page_count : g_last_pages)
                                       : AC_BOOK_MAX_PAGES;
    const size_t span = BOOK_SESSION_HEADER_BYTES + pages * sizeof(AcBookPage);
    if (g_published && memcmp(reinterpret_cast<const uint8_t*>(&value) + 4,
                              reinterpret_cast<const uint8_t*>(&g_last) + 4, span - 4) == 0) {
        return;
    }
    _InterlockedIncrement(reinterpret_cast<volatile long*>(&session.seq));
    _ReadWriteBarrier();
    memcpy(reinterpret_cast<uint8_t*>(&session) + 4, reinterpret_cast<const uint8_t*>(&value) + 4, span - 4);
    _ReadWriteBarrier();
    _InterlockedIncrement(reinterpret_cast<volatile long*>(&session.seq));
    memcpy(reinterpret_cast<uint8_t*>(&g_last) + 4, reinterpret_cast<const uint8_t*>(&value) + 4, span - 4);
    g_last_pages = value.page_count;
    g_published = true;
}

void AcBridge_BookInitialize(AcBridgeShared* shared, HANDLE input_mutex) {
    g_shared = shared;
    g_input_mutex = input_mutex;
    g_base = reinterpret_cast<uintptr_t>(AcClientModule());
    memset(&g_scratch, 0, sizeof(g_scratch));
    memset(&g_last, 0, sizeof(g_last));
    g_scratch_pages = 0u;
    g_last_pages = 0u;
    g_published = false;
    g_generation = 0u;
    g_previous_iid = 0u;
    g_previous_open = false;
    g_last_request_seq = 0u;
    g_last_result = AC_BOOK_RESULT_NONE;
    g_last_refusal = AC_BOOK_REFUSAL_NONE;
    g_title_generation = 0u;
    g_object_name[0] = '\0';
    memset(&g_text, 0, sizeof(g_text));
    g_wide_text[0] = L'\0';
    if (!shared) {
        return;
    }
    // A request written for an earlier bridge is never applied by this one.
    const DWORD locked = input_mutex ? WaitForSingleObject(input_mutex, 1000u) : WAIT_FAILED;
    if (locked == WAIT_OBJECT_0 || locked == WAIT_ABANDONED) {
        AcBookRequest& request = shared->book.request;
        request.schema = AC_BOOK_SCHEMA;
        request.accepted_seq = request.publish_seq;
        ReleaseMutex(input_mutex);
    }
}

void AcBridge_BookShutdown() {
    g_shared = nullptr;
    g_input_mutex = nullptr;
}

void AcBridge_TickBook(AcBridgeShared* shared) {
    if (!shared || shared != g_shared || !g_base) {
        return;
    }
    AcBookSession& value = g_scratch;
    // The request taken this tick and not yet answered: a fault in retail's call still answers it (refused), so UE
    // never waits on it.
    volatile uint32_t unansweredSeq = 0u;
    __try {
        const uintptr_t ui = g_calls_ok ? FindBookWindow() : 0u;
        BuildSession(ui, value);
        // UE's request: acked whatever it is; applied only when it is current.
        const DWORD locked = g_input_mutex ? WaitForSingleObject(g_input_mutex, 0) : WAIT_FAILED;
        if (locked == WAIT_OBJECT_0 || locked == WAIT_ABANDONED) {
            AcBookRequest& channel = shared->book.request;
            const bool bPending = channel.publish_seq != channel.accepted_seq;
            const AcBookRequest request = channel;
            if (bPending) {
                channel.accepted_seq = channel.publish_seq;
                if (request.operation == AC_BOOK_OP_SET_PAGE_TEXT) {
                    memcpy(&g_text, &shared->book_text, sizeof(g_text));
                }
            }
            ReleaseMutex(g_input_mutex);
            if (bPending) {
                unansweredSeq = request.publish_seq;
                uint32_t refusal = AC_BOOK_REFUSAL_UNAVAILABLE;
                if (ui) {
                    AcBookWindowState window{};
                    window.BookGeneration = value.book_generation;
                    window.bOpen = (value.flags & AC_BOOK_OPEN) != 0u;
                    window.SourcePageCount = value.source_page_count;
                    window.MaxPages = value.max_pages;
                    window.CurrentPage = value.current_page;
                    window.bRequestPending = (value.flags & AC_BOOK_REQUEST_PENDING) != 0u;
                    window.bCurrentPageEditable = CurrentPageEditable(value);
                    refusal = AcBook_CheckRequest(request, g_text, value.bridge_epoch, window);
                }
                uint32_t result = AC_BOOK_RESULT_REFUSED;
                if (refusal == AC_BOOK_REFUSAL_NONE) {
                    if (request.operation == AC_BOOK_OP_SHOW_PAGE) {
                        reinterpret_cast<SetCurPageFn>(g_base + SET_CUR_PAGE_RVA)(reinterpret_cast<void*>(ui),
                                                                                  request.page);
                        result = AC_BOOK_RESULT_DONE;
                    } else if (request.operation == AC_BOOK_OP_CLOSE) {
                        reinterpret_cast<SetVisibleFn>(g_base + SET_VISIBLE_RVA)(reinterpret_cast<void*>(ui), false);
                        result = AC_BOOK_RESULT_DONE;
                    } else if (!WidenText()) {
                        refusal = AC_BOOK_REFUSAL_BAD_TEXT;
                    } else if (!SetPageText(ui)) {
                        refusal = AC_BOOK_REFUSAL_UNAVAILABLE;
                    } else {
                        result = AC_BOOK_RESULT_DONE;
                    }
                }
                g_last_request_seq = request.publish_seq;
                g_last_result = result;
                g_last_refusal = result == AC_BOOK_RESULT_REFUSED ? refusal : AC_BOOK_REFUSAL_NONE;
                unansweredSeq = 0u;
                if (result == AC_BOOK_RESULT_DONE) {
                    // The window changed under the request (another page, or the book closed): publish it as it is now.
                    BuildSession(ui, value);
                } else {
                    value.last_request_seq = g_last_request_seq;
                    value.last_result = g_last_result;
                    value.last_refusal = g_last_refusal;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (unansweredSeq != 0u) {
            g_last_request_seq = unansweredSeq;
            g_last_result = AC_BOOK_RESULT_REFUSED;
            g_last_refusal = AC_BOOK_REFUSAL_UNAVAILABLE;
        }
        memset(&value, 0, BOOK_SESSION_HEADER_BYTES);
        value.schema = AC_BOOK_SCHEMA;
        value.bridge_epoch = BridgeEpoch();
        value.book_generation = g_generation;
        value.current_page = -1;
        value.last_request_seq = g_last_request_seq;
        value.last_result = g_last_result;
        value.last_refusal = g_last_refusal;
        TrimScratchPages(value);
    }
    Publish(value);
}

bool AcBridge_InstallBook() {
    if (!g_base || !g_shared) {
        return false;
    }
    g_calls_ok =
        PrologueMatches(g_base + GET_EVENT_HANDLER_RVA, GET_EVENT_HANDLER_PROLOGUE, sizeof(GET_EVENT_HANDLER_PROLOGUE)) &&
        PrologueMatches(g_base + SET_CUR_PAGE_RVA, SET_CUR_PAGE_PROLOGUE, sizeof(SET_CUR_PAGE_PROLOGUE)) &&
        PrologueMatches(g_base + IS_VISIBLE_RVA, IS_VISIBLE_PROLOGUE, sizeof(IS_VISIBLE_PROLOGUE)) &&
        PrologueMatches(g_base + SET_VISIBLE_RVA, SET_VISIBLE_PROLOGUE, sizeof(SET_VISIBLE_PROLOGUE)) &&
        PrologueMatches(g_base + PSTRING_WIDE_CTOR_RVA, PSTRING_WIDE_CTOR_PROLOGUE,
                        sizeof(PSTRING_WIDE_CTOR_PROLOGUE)) &&
        PrologueMatches(g_base + PSTRING_WIDE_DTOR_RVA, PSTRING_WIDE_DTOR_PROLOGUE,
                        sizeof(PSTRING_WIDE_DTOR_PROLOGUE)) &&
        PrologueMatches(g_base + SET_TEXT_RVA, SET_TEXT_PROLOGUE, sizeof(SET_TEXT_PROLOGUE));
    // The window's own vtable must still send SetVisible where retail hides it.
    __try {
        g_calls_ok = g_calls_ok &&
            U32(g_base + UI_VTABLE_RVA + UI_SET_VISIBLE_SLOT) == g_base + SET_VISIBLE_RVA;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_calls_ok = false;
    }
    if (!g_calls_ok) {
        OutputDebugStringA("acbridge: book call prologue mismatch; books stay in the client\n");
    }
    return g_calls_ok;
}
