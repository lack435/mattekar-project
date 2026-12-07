#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcGameEnvelopes.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace AcCore
{
	struct FChessSquare
	{
		int32_t File = -1;
		int32_t Rank = -1;

		bool IsValid() const { return File >= 0 && File < 8 && Rank >= 0 && Rank < 8; }
		bool operator==(const FChessSquare& Other) const { return File == Other.File && Rank == Other.Rank; }
	};

	struct FChessMove
	{
		FChessSquare From{};
		FChessSquare To{};
	};

	enum class EChessActionType : uint32_t
	{
		Join = 0x0269,
		Quit = 0x026A,
		Move = 0x026B,
		Pass = 0x026D,
		Stalemate = 0x026E,
	};

	enum class EChessEventType : uint32_t
	{
		JoinResponse = 0x0281,
		Start = 0x0282,
		MoveResponse = 0x0283,
		OpponentTurn = 0x0284,
		OpponentStalemate = 0x0285,
		GameOver = 0x028C,
	};

	enum class EChessMoveType : uint32_t
	{
		Invalid = 0,
		Pass = 1,
		Resign = 2,
		Stalemate = 3,
		Grid = 4,
		FromTo = 5,
		SelectedPiece = 6,
	};

	struct FChessAction
	{
		FGameActionEnvelope Envelope{};
		uint32_t BoardId = 0;
		int32_t RequestedTeam = 0;
		int32_t Offer = 0;
		FChessMove Move{};
	};

	struct FChessEvent
	{
		FGameEventEnvelope Envelope{};
		uint32_t BoardId = 0;
		int32_t Team = 0; // Assigned, starting, or offering team, according to the event.
		int32_t Result = 0; // Move response or opponent turn.
		int32_t Offer = 0;
		int32_t Winner = 0;
		EChessMoveType MoveType = EChessMoveType::Invalid;
		uint32_t MovingPlayerId = 0;
		FChessMove Move{};
	};

	bool DecodeChessAction(const uint8_t* Message, size_t Size, FChessAction& OutAction);
	AC_CORE_API bool DecodeChessEvent(const uint8_t* Message, size_t Size, FChessEvent& OutEvent);

	std::array<uint8_t, 20> EncodeChessJoin(uint32_t Sequence, uint32_t BoardId, int32_t RequestedTeam = -1);
	std::array<uint8_t, 12> EncodeChessQuit(uint32_t Sequence);
	std::array<uint8_t, 28> EncodeChessMove(uint32_t Sequence, const FChessMove& Move);
	std::array<uint8_t, 12> EncodeChessPass(uint32_t Sequence);
	std::array<uint8_t, 16> EncodeChessStalemate(uint32_t Sequence, int32_t Offer);
}
