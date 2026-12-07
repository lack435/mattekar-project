#pragma once

#include "AcCore/AcChessMessages.h"

#include <array>
#include <cstdint>

namespace AcCore
{
	enum class EChessPiece : uint8_t
	{
		Empty, Pawn, Rook, Knight, Bishop, Queen, King,
	};

	enum class EChessSide : uint8_t
	{
		White, Black,
	};

	struct FChessPiece
	{
		EChessPiece Type = EChessPiece::Empty;
		EChessSide Side = EChessSide::White;
		bool bHasMoved = false;
	};

	struct FChessPosition
	{
		std::array<std::array<FChessPiece, 8>, 8> Squares{}; // [file][rank]
		EChessSide SideToMove = EChessSide::White;
		bool bLastMoveWasCheck = false;
		FChessSquare EnPassantTarget{};
		FChessSquare EnPassantVictim{};
	};

	enum class EChessMoveResult : int32_t
	{
		InvalidBoard = -111,
		CastleAfterMoving = -110,
		CastleThroughCheck = -109,
		CastleOutOfCheck = -108,
		Obstructed = -107,
		SelfCheck = -106,
		FriendlyDestination = -105,
		OffBoard = -104,
		WrongSide = -103,
		EmptySource = -102,
		TooFar = -101,
		InvalidDirection = -100,
		NotYourTurn = -3,
		None = 0,
		Quiet = 1,
		Capture = 2,
		EnPassant = 3,
		Check = 0x400,
		Checkmate = 0x800,
		Promotion = 0x1000,
	};

	constexpr bool IsChessMoveAccepted(EChessMoveResult Result) { return static_cast<int32_t>(Result) > 0; }

	FChessPosition MakeInitialChessPosition();

	// Applies the board's move. Refusals leave Position intact. On promotion the pawn is still
	// in place, so callers needing the UI result can complete it with PromoteChessPawn.
	EChessMoveResult ApplyChessMove(FChessPosition& Position, const FChessMove& Move);
	EChessMoveResult PromoteChessPawn(FChessPosition& Position, FChessSquare Square, EChessMoveResult Result);
}
