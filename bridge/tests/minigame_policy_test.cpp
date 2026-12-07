#include <cassert>
#include <cstdint>
#include <cstring>

#include "ac_bridge_protocol.h"
#include "minigame_policy.h"

int main() {
    // A request counts only for this bridge; all but CLOSE only for the game in progress, and with no game the
    // refusal says so rather than calling the request stale.
    const uint32_t game = 0x7C6600A1u;
    AcMiniGameRequest request{};
    request.schema = AC_MINIGAME_SCHEMA;
    request.bridge_epoch = 2u;
    request.game_generation = 5u;
    request.operation = AC_MINIGAME_OP_STALEMATE;
    assert(AcMiniGame_CheckRequest(request, 2u, 5u, game) == AC_MINIGAME_REFUSAL_NONE);
    assert(AcMiniGame_CheckRequest(request, 3u, 5u, game) == AC_MINIGAME_REFUSAL_STALE);
    assert(AcMiniGame_CheckRequest(request, 2u, 6u, game) == AC_MINIGAME_REFUSAL_STALE);
    assert(AcMiniGame_CheckRequest(request, 2u, 5u, 0u) == AC_MINIGAME_REFUSAL_NOT_PLAYING);
    request.operation = 99u;
    assert(AcMiniGame_CheckRequest(request, 2u, 5u, game) == AC_MINIGAME_REFUSAL_UNKNOWN_OP);
    request.operation = AC_MINIGAME_OP_NONE;
    assert(AcMiniGame_CheckRequest(request, 2u, 5u, game) == AC_MINIGAME_REFUSAL_UNKNOWN_OP);
    request.operation = AC_MINIGAME_OP_CLOSE;
    request.game_generation = 0u;
    assert(AcMiniGame_CheckRequest(request, 2u, 0u, 0u) == AC_MINIGAME_REFUSAL_NONE);
    assert(AcMiniGame_CheckRequest(request, 2u, 9u, game) == AC_MINIGAME_REFUSAL_NONE);
    assert(AcMiniGame_CheckRequest(request, 3u, 0u, 0u) == AC_MINIGAME_REFUSAL_STALE);
    request.schema = 0u;
    assert(AcMiniGame_CheckRequest(request, 2u, 0u, 0u) == AC_MINIGAME_REFUSAL_STALE);

    // MOVE: your turn, on the board, your own piece on the first square.
    uint8_t board[AC_MINIGAME_BOARD_SQUARES];
    memset(board, 0, sizeof(board));
    board[4 * 8 + 1] = AC_MINIGAME_PIECE_PAWN;                                 // team 0 pawn on e2
    board[4 * 8 + 6] = AC_MINIGAME_PIECE_PAWN | AC_MINIGAME_PIECE_TEAM_ONE;   // team 1 pawn on e7
    AcMiniGameRequest move{};
    move.operation = AC_MINIGAME_OP_MOVE;
    move.from_x = 4u;
    move.from_y = 1u;
    move.to_x = 4u;
    move.to_y = 3u;
    assert(AcMiniGame_CheckMove(move, AC_MINIGAME_STATE_MY_TURN, 0, board) == AC_MINIGAME_REFUSAL_NONE);
    assert(AcMiniGame_CheckMove(move, AC_MINIGAME_STATE_MOVING, 0, board) == AC_MINIGAME_REFUSAL_NOT_YOUR_TURN);
    assert(AcMiniGame_CheckMove(move, AC_MINIGAME_STATE_OPPONENT_TURN, 0, board) ==
           AC_MINIGAME_REFUSAL_NOT_YOUR_TURN);
    assert(AcMiniGame_CheckMove(move, AC_MINIGAME_STATE_MY_TURN, 1, board) == AC_MINIGAME_REFUSAL_NOT_YOUR_PIECE);
    move.from_y = 6u;
    move.to_y = 4u;
    assert(AcMiniGame_CheckMove(move, AC_MINIGAME_STATE_MY_TURN, 1, board) == AC_MINIGAME_REFUSAL_NONE);
    move.from_y = 3u;
    assert(AcMiniGame_CheckMove(move, AC_MINIGAME_STATE_MY_TURN, 0, board) == AC_MINIGAME_REFUSAL_NOT_YOUR_PIECE);
    move.from_y = 1u;
    move.to_y = 8u;
    assert(AcMiniGame_CheckMove(move, AC_MINIGAME_STATE_MY_TURN, 0, board) == AC_MINIGAME_REFUSAL_OFF_BOARD);
    move.to_y = 3u;
    move.from_x = 0xFFFFFFFFu;  // -1 as UE might write it
    assert(AcMiniGame_CheckMove(move, AC_MINIGAME_STATE_MY_TURN, 0, board) == AC_MINIGAME_REFUSAL_OFF_BOARD);

    // A square holds the piece's kind and its team; anything else is empty.
    assert(AcMiniGame_EncodePiece(AC_MINIGAME_PIECE_KING, 0) == AC_MINIGAME_PIECE_KING);
    assert(AcMiniGame_EncodePiece(AC_MINIGAME_PIECE_QUEEN, 1) ==
           (AC_MINIGAME_PIECE_QUEEN | AC_MINIGAME_PIECE_TEAM_ONE));
    assert(AcMiniGame_EncodePiece(0u, 1) == AC_MINIGAME_PIECE_EMPTY);
    assert(AcMiniGame_EncodePiece(7u, 0) == AC_MINIGAME_PIECE_EMPTY);

    // The server's winner, as retail's GameOver words it.
    assert(AcMiniGame_Outcome(0, 0) == AC_MINIGAME_OUTCOME_WON);
    assert(AcMiniGame_Outcome(1, 0) == AC_MINIGAME_OUTCOME_LOST);
    assert(AcMiniGame_Outcome(1, 1) == AC_MINIGAME_OUTCOME_WON);
    assert(AcMiniGame_Outcome(-1, 0) == AC_MINIGAME_OUTCOME_STALEMATE);
    assert(AcMiniGame_Outcome(-2, 1) == AC_MINIGAME_OUTCOME_ENDED);

    // A game starts with a new game id; the same one or none keeps the generation, and it never wraps to 0.
    assert(AcMiniGame_NextGeneration(0u, 0u, game) == 1u);
    assert(AcMiniGame_NextGeneration(1u, game, game) == 1u);
    assert(AcMiniGame_NextGeneration(1u, game, 0u) == 1u);
    assert(AcMiniGame_NextGeneration(1u, 0u, game) == 2u);
    assert(AcMiniGame_NextGeneration(1u, game, game + 1u) == 2u);
    assert(AcMiniGame_NextGeneration(0xFFFFFFFFu, 0u, game) == 1u);

    // A refused join drops the game while it was joining; leaving any other state is not one.
    assert(AcMiniGame_JoinRefused(AC_MINIGAME_STATE_JOINING, game, AC_MINIGAME_STATE_NOT_PLAYING, 0u));
    assert(!AcMiniGame_JoinRefused(AC_MINIGAME_STATE_JOINING, game, AC_MINIGAME_STATE_WAITING_TO_START, game));
    assert(!AcMiniGame_JoinRefused(AC_MINIGAME_STATE_MY_TURN, game, AC_MINIGAME_STATE_NOT_PLAYING, 0u));
    assert(!AcMiniGame_JoinRefused(AC_MINIGAME_STATE_JOINING, 0u, AC_MINIGAME_STATE_NOT_PLAYING, 0u));
    return 0;
}
