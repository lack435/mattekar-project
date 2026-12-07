// minigame_policy.h -- the pure rules of the v147 chess board (#3225), kept apart from the client calls so a
// policy test runs them without a client (re/offsets/minigame.md).
#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

// Whether a request may be applied at all, before its own operation's rules: it is for this bridge, it names
// a known operation, and (except CLOSE, which only hides the window) a game is in progress and it is that game.
// The order is what the refusal says: no game is NOT_PLAYING, not STALE.
inline uint32_t AcMiniGame_CheckRequest(const AcMiniGameRequest& Request, uint32_t BridgeEpoch,
                                        uint32_t GameGeneration, uint32_t GameId) {
    if (Request.schema != AC_MINIGAME_SCHEMA || Request.bridge_epoch != BridgeEpoch) {
        return AC_MINIGAME_REFUSAL_STALE;
    }
    if (Request.operation == AC_MINIGAME_OP_CLOSE) {
        return AC_MINIGAME_REFUSAL_NONE;
    }
    if (Request.operation != AC_MINIGAME_OP_MOVE && Request.operation != AC_MINIGAME_OP_STALEMATE &&
        Request.operation != AC_MINIGAME_OP_RESIGN) {
        return AC_MINIGAME_REFUSAL_UNKNOWN_OP;
    }
    if (GameId == 0u) {
        return AC_MINIGAME_REFUSAL_NOT_PLAYING;
    }
    if (GameGeneration == 0u || Request.game_generation != GameGeneration) {
        return AC_MINIGAME_REFUSAL_STALE;
    }
    return AC_MINIGAME_REFUSAL_NONE;
}

// A MOVE before the client's rules see it, as retail's board click (GameBoardGrid::HandleMousePresses) admits
// one: your turn, both squares on the board, your own piece on the first. The rules decide the rest.
inline uint32_t AcMiniGame_CheckMove(const AcMiniGameRequest& Request, uint32_t State, int32_t Team,
                                     const uint8_t* Board) {
    if (State != AC_MINIGAME_STATE_MY_TURN) {
        return AC_MINIGAME_REFUSAL_NOT_YOUR_TURN;
    }
    if (Request.from_x > 7u || Request.from_y > 7u || Request.to_x > 7u || Request.to_y > 7u) {
        return AC_MINIGAME_REFUSAL_OFF_BOARD;
    }
    const uint8_t Piece = Board[Request.from_x * 8u + Request.from_y];
    const int32_t Owner = (Piece & AC_MINIGAME_PIECE_TEAM_ONE) != 0u ? 1 : 0;
    if ((Piece & AC_MINIGAME_PIECE_KIND_MASK) == AC_MINIGAME_PIECE_EMPTY || Owner != Team) {
        return AC_MINIGAME_REFUSAL_NOT_YOUR_PIECE;
    }
    return AC_MINIGAME_REFUSAL_NONE;
}

// One square of CChessLogic's board as published: the piece's kind (ChessPieceType 1-6) and its team.
inline uint8_t AcMiniGame_EncodePiece(uint32_t Kind, int32_t Player) {
    if (Kind < AC_MINIGAME_PIECE_PAWN || Kind > AC_MINIGAME_PIECE_KING) {
        return AC_MINIGAME_PIECE_EMPTY;
    }
    return static_cast<uint8_t>(Kind | (Player == 1 ? AC_MINIGAME_PIECE_TEAM_ONE : 0u));
}

// The server's GameOver for your game: its winner is a team, -1 for a stalemate, -2 for a game it ended with
// no result (gmMiniGameUI::RecvNotice_GameOver words them so).
inline uint32_t AcMiniGame_Outcome(int32_t Winner, int32_t Team) {
    if (Winner == -1) {
        return AC_MINIGAME_OUTCOME_STALEMATE;
    }
    if (Winner == -2) {
        return AC_MINIGAME_OUTCOME_ENDED;
    }
    return Winner == Team ? AC_MINIGAME_OUTCOME_WON : AC_MINIGAME_OUTCOME_LOST;
}

// A game starts when the window takes a game: a game id where there was none, or another one.
inline uint32_t AcMiniGame_NextGeneration(uint32_t Generation, uint32_t PreviousGameId, uint32_t GameId) {
    if (GameId == 0u || GameId == PreviousGameId) {
        return Generation;
    }
    const uint32_t Next = Generation + 1u;
    return Next == 0u ? 1u : Next;
}

// The server refused a join: retail's JoinGameResponse(-1) drops the game while it was joining, with no
// GameOver. Any other way out of a game passes through GameOver or a resign the bridge records itself.
inline bool AcMiniGame_JoinRefused(uint32_t PreviousState, uint32_t PreviousGameId, uint32_t State,
                                   uint32_t GameId) {
    return PreviousState == AC_MINIGAME_STATE_JOINING && PreviousGameId != 0u && GameId == 0u &&
        State == AC_MINIGAME_STATE_NOT_PLAYING;
}
