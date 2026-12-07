// minigame_capture.cpp -- v147 (#3225): retail's chess board (re/offsets/minigame.md). Using a game board in the
// world sends the client's BeginGame notice: retail's mini-game window (gmMiniGameUI) shows itself and joins the
// game, and the server's join, start, move, opponent and GameOver answers keep its state and its board (a
// GameBoardGrid over CChessLogic, the client's own chess rules) current. Between frames the bridge finds that
// window among the global event handler's BeginGame listeners (no detour), publishes it, and applies UE's request
// through the window's own calls: a move takes the path a click on its board takes, so the client's rules judge it
// and the server's answer confirms it or puts the pieces back. One leaf detour, on the window's GameOver notice,
// keeps who won, which the window forgets as it handles it.

#include <windows.h>
#include "client_module.h"
#include <intrin.h>
#include <stdint.h>
#include <string.h>

#include "MinHook.h"
#include "minigame_capture.h"
#include "minigame_policy.h"
#include "present_hook.h"

// VAs - 0x400000; disassembled from the 2015 client (re/offsets/minigame.md).
// gmGlobalEventHandler: the global its getter (0x43C680) returns; FindListeners(notice) is its vtable slot 0x10 and
// returns the listener collection, {?, head} with nodes {listener, next}.
static const uint32_t EVENT_HANDLER_GLOBAL_RVA = 0x438374u;
static const uint32_t GET_EVENT_HANDLER_RVA = 0x03C680u;
static const uint8_t GET_EVENT_HANDLER_PROLOGUE[] = { 0xA1, 0x74, 0x83, 0x83, 0x00, 0xC3 };
static const uint32_t FIND_LISTENERS_SLOT = 0x10u;
static const uint32_t COLLECTION_HEAD = 0x04u;
static const uint32_t NODE_NEXT = 0x04u;
static const uint32_t LISTENER_WALK_LIMIT = 64u;
static const uint32_t BEGIN_GAME_NOTICE = 0x4DD219u;
// gmMiniGameUI (0x620 bytes): its vtable, and its gmNoticeHandler subobject's, which is the listener.
static const uint32_t UI_VTABLE_RVA = 0x3AF000u;
static const uint32_t UI_NOTICE_VTABLE_RVA = 0x3AED58u;
static const uint32_t UI_NOTICE_SUBOBJECT = 0x5F8u;
static const uint32_t UI_TEAM = 0x608u;         // m_iTeam
static const uint32_t UI_GAME = 0x60Cu;         // m_idCurrentGame
static const uint32_t UI_STATE = 0x610u;        // m_state (GS_*)
static const uint32_t UI_STALEMATE = 0x614u;    // m_fStalemate
static const uint32_t UI_BOARD = 0x618u;        // GameBoardGrid* m_pGameBoard
static const uint32_t UI_SET_VISIBLE_SLOT = 0x18u;
// GameBoardGrid: CChessLogic {vtable, m_Board[8][8], m_Pieces[2], m_CurPlayer, m_bLastMoveWasCheck, ...} first.
static const uint32_t BOARD_SQUARES = 0x004u;
static const uint32_t BOARD_CUR_PLAYER = 0x11Cu;
static const uint32_t BOARD_LAST_CHECK = 0x120u;
static const uint32_t BOARD_SELECTED = 0x26Cu;  // TCoord m_coordSelected
// The twelve piece icons the board read from its layout: per team pawn, rook, bishop, knight, queen, king.
static const uint32_t BOARD_PIECE_ICONS = 0x13Cu;
static const uint32_t ICON_KINDS[6] = { AC_MINIGAME_PIECE_PAWN, AC_MINIGAME_PIECE_ROOK, AC_MINIGAME_PIECE_BISHOP,
                                        AC_MINIGAME_PIECE_KNIGHT, AC_MINIGAME_PIECE_QUEEN, AC_MINIGAME_PIECE_KING };
// TChessPiece: {vtable, m_didIcon, m_Type, m_Player, ...}.
static const uint32_t PIECE_TYPE = 0x08u;
static const uint32_t PIECE_PLAYER = 0x0Cu;
// ChessMoveResult bit: a pawn reached the last rank (GameBoardGrid::DoPromotion makes it a queen).
static const int32_t MOVE_PROMOTION = 0x1000;

// The window's calls, as GameBoardGrid::HandleMousePresses (0x4AA9A0) makes them. thiscall, callee cleans.
static const uint32_t PREPARE_MOVE_RVA = 0x0A7EE0u;  // GameBoardGrid::PrepareNewMove(), ret
static const uint8_t PREPARE_MOVE_PROLOGUE[] = { 0x8D, 0x81, 0x6C, 0x01, 0x00, 0x00, 0xB9, 0x08 };
static const uint32_t MOVE_RVA = 0x0AA1C0u;          // CChessLogic::Move(TCoord* from, TCoord* to) -> result, ret 8
static const uint8_t MOVE_PROLOGUE[] = { 0x51, 0x8B, 0x44, 0x24, 0x08, 0x53, 0x55, 0x56 };
static const uint32_t PROMOTE_RVA = 0x0AA090u;       // GameBoardGrid::DoPromotion(x, y, result) -> result, ret 0xC
static const uint8_t PROMOTE_PROLOGUE[] = { 0x83, 0xEC, 0x0C, 0x8B, 0x44, 0x24, 0x10, 0x53 };
static const uint32_t DO_MOVE_RVA = 0x0A8090u;       // gmMiniGameUI::DoMove(fx, fy, tx, ty): Event_Move, ret 0x10
static const uint8_t DO_MOVE_PROLOGUE[] = { 0x8B, 0x44, 0x24, 0x10, 0x8B, 0x54, 0x24, 0x08 };
static const uint32_t SHOW_RESULT_RVA = 0x0AA5C0u;   // gmMiniGameUI: the move result's line (retail's words), ret 4
static const uint8_t SHOW_RESULT_PROLOGUE[] = { 0x51, 0xA1, 0x1C, 0xF1, 0x8E, 0x00, 0x53, 0x56 };
static const uint32_t REDRAW_RVA = 0x0A80C0u;        // GameBoardGrid: redraw the piece list, ret
static const uint8_t REDRAW_PROLOGUE[] = { 0x51, 0x53, 0x55, 0x56, 0x57, 0x8B, 0xF9, 0x33 };
static const uint32_t IS_VISIBLE_RVA = 0x0603A0u;    // UIElement::IsVisible() -> bool
static const uint8_t IS_VISIBLE_PROLOGUE[] = { 0xA1, 0x3C, 0xE0, 0x83, 0x00, 0x85, 0xC0, 0x56 };
static const uint32_t SET_VISIBLE_RVA = 0x062390u;   // UIElement::SetVisible(bool), ret 4 (the window's vtable 0x18)
static const uint8_t SET_VISIBLE_PROLOGUE[] = { 0x51, 0x53, 0x56, 0x57, 0x8B, 0x3D, 0x3C, 0xE0 };
// cdecl, caller cleans.
static const uint32_t STALEMATE_RVA = 0x2A9D10u;     // CM_Game::Event_Stalemate(int on)
static const uint8_t STALEMATE_PROLOGUE[] = { 0x83, 0xEC, 0x0C, 0x53, 0x56, 0x57, 0xE8, 0x85 };
static const uint32_t TRY_TO_QUIT_RVA = 0x2AA140u;   // CM_Game::SendNotice_TryToQuitGame(bool): retail's confirmed Resign
static const uint8_t TRY_TO_QUIT_PROLOGUE[] = { 0xE8, 0xCB, 0x06, 0xDD, 0xFF, 0x8B, 0x10, 0x68 };
// gmMiniGameUI::RecvNotice_GameOver(game, winner): thiscall on the notice subobject, ret 8. Detoured.
static const uint32_t GAME_OVER_RVA = 0x0AACD0u;
static const uint8_t GAME_OVER_PROLOGUE[] = { 0x8B, 0x44, 0x24, 0x04, 0x55, 0x8B, 0xE9, 0x3B };

struct ChessCoord {
    int32_t X;
    int32_t Y;
};

using FindListenersFn = void* (__thiscall*)(void* handler, uint32_t notice);
using BoardFn = void (__thiscall*)(void* board);
using MoveFn = int32_t (__thiscall*)(void* board, ChessCoord* from, ChessCoord* to);
using PromoteFn = int32_t (__thiscall*)(void* board, int32_t x, int32_t y, int32_t result);
using DoMoveFn = bool (__thiscall*)(void* ui, int32_t fromX, int32_t fromY, int32_t toX, int32_t toY);
using ShowResultFn = void (__thiscall*)(void* ui, int32_t result);
using IsVisibleFn = bool (__thiscall*)(void* element);
using SetVisibleFn = void (__thiscall*)(void* element, bool visible);
using StalemateFn = void (__cdecl*)(int32_t on);
using TryToQuitFn = void (__cdecl*)(bool confirmed);
using GameOverFn = void (__thiscall*)(void* notice, uint32_t game, int32_t winner);

static AcBridgeShared* g_shared = nullptr;
static HANDLE g_input_mutex = nullptr;
static uintptr_t g_base = 0u;
static bool g_calls_ok = false;
static AcMiniGameSession g_last{};
static bool g_published = false;
static uint32_t g_previous_game = 0u;
static uint32_t g_previous_state = AC_MINIGAME_STATE_NOT_PLAYING;
static GameOverFn g_original_game_over = nullptr;
static void* g_game_over_hook = nullptr;
// The detour's record of the last GameOver for the window's game (written on the render thread, read by the tick
// on the same thread).
static volatile LONG g_game_over_events = 0;
static uint32_t g_game_over_outcome = AC_MINIGAME_OUTCOME_NONE;
static uint32_t g_game_over_game = 0u;
static LONG g_game_over_seen = 0;
// Leaf-detour bookkeeping for removal under the eject park (client_weather.cpp's rule).
static volatile LONG g_active_depth = 0;
static volatile LONG g_foreign_thread_seen = 0;
static volatile LONG g_unattributed_thread_id = 0;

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

static void EnterDetour() {
    InterlockedIncrement(&g_active_depth);
    const LONG threadId = static_cast<LONG>(GetCurrentThreadId());
    const DWORD renderThreadId = AcBridge_GetRenderThreadId();
    if (renderThreadId == 0u) {
        const LONG first = InterlockedCompareExchange(&g_unattributed_thread_id, threadId, 0);
        if (first != 0 && first != threadId) {
            InterlockedExchange(&g_foreign_thread_seen, 1);
        }
    } else if (threadId != static_cast<LONG>(renderThreadId)) {
        InterlockedExchange(&g_foreign_thread_seen, 1);
    }
}

// The window clears its game as it handles the GameOver, so who won is kept here first. Retail ignores a GameOver
// for any game but its own; so does this.
static void __fastcall HookedGameOver(void* notice, void* edx, uint32_t game, int32_t winner) {
    (void)edx;
    EnterDetour();
    __try {
        __try {
            const uintptr_t ui = reinterpret_cast<uintptr_t>(notice) - UI_NOTICE_SUBOBJECT;
            if (game != 0u && U32(ui + UI_GAME) == game) {
                g_game_over_outcome = AcMiniGame_Outcome(winner, static_cast<int32_t>(U32(ui + UI_TEAM)));
                g_game_over_game = game;
                InterlockedIncrement(&g_game_over_events);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        if (const GameOverFn original = g_original_game_over) {
            original(notice, game, winner);
        }
    } __finally {
        InterlockedDecrement(&g_active_depth);
    }
}

// Retail's mini-game window: the gmMiniGameUI whose notice subobject listens for BeginGame (the HUD's mini-game
// indicator listens too, with its own vtable). 0 before the in-world UI exists.
static uintptr_t FindGameWindow() {
    const uintptr_t handler = U32(g_base + EVENT_HANDLER_GLOBAL_RVA);
    if (!handler) {
        return 0u;
    }
    const FindListenersFn find = reinterpret_cast<FindListenersFn>(U32(U32(handler) + FIND_LISTENERS_SLOT));
    const uintptr_t collection = reinterpret_cast<uintptr_t>(find(reinterpret_cast<void*>(handler), BEGIN_GAME_NOTICE));
    if (!collection) {
        return 0u;
    }
    uint32_t walked = 0u;
    for (uintptr_t node = U32(collection + COLLECTION_HEAD); node && walked < LISTENER_WALK_LIMIT;
         node = U32(node + NODE_NEXT), ++walked) {
        const uintptr_t listener = U32(node);
        if (listener && U32(listener) == g_base + UI_NOTICE_VTABLE_RVA) {
            const uintptr_t ui = listener - UI_NOTICE_SUBOBJECT;
            if (U32(ui) == g_base + UI_VTABLE_RVA && U32(ui + UI_BOARD)) {
                return ui;
            }
        }
    }
    return 0u;
}

// The window as it is now: shown, its game, state, team, whose turn, the flags and the 64 squares.
static void ReadWindow(uintptr_t ui, uintptr_t board, AcMiniGameSession& value) {
    value.flags = AC_MINIGAME_SESSION_VALID;
    if (reinterpret_cast<IsVisibleFn>(g_base + IS_VISIBLE_RVA)(reinterpret_cast<void*>(ui))) {
        value.flags |= AC_MINIGAME_SESSION_SHOWN;
    }
    value.game_id = U32(ui + UI_GAME);
    value.state = U32(ui + UI_STATE);
    value.team = static_cast<int32_t>(U32(ui + UI_TEAM));
    value.side_to_move = static_cast<int32_t>(U32(board + BOARD_CUR_PLAYER));
    if (value.game_id) {
        value.flags |= AC_MINIGAME_SESSION_IN_GAME;
    }
    if (U32(ui + UI_STALEMATE)) {
        value.flags |= AC_MINIGAME_SESSION_STALEMATE_OFFERED;
    }
    if (U32(board + BOARD_LAST_CHECK)) {
        value.flags |= AC_MINIGAME_SESSION_CHECK;
    }
    for (uint32_t team = 0u; team < 2u; ++team) {
        for (uint32_t index = 0u; index < 6u; ++index) {
            value.piece_icons[team * 6u + ICON_KINDS[index] - 1u] =
                U32(board + BOARD_PIECE_ICONS + (team * 6u + index) * 4u);
        }
    }
    for (uint32_t square = 0u; square < AC_MINIGAME_BOARD_SQUARES; ++square) {
        const uintptr_t piece = U32(board + BOARD_SQUARES + square * 4u);
        value.board[square] = piece ? AcMiniGame_EncodePiece(U32(piece + PIECE_TYPE),
                                                             static_cast<int32_t>(U32(piece + PIECE_PLAYER)))
                                    : static_cast<uint8_t>(AC_MINIGAME_PIECE_EMPTY);
    }
}

static uint32_t NextOutcomeGeneration(uint32_t Generation) {
    return Generation + 1u == 0u ? 1u : Generation + 1u;
}

// The rest of GameBoardGrid::HandleMousePresses once it has the two squares: the client's rules move the piece
// (and make a pawn on the last rank a queen), DoMove sends it, the window says the result in retail's words and
// redraws. A refused move changes nothing and says why.
static uint32_t ApplyMove(uintptr_t ui, uintptr_t board, const AcMiniGameRequest& request, int32_t* outMoveCode) {
    void* const boardObject = reinterpret_cast<void*>(board);
    void* const uiObject = reinterpret_cast<void*>(ui);
    ChessCoord* const selected = reinterpret_cast<ChessCoord*>(board + BOARD_SELECTED);
    ChessCoord from{ static_cast<int32_t>(request.from_x), static_cast<int32_t>(request.from_y) };
    ChessCoord to{ static_cast<int32_t>(request.to_x), static_cast<int32_t>(request.to_y) };
    *selected = from;
    reinterpret_cast<BoardFn>(g_base + PREPARE_MOVE_RVA)(boardObject);
    int32_t result = reinterpret_cast<MoveFn>(g_base + MOVE_RVA)(boardObject, selected, &to);
    if (result > 0) {
        if ((result & MOVE_PROMOTION) != 0) {
            result = reinterpret_cast<PromoteFn>(g_base + PROMOTE_RVA)(boardObject, to.X, to.Y, result);
        }
        reinterpret_cast<DoMoveFn>(g_base + DO_MOVE_RVA)(uiObject, from.X, from.Y, to.X, to.Y);
        *selected = to;
    } else {
        *selected = ChessCoord{ -1, -1 };
    }
    reinterpret_cast<ShowResultFn>(g_base + SHOW_RESULT_RVA)(uiObject, result);
    reinterpret_cast<BoardFn>(g_base + REDRAW_RVA)(boardObject);
    *outMoveCode = result;
    return result > 0 ? static_cast<uint32_t>(AC_MINIGAME_REFUSAL_NONE)
                      : static_cast<uint32_t>(AC_MINIGAME_REFUSAL_ILLEGAL_MOVE);
}

// Applies one current request; the result is what the client did with it (the session follows the server).
static uint32_t ApplyRequest(uintptr_t ui, uintptr_t board, AcMiniGameSession& session,
                             const AcMiniGameRequest& request, uint32_t* outRefusal) {
    switch (request.operation) {
    case AC_MINIGAME_OP_MOVE:
        *outRefusal = AcMiniGame_CheckMove(request, session.state, session.team, session.board);
        if (*outRefusal == AC_MINIGAME_REFUSAL_NONE) {
            *outRefusal = ApplyMove(ui, board, request, &session.last_move_code);
        }
        return *outRefusal == AC_MINIGAME_REFUSAL_NONE ? AC_MINIGAME_RESULT_SENT : AC_MINIGAME_RESULT_REFUSED;
    case AC_MINIGAME_OP_STALEMATE: {
        // Retail's Stalemate button toggles the flag and sends it; the request names the value instead.
        const int32_t on = request.stalemate != 0u ? 1 : 0;
        *reinterpret_cast<volatile uint32_t*>(ui + UI_STALEMATE) = static_cast<uint32_t>(on);
        reinterpret_cast<StalemateFn>(g_base + STALEMATE_RVA)(on);
        return AC_MINIGAME_RESULT_SENT;
    }
    case AC_MINIGAME_OP_RESIGN:
        // What retail's Resign dialog does on Yes: Event_Quit, the window leaves the game and hides.
        session.outcome = AC_MINIGAME_OUTCOME_RESIGNED;
        session.outcome_game_id = session.game_id;
        session.outcome_generation = NextOutcomeGeneration(session.outcome_generation);
        reinterpret_cast<TryToQuitFn>(g_base + TRY_TO_QUIT_RVA)(true);
        return AC_MINIGAME_RESULT_SENT;
    case AC_MINIGAME_OP_CLOSE:
        reinterpret_cast<SetVisibleFn>(g_base + SET_VISIBLE_RVA)(reinterpret_cast<void*>(ui), false);
        return AC_MINIGAME_RESULT_SENT;
    default:
        *outRefusal = AC_MINIGAME_REFUSAL_UNKNOWN_OP;
        return AC_MINIGAME_RESULT_REFUSED;
    }
}

static void Publish(const AcMiniGameSession& value) {
    AcMiniGameSession& session = g_shared->minigame.session;
    if (g_published && memcmp(reinterpret_cast<const uint8_t*>(&value) + 4,
                              reinterpret_cast<const uint8_t*>(&g_last) + 4, sizeof(value) - 4) == 0) {
        return;
    }
    _InterlockedIncrement(reinterpret_cast<volatile long*>(&session.seq));
    _ReadWriteBarrier();
    memcpy(reinterpret_cast<uint8_t*>(&session) + 4, reinterpret_cast<const uint8_t*>(&value) + 4,
           sizeof(session) - 4);
    _ReadWriteBarrier();
    _InterlockedIncrement(reinterpret_cast<volatile long*>(&session.seq));
    g_last = value;
    g_published = true;
}

void AcBridge_MiniGameInitialize(AcBridgeShared* shared, HANDLE input_mutex) {
    g_shared = shared;
    g_input_mutex = input_mutex;
    g_base = reinterpret_cast<uintptr_t>(AcClientModule());
    g_published = false;
    g_last = AcMiniGameSession{};
    g_previous_game = 0u;
    g_previous_state = AC_MINIGAME_STATE_NOT_PLAYING;
    g_game_over_seen = InterlockedCompareExchange(&g_game_over_events, 0, 0);
    if (!shared) {
        return;
    }
    // A request written for an earlier bridge is never applied by this one.
    const DWORD locked = input_mutex ? WaitForSingleObject(input_mutex, 1000u) : WAIT_FAILED;
    if (locked == WAIT_OBJECT_0 || locked == WAIT_ABANDONED) {
        AcMiniGameRequest& request = shared->minigame.request;
        request.schema = AC_MINIGAME_SCHEMA;
        request.accepted_seq = request.publish_seq;
        ReleaseMutex(input_mutex);
    }
}

void AcBridge_MiniGameShutdown() {
    g_shared = nullptr;
    g_input_mutex = nullptr;
}

void AcBridge_TickMiniGame(AcBridgeShared* shared) {
    if (!shared || shared != g_shared || !g_base) {
        return;
    }
    AcMiniGameSession value{};
    value.schema = AC_MINIGAME_SCHEMA;
    value.bridge_epoch = BridgeEpoch();
    value.team = -1;
    value.game_generation = g_last.game_generation;
    value.last_request_seq = g_last.last_request_seq;
    value.last_result = g_last.last_result;
    value.last_refusal = g_last.last_refusal;
    value.last_move_code = g_last.last_move_code;
    value.outcome = g_last.outcome;
    value.outcome_game_id = g_last.outcome_game_id;
    value.outcome_generation = g_last.outcome_generation;
    __try {
        const uintptr_t ui = g_calls_ok ? FindGameWindow() : 0u;
        const uintptr_t board = ui ? U32(ui + UI_BOARD) : 0u;
        if (board) {
            ReadWindow(ui, board, value);
            value.game_generation = AcMiniGame_NextGeneration(value.game_generation, g_previous_game, value.game_id);
            const LONG events = InterlockedCompareExchange(&g_game_over_events, 0, 0);
            if (events != g_game_over_seen) {
                g_game_over_seen = events;
                value.outcome = g_game_over_outcome;
                value.outcome_game_id = g_game_over_game;
                value.outcome_generation = NextOutcomeGeneration(value.outcome_generation);
            } else if (AcMiniGame_JoinRefused(g_previous_state, g_previous_game, value.state, value.game_id)) {
                value.outcome = AC_MINIGAME_OUTCOME_JOIN_REFUSED;
                value.outcome_game_id = g_previous_game;
                value.outcome_generation = NextOutcomeGeneration(value.outcome_generation);
            }
            g_previous_game = value.game_id;
            g_previous_state = value.state;
        }
        // UE's request: acked whatever it is; applied only when it is current.
        const DWORD locked = g_input_mutex ? WaitForSingleObject(g_input_mutex, 0) : WAIT_FAILED;
        if (locked == WAIT_OBJECT_0 || locked == WAIT_ABANDONED) {
            AcMiniGameRequest& channel = shared->minigame.request;
            const bool bPending = channel.publish_seq != channel.accepted_seq;
            const AcMiniGameRequest request = channel;
            if (bPending) {
                channel.accepted_seq = channel.publish_seq;
            }
            ReleaseMutex(g_input_mutex);
            if (bPending) {
                uint32_t refusal = board
                    ? AcMiniGame_CheckRequest(request, value.bridge_epoch, value.game_generation, value.game_id)
                    : static_cast<uint32_t>(AC_MINIGAME_REFUSAL_UNAVAILABLE);
                uint32_t result = AC_MINIGAME_RESULT_REFUSED;
                if (refusal == AC_MINIGAME_REFUSAL_NONE) {
                    result = ApplyRequest(ui, board, value, request, &refusal);
                }
                value.last_request_seq = request.publish_seq;
                value.last_result = result;
                value.last_refusal = result == AC_MINIGAME_RESULT_REFUSED ? refusal : AC_MINIGAME_REFUSAL_NONE;
                if (result == AC_MINIGAME_RESULT_SENT) {
                    // The window changed under the request (a move, a resign, a hidden window): publish it as it is
                    // now. A resign that left the game is its own outcome, never a refused join.
                    ReadWindow(ui, board, value);
                    g_previous_game = value.game_id;
                    g_previous_state = value.state;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        value.flags = AC_MINIGAME_SESSION_NONE;
        value.game_id = 0u;
        value.state = AC_MINIGAME_STATE_NOT_PLAYING;
        value.team = -1;
        memset(value.board, 0, sizeof(value.board));
    }
    Publish(value);
}

bool AcBridge_InstallMiniGame() {
    if (!g_base || !g_shared) {
        return false;
    }
    g_calls_ok =
        PrologueMatches(g_base + GET_EVENT_HANDLER_RVA, GET_EVENT_HANDLER_PROLOGUE, sizeof(GET_EVENT_HANDLER_PROLOGUE)) &&
        PrologueMatches(g_base + PREPARE_MOVE_RVA, PREPARE_MOVE_PROLOGUE, sizeof(PREPARE_MOVE_PROLOGUE)) &&
        PrologueMatches(g_base + MOVE_RVA, MOVE_PROLOGUE, sizeof(MOVE_PROLOGUE)) &&
        PrologueMatches(g_base + PROMOTE_RVA, PROMOTE_PROLOGUE, sizeof(PROMOTE_PROLOGUE)) &&
        PrologueMatches(g_base + DO_MOVE_RVA, DO_MOVE_PROLOGUE, sizeof(DO_MOVE_PROLOGUE)) &&
        PrologueMatches(g_base + SHOW_RESULT_RVA, SHOW_RESULT_PROLOGUE, sizeof(SHOW_RESULT_PROLOGUE)) &&
        PrologueMatches(g_base + REDRAW_RVA, REDRAW_PROLOGUE, sizeof(REDRAW_PROLOGUE)) &&
        PrologueMatches(g_base + IS_VISIBLE_RVA, IS_VISIBLE_PROLOGUE, sizeof(IS_VISIBLE_PROLOGUE)) &&
        PrologueMatches(g_base + SET_VISIBLE_RVA, SET_VISIBLE_PROLOGUE, sizeof(SET_VISIBLE_PROLOGUE)) &&
        PrologueMatches(g_base + STALEMATE_RVA, STALEMATE_PROLOGUE, sizeof(STALEMATE_PROLOGUE)) &&
        PrologueMatches(g_base + TRY_TO_QUIT_RVA, TRY_TO_QUIT_PROLOGUE, sizeof(TRY_TO_QUIT_PROLOGUE));
    // The window's own vtable must still send SetVisible where the BeginGame/EndGame notices call it.
    __try {
        g_calls_ok = g_calls_ok &&
            U32(g_base + UI_VTABLE_RVA + UI_SET_VISIBLE_SLOT) == g_base + SET_VISIBLE_RVA;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_calls_ok = false;
    }
    if (!g_calls_ok) {
        OutputDebugStringA("acbridge: mini-game call prologue mismatch; the chess board stays in the client\n");
        return false;
    }
    if (g_game_over_hook) {
        return true;
    }
    void* const target = reinterpret_cast<void*>(g_base + GAME_OVER_RVA);
    // Without it a game's result would be lost: the board then stays in the client.
    if (!PrologueMatches(g_base + GAME_OVER_RVA, GAME_OVER_PROLOGUE, sizeof(GAME_OVER_PROLOGUE)) ||
        MH_CreateHook(target, reinterpret_cast<void*>(&HookedGameOver),
                      reinterpret_cast<void**>(&g_original_game_over)) != MH_OK ||
        MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        g_original_game_over = nullptr;
        g_calls_ok = false;
        OutputDebugStringA("acbridge: mini-game GameOver not hooked; the chess board stays in the client\n");
        return false;
    }
    g_game_over_hook = target;
    return true;
}

bool AcBridge_RemoveMiniGameHooks(DWORD renderThreadId) {
    const LONG unattributed = InterlockedCompareExchange(&g_unattributed_thread_id, 0, 0);
    if (renderThreadId == 0u || InterlockedCompareExchange(&g_active_depth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_foreign_thread_seen, 0, 0) != 0 ||
        (unattributed != 0 && unattributed != static_cast<LONG>(renderThreadId))) {
        return false;
    }
    g_calls_ok = false;
    if (g_game_over_hook) {
        const MH_STATUS removed = MH_RemoveHook(g_game_over_hook);
        if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) {
            return false;
        }
        g_game_over_hook = nullptr;
        g_original_game_over = nullptr;
    }
    return true;
}
