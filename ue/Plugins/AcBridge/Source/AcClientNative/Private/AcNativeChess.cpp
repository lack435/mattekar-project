#include "AcNativeSessionWorker.h"

#include "AcNativeSession.h"
#include "Misc/ScopeLock.h"

// gmMiniGameUI's own words. The client says them itself (the server sends none of these), each through SetInfoText to
// chat type 0, except the two "already playing" lines, which go to the centre line (type 0x1A). Retail ends each chat
// line with a newline; it is left off here, as the bridge's capture of the same lines trims it.
static constexpr const TCHAR* ChessJoinBoardLine = TEXT("To join a game, select and use the game board.");

static const TCHAR* ChessMoveReason(int32 Code)
{
	switch (Code)
	{
	case -100: return TEXT("The selected piece cannot move that direction");
	case -101: return TEXT("The selected piece cannot move that far");
	case -102: return TEXT("You tried to move an empty square");
	case -103: return TEXT("The selected piece is not yours");
	case -104: return TEXT("You cannot move off the board");
	case -105: return TEXT("You cannot attack your own pieces");
	case -106: return TEXT("That move would put you in check");
	case -107: return TEXT("You can only move through empty squares");
	case -108: return TEXT("You cannot castle out of check");
	case -109: return TEXT("You cannot castle through check");
	case -110: return TEXT("You cannot castle after moving the King or Rook");
	default: return TEXT("That move is invalid");
	}
}

// The line for the player's own move: the rules' result when the board tries it, or the server's code when it refuses.
static FString ChessMoveResultLine(int32 Result)
{
	if (Result > 0)
	{
		if ((Result & static_cast<int32>(AcCore::EChessMoveResult::Checkmate)) != 0)
		{
			return TEXT("You have checkmated your opponent!");
		}
		return (Result & static_cast<int32>(AcCore::EChessMoveResult::Check)) != 0
			? TEXT("Move in progress.  Your opponent is in Check.") : TEXT("Move in progress.");
	}
	if (Result == static_cast<int32>(AcCore::EChessMoveResult::NotYourTurn))
	{
		return TEXT("Its not your turn, please wait for your opponents move.");
	}
	return FString::Printf(TEXT("%s, try again.  It is your turn to move."), ChessMoveReason(Result));
}

// The line for the opponent's move, from the rules' result for it.
static const TCHAR* ChessOpponentMoveLine(AcCore::EChessMoveResult Result)
{
	const int32 Flags = static_cast<int32>(Result);
	if ((Flags & static_cast<int32>(AcCore::EChessMoveResult::Checkmate)) != 0)
	{
		return TEXT("You have been checkmated!");
	}
	return (Flags & static_cast<int32>(AcCore::EChessMoveResult::Check)) != 0
		? TEXT("You are in check!  It is your turn to move.") : TEXT("It is your turn to move.");
}

bool FAcNativeSessionWorker::SendGameAction(uint32 Sequence, std::vector<uint8_t> Bytes)
{
	if (Bytes.empty() || bCloseRequested.load() || !Send(GameQueue, std::move(Bytes)))
	{
		return false;
	}
	LastActionSequence.store(Sequence);
	return true;
}

bool FAcNativeSessionWorker::CopyChess(uint32& InOutRevision, AcMiniGameSession& Out) const
{
	FScopeLock Lock(&UpdateMutex);
	if (ChessSnapshot.seq == InOutRevision)
	{
		return false;
	}
	Out = ChessSnapshot;
	InOutRevision = ChessSnapshot.seq;
	return true;
}

EAcNativeGameplayResult FAcNativeSessionWorker::RequestChess(AcMiniGameRequest Request)
{
	FScopeLock Lock(&UpdateMutex);
	return GameplayCommands.Enqueue(Request);
}

bool FAcNativeSessionWorker::UseChessBoard(uint32 ObjectId)
{
	const uint32 Sequence = LastActionSequence.load() + 1u;
	const uint32 PlayingBoard = Chess.GetBoardId();
	if (Chess.Begin(ObjectId, Sequence, [this, Sequence](const uint8* Bytes, size_t Size)
		{
			return SendGameAction(Sequence, {Bytes, Bytes + Size});
		}))
	{
		++ChessState.game_generation;
		ChessState.outcome = AC_MINIGAME_OUTCOME_NONE;
		PostChessLine(TEXT("Attempting to join game, please wait..."));
	}
	else if (PlayingBoard && ObjectId)
	{
		PostGameplayNotice(PlayingBoard == ObjectId
			? TEXT("You are already playing this game.") : TEXT("You are already playing another game."));
	}
	PublishChess();
	return Chess.IsVisible();
}

void FAcNativeSessionWorker::SendChess(const AcMiniGameRequest& Request)
{
	const uint32 Sequence = LastActionSequence.load() + 1u;
	const AcCore::FChessActionSink Submit = [this, Sequence](const uint8* Bytes, size_t Size)
	{
		return SendGameAction(Sequence, {Bytes, Bytes + Size});
	};
	uint32 Refusal = AC_MINIGAME_REFUSAL_NONE;
	int32 MoveCode = 0;
	const uint32 BoardId = Chess.GetBoardId();
	if (Request.game_generation != ChessState.game_generation)
	{
		Refusal = AC_MINIGAME_REFUSAL_STALE;
	}
	else if (Request.operation == AC_MINIGAME_OP_CLOSE)
	{
		Chess.Hide();
	}
	else if (!BoardId)
	{
		Refusal = AC_MINIGAME_REFUSAL_NOT_PLAYING;
	}
	else
	{
		switch (Request.operation)
		{
		case AC_MINIGAME_OP_MOVE:
			if (Chess.GetState() != AcCore::EChessGameState::MyTurn)
			{
				// Retail's board takes a press only on the player's turn, and says nothing otherwise.
				Refusal = AC_MINIGAME_REFUSAL_NOT_YOUR_TURN;
				break;
			}
			MoveCode = static_cast<int32>(Chess.Move(
				{{static_cast<int32>(Request.from_x), static_cast<int32>(Request.from_y)},
				 {static_cast<int32>(Request.to_x), static_cast<int32>(Request.to_y)}}, Sequence, Submit));
			if (MoveCode)
			{
				// Moved and sent, or refused by the rules: either way the board says the result.
				PostChessLine(ChessMoveResultLine(MoveCode));
			}
			if (MoveCode <= 0)
			{
				Refusal = MoveCode ? AC_MINIGAME_REFUSAL_ILLEGAL_MOVE : AC_MINIGAME_REFUSAL_UNAVAILABLE;
			}
			break;
		case AC_MINIGAME_OP_STALEMATE:
			if ((Request.stalemate != 0) != Chess.HasOfferedStalemate() &&
				!Chess.ToggleStalemate(Sequence, Submit))
			{
				Refusal = AC_MINIGAME_REFUSAL_UNAVAILABLE;
			}
			break;
		case AC_MINIGAME_OP_RESIGN:
			if (Chess.Quit(Sequence, Submit))
			{
				PostChessLine(ChessJoinBoardLine);
				ChessState.outcome = AC_MINIGAME_OUTCOME_RESIGNED;
				ChessState.outcome_game_id = BoardId;
				++ChessState.outcome_generation;
			}
			else
			{
				Refusal = AC_MINIGAME_REFUSAL_UNAVAILABLE;
			}
			break;
		default:
			Refusal = AC_MINIGAME_REFUSAL_UNKNOWN_OP;
			break;
		}
	}
	ChessState.last_request_seq = Request.publish_seq;
	ChessState.last_result = Refusal ? AC_MINIGAME_RESULT_REFUSED : AC_MINIGAME_RESULT_SENT;
	ChessState.last_refusal = Refusal;
	ChessState.last_move_code = MoveCode;
	PublishChess();
}

void FAcNativeSessionWorker::ObserveChess(const uint8* Data, size_t Size)
{
	AcCore::FChessEvent Event;
	if (!AcCore::DecodeChessEvent(Data, Size, Event) || Event.Envelope.ObjectId != PlayerId || !Chess.Apply(Event))
	{
		return;
	}
	const auto Type = static_cast<AcCore::EChessEventType>(Event.Envelope.EventType);
	if (Type == AcCore::EChessEventType::JoinResponse && Event.Team == -1)
	{
		// Retail's gmMiniGameUI says it on the window's info line and keeps the window up (#5793).
		ChessState.outcome = AC_MINIGAME_OUTCOME_JOIN_REFUSED;
	}
	if (Type == AcCore::EChessEventType::GameOver)
	{
		switch (Chess.GetResult()->Outcome)
		{
		case AcCore::EChessGameOutcome::Victory: ChessState.outcome = AC_MINIGAME_OUTCOME_WON; break;
		case AcCore::EChessGameOutcome::Defeat: ChessState.outcome = AC_MINIGAME_OUTCOME_LOST; break;
		case AcCore::EChessGameOutcome::Stalemate: ChessState.outcome = AC_MINIGAME_OUTCOME_STALEMATE; break;
		case AcCore::EChessGameOutcome::EndedBeforePlay: ChessState.outcome = AC_MINIGAME_OUTCOME_ENDED; break;
		}
	}
	if (Type == AcCore::EChessEventType::GameOver ||
		(Type == AcCore::EChessEventType::JoinResponse && Event.Team == -1))
	{
		ChessState.outcome_game_id = Event.BoardId;
		++ChessState.outcome_generation;
	}
	switch (Type)
	{
	case AcCore::EChessEventType::JoinResponse:
		PostChessLine(Event.Team == -1 ? TEXT("You could not join that game.")
			: TEXT("You have joined the game, waiting for all players to be ready."));
		break;
	case AcCore::EChessEventType::Start:
		PostChessLine(Chess.GetState() == AcCore::EChessGameState::MyTurn
			? TEXT("The game has begun, it is your turn to move.")
			: TEXT("The game has begun, waiting for your opponent to move."));
		break;
	case AcCore::EChessEventType::MoveResponse:
		PostChessLine(Event.Result > 0 ? FString(TEXT("Waiting for your opponent to move.")) : ChessMoveResultLine(Event.Result));
		break;
	case AcCore::EChessEventType::OpponentTurn:
		// A pass moves nothing, and retail says nothing for it.
		if (const std::optional<AcCore::EChessMoveResult> Result = Chess.GetLastOpponentMove())
		{
			PostChessLine(ChessOpponentMoveLine(*Result));
		}
		break;
	case AcCore::EChessEventType::OpponentStalemate:
		PostChessLine(Event.Offer != 0
			? TEXT("Your opponent has declared a stalemate.  To agree, press your stalemate button.")
			: TEXT("Your opponent has retracted their offer of stalemate."));
		break;
	case AcCore::EChessEventType::GameOver:
	{
		// A game ended before play says only how to join another.
		const TCHAR* Ending = TEXT("");
		switch (Chess.GetResult()->Outcome)
		{
		case AcCore::EChessGameOutcome::Victory: Ending = TEXT("You are victorious!  "); break;
		case AcCore::EChessGameOutcome::Defeat: Ending = TEXT("You have been defeated!  "); break;
		case AcCore::EChessGameOutcome::Stalemate: Ending = TEXT("The game has ended in a stalemate.  "); break;
		case AcCore::EChessGameOutcome::EndedBeforePlay: break;
		}
		PostChessLine(FString(Ending) + ChessJoinBoardLine);
		break;
	}
	}
	PublishChess();
}

void FAcNativeSessionWorker::PostChessLine(const FString& Text)
{
	FScopeLock Lock(&UpdateMutex);
	if (!bCloseRequested.load())
	{
		FAcNativeGameplayText Line;
		Line.Text = Text;
		Line.ChatType = 0;
		AppendUiEvent({MoveTemp(Line)});
	}
}

void FAcNativeSessionWorker::PublishChess()
{
	++ChessState.seq;
	ChessState.schema = AC_MINIGAME_SCHEMA;
	ChessState.flags = AC_MINIGAME_SESSION_VALID;
	ChessState.game_id = Chess.GetBoardId();
	ChessState.team = Chess.GetTeam();
	ChessState.state = static_cast<uint32>(Chess.GetState());
	// piece_icons is indexed team * 6 + kind - 1 (pawn, rook, knight, bishop, queen, king); retail's icons run pawn,
	// bishop, knight, rook, queen, king, white then black six later (the bridge reads the client's own).
	static constexpr uint32 KindIcons[6] = {0x06004CFDu, 0x06004D00u, 0x06004CFFu, 0x06004CFEu, 0x06004D01u, 0x06004D02u};
	for (uint32 Index = 0; Index < AC_MINIGAME_PIECE_ICONS; ++Index)
	{
		ChessState.piece_icons[Index] = KindIcons[Index % 6u] + (Index / 6u) * 6u;
	}
	const AcCore::FChessPosition& Position = Chess.GetPosition();
	ChessState.side_to_move = static_cast<int32>(Position.SideToMove);
	if (Chess.IsVisible())
	{
		ChessState.flags |= AC_MINIGAME_SESSION_SHOWN;
	}
	if (Chess.GetBoardId())
	{
		ChessState.flags |= AC_MINIGAME_SESSION_IN_GAME;
	}
	if (Chess.HasOfferedStalemate())
	{
		ChessState.flags |= AC_MINIGAME_SESSION_STALEMATE_OFFERED;
	}
	if (Position.bLastMoveWasCheck)
	{
		ChessState.flags |= AC_MINIGAME_SESSION_CHECK;
	}
	for (size_t File = 0; File < 8; ++File)
	{
		for (size_t Rank = 0; Rank < 8; ++Rank)
		{
			const AcCore::FChessPiece& Piece = Position.Squares[File][Rank];
			const uint8 Kind = static_cast<uint8>(Piece.Type);
			ChessState.board[File * 8 + Rank] = Kind && Piece.Side == AcCore::EChessSide::Black
				? Kind | AC_MINIGAME_PIECE_TEAM_ONE : Kind;
		}
	}
	FScopeLock Lock(&UpdateMutex);
	ChessSnapshot = ChessState;
}

bool FAcNativeSession::CopyChess(uint32& InOutRevision, AcMiniGameSession& Out) const
{
	return Worker && Worker->CopyChess(InOutRevision, Out);
}

EAcNativeGameplayResult FAcNativeSession::RequestChess(AcMiniGameRequest Request)
{
	return Worker ? Worker->RequestChess(Request) : EAcNativeGameplayResult::Unavailable;
}
