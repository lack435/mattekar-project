#include "AcCore/AcChessBoard.h"

#include <algorithm>
#include <cstdlib>

namespace AcCore
{
	static FChessPiece& PieceAt(FChessPosition& Position, FChessSquare Square)
	{
		return Position.Squares[Square.File][Square.Rank];
	}

	static const FChessPiece& PieceAt(const FChessPosition& Position, FChessSquare Square)
	{
		return Position.Squares[Square.File][Square.Rank];
	}

	static EChessSide OpposingSide(EChessSide Side)
	{
		return Side == EChessSide::White ? EChessSide::Black : EChessSide::White;
	}

	static FChessSquare FindKing(const FChessPosition& Position, EChessSide Side)
	{
		for (int32_t File = 0; File < 8; ++File)
		{
			for (int32_t Rank = 0; Rank < 8; ++Rank)
			{
				const FChessPiece& Piece = Position.Squares[File][Rank];
				if (Piece.Type == EChessPiece::King && Piece.Side == Side)
				{
					return {File, Rank};
				}
			}
		}
		return {};
	}

	static bool AllowsDirection(const FChessPiece& Piece, const FChessMove& Move, bool bCapture)
	{
		const int32_t Files = std::abs(Move.To.File - Move.From.File);
		const int32_t Ranks = std::abs(Move.To.Rank - Move.From.Rank);
		switch (Piece.Type)
		{
		case EChessPiece::Pawn:
		{
			const int32_t Forward = Piece.Side == EChessSide::White ? Move.To.Rank - Move.From.Rank :
				Move.From.Rank - Move.To.Rank;
			return bCapture ? Files == 1 && Forward == 1 :
				Files == 0 && (Forward == 1 || (Forward == 2 && !Piece.bHasMoved));
		}
		case EChessPiece::Rook:
			return (Files == 0) != (Ranks == 0);
		case EChessPiece::Bishop:
			return Files == Ranks;
		case EChessPiece::Knight:
			return (Files == 1 && Ranks == 2) || (Files == 2 && Ranks == 1);
		case EChessPiece::Queen:
			return Files == 0 || Ranks == 0 || Files == Ranks;
		case EChessPiece::King:
			return Files <= 1 && Ranks <= 1;
		default:
			return false;
		}
	}

	static int32_t StepDirection(int32_t From, int32_t To)
	{
		return (To > From) - (To < From);
	}

	static EChessMoveResult TestReach(const FChessPosition& Position, const FChessMove& Move,
		bool bAllowEnPassant)
	{
		if (!Move.To.IsValid())
		{
			return EChessMoveResult::OffBoard;
		}
		const FChessPiece& Piece = PieceAt(Position, Move.From);
		const bool bEnPassant = bAllowEnPassant && Piece.Type == EChessPiece::Pawn &&
			Move.To == Position.EnPassantTarget && Position.EnPassantVictim.IsValid() &&
			PieceAt(Position, Position.EnPassantVictim).Type == EChessPiece::Pawn &&
			AllowsDirection(Piece, Move, true);
		const FChessPiece& Target = PieceAt(Position, bEnPassant ? Position.EnPassantVictim : Move.To);
		const bool bCapture = Target.Type != EChessPiece::Empty;
		if (bCapture && Target.Side == Piece.Side)
		{
			return EChessMoveResult::FriendlyDestination;
		}
		if (!AllowsDirection(Piece, Move, bCapture))
		{
			return EChessMoveResult::InvalidDirection;
		}
		if (Piece.Type != EChessPiece::Knight)
		{
			const int32_t Steps = std::max(std::abs(Move.To.File - Move.From.File),
				std::abs(Move.To.Rank - Move.From.Rank));
			const int32_t FileStep = StepDirection(Move.From.File, Move.To.File);
			const int32_t RankStep = StepDirection(Move.From.Rank, Move.To.Rank);
			for (int32_t Step = 1; Step < Steps; ++Step)
			{
				const FChessSquare Intermediate{Move.From.File + Step * FileStep, Move.From.Rank + Step * RankStep};
				if (PieceAt(Position, Intermediate).Type != EChessPiece::Empty)
				{
					return EChessMoveResult::Obstructed;
				}
			}
		}
		if (bEnPassant)
		{
			return EChessMoveResult::EnPassant;
		}
		return bCapture ? EChessMoveResult::Capture : EChessMoveResult::Quiet;
	}

	static FChessSquare FindAttacker(const FChessPosition& Position, FChessSquare Square, EChessSide Side)
	{
		if (Square.IsValid())
		{
			for (int32_t File = 0; File < 8; ++File)
			{
				for (int32_t Rank = 0; Rank < 8; ++Rank)
				{
					const FChessPiece& Piece = Position.Squares[File][Rank];
					if (Piece.Type != EChessPiece::Empty && Piece.Side != Side &&
						IsChessMoveAccepted(TestReach(Position, {{File, Rank}, Square}, false)))
					{
						return {File, Rank};
					}
				}
			}
		}
		return {};
	}

	static void RelocatePiece(FChessPosition& Position, const FChessMove& Move)
	{
		FChessPiece Piece = PieceAt(Position, Move.From);
		PieceAt(Position, Move.From) = {};
		Piece.bHasMoved = true;
		PieceAt(Position, Move.To) = Piece;
	}

	static bool CanEscapeCheck(const FChessPosition& Position, const FChessMove& Move, EChessMoveResult Result)
	{
		if (!IsChessMoveAccepted(Result))
		{
			return false;
		}
		const EChessSide Side = PieceAt(Position, Move.From).Side;
		FChessPosition Candidate = Position;
		if (Result == EChessMoveResult::EnPassant)
		{
			PieceAt(Candidate, Position.EnPassantVictim) = {};
		}
		RelocatePiece(Candidate, Move);
		return !FindAttacker(Candidate, FindKing(Candidate, Side), Side).IsValid();
	}

	static EChessMoveResult ApplyCastle(FChessPosition& Position, const FChessMove& Move)
	{
		const FChessPiece King = PieceAt(Position, Move.From);
		if (Position.bLastMoveWasCheck)
		{
			return EChessMoveResult::CastleOutOfCheck;
		}
		if (King.bHasMoved)
		{
			return EChessMoveResult::CastleAfterMoving;
		}
		const int32_t Step = StepDirection(Move.From.File, Move.To.File);
		const FChessSquare Crossing{Move.From.File + Step, Move.From.Rank};
		FChessSquare RookSquare = Crossing;
		while (RookSquare.IsValid() && PieceAt(Position, RookSquare).Type == EChessPiece::Empty)
		{
			RookSquare.File += Step;
		}
		if (!RookSquare.IsValid())
		{
			return EChessMoveResult::EmptySource;
		}
		const FChessPiece Rook = PieceAt(Position, RookSquare);
		if (Rook.Type != EChessPiece::Rook || Rook.Side != King.Side)
		{
			return EChessMoveResult::Obstructed;
		}
		if (Rook.bHasMoved)
		{
			return EChessMoveResult::CastleAfterMoving;
		}
		if (!CanEscapeCheck(Position, {Move.From, Crossing}, EChessMoveResult::Quiet))
		{
			return EChessMoveResult::CastleThroughCheck;
		}
		if (!CanEscapeCheck(Position, Move, EChessMoveResult::Quiet))
		{
			return EChessMoveResult::SelfCheck;
		}
		RelocatePiece(Position, {RookSquare, Crossing});
		RelocatePiece(Position, Move);
		if (RookSquare == Move.To)
		{
			PieceAt(Position, Crossing) = {};
		}
		return EChessMoveResult::Quiet;
	}

	static bool HasEscape(const FChessPosition& Position, EChessSide Side, FChessSquare King, FChessSquare Attacker)
	{
		for (int32_t File = -1; File <= 1; ++File)
		{
			for (int32_t Rank = -1; Rank <= 1; ++Rank)
			{
				const FChessMove Move{King, {King.File + File, King.Rank + Rank}};
				if (CanEscapeCheck(Position, Move, TestReach(Position, Move, true)))
				{
					return true;
				}
			}
		}

		// Retail tests captures of the attacker and blocks along its ray.
		const int32_t FileStep = StepDirection(Attacker.File, King.File);
		const int32_t RankStep = StepDirection(Attacker.Rank, King.Rank);
		const bool bAttackerJumps = PieceAt(Position, Attacker).Type == EChessPiece::Knight;
		FChessSquare Target = Attacker;
		do
		{
			for (int32_t File = 0; File < 8; ++File)
			{
				for (int32_t Rank = 0; Rank < 8; ++Rank)
				{
					const FChessPiece& Piece = Position.Squares[File][Rank];
					if (Piece.Type == EChessPiece::Empty || Piece.Type == EChessPiece::King || Piece.Side != Side)
					{
						continue;
					}
					const FChessMove Move{{File, Rank}, Target};
					if (CanEscapeCheck(Position, Move, TestReach(Position, Move, true)))
					{
						return true;
					}
				}
			}
			Target.File += FileStep;
			Target.Rank += RankStep;
		} while (!bAttackerJumps && !(Target == King));
		return false;
	}

	static EChessMoveResult AddCheckResult(FChessPosition& Position, EChessMoveResult Result)
	{
		const EChessSide Side = Position.SideToMove;
		const FChessSquare King = FindKing(Position, Side);
		const FChessSquare Attacker = FindAttacker(Position, King, Side);
		Position.bLastMoveWasCheck = Attacker.IsValid();
		if (!Position.bLastMoveWasCheck)
		{
			return Result;
		}
		const EChessMoveResult Check = HasEscape(Position, Side, King, Attacker) ?
			EChessMoveResult::Check : EChessMoveResult::Checkmate;
		return static_cast<EChessMoveResult>(static_cast<int32_t>(Result) | static_cast<int32_t>(Check));
	}

	FChessPosition MakeInitialChessPosition()
	{
		constexpr std::array<EChessPiece, 8> BackRank{EChessPiece::Rook, EChessPiece::Knight,
			EChessPiece::Bishop, EChessPiece::Queen, EChessPiece::King, EChessPiece::Bishop,
			EChessPiece::Knight, EChessPiece::Rook};
		FChessPosition Position{};
		for (int32_t File = 0; File < 8; ++File)
		{
			Position.Squares[File][0] = {BackRank[File], EChessSide::White};
			Position.Squares[File][1] = {EChessPiece::Pawn, EChessSide::White};
			Position.Squares[File][6] = {EChessPiece::Pawn, EChessSide::Black};
			Position.Squares[File][7] = {BackRank[File], EChessSide::Black};
		}
		return Position;
	}

	EChessMoveResult ApplyChessMove(FChessPosition& Position, const FChessMove& Move)
	{
		if (!Move.From.IsValid() || !Move.To.IsValid())
		{
			return EChessMoveResult::OffBoard;
		}
		if (!FindKing(Position, EChessSide::White).IsValid() || !FindKing(Position, EChessSide::Black).IsValid())
		{
			return EChessMoveResult::InvalidBoard;
		}
		const FChessPiece Piece = PieceAt(Position, Move.From);
		if (Piece.Type == EChessPiece::Empty)
		{
			return EChessMoveResult::EmptySource;
		}
		if (Piece.Side != Position.SideToMove)
		{
			return EChessMoveResult::WrongSide;
		}

		const bool bCastle = Piece.Type == EChessPiece::King && Move.From.Rank == Move.To.Rank &&
			std::abs(Move.From.File - Move.To.File) == 2;
		EChessMoveResult Result = bCastle ? ApplyCastle(Position, Move) : TestReach(Position, Move, true);
		if (!IsChessMoveAccepted(Result))
		{
			return Result;
		}
		if (!bCastle)
		{
			if (!CanEscapeCheck(Position, Move, Result))
			{
				return EChessMoveResult::SelfCheck;
			}
			if (Result == EChessMoveResult::EnPassant)
			{
				PieceAt(Position, Position.EnPassantVictim) = {};
			}
			RelocatePiece(Position, Move);
		}

		Position.EnPassantTarget = {};
		Position.EnPassantVictim = {};
		if (Piece.Type == EChessPiece::Pawn)
		{
			if (std::abs(Move.To.Rank - Move.From.Rank) == 2)
			{
				Position.EnPassantTarget = {Move.From.File, (Move.From.Rank + Move.To.Rank) / 2};
				Position.EnPassantVictim = Move.To;
			}
			if (Move.To.Rank == 0 || Move.To.Rank == 7)
			{
				Result = static_cast<EChessMoveResult>(static_cast<int32_t>(Result) |
					static_cast<int32_t>(EChessMoveResult::Promotion));
			}
		}
		Position.SideToMove = OpposingSide(Piece.Side);
		return AddCheckResult(Position, Result);
	}

	EChessMoveResult PromoteChessPawn(FChessPosition& Position, FChessSquare Square, EChessMoveResult Result)
	{
		if (IsChessMoveAccepted(Result) && (static_cast<int32_t>(Result) &
			static_cast<int32_t>(EChessMoveResult::Promotion)) != 0 && Square.IsValid())
		{
			FChessPiece& Piece = PieceAt(Position, Square);
			if (Piece.Type == EChessPiece::Pawn && (Square.Rank == 0 || Square.Rank == 7))
			{
				Piece.Type = EChessPiece::Queen;
				Piece.bHasMoved = false;
				return AddCheckResult(Position, Result);
			}
		}
		return Result;
	}
}
