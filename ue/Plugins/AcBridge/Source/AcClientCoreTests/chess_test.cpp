#include "AcCore/AcChessGame.h"
#include "AcCore/AcInboundMessages.h"

#include <cassert>
#include <initializer_list>
#include <vector>

using AcCore::ApplyChessMove;
using AcCore::DecodeChessAction;
using AcCore::DecodeChessEvent;
using AcCore::DecodeInboundMessage;
using AcCore::EChessActionType;
using AcCore::EChessGameOutcome;
using AcCore::EChessMoveType;
using AcCore::EInboundDecode;
using AcCore::EncodeChessJoin;
using AcCore::EncodeChessMove;
using AcCore::EncodeChessPass;
using AcCore::EncodeChessQuit;
using AcCore::EncodeChessStalemate;
using AcCore::FChessAction;
using AcCore::FChessActionSink;
using AcCore::FChessEvent;
using AcCore::FChessGame;
using AcCore::FChessMove;
using AcCore::FChessPiece;
using AcCore::FChessPosition;
using AcCore::FChessSquare;
using AcCore::FInboundMessage;
using AcCore::MakeInitialChessPosition;
using AcCore::PromoteChessPawn;
using Piece = AcCore::EChessPiece;
using Side = AcCore::EChessSide;
using Result = AcCore::EChessMoveResult;
using State = AcCore::EChessGameState;
using EventType = AcCore::EChessEventType;

static std::vector<uint8_t> Bytes(std::initializer_list<uint32_t> Words)
{
	std::vector<uint8_t> Message;
	for (uint32_t Word : Words)
	{
		for (int32_t Shift = 0; Shift < 32; Shift += 8)
		{
			Message.push_back(static_cast<uint8_t>(Word >> Shift));
		}
	}
	return Message;
}

template <size_t Size>
static FChessAction CheckAction(const std::array<uint8_t, Size>& Encoded, std::initializer_list<uint32_t> Words)
{
	std::vector<uint8_t> Expected = Bytes(Words);
	assert(std::vector<uint8_t>(Encoded.begin(), Encoded.end()) == Expected);
	FChessAction Action{};
	for (size_t Prefix = 0; Prefix < Size; ++Prefix)
	{
		Action.BoardId = 1;
		assert(!DecodeChessAction(Encoded.data(), Prefix, Action));
		assert(Action.Envelope.ActionType == 0 && Action.BoardId == 0 && !Action.Move.From.IsValid());
	}
	Expected.push_back(0xEE);
	assert(DecodeChessAction(Expected.data(), Expected.size(), Action));
	return Action;
}

static FChessEvent CheckEvent(std::initializer_list<uint32_t> Words)
{
	std::vector<uint8_t> Message = Bytes(Words);
	FChessEvent Event{};
	for (size_t Prefix = 0; Prefix < Message.size(); ++Prefix)
	{
		Event.BoardId = 1;
		assert(!DecodeChessEvent(Message.data(), Prefix, Event));
		assert(Event.Envelope.EventType == 0 && Event.BoardId == 0 && !Event.Move.From.IsValid());
	}
	Message.push_back(0xEE);
	assert(DecodeChessEvent(Message.data(), Message.size(), Event));
	FInboundMessage Inbound{};
	assert(DecodeInboundMessage(Message.data(), Message.size(), Inbound) == EInboundDecode::Decoded);
	assert(Inbound.ObjectId == 13 && std::get<FChessEvent>(Inbound.Payload).BoardId == 42);
	assert(DecodeInboundMessage(Message.data(), Message.size() - 2, Inbound) == EInboundDecode::Malformed);
	return Event;
}

static FChessSquare Square(const char* Name)
{
	return {Name[0] - 'a', Name[1] - '1'};
}

static FChessMove Move(const char* From, const char* To)
{
	return {Square(From), Square(To)};
}

static FChessPiece& At(FChessPosition& Board, const char* Name)
{
	const FChessSquare Position = Square(Name);
	return Board.Squares[Position.File][Position.Rank];
}

static FChessPiece At(const FChessPosition& Board, const char* Name)
{
	const FChessSquare Position = Square(Name);
	return Board.Squares[Position.File][Position.Rank];
}

static FChessPosition Kings(const char* White, const char* Black)
{
	FChessPosition Board{};
	At(Board, White) = {Piece::King, Side::White};
	At(Board, Black) = {Piece::King, Side::Black};
	return Board;
}

static bool Has(Result Value, Result Flag)
{
	return (static_cast<int32_t>(Value) & static_cast<int32_t>(Flag)) != 0;
}

static void CheckCodecs()
{
	assert(CheckAction(EncodeChessJoin(3, 42), {0xF7B1, 3, 0x269, 42, 0xFFFFFFFF}).RequestedTeam == -1);
	assert(CheckAction(EncodeChessJoin(3, 42, 1), {0xF7B1, 3, 0x269, 42, 1}).BoardId == 42);
	assert(CheckAction(EncodeChessQuit(4), {0xF7B1, 4, 0x26A}).Envelope.Sequence == 4);
	assert(CheckAction(EncodeChessMove(5, Move("b2", "d4")), {0xF7B1, 5, 0x26B, 1, 1, 3, 3}).Move.To == Square("d4"));
	CheckAction(EncodeChessPass(6), {0xF7B1, 6, 0x26D});
	assert(CheckAction(EncodeChessStalemate(7, -5), {0xF7B1, 7, 0x26E, 0xFFFFFFFB}).Offer == -5);

	assert(CheckEvent({0xF7B0, 13, 9, 0x281, 42, 0xFFFFFFFF}).Team == -1);
	assert(CheckEvent({0xF7B0, 13, 9, 0x282, 42, 1}).Team == 1);
	assert(CheckEvent({0xF7B0, 13, 9, 0x283, 42, 0xFFFFFF9B}).Result == -101);
	const FChessEvent Opponent = CheckEvent({0xF7B0, 13, 9, 0x284, 42, 0, 5, 53, 1, 2, 3, 4});
	assert(Opponent.MoveType == EChessMoveType::FromTo && Opponent.MovingPlayerId == 53);
	assert(Opponent.Move.From == Square("b3") && Opponent.Move.To == Square("d5"));
	const FChessEvent Grid = CheckEvent({0xF7B0, 13, 9, 0x284, 42, 0, 4, 53, 1, 2});
	assert(Grid.Move.From == Square("b3") && !Grid.Move.To.IsValid());
	const FChessEvent Selection = CheckEvent({0xF7B0, 13, 9, 0x284, 42, 0, 6, 53, 1});
	assert(Selection.Move.From.File == 1 && Selection.Move.From.Rank == -1);
	for (uint32_t MoveType : {0u, 1u, 2u, 3u, 123u})
	{
		const FChessEvent Short = CheckEvent({0xF7B0, 13, 9, 0x284, 42, 0, MoveType, 53});
		assert(static_cast<uint32_t>(Short.MoveType) == MoveType && !Short.Move.From.IsValid());
	}
	const FChessEvent Offer = CheckEvent({0xF7B0, 13, 9, 0x285, 42, 1, 0xFFFFFFFF});
	assert(Offer.Team == 1 && Offer.Offer == -1);
	assert(CheckEvent({0xF7B0, 13, 9, 0x28C, 42, 0xFFFFFFFE}).Winner == -2);

	FChessEvent WrongEvent{};
	WrongEvent.BoardId = 42;
	const std::vector<uint8_t> WrongEventBytes = Bytes({0xF7B0, 13, 9, 0x280, 42, 0});
	assert(!DecodeChessEvent(WrongEventBytes.data(), WrongEventBytes.size(), WrongEvent));
	assert(WrongEvent.BoardId == 0);
	FChessAction WrongAction{};
	WrongAction.BoardId = 42;
	const std::vector<uint8_t> WrongActionBytes = Bytes({0xF7B1, 9, 0x26C});
	assert(!DecodeChessAction(WrongActionBytes.data(), WrongActionBytes.size(), WrongAction));
	assert(WrongAction.BoardId == 0);
}

static void CheckBasicMoves()
{
	FChessPosition Board = MakeInitialChessPosition();
	assert(At(Board, "b1").Type == Piece::Knight && At(Board, "e8").Side == Side::Black);
	assert(ApplyChessMove(Board, {{-1, 0}, Square("a2")}) == Result::OffBoard);
	assert(ApplyChessMove(Board, {Square("a2"), {8, 0}}) == Result::OffBoard);
	assert(ApplyChessMove(Board, Move("b4", "b5")) == Result::EmptySource);
	assert(ApplyChessMove(Board, Move("e7", "e5")) == Result::WrongSide);
	assert(ApplyChessMove(Board, Move("e2", "e2")) == Result::FriendlyDestination);
	assert(ApplyChessMove(Board, Move("b1", "c2")) == Result::FriendlyDestination);
	assert(ApplyChessMove(Board, Move("e2", "e5")) == Result::InvalidDirection);
	assert(ApplyChessMove(Board, Move("a1", "a3")) == Result::Obstructed);
	assert(ApplyChessMove(Board, Move("g1", "f3")) == Result::Quiet);
	assert(ApplyChessMove(Board, Move("d7", "d5")) == Result::Quiet);
	assert(Board.EnPassantTarget == Square("d6") && Board.EnPassantVictim == Square("d5"));
	assert(ApplyChessMove(Board, Move("e2", "e4")) == Result::Quiet);
	assert(ApplyChessMove(Board, Move("d5", "e4")) == Result::Capture);
	assert(At(Board, "e4").Side == Side::Black && !Board.EnPassantTarget.IsValid());

	Board = Kings("a1", "h8");
	At(Board, "d4") = {Piece::Pawn, Side::White};
	assert(ApplyChessMove(Board, Move("d4", "d6")) == Result::Quiet);
	assert(At(Board, "d6").bHasMoved);
	Board.SideToMove = Side::White;
	assert(ApplyChessMove(Board, Move("d6", "d8")) == Result::InvalidDirection);
	At(Board, "h8") = {};
	assert(ApplyChessMove(Board, Move("d6", "d7")) == Result::InvalidBoard);
}

static void CheckCheckAndMate()
{
	FChessPosition Board = Kings("e1", "h8");
	At(Board, "e2") = {Piece::Rook, Side::White};
	At(Board, "e8") = {Piece::Rook, Side::Black};
	assert(ApplyChessMove(Board, Move("e2", "d2")) == Result::SelfCheck);

	Board = Kings("c5", "e8");
	At(Board, "e1") = {Piece::Rook, Side::White};
	At(Board, "e7") = {Piece::Knight, Side::Black};
	assert(ApplyChessMove(Board, Move("c5", "c6")) == Result::SelfCheck);

	Board = MakeInitialChessPosition();
	assert(ApplyChessMove(Board, Move("f2", "f3")) == Result::Quiet);
	assert(ApplyChessMove(Board, Move("e7", "e5")) == Result::Quiet);
	assert(ApplyChessMove(Board, Move("g2", "g4")) == Result::Quiet);
	assert(Has(ApplyChessMove(Board, Move("d8", "h4")), Result::Checkmate));
	assert(Board.bLastMoveWasCheck);

	Board = Kings("c6", "a8");
	At(Board, "c7") = {Piece::Queen, Side::White};
	assert(ApplyChessMove(Board, Move("c7", "b6")) == Result::Quiet);
	assert(!Board.bLastMoveWasCheck);
}

static void CheckCastles()
{
	FChessPosition Board = Kings("e1", "a8");
	assert(ApplyChessMove(Board, Move("e1", "g1")) == Result::EmptySource);
	At(Board, "h1") = {Piece::Rook, Side::White};
	At(Board, "f1") = {Piece::Bishop, Side::White};
	assert(ApplyChessMove(Board, Move("e1", "g1")) == Result::Obstructed);
	At(Board, "f1") = {};
	At(Board, "h1").bHasMoved = true;
	assert(ApplyChessMove(Board, Move("e1", "g1")) == Result::CastleAfterMoving);
	At(Board, "h1").bHasMoved = false;
	At(Board, "e1").bHasMoved = true;
	assert(ApplyChessMove(Board, Move("e1", "g1")) == Result::CastleAfterMoving);
	Board.bLastMoveWasCheck = true;
	assert(ApplyChessMove(Board, Move("e1", "g1")) == Result::CastleOutOfCheck);
	Board.bLastMoveWasCheck = false;
	At(Board, "e1").bHasMoved = false;
	At(Board, "f8") = {Piece::Rook, Side::Black};
	assert(ApplyChessMove(Board, Move("e1", "g1")) == Result::CastleThroughCheck);
	At(Board, "f8") = {};
	At(Board, "g8") = {Piece::Rook, Side::Black};
	assert(ApplyChessMove(Board, Move("e1", "g1")) == Result::SelfCheck);
	At(Board, "g8") = {};
	assert(ApplyChessMove(Board, Move("e1", "g1")) == Result::Quiet);
	assert(At(Board, "g1").Type == Piece::King && At(Board, "f1").Type == Piece::Rook);
	assert(At(Board, "g1").bHasMoved && At(Board, "f1").bHasMoved && At(Board, "h1").Type == Piece::Empty);

	Board = Kings("e1", "e5");
	Board.SideToMove = Side::Black;
	At(Board, "b5") = {Piece::Rook, Side::Black};
	assert(ApplyChessMove(Board, Move("e5", "c5")) == Result::Quiet);
	assert(At(Board, "c5").Type == Piece::King && At(Board, "d5").Type == Piece::Rook);
	Board = Kings("e1", "a8");
	At(Board, "g1") = {Piece::Rook, Side::White};
	assert(ApplyChessMove(Board, Move("e1", "g1")) == Result::Quiet);
	assert(At(Board, "g1").Type == Piece::King && At(Board, "f1").Type == Piece::Empty);
}

static void CheckPawnSpecials()
{
	FChessPosition Board = Kings("a1", "h8");
	At(Board, "e5") = {Piece::Pawn, Side::White, true};
	At(Board, "d7") = {Piece::Pawn, Side::Black};
	Board.SideToMove = Side::Black;
	assert(ApplyChessMove(Board, Move("d7", "d5")) == Result::Quiet);
	FChessPosition Expired = Board;
	assert(ApplyChessMove(Expired, Move("a1", "b1")) == Result::Quiet);
	assert(ApplyChessMove(Expired, Move("h8", "g8")) == Result::Quiet);
	assert(ApplyChessMove(Expired, Move("e5", "d6")) == Result::InvalidDirection);
	assert(ApplyChessMove(Board, Move("e5", "d6")) == Result::EnPassant);
	assert(At(Board, "d6").Side == Side::White && At(Board, "d5").Type == Piece::Empty);

	Board = Kings("h5", "h8");
	At(Board, "g5") = {Piece::Pawn, Side::White, true};
	At(Board, "a5") = {Piece::Rook, Side::Black};
	At(Board, "f5") = {Piece::Pawn, Side::Black, true};
	Board.EnPassantTarget = Square("f6");
	Board.EnPassantVictim = Square("f5");
	assert(ApplyChessMove(Board, Move("g5", "f6")) == Result::SelfCheck);
	assert(At(Board, "f5").Type == Piece::Pawn && At(Board, "f6").Type == Piece::Empty);
	assert(Board.EnPassantVictim == Square("f5") && Board.SideToMove == Side::White);

	Board = Kings("a1", "h8");
	At(Board, "g7") = {Piece::Pawn, Side::White, true};
	const Result Promotion = ApplyChessMove(Board, Move("g7", "g8"));
	assert(Has(Promotion, Result::Promotion) && !Has(Promotion, Result::Check));
	assert(At(Board, "g8").Type == Piece::Pawn);
	assert(Has(PromoteChessPawn(Board, Square("g8"), Promotion), Result::Check));
	assert(At(Board, "g8").Type == Piece::Queen && Board.bLastMoveWasCheck);
	Board = Kings("a1", "h8");
	Board.SideToMove = Side::Black;
	At(Board, "g2") = {Piece::Pawn, Side::Black, true};
	At(Board, "h1") = {Piece::Rook, Side::White};
	const Result CapturePromotion = ApplyChessMove(Board, Move("g2", "h1"));
	assert(Has(CapturePromotion, Result::Promotion) && Has(CapturePromotion, Result::Capture));
	assert(Has(PromoteChessPawn(Board, Square("h1"), CapturePromotion), Result::Check));
	assert(At(Board, "h1").Type == Piece::Queen && At(Board, "h1").Side == Side::Black);

	Board = Kings("b5", "a7");
	At(Board, "b7") = {Piece::Pawn, Side::White, true};
	At(Board, "h7") = {Piece::Rook, Side::White};
	At(Board, "h8") = {Piece::Rook, Side::White};
	const Result DiscoveredCheck = ApplyChessMove(Board, Move("b7", "b8"));
	assert(Has(DiscoveredCheck, Result::Check) && !Has(DiscoveredCheck, Result::Checkmate));
	const Result QueenMate = PromoteChessPawn(Board, Square("b8"), DiscoveredCheck);
	assert(Has(QueenMate, Result::Check) && Has(QueenMate, Result::Checkmate));
}

static void CheckSession()
{
	constexpr uint32_t BoardId = 42;
	FChessGame Game{};
	std::vector<FChessAction> Actions;
	const FChessActionSink Send = [&](const uint8_t* Data, size_t Size)
	{
		FChessAction Action{};
		assert(DecodeChessAction(Data, Size, Action));
		Actions.push_back(Action);
		return true;
	};
	const FChessActionSink Refuse = [](const uint8_t*, size_t) { return false; };
	const auto Event = [&](EventType Type)
	{
		FChessEvent Value{};
		Value.Envelope.EventType = static_cast<uint32_t>(Type);
		Value.BoardId = BoardId;
		return Value;
	};
	assert(!Game.Quit(1, Send) && !Game.ToggleStalemate(1, Send));
	assert(!Game.Begin(0, 1, Send) && !Game.Begin(BoardId, 1, Refuse));
	assert(Game.Begin(BoardId, 1, Send) && Game.GetState() == State::Joining);
	assert(Actions.back().BoardId == BoardId && Actions.back().RequestedTeam == -1);
	FChessEvent Join = Event(EventType::JoinResponse);
	Join.Team = -1;
	assert(!Game.Apply(Event(EventType::Start)));
	assert(Game.Apply(Join) && Game.GetState() == State::Idle && Game.IsVisible());
	assert(At(Game.GetPosition(), "e1").Type == Piece::Empty);
	assert(Game.Begin(BoardId, 2, Send));
	Game.Hide();
	assert(!Game.Begin(BoardId, 3, Send) && Game.IsVisible());
	assert(!Game.Begin(43, 3, Send) && Actions.size() == 2);
	Join.Team = 0;
	Join.BoardId = 43;
	assert(!Game.Apply(Join));
	Join.BoardId = BoardId;
	assert(Game.Apply(Join) && Game.GetState() == State::WaitingToStart);
	assert(At(Game.GetPosition(), "e1").Type == Piece::King);
	assert(!Game.Apply(Join));
	assert(Game.Move(Move("e2", "e4"), 3, Send) == Result::NotYourTurn);
	assert(Game.Apply(Event(EventType::Start)) && Game.GetState() == State::MyTurn);
	assert(Game.Move(Move("e2", "e5"), 3, Send) == Result::InvalidDirection && Actions.size() == 2);
	assert(Game.Move(Move("e2", "e4"), 3, Refuse) == Result::None);
	assert(At(Game.GetPosition(), "e2").Type == Piece::Pawn);
	assert(Game.Move(Move("e2", "e4"), 3, Send) == Result::Quiet);
	assert(Game.GetState() == State::MovePending && At(Game.GetPosition(), "e4").bHasMoved);
	assert(Game.Move(Move("d2", "d4"), 4, Send) == Result::NotYourTurn);
	FChessEvent Opponent = Event(EventType::OpponentTurn);
	Opponent.MoveType = EChessMoveType::FromTo;
	Opponent.Move = Move("d7", "d5");
	Opponent.Result = -100;
	assert(!Game.Apply(Opponent));
	FChessEvent Response = Event(EventType::MoveResponse);
	assert(Game.Apply(Response) && Game.GetLastMoveResponse() == 0 && Game.GetState() == State::MyTurn);
	assert(At(Game.GetPosition(), "e4").Type == Piece::Empty && !At(Game.GetPosition(), "e2").bHasMoved);
	assert(!Game.GetPosition().EnPassantTarget.IsValid() && Game.GetPosition().SideToMove == Side::White);
	assert(Game.Move(Move("e2", "e4"), 4, Send) == Result::Quiet);
	Response.Result = 1;
	assert(Game.Apply(Response) && Game.GetState() == State::OpponentTurn && !Game.Apply(Response));
	FChessEvent InvalidOpponent = Opponent;
	InvalidOpponent.Move = Move("d7", "d4");
	assert(!Game.Apply(InvalidOpponent) && Game.GetState() == State::OpponentTurn);
	InvalidOpponent.MoveType = EChessMoveType::Grid;
	assert(!Game.Apply(InvalidOpponent) && Game.GetPosition().SideToMove == Side::Black);
	assert(Game.GetPosition().EnPassantTarget == Square("e3"));
	assert(Game.Apply(Opponent) && Game.GetState() == State::MyTurn);
	assert(At(Game.GetPosition(), "d5").Type == Piece::Pawn);
	assert(Game.GetLastOpponentMove() == Result::Quiet);
	assert(Game.Move(Move("e4", "d5"), 5, Send) == Result::Capture);
	Response.Result = -101;
	assert(Game.Apply(Response) && Game.GetLastMoveResponse() == -101);
	assert(At(Game.GetPosition(), "d5").Side == Side::Black && At(Game.GetPosition(), "e4").Type == Piece::Pawn);
	assert(Game.GetPosition().EnPassantTarget == Square("d6"));
	assert(Game.Move(Move("g2", "g4"), 6, Send) == Result::Quiet);
	Response.Result = 1;
	assert(Game.Apply(Response) && Game.GetPosition().EnPassantTarget == Square("g3"));
	FChessEvent Pass = Event(EventType::OpponentTurn);
	Pass.MoveType = EChessMoveType::Pass;
	assert(Game.Apply(Pass) && Game.GetState() == State::MyTurn);
	assert(!Game.GetLastOpponentMove());
	assert(!Game.GetPosition().EnPassantTarget.IsValid() && !Game.GetPosition().EnPassantVictim.IsValid());
	assert(Game.Move(Move("e4", "e5"), 7, Send) == Result::Quiet);
	Response.Result = 0;
	assert(Game.Apply(Response) && Game.GetState() == State::MyTurn);
	assert(!Game.ToggleStalemate(6, Refuse) && !Game.HasOfferedStalemate());
	assert(Game.ToggleStalemate(6, Send) && Actions.back().Offer == 1 && Game.HasOfferedStalemate());
	assert(Game.ToggleStalemate(7, Send) && Actions.back().Offer == 0 && !Game.HasOfferedStalemate());
	FChessEvent Offer = Event(EventType::OpponentStalemate);
	Offer.Offer = -1;
	assert(Game.Apply(Offer) && Game.HasOpponentOfferedStalemate());
	Offer.Offer = 0;
	assert(Game.Apply(Offer) && !Game.HasOpponentOfferedStalemate());
	FChessEvent Over = Event(EventType::GameOver);
	Over.Winner = -1;
	assert(Game.Apply(Over) && Game.GetState() == State::Idle);
	assert(Game.GetResult()->Winner == -1 && Game.GetResult()->Outcome == EChessGameOutcome::Stalemate);
	assert(Game.GetTeam() == -1 && Game.GetBoardId() == 0 && Game.IsVisible());
	assert(At(Game.GetPosition(), "e4").Type == Piece::Pawn && !Game.Apply(Over));

	assert(Game.Begin(BoardId, 8, Send));
	Join.Team = 1;
	assert(Game.Apply(Join) && Game.Apply(Event(EventType::Start)));
	assert(Game.GetState() == State::OpponentTurn);
	assert(Game.Apply(Pass) && Game.GetState() == State::MyTurn && Game.GetPosition().SideToMove == Side::Black);
	assert(At(Game.GetPosition(), "e4").Type == Piece::Empty);
	Over.Winner = -2;
	assert(Game.Apply(Over) && !Game.IsVisible());
	assert(Game.GetResult()->Winner == -2 && Game.GetResult()->Outcome == EChessGameOutcome::EndedBeforePlay);
	assert(Game.Begin(BoardId, 9, Send) && !Game.GetResult());
	assert(!Game.Quit(10, Refuse) && Game.GetState() == State::Joining);
	assert(Game.Quit(10, Send) && Game.GetState() == State::Idle && !Game.IsVisible());
	assert(Actions.back().Envelope.ActionType == static_cast<uint32_t>(EChessActionType::Quit));
	for (int32_t Winner : {0, 1})
	{
		assert(Game.Begin(BoardId, 11, Send) && Game.Apply(Join) && Game.Apply(Event(EventType::Start)));
		Over.Winner = Winner;
		assert(Game.Apply(Over) && Game.IsVisible() && Game.GetResult()->Winner == Winner);
		assert(Game.GetResult()->Outcome == (Winner == 1 ? EChessGameOutcome::Victory : EChessGameOutcome::Defeat));
	}
}

int main()
{
	CheckCodecs();
	CheckBasicMoves();
	CheckCheckAndMate();
	CheckCastles();
	CheckPawnSpecials();
	CheckSession();
}
