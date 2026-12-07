// #3225 (v147): retail's chess board, read for UE; requests go through FAcBridgeInputWriter::SubmitMiniGameRequest.

#include "AcBridgeReader.h"
#include "AcMiniGameSessionState.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeMiniGame.h"
#include "HAL/PlatformMisc.h"

/** A square holds nothing, or a piece of a known kind (with or without the team-one bit). */
static bool IsKnownSquare(uint8 Square)
{
	const uint8 Kind = Square & AC_MINIGAME_PIECE_KIND_MASK;
	const bool bTeamOne = (Square & AC_MINIGAME_PIECE_TEAM_ONE) != 0u;
	if ((Square & ~(AC_MINIGAME_PIECE_KIND_MASK | AC_MINIGAME_PIECE_TEAM_ONE)) != 0u)
	{
		return false;
	}
	return Kind == AC_MINIGAME_PIECE_EMPTY ? !bTeamOne : Kind <= AC_MINIGAME_PIECE_KING;
}

static void DecodeMiniGameSession(const AcMiniGameSession& Copy, FAcMiniGameSessionState& Out)
{
	FAcMiniGameSessionState Tmp;
	Tmp.BridgeEpoch = Copy.bridge_epoch;
	Tmp.GameGeneration = Copy.game_generation;
	Tmp.LastRequestSeq = Copy.last_request_seq;
	Tmp.LastResult = Copy.last_result;
	Tmp.LastRefusal = Copy.last_refusal;
	Tmp.LastMoveCode = Copy.last_move_code;
	Tmp.Outcome = Copy.outcome;
	Tmp.OutcomeGameId = Copy.outcome_game_id;
	Tmp.OutcomeGeneration = Copy.outcome_generation;
	bool bWellFormed = Copy.state <= AC_MINIGAME_STATE_OPPONENT_TURN && Copy.team >= -1 && Copy.team <= 1 &&
		Copy.outcome <= AC_MINIGAME_OUTCOME_JOIN_REFUSED;
	for (uint32 Square = 0u; bWellFormed && Square < AC_MINIGAME_BOARD_SQUARES; ++Square)
	{
		bWellFormed = IsKnownSquare(Copy.board[Square]);
	}
	if (bWellFormed && (Copy.flags & AC_MINIGAME_SESSION_VALID) != 0u)
	{
		Tmp.bValid = true;
		Tmp.bShown = (Copy.flags & AC_MINIGAME_SESSION_SHOWN) != 0u;
		Tmp.bInGame = (Copy.flags & AC_MINIGAME_SESSION_IN_GAME) != 0u && Copy.game_id != 0u;
		Tmp.bStalemateOffered = (Copy.flags & AC_MINIGAME_SESSION_STALEMATE_OFFERED) != 0u;
		Tmp.bCheck = (Copy.flags & AC_MINIGAME_SESSION_CHECK) != 0u;
		Tmp.GameId = Copy.game_id;
		Tmp.State = Copy.state;
		Tmp.Team = Copy.team;
		Tmp.SideToMove = Copy.side_to_move;
		FMemory::Memcpy(Tmp.PieceIcons, Copy.piece_icons, sizeof(Tmp.PieceIcons));
		FMemory::Memcpy(Tmp.Board, Copy.board, sizeof(Tmp.Board));
	}
	Out = Tmp;
}

bool FAcBridgeReader::ReadMiniGameSession(uint32& InOutSeq, FAcMiniGameSessionState& Out) const
{
	if (NativeLobby)
	{
		AcMiniGameSession Copy{};
		if (!NativeEpoch || !AcLobbyNativeMiniGame::CopyChess(*NativeLobby, InOutSeq, Copy))
		{
			return false;
		}
		Copy.bridge_epoch = NativeEpoch;
		DecodeMiniGameSession(Copy, Out);
		return true;
	}
	if (!Shared || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const AcMiniGameSession& Session = Shared->minigame.session;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq = Session.seq;
		if (Seq == 0u || (Seq & 1u) != 0u)
		{
			continue;
		}
		if (Seq == InOutSeq)
		{
			return false;
		}
		AcMiniGameSession Copy{};
		FPlatformMisc::MemoryBarrier();
		FMemory::Memcpy(&Copy, &Session, sizeof(AcMiniGameSession));
		FPlatformMisc::MemoryBarrier();
		if (Session.seq != Seq)
		{
			continue;
		}
		InOutSeq = Seq;
		if (Copy.schema != AC_MINIGAME_SCHEMA)
		{
			return false;
		}
		DecodeMiniGameSession(Copy, Out);
		return true;
	}
	return false;
}
