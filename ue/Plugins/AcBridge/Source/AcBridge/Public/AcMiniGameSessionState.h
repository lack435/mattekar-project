#pragma once

#include "CoreTypes.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h" // the IPC contract (shared/include)
THIRD_PARTY_INCLUDES_END

#include "HAL/Platform.h"

/** v147 (#3225): retail's chess board as the bridge publishes it (AcMiniGameSession), copied out. */
struct FAcMiniGameSessionState
{
	/** The bridge found retail's mini-game window (its calls passed their checks). */
	bool bValid = false;
	/** Retail's window is shown. */
	bool bShown = false;
	/** The window has a game (GameId != 0). */
	bool bInGame = false;
	/** You have offered a stalemate. */
	bool bStalemateOffered = false;
	/** The last move put the side to move in check. */
	bool bCheck = false;
	uint32 BridgeEpoch = 0;
	/** The board's object id; 0 = no game. */
	uint32 GameId = 0;
	/** AcMiniGameState. */
	uint32 State = AC_MINIGAME_STATE_NOT_PLAYING;
	/** 0 or 1 (team 0 is white and moves first); -1 until the server seats you. */
	int32 Team = -1;
	int32 SideToMove = 0;
	/** Bumps each time a game starts; requests name it. */
	uint32 GameGeneration = 0;
	/** The request publish_seq the bridge last took, its AcMiniGameResult and, when refused, its AcMiniGameRefusal. */
	uint32 LastRequestSeq = 0;
	uint32 LastResult = AC_MINIGAME_RESULT_NONE;
	uint32 LastRefusal = AC_MINIGAME_REFUSAL_NONE;
	/** The client's ChessMoveResult for the last MOVE: > 0 moved, < 0 retail's reason. */
	int32 LastMoveCode = 0;
	/** AcMiniGameOutcome of the last game that ended, its board, and a count that bumps each time a game ends. */
	uint32 Outcome = AC_MINIGAME_OUTCOME_NONE;
	uint32 OutcomeGameId = 0;
	uint32 OutcomeGeneration = 0;
	/** Retail's piece art (0x06 icon DIDs), [team * 6 + kind - 1]; 0 until the window loaded them. */
	uint32 PieceIcons[AC_MINIGAME_PIECE_ICONS] = {};
	/** AcMiniGamePiece per square, [x * 8 + y]: x the file (0 = a), y the rank (0 = rank 1). */
	uint8 Board[AC_MINIGAME_BOARD_SQUARES] = {};
};
