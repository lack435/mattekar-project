#include "AcCore/AcChessMessages.h"

#include "AcCore/AcByteReader.h"

#include <cstring>

namespace AcCore
{
	static void ReadChessSquare(FByteReader& Reader, FChessSquare& OutSquare)
	{
		Reader.ReadI32(OutSquare.File);
		Reader.ReadI32(OutSquare.Rank);
	}

	bool DecodeChessAction(const uint8_t* Message, size_t Size, FChessAction& OutAction)
	{
		OutAction = {};
		FChessAction Action{};
		if (!DecodeGameActionEnvelope(Message, Size, Action.Envelope))
		{
			return false;
		}

		constexpr size_t PayloadOffset = 12;
		FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
		switch (static_cast<EChessActionType>(Action.Envelope.ActionType))
		{
		case EChessActionType::Join:
			Reader.ReadU32(Action.BoardId);
			Reader.ReadI32(Action.RequestedTeam);
			break;
		case EChessActionType::Quit:
		case EChessActionType::Pass:
			break;
		case EChessActionType::Move:
			ReadChessSquare(Reader, Action.Move.From);
			ReadChessSquare(Reader, Action.Move.To);
			break;
		case EChessActionType::Stalemate:
			Reader.ReadI32(Action.Offer);
			break;
		default:
			return false;
		}

		if (Reader.HasFailed())
		{
			return false;
		}
		OutAction = Action;
		return true;
	}

	static void ReadChessMoveData(FByteReader& Reader, FChessEvent& OutEvent)
	{
		uint32_t MoveType = 0;
		Reader.ReadU32(MoveType);
		OutEvent.MoveType = static_cast<EChessMoveType>(MoveType);
		Reader.ReadU32(OutEvent.MovingPlayerId);
		switch (OutEvent.MoveType)
		{
		case EChessMoveType::FromTo:
			ReadChessSquare(Reader, OutEvent.Move.From);
			ReadChessSquare(Reader, OutEvent.Move.To);
			break;
		case EChessMoveType::Grid:
			ReadChessSquare(Reader, OutEvent.Move.From);
			break;
		case EChessMoveType::SelectedPiece:
			Reader.ReadI32(OutEvent.Move.From.File);
			break;
		default:
			break;
		}
	}

	bool DecodeChessEvent(const uint8_t* Message, size_t Size, FChessEvent& OutEvent)
	{
		OutEvent = {};
		FChessEvent Event{};
		if (!DecodeGameEventEnvelope(Message, Size, Event.Envelope))
		{
			return false;
		}

		constexpr size_t PayloadOffset = 16;
		FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
		Reader.ReadU32(Event.BoardId);
		switch (static_cast<EChessEventType>(Event.Envelope.EventType))
		{
		case EChessEventType::JoinResponse:
		case EChessEventType::Start:
			Reader.ReadI32(Event.Team);
			break;
		case EChessEventType::MoveResponse:
			Reader.ReadI32(Event.Result);
			break;
		case EChessEventType::OpponentTurn:
			Reader.ReadI32(Event.Result);
			ReadChessMoveData(Reader, Event);
			break;
		case EChessEventType::OpponentStalemate:
			Reader.ReadI32(Event.Team);
			Reader.ReadI32(Event.Offer);
			break;
		case EChessEventType::GameOver:
			Reader.ReadI32(Event.Winner);
			break;
		default:
			return false;
		}

		if (Reader.HasFailed())
		{
			return false;
		}
		OutEvent = Event;
		return true;
	}

	template <typename... WordTypes>
	static std::array<uint8_t, 12 + 4 * sizeof...(WordTypes)> EncodeChessAction(
		uint32_t Sequence, EChessActionType Type, WordTypes... Payload)
	{
		const uint32_t Words[] = {GameActionMessageType, Sequence, static_cast<uint32_t>(Type),
			static_cast<uint32_t>(Payload)...};
		std::array<uint8_t, sizeof(Words)> Message{};
		std::memcpy(Message.data(), Words, sizeof(Words));
		return Message;
	}

	std::array<uint8_t, 20> EncodeChessJoin(uint32_t Sequence, uint32_t BoardId, int32_t RequestedTeam)
	{
		return EncodeChessAction(Sequence, EChessActionType::Join, BoardId, RequestedTeam);
	}

	std::array<uint8_t, 12> EncodeChessQuit(uint32_t Sequence)
	{
		return EncodeChessAction(Sequence, EChessActionType::Quit);
	}

	std::array<uint8_t, 28> EncodeChessMove(uint32_t Sequence, const FChessMove& Move)
	{
		return EncodeChessAction(Sequence, EChessActionType::Move,
			Move.From.File, Move.From.Rank, Move.To.File, Move.To.Rank);
	}

	std::array<uint8_t, 12> EncodeChessPass(uint32_t Sequence)
	{
		return EncodeChessAction(Sequence, EChessActionType::Pass);
	}

	std::array<uint8_t, 16> EncodeChessStalemate(uint32_t Sequence, int32_t Offer)
	{
		return EncodeChessAction(Sequence, EChessActionType::Stalemate, Offer);
	}
}
