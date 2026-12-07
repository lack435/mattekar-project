#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Sockets.h"

using FAcNativeChessTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeChessTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeChessTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;
	static constexpr uint32 Board = 0x70005678;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		return Worker;
	}

	/** Connects the transport to a loopback peer, so game actions go out. No login goes onto the socket. */
	static bool ConnectTransport(FAcNativeSessionWorker& Worker, FInternetAddr& Destination, uint16 Port)
	{
		Worker.Socket = Worker.Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Native chess client"), FNetworkProtocolTypes::IPv4);
		Worker.SendAddress = &Destination;
		if (!Worker.Socket)
		{
			return false;
		}
		// Synthetic connect request and sequenced confirmation.
		constexpr uint8 Challenge[] = {
			0, 0, 0, 0, 0, 0, 4, 0, 0x80, 0x96, 0xEC, 0x22, 11, 0, 5, 0, 32, 0, 7, 0,
			0, 0, 0, 0, 0, 0, 0x50, 0x40, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
			0x33, 0x22, 0xBB, 0xAA, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0, 1, 2, 3, 4
		};
		constexpr uint8 Confirm[] = {1, 0, 0, 0, 0, 0, 0, 0, 0xE9, 0x70, 0xFD, 0xBA, 11, 0, 5, 0, 0, 0, 7, 0};
		const AcCore::FTransportEndpoint Peer{{127, 0, 0, 1}, Port};
		const double Now = FPlatformTime::Seconds();
		return Worker.Connection.BeginLogin(Peer, {}, Now).State == AcCore::ETransportState::AwaitingConnect
			&& Worker.Connection.Receive(Peer, Challenge, sizeof(Challenge), Now).State == AcCore::ETransportState::AwaitingConfirmation
			&& Worker.Connection.Receive(Peer, Confirm, sizeof(Confirm), Now).State == AcCore::ETransportState::Connected;
	}

	static void ChessEvent(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.ObserveChess(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32));
	}

	static void PreparePendingChessMove(FAcNativeSessionWorker& Worker)
	{
		const AcCore::FChessActionSink Submit = [](const uint8*, size_t) { return true; };
		Worker.Chess.Begin(Board, 1, Submit);
		ChessEvent(Worker, {0xF7B0, Player, 1, 0x0281, Board, 0});
		ChessEvent(Worker, {0xF7B0, Player, 2, 0x0282, Board, 0});
		Worker.Chess.Move({{4, 1}, {4, 3}}, 2, Submit);
		Worker.PublishChess();
	}

	static bool UseChessBoard(FAcNativeSessionWorker& Worker, uint32 ObjectId) { return Worker.UseChessBoard(ObjectId); }

	/** Asks for a move from (file, rank) to (file, rank), 0-based, as the chess window does. */
	static AcMiniGameSession MoveChess(FAcNativeSessionWorker& Worker, uint32 FromX, uint32 FromY, uint32 ToX, uint32 ToY)
	{
		AcMiniGameRequest Request{};
		Request.publish_seq = Worker.ChessState.last_request_seq + 1u;
		Request.game_generation = Worker.ChessState.game_generation;
		Request.operation = AC_MINIGAME_OP_MOVE;
		Request.from_x = FromX;
		Request.from_y = FromY;
		Request.to_x = ToX;
		Request.to_y = ToY;
		Worker.SendChess(Request);
		return Worker.ChessState;
	}

	static TArray<FAcNativeGameplayText> GameplayText(const FAcNativeSessionWorker& Worker)
	{
		TArray<FAcNativeGameplayText> TextEvents;
		for (const FAcNativeUiEvent& Event : Worker.UiEvents)
		{
			if (const FAcNativeGameplayText* Text = std::get_if<FAcNativeGameplayText>(&Event.Payload))
			{
				TextEvents.Add(*Text);
			}
		}
		return TextEvents;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeChessRejectionTest,
	"Mattekar.NativeCore.Gameplay.ChessRejectedMove", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeChessRejectionTest::RunTest(const FString& Parameters)
{
	TUniquePtr<FAcNativeSessionWorker> Worker = FAcNativeChessTestAccess::MakeWorker();
	FAcNativeChessTestAccess::PreparePendingChessMove(*Worker);
	AcMiniGameSession Session{};
	uint32 Revision = 0;
	TestTrue(TEXT("a pending move publishes to the window"), Worker->CopyChess(Revision, Session));
	TestEqual(TEXT("pending turn"), Session.state, static_cast<uint32>(AC_MINIGAME_STATE_MOVING));
	TestEqual(TEXT("the optimistic pawn is on e4"), Session.board[4 * 8 + 3], static_cast<uint8>(AC_MINIGAME_PIECE_PAWN));
	// Each kind's icon is retail's art for it: a rook the tower, a bishop the mitre, black's six after white's.
	const auto Icon = [&Session](uint32 Team, uint32 Kind) { return Session.piece_icons[Team * 6u + Kind - 1u]; };
	TestEqual(TEXT("white pawn"), Icon(0, AC_MINIGAME_PIECE_PAWN), 0x06004CFDu);
	TestEqual(TEXT("white rook"), Icon(0, AC_MINIGAME_PIECE_ROOK), 0x06004D00u);
	TestEqual(TEXT("white knight"), Icon(0, AC_MINIGAME_PIECE_KNIGHT), 0x06004CFFu);
	TestEqual(TEXT("white bishop"), Icon(0, AC_MINIGAME_PIECE_BISHOP), 0x06004CFEu);
	TestEqual(TEXT("white king"), Icon(0, AC_MINIGAME_PIECE_KING), 0x06004D02u);
	TestEqual(TEXT("black rook"), Icon(1, AC_MINIGAME_PIECE_ROOK), 0x06004D06u);
	TestEqual(TEXT("black bishop"), Icon(1, AC_MINIGAME_PIECE_BISHOP), 0x06004D04u);
	constexpr uint32 Player = FAcNativeChessTestAccess::Player;
	constexpr uint32 Board = FAcNativeChessTestAccess::Board;
	FAcNativeChessTestAccess::ChessEvent(*Worker, {0xF7B0, Player, 3, 0x0283, Board + 1, 0});
	TestFalse(TEXT("a refusal for a different board leaves the snapshot alone"), Worker->CopyChess(Revision, Session));
	FAcNativeChessTestAccess::ChessEvent(*Worker, {0xF7B0, Player, 4, 0x0283, Board, 0});
	TestTrue(TEXT("a matching refusal publishes rollback"), Worker->CopyChess(Revision, Session));
	TestEqual(TEXT("local turn is restored"), Session.state, static_cast<uint32>(AC_MINIGAME_STATE_MY_TURN));
	TestEqual(TEXT("the pawn returns to e2"), Session.board[4 * 8 + 1], static_cast<uint8>(AC_MINIGAME_PIECE_PAWN));
	TestEqual(TEXT("e4 is empty"), Session.board[4 * 8 + 3], static_cast<uint8>(AC_MINIGAME_PIECE_EMPTY));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeChessLinesTest,
	"Mattekar.NativeCore.Gameplay.ChessLines", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeChessLinesTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeChessTestAccess;
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Native chess peer"), FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetIp(0x7F000001u);
	Address->SetPort(0);
	if (!TestTrue(TEXT("loopback peer binds"), Peer && Peer->Bind(*Address) && Peer->SetNonBlocking(true)))
	{
		return false;
	}
	Peer->GetAddress(*Address);
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("the transport connects"),
		Access::ConnectTransport(*Worker, *Destination, static_cast<uint16>(Address->GetPort()))))
	{
		return false;
	}

	// Each step's lines, as the chat (chat type 0) or the centre line (0x1A) shows them.
	int32 Seen = 0;
	const auto Said = [&]()
	{
		const TArray<FAcNativeGameplayText> All = Access::GameplayText(*Worker);
		TArray<FString> Lines;
		for (int32 Index = Seen; Index < All.Num(); ++Index)
		{
			Lines.Add(FString::Printf(TEXT("%s:%s"), All[Index].bScreen ? TEXT("screen") : TEXT("chat"), *All[Index].Text));
			TestEqual(TEXT("the destination's chat type"), All[Index].ChatType, All[Index].bScreen ? 0x1Au : 0u);
		}
		Seen = All.Num();
		return FString::Join(Lines, TEXT("|"));
	};
	constexpr uint32 Player = Access::Player;
	constexpr uint32 Board = Access::Board;

	TestTrue(TEXT("using the board joins"), Access::UseChessBoard(*Worker, Board));
	TestEqual(TEXT("the join"), Said(), FString(TEXT("chat:Attempting to join game, please wait...")));
	Access::UseChessBoard(*Worker, Board);
	TestEqual(TEXT("using it again"), Said(), FString(TEXT("screen:You are already playing this game.")));
	Access::ChessEvent(*Worker, {0xF7B0, Player, 1, 0x0281, Board, 0});
	TestEqual(TEXT("seated"), Said(), FString(TEXT("chat:You have joined the game, waiting for all players to be ready.")));
	Access::ChessEvent(*Worker, {0xF7B0, Player, 2, 0x0282, Board, 0});
	TestEqual(TEXT("the start on your turn"), Said(), FString(TEXT("chat:The game has begun, it is your turn to move.")));

	// The board's rules refuse a pawn three squares, in retail's words; then the server refuses a legal one.
	const AcMiniGameSession Refused = Access::MoveChess(*Worker, 4, 1, 4, 4);
	TestEqual(TEXT("refused by the rules"), Refused.last_refusal, static_cast<uint32>(AC_MINIGAME_REFUSAL_ILLEGAL_MOVE));
	TestEqual(TEXT("the rules' reason"), Said(),
		FString(TEXT("chat:The selected piece cannot move that direction, try again.  It is your turn to move.")));
	Access::MoveChess(*Worker, 4, 1, 4, 3);
	TestEqual(TEXT("a legal move"), Said(), FString(TEXT("chat:Move in progress.")));
	Access::ChessEvent(*Worker, {0xF7B0, Player, 3, 0x0283, Board, static_cast<uint32>(-101)});
	TestEqual(TEXT("the server's reason"), Said(),
		FString(TEXT("chat:The selected piece cannot move that far, try again.  It is your turn to move.")));

	// f3, e5, e4, Qh4+: the opponent's moves, the second with check.
	Access::MoveChess(*Worker, 5, 1, 5, 2);
	Access::ChessEvent(*Worker, {0xF7B0, Player, 4, 0x0283, Board, 1});
	TestEqual(TEXT("the server takes it"), Said(), FString(TEXT("chat:Move in progress.|chat:Waiting for your opponent to move.")));
	Access::ChessEvent(*Worker, {0xF7B0, Player, 5, 0x0284, Board, 1, 5, Player + 1, 4, 6, 4, 4});
	TestEqual(TEXT("the opponent's move"), Said(), FString(TEXT("chat:It is your turn to move.")));
	Access::MoveChess(*Worker, 4, 1, 4, 3);
	Access::ChessEvent(*Worker, {0xF7B0, Player, 6, 0x0283, Board, 1});
	Said();
	Access::ChessEvent(*Worker, {0xF7B0, Player, 7, 0x0284, Board, 1, 5, Player + 1, 3, 7, 7, 3});
	TestEqual(TEXT("the opponent's check"), Said(), FString(TEXT("chat:You are in check!  It is your turn to move.")));

	Access::ChessEvent(*Worker, {0xF7B0, Player, 8, 0x028C, Board, 1});
	TestEqual(TEXT("a loss"), Said(),
		FString(TEXT("chat:You have been defeated!  To join a game, select and use the game board.")));
	return true;
}

#endif
