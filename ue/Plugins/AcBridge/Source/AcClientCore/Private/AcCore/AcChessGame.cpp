#include "AcCore/AcChessGame.h"

namespace AcCore
{
	bool FChessGame::Begin(uint32_t BoardId, uint32_t Sequence, const FChessActionSink& Submit)
	{
		if (BoardId == 0)
		{
			return false;
		}
		if (ActiveBoardId != 0)
		{
			bVisible = true;
			return false;
		}
		const std::array<uint8_t, 20> Message = EncodeChessJoin(Sequence, BoardId);
		if (!Submit(Message.data(), Message.size()))
		{
			return false;
		}
		ActiveBoardId = BoardId;
		State = EChessGameState::Joining;
		bVisible = true;
		GameResult.reset();
		LastMoveResponse.reset();
		LastOpponentMove.reset();
		return true;
	}

	EChessMoveResult FChessGame::Move(const FChessMove& Move, uint32_t Sequence, const FChessActionSink& Submit)
	{
		if (State != EChessGameState::MyTurn || static_cast<int32_t>(Position.SideToMove) != Team)
		{
			return EChessMoveResult::NotYourTurn;
		}
		FChessPosition Candidate = Position;
		const EChessMoveResult Result = ApplyChessMove(Candidate, Move);
		if (!IsChessMoveAccepted(Result))
		{
			return Result;
		}
		const std::array<uint8_t, 28> Message = EncodeChessMove(Sequence, Move);
		if (!Submit(Message.data(), Message.size()))
		{
			return EChessMoveResult::None;
		}
		BeforePendingMove = Position;
		State = EChessGameState::MovePending;
		Position = Candidate;
		LastMoveResponse.reset();
		return PromoteChessPawn(Position, Move.To, Result);
	}

	bool FChessGame::ToggleStalemate(uint32_t Sequence, const FChessActionSink& Submit)
	{
		if (ActiveBoardId == 0)
		{
			return false;
		}
		const std::array<uint8_t, 16> Message = EncodeChessStalemate(Sequence, !bLocalOffer);
		if (!Submit(Message.data(), Message.size()))
		{
			return false;
		}
		bLocalOffer = !bLocalOffer;
		return true;
	}

	bool FChessGame::Quit(uint32_t Sequence, const FChessActionSink& Submit)
	{
		if (ActiveBoardId == 0)
		{
			return false;
		}
		const std::array<uint8_t, 12> Message = EncodeChessQuit(Sequence);
		if (!Submit(Message.data(), Message.size()))
		{
			return false;
		}
		Leave();
		Hide();
		return true;
	}

	bool FChessGame::Apply(const FChessEvent& Event)
	{
		if (ActiveBoardId == 0 || Event.BoardId != ActiveBoardId)
		{
			return false;
		}

		switch (static_cast<EChessEventType>(Event.Envelope.EventType))
		{
		case EChessEventType::JoinResponse:
			if (State != EChessGameState::Joining)
			{
				return false;
			}
			if (Event.Team == -1)
			{
				Leave();
			}
			else
			{
				Team = Event.Team;
				Position = MakeInitialChessPosition();
				State = EChessGameState::WaitingToStart;
				bLocalOffer = false;
			}
			return true;
		case EChessEventType::Start:
			if (State != EChessGameState::WaitingToStart)
			{
				return false;
			}
			State = Event.Team == Team ? EChessGameState::MyTurn : EChessGameState::OpponentTurn;
			return true;
		case EChessEventType::MoveResponse:
			if (State != EChessGameState::MovePending)
			{
				return false;
			}
			LastMoveResponse = Event.Result;
			if (Event.Result > 0)
			{
				State = EChessGameState::OpponentTurn;
			}
			else
			{
				Position = *BeforePendingMove;
				State = EChessGameState::MyTurn;
			}
			BeforePendingMove.reset();
			return true;
		case EChessEventType::OpponentTurn:
			if (State != EChessGameState::OpponentTurn || Team < 0 || Team > 1 ||
				static_cast<int32_t>(Position.SideToMove) == Team)
			{
				return false;
			}
			if (Event.MoveType == EChessMoveType::Pass)
			{
				Position.SideToMove = static_cast<EChessSide>(Team);
				LastOpponentMove.reset();
				Position.bLastMoveWasCheck = false;
				Position.EnPassantTarget = {};
				Position.EnPassantVictim = {};
			}
			else if (Event.MoveType == EChessMoveType::FromTo)
			{
				const EChessMoveResult Result = ApplyChessMove(Position, Event.Move);
				if (!IsChessMoveAccepted(Result))
				{
					return false;
				}
				LastOpponentMove = PromoteChessPawn(Position, Event.Move.To, Result);
			}
			else
			{
				return false;
			}
			State = EChessGameState::MyTurn;
			return true;
		case EChessEventType::OpponentStalemate:
			bOpponentOffer = Event.Offer != 0;
			return true;
		case EChessEventType::GameOver:
		{
			EChessGameOutcome Outcome = Event.Winner == Team ? EChessGameOutcome::Victory : EChessGameOutcome::Defeat;
			if (Event.Winner == -1)
			{
				Outcome = EChessGameOutcome::Stalemate;
			}
			else if (Event.Winner == -2)
			{
				Outcome = EChessGameOutcome::EndedBeforePlay;
				Hide();
			}
			GameResult = FChessGameResult{Event.Winner, Outcome};
			Leave();
			return true;
		}
		default:
			return false;
		}
	}

	void FChessGame::Leave()
	{
		State = EChessGameState::Idle;
		ActiveBoardId = 0;
		Team = -1;
		BeforePendingMove.reset();
		bLocalOffer = false;
		bOpponentOffer = false;
		Position.SideToMove = EChessSide::White;
		Position.bLastMoveWasCheck = false;
		Position.EnPassantTarget = {};
		Position.EnPassantVictim = {};
	}
}
