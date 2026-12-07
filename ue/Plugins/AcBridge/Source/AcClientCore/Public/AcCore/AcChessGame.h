#pragma once

#include "AcCore/AcChessBoard.h"

#include <functional>
#include <optional>

namespace AcCore
{
	enum class EChessGameState : uint8_t
	{
		Idle, Joining, WaitingToStart, MyTurn, MovePending, OpponentTurn,
	};

	enum class EChessGameOutcome : uint8_t
	{
		Victory, Defeat, Stalemate, EndedBeforePlay,
	};

	struct FChessGameResult
	{
		int32_t Winner = 0;
		EChessGameOutcome Outcome = EChessGameOutcome::Victory;
	};

	// The sink copies the complete GameAction before returning true.
	using FChessActionSink = std::function<bool(const uint8_t*, size_t)>;

	class FChessGame final
	{
	public:
		AC_CORE_API bool Begin(uint32_t BoardId, uint32_t Sequence, const FChessActionSink& Submit);
		AC_CORE_API EChessMoveResult Move(const FChessMove& Move, uint32_t Sequence, const FChessActionSink& Submit);
		AC_CORE_API bool ToggleStalemate(uint32_t Sequence, const FChessActionSink& Submit);
		AC_CORE_API bool Quit(uint32_t Sequence, const FChessActionSink& Submit);
		AC_CORE_API bool Apply(const FChessEvent& Event);
		void Hide() { bVisible = false; }

		EChessGameState GetState() const { return State; }
		uint32_t GetBoardId() const { return ActiveBoardId; }
		int32_t GetTeam() const { return Team; }
		const FChessPosition& GetPosition() const { return Position; }
		bool IsVisible() const { return bVisible; }
		bool HasOfferedStalemate() const { return bLocalOffer; }
		bool HasOpponentOfferedStalemate() const { return bOpponentOffer; }
		std::optional<FChessGameResult> GetResult() const { return GameResult; }
		std::optional<int32_t> GetLastMoveResponse() const { return LastMoveResponse; }
		// The rules' result for the opponent's last board move (check and mate flags included); empty after a pass.
		std::optional<EChessMoveResult> GetLastOpponentMove() const { return LastOpponentMove; }

	private:
		void Leave();

		FChessPosition Position{};
		std::optional<FChessPosition> BeforePendingMove;
		std::optional<FChessGameResult> GameResult;
		std::optional<int32_t> LastMoveResponse;
		std::optional<EChessMoveResult> LastOpponentMove;
		uint32_t ActiveBoardId = 0;
		int32_t Team = -1;
		EChessGameState State = EChessGameState::Idle;
		bool bVisible = false;
		bool bLocalOffer = false;
		bool bOpponentOffer = false;
	};
}
