#include "AcMiniGameDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcMiniGameWidget.h"
#include "AcNotificationsDomain.h"
#include "AcUiEscape.h"
#include "AcUiKitConformance.h"
#include "AcUiPanelRegistry.h"
#include "AcUiTextCheck.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"

#include "AcHudLayoutTestViewport.h"

// #3225: the Chess window, driven through its domain with no bridge: the session comes through the test access as the
// bridge would publish it, and requests go to a recorder that hands out publish seqs (and can be "busy", as a bridge
// that has not taken the last request is). The bridge's answer is the session's last request seq, result, refusal and
// move code. The window is presented on a game viewport overlay the test owns.

namespace AcMiniGameTests
{
	constexpr uint32 Epoch = 9u;
	constexpr uint32 BoardIid = 0x77C66000u;

	struct FSentRequest
	{
		uint32 BridgeEpoch = 0u;
		uint32 GameGeneration = 0u;
		FAcMiniGameRequest Request;
		uint32 Seq = 0u;
	};

	inline int32 Square(int32 X, int32 Y) { return X * 8 + Y; }

	/** Two colours read apart as seen: some sRGB channel differs by at least 32/255 (a horn wash on vellum did not). */
	inline bool ReadsApart(const FLinearColor& A, const FLinearColor& B)
	{
		const FColor First = A.ToFColorSRGB();
		const FColor Second = B.ToFColorSRGB();
		return FMath::Max3(FMath::Abs(First.R - Second.R), FMath::Abs(First.G - Second.G),
			FMath::Abs(First.B - Second.B)) >= 32;
	}

	/** Chess's starting position: team 0 (white) on ranks 1-2, team 1 on ranks 7-8. */
	inline void SetStartPosition(uint8* Board)
	{
		FMemory::Memzero(Board, AC_MINIGAME_BOARD_SQUARES);
		const uint8 BackRank[8] = {AC_MINIGAME_PIECE_ROOK, AC_MINIGAME_PIECE_KNIGHT, AC_MINIGAME_PIECE_BISHOP,
			AC_MINIGAME_PIECE_QUEEN, AC_MINIGAME_PIECE_KING, AC_MINIGAME_PIECE_BISHOP, AC_MINIGAME_PIECE_KNIGHT,
			AC_MINIGAME_PIECE_ROOK};
		for (int32 X = 0; X < 8; ++X)
		{
			Board[Square(X, 0)] = BackRank[X];
			Board[Square(X, 1)] = AC_MINIGAME_PIECE_PAWN;
			Board[Square(X, 6)] = AC_MINIGAME_PIECE_PAWN | AC_MINIGAME_PIECE_TEAM_ONE;
			Board[Square(X, 7)] = BackRank[X] | AC_MINIGAME_PIECE_TEAM_ONE;
		}
	}

	inline void MovePiece(uint8* Board, int32 FromX, int32 FromY, int32 ToX, int32 ToY)
	{
		Board[Square(ToX, ToY)] = Board[Square(FromX, FromY)];
		Board[Square(FromX, FromY)] = AC_MINIGAME_PIECE_EMPTY;
	}

	struct FMiniGameFixture
	{
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcMiniGameDomain* Domain = NewObject<UAcMiniGameDomain>();
		UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>();
		UAcMiniGameWidget* Window = nullptr;
		TArray<FSentRequest> Sent;
		/** False: the bridge has not taken the last request, so the writer refuses a new one. */
		bool bBridgeFree = true;
		uint32 NextSeq = 50u;
		FAcMiniGameSessionState Session;

		FMiniGameFixture()
		{
			Window = CreateWidget<UAcMiniGameWidget>(Viewport.World, UAcMiniGameWidget::StaticClass());
			Domain->RegisterWindowHooks(*WindowManager);
			Domain->ConnectForTesting(Window, Notifications,
				[this](uint32 BridgeEpoch, uint32 Generation, const FAcMiniGameRequest& Request, uint32& OutSeq)
				{
					if (!bBridgeFree)
					{
						return false;
					}
					OutSeq = ++NextSeq;
					Sent.Add({BridgeEpoch, Generation, Request, OutSeq});
					return true;
				});
			WindowManager->Present(Window);
			Session.bValid = true;
			Session.BridgeEpoch = Epoch;
		}

		~FMiniGameFixture()
		{
			Window->RemoveFromParent();
		}

		/** Using the board: retail's window shows and joins a new game, seated on Team, at the starting position. */
		void StartGame(int32 Team = 0, uint32 State = AC_MINIGAME_STATE_MY_TURN)
		{
			Session.bShown = true;
			Session.bInGame = true;
			Session.GameId = BoardIid;
			Session.State = State;
			Session.Team = Team;
			++Session.GameGeneration;
			SetStartPosition(Session.Board);
			Publish();
		}

		/** The server ended the game (GameOver): the window keeps its board and says how it ended. */
		void EndGame(uint32 Outcome)
		{
			Session.bInGame = false;
			Session.GameId = 0u;
			Session.State = AC_MINIGAME_STATE_NOT_PLAYING;
			Session.bCheck = false;
			Session.bStalemateOffered = false;
			Session.Outcome = Outcome;
			Session.OutcomeGameId = BoardIid;
			++Session.OutcomeGeneration;
			Publish();
		}

		void Publish(bool bInWorld = true) { Domain->ApplyForTesting(&Session, bInWorld); }
		void Tick(float Dt = 0.0f) { Domain->ApplyForTesting(nullptr, true, Dt); }

		/** The bridge took the newest request with Result (and Refusal, and the client's move code). */
		void Answer(uint32 Result = AC_MINIGAME_RESULT_SENT, uint32 Refusal = AC_MINIGAME_REFUSAL_NONE, int32 MoveCode = 0)
		{
			Session.LastRequestSeq = Sent.Last().Seq;
			Session.LastResult = Result;
			Session.LastRefusal = Refusal;
			Session.LastMoveCode = MoveCode;
			Publish();
		}

		uint32 LastOperation() const { return Sent.IsEmpty() ? 0u : Sent.Last().Request.Operation; }

		template <typename WidgetType>
		WidgetType* Find(const TCHAR* Name) const
		{
			return Cast<WidgetType>(AcUiKitChrome::Resolve(*Window->WidgetTree, nullptr, Name));
		}

		void Click(const TCHAR* Name) const
		{
			if (UAcUiButton* Button = Find<UAcUiButton>(Name))
			{
				Button->OnClicked.Broadcast();
			}
		}

		/** A click on the square at (X, Y), as the pointer's on an enabled square (a disabled one takes none). */
		void ClickSquare(int32 X, int32 Y) const { Window->ClickSquare(X, Y); }

		FString Turn() const { return Window->GetTurnLine().ToString(); }

		FString Footer() const
		{
			const UAcUiWindowFrame* Frame = Window->GetWindowFrame();
			return Frame ? Frame->GetStatus().ToString() : FString();
		}

		bool IsShown() const { return Window->IsEffectivelyShown(); }

		/** One Escape through the window steps, as HandleEscape walks them: the label of the step that consumed it. */
		FString PressEscape() const
		{
			FAcUiEscapeInputs Inputs;
			WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
			WindowManager->DescribeEscapeFocus(Inputs);
			TArray<FAcUiEscapeStep> Steps;
			AcUiEscape::BuildEscapePlan(Inputs, Steps);
			for (const FAcUiEscapeStep& Step : Steps)
			{
				if (Step.Kind == EAcUiEscapeStepKind::OpenSystemMenu)
				{
					return AcUiEscape::DescribeStep(Step);
				}
				UObject* Consumer = nullptr;
				bool bOpenSystemMenu = false;
				if (WindowManager->RunEscapeWindowStep(Step, Consumer, &bOpenSystemMenu))
				{
					return AcUiEscape::DescribeStep(Step);
				}
			}
			return FString();
		}

		int32 LineCount() const { return Notifications->GetStack().GetLines().Num(); }

		void Paint() const
		{
			for (int32 Frame = 0; Frame < 3; ++Frame)
			{
				PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			}
		}
	};
}

// The window follows retail's: shown while retail's window is shown in world, centred, titled Chess; gone when it hides.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMiniGameShowsWithRetailWindowTest,
	"Mattekar.UI.MiniGame.ShowsWhileRetailWindowShown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMiniGameShowsWithRetailWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMiniGameTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("MiniGame"));
	TestTrue(TEXT("a registered window, centred, closed by its close alone"), Descriptor &&
		Descriptor->Tier == EAcUiTier::Window && Descriptor->DefaultZone == EAcUiZone::ViewportCentre &&
		Descriptor->Control == EAcUiPanelControl::CloseOnly && Descriptor->ToggleAction.IsNone());
	TestEqual(TEXT("named for the player"), AcUiPanels::GetDisplayName(TEXT("MiniGame")).ToString(), FString(TEXT("Chess")));

	FMiniGameFixture Fixture;
	TestFalse(TEXT("no session, no window"), Fixture.IsShown());
	Fixture.Publish();
	TestFalse(TEXT("retail's window hidden, no window"), Fixture.IsShown());
	Fixture.StartGame();
	TestTrue(TEXT("retail's window shown shows it"), Fixture.IsShown());
	const UAcUiWindowFrame* Frame = Fixture.Window->GetWindowFrame();
	TestTrue(TEXT("on the kit's frame, titled Chess"), Frame && Frame->GetTitle().ToString() == TEXT("Chess"));
	TestEqual(TEXT("whose turn it is"), Fixture.Turn(), FString(TEXT("Your move")));
	Fixture.Publish(false);
	TestFalse(TEXT("out of world it goes"), Fixture.IsShown());
	Fixture.Publish();
	TestTrue(TEXT("and comes back in world"), Fixture.IsShown());
	Fixture.Session.bShown = false;
	Fixture.Publish();
	TestFalse(TEXT("retail's window hiding hides it"), Fixture.IsShown());
	Fixture.Session.bShown = true;
	Fixture.Publish();
	TestTrue(TEXT("using the board again shows the same game"), Fixture.IsShown());
	return true;
}

// The board is drawn from the player's side: white sees a1 at the bottom left, black (team 1) sees it turned 180
// degrees, a1 at the top right, as retail's board flips for the player.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMiniGameBoardFacesPlayerTest,
	"Mattekar.UI.MiniGame.BoardFacesThePlayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMiniGameBoardFacesPlayerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMiniGameTests;
	FMiniGameFixture Fixture;
	Fixture.StartGame(0);
	TestEqual(TEXT("white: a1 bottom left"), Fixture.Window->GetDisplayCell(0, 0), FIntPoint(7, 0));
	TestEqual(TEXT("white: h8 top right"), Fixture.Window->GetDisplayCell(7, 7), FIntPoint(0, 7));
	TestEqual(TEXT("white: e2 on the second row from the bottom"), Fixture.Window->GetDisplayCell(4, 1), FIntPoint(6, 4));
	const UAcUiItemSlot* A1 = Fixture.Window->GetSquare(0, 0);
	const UAcUiItemSlot* B1 = Fixture.Window->GetSquare(1, 0);
	const UAcUiItemSlot* A3 = Fixture.Window->GetSquare(0, 2);
	// No icon path in the test: a piece shows the kit's missing-art mark rather than nothing.
	TestTrue(TEXT("a square holding a piece draws it"), A1 && (A1->GetArt().Base || A1->GetArt().bMissingBase));
	TestTrue(TEXT("an empty square draws none"), A3 && !A3->GetArt().Base && !A3->GetArt().bMissingBase);
	TestTrue(TEXT("squares alternate light and dark"), A1 && B1 &&
		!A1->GetArt().BackdropColor.Equals(B1->GetArt().BackdropColor));

	Fixture.StartGame(1, AC_MINIGAME_STATE_OPPONENT_TURN);
	TestEqual(TEXT("black: a1 top right"), Fixture.Window->GetDisplayCell(0, 0), FIntPoint(0, 7));
	TestEqual(TEXT("black: h8 bottom left"), Fixture.Window->GetDisplayCell(7, 7), FIntPoint(7, 0));
	TestEqual(TEXT("black: e7 on the second row from the bottom"), Fixture.Window->GetDisplayCell(4, 6), FIntPoint(6, 3));

	// The game ends and the server unseats the player: the board keeps facing them.
	Fixture.Session.Team = -1;
	Fixture.EndGame(AC_MINIGAME_OUTCOME_LOST);
	TestEqual(TEXT("an ended game keeps its side"), Fixture.Window->GetDisplayCell(0, 0), FIntPoint(0, 7));
	return true;
}

// On the player's turn a click on their piece picks it up, a click on another square sends that move (board
// coordinates, this game), a click on the held piece again lets go, and a new board lets go too.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMiniGameSelectAndMoveTest,
	"Mattekar.UI.MiniGame.SelectAndMove",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMiniGameSelectAndMoveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMiniGameTests;
	FMiniGameFixture Fixture;
	Fixture.StartGame(0);
	const auto Ground = [&Fixture](int32 X, int32 Y) { return Fixture.Window->GetSquare(X, Y)->GetArt().BackdropColor; };
	const auto Hover = [&Fixture](int32 X, int32 Y, bool bOver)
	{
		UAcUiItemSlot& Slot = *Fixture.Window->GetSquare(X, Y);
		(bOver ? Slot.OnSlotHovered() : Slot.OnSlotUnhovered()).Broadcast(Slot, Slot.GetPayload());
	};
	// Under the pointer a square that takes a click washes too (the kit's faint hover veil is lost on the vellum).
	Hover(4, 1, true);
	const FLinearColor HoveredE2 = Ground(4, 1);
	TestTrue(TEXT("a hovered piece of yours reads apart (e2, light like c2)"), ReadsApart(HoveredE2, Ground(2, 1)));
	Hover(4, 1, false);
	TestTrue(TEXT("and is plain again once the pointer leaves"), Ground(4, 1).Equals(Ground(2, 1)));
	Hover(4, 6, true);
	TestTrue(TEXT("a square that takes no click does not wash (their e7, dark like c7)"), Ground(4, 6).Equals(Ground(2, 6)));
	Hover(4, 6, false);
	Fixture.ClickSquare(4, 1);
	TestEqual(TEXT("e2 picked up"), Fixture.Window->GetSelectedSquare(), Square(4, 1));
	TestTrue(TEXT("and highlighted"), Fixture.Window->GetSquare(4, 1)->IsSelected());
	// Washed to read apart from its own colour (the kit's horn ring alone was lost on the vellum): e2 is light like c2.
	TestTrue(TEXT("the held light square reads apart"), ReadsApart(Ground(4, 1), Ground(2, 1)));
	TestFalse(TEXT("and from the hover wash"), Ground(4, 1).Equals(HoveredE2));
	TestTrue(TEXT("nothing sent yet"), Fixture.Sent.IsEmpty());
	Fixture.ClickSquare(4, 1);
	TestEqual(TEXT("the held piece again lets go"), Fixture.Window->GetSelectedSquare(), static_cast<int32>(INDEX_NONE));
	TestTrue(TEXT("still nothing sent"), Fixture.Sent.IsEmpty());

	TestTrue(TEXT("let go, e2 is plain again"), Ground(4, 1).Equals(Ground(2, 1)));

	Fixture.ClickSquare(6, 0);
	TestTrue(TEXT("the held dark square reads apart (g1, dark like e1)"), ReadsApart(Ground(6, 0), Ground(4, 0)));
	Fixture.ClickSquare(4, 1);
	TestEqual(TEXT("another of yours takes the held one's place"), Fixture.Window->GetSelectedSquare(), Square(4, 1));
	Fixture.ClickSquare(4, 3);
	if (!TestEqual(TEXT("a target square sends one move"), Fixture.Sent.Num(), 1))
	{
		return false;
	}
	const FSentRequest& Move = Fixture.Sent[0];
	TestEqual(TEXT("MOVE"), Move.Request.Operation, static_cast<uint32>(AC_MINIGAME_OP_MOVE));
	TestTrue(TEXT("from e2 to e4, in board coordinates"), Move.Request.FromX == 4u && Move.Request.FromY == 1u &&
		Move.Request.ToX == 4u && Move.Request.ToY == 3u);
	TestTrue(TEXT("for this bridge and this game"), Move.BridgeEpoch == Epoch &&
		Move.GameGeneration == Fixture.Session.GameGeneration);
	TestEqual(TEXT("the move lets go of the piece"), Fixture.Window->GetSelectedSquare(), static_cast<int32>(INDEX_NONE));

	// Black seated: the same clicks, its pieces, its coordinates.
	Fixture.Answer();
	Fixture.StartGame(1);
	Fixture.ClickSquare(3, 6);
	Fixture.ClickSquare(3, 4);
	TestTrue(TEXT("black's d7-d5"), Fixture.Sent.Num() == 2 && Fixture.Sent[1].Request.FromX == 3u &&
		Fixture.Sent[1].Request.FromY == 6u && Fixture.Sent[1].Request.ToY == 4u);

	Fixture.Answer();
	Fixture.ClickSquare(6, 7);
	TestEqual(TEXT("picked up again"), Fixture.Window->GetSelectedSquare(), Square(6, 7));
	MovePiece(Fixture.Session.Board, 3, 6, 3, 4);
	Fixture.Publish();
	TestEqual(TEXT("a new board lets go of it"), Fixture.Window->GetSelectedSquare(), static_cast<int32>(INDEX_NONE));
	return true;
}

// Only your own pieces, and only on your turn, can be picked up; with nothing held the other squares take no click.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMiniGameOnlyYourPiecesTest,
	"Mattekar.UI.MiniGame.OnlyYourPiecesOnYourTurn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMiniGameOnlyYourPiecesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMiniGameTests;
	FMiniGameFixture Fixture;
	Fixture.StartGame(0);
	TestTrue(TEXT("your pawn takes a click"), Fixture.Window->GetSquare(4, 1)->GetIsEnabled());
	TestFalse(TEXT("theirs does not"), Fixture.Window->GetSquare(4, 6)->GetIsEnabled());
	TestFalse(TEXT("nor an empty square"), Fixture.Window->GetSquare(4, 3)->GetIsEnabled());
	Fixture.ClickSquare(4, 6);
	TestEqual(TEXT("their piece is not picked up"), Fixture.Window->GetSelectedSquare(), static_cast<int32>(INDEX_NONE));
	TestFalse(TEXT("and the domain moves none of theirs"), Fixture.Domain->Move(4, 6, 4, 4));
	TestTrue(TEXT("nothing sent"), Fixture.Sent.IsEmpty());

	Fixture.ClickSquare(4, 1);
	Fixture.Session.State = AC_MINIGAME_STATE_OPPONENT_TURN;
	Fixture.Publish();
	TestEqual(TEXT("the turn passing lets go"), Fixture.Window->GetSelectedSquare(), static_cast<int32>(INDEX_NONE));
	TestFalse(TEXT("on their turn your pieces take no click"), Fixture.Window->GetSquare(4, 1)->GetIsEnabled());
	TestEqual(TEXT("the status line says so"), Fixture.Turn(), FString(TEXT("Your opponent is thinking...")));
	TestFalse(TEXT("and the domain sends no move"), Fixture.Domain->Move(4, 1, 4, 3));

	Fixture.Session.State = AC_MINIGAME_STATE_MY_TURN;
	Fixture.Publish();
	Fixture.ClickSquare(4, 1);
	Fixture.ClickSquare(4, 3);
	TestFalse(TEXT("while a move is on its way, no other piece"), Fixture.Window->GetSquare(3, 1)->GetIsEnabled());
	TestEqual(TEXT("one move sent"), Fixture.Sent.Num(), 1);
	return true;
}

// A move the client's rules refuse says retail's reason in the footer, mapped from its ChessMoveResult; the bridge's
// own refusals read plainly; a request slow to be answered is said so and stays in flight until it is.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMiniGameRefusedMoveTest,
	"Mattekar.UI.MiniGame.RefusedMoveSaysRetailsReason",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMiniGameRefusedMoveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMiniGameTests;
	FMiniGameFixture Fixture;
	Fixture.StartGame(0);
	const auto TryMove = [&Fixture](uint32 Refusal, int32 MoveCode)
	{
		Fixture.ClickSquare(4, 1);
		Fixture.ClickSquare(4, 4);
		Fixture.Answer(AC_MINIGAME_RESULT_REFUSED, Refusal, MoveCode);
		return Fixture.Footer();
	};
	TestEqual(TEXT("-100"), TryMove(AC_MINIGAME_REFUSAL_ILLEGAL_MOVE, -100),
		FString(TEXT("The selected piece cannot move that direction")));
	TestEqual(TEXT("-106"), TryMove(AC_MINIGAME_REFUSAL_ILLEGAL_MOVE, -106), FString(TEXT("That move would put you in check")));
	TestEqual(TEXT("-3, retail's spelling kept"), TryMove(AC_MINIGAME_REFUSAL_ILLEGAL_MOVE, -3),
		FString(TEXT("Its not your turn, please wait for your opponents move.")));
	TestEqual(TEXT("an unknown reason"), TryMove(AC_MINIGAME_REFUSAL_ILLEGAL_MOVE, -42), FString(TEXT("That move is invalid")));
	TestEqual(TEXT("the bridge's own: not your piece"), TryMove(AC_MINIGAME_REFUSAL_NOT_YOUR_PIECE, 0),
		FString(TEXT("That isn't your piece.")));
	TestEqual(TEXT("the bridge's own: another game"), TryMove(AC_MINIGAME_REFUSAL_STALE, 0),
		FString(TEXT("The game changed. Try again.")));
	TestEqual(TEXT("every retail reason has its words"), UAcMiniGameDomain::MoveRefusalText(-110).ToString(),
		FString(TEXT("You cannot castle after moving the King or Rook")));

	Fixture.ClickSquare(4, 1);
	Fixture.ClickSquare(4, 3);
	TestTrue(TEXT("the next move clears the line"), Fixture.Footer().IsEmpty());
	Fixture.Tick(4.0f);
	TestEqual(TEXT("a slow answer is said"), Fixture.Footer(), FString(TEXT("The game hasn't answered yet.")));
	// Once published the bridge may still apply it, so it is never given up while the bridge is there.
	TestTrue(TEXT("and the move stays in flight"), Fixture.Domain->IsBusy());
	Fixture.Answer();
	Fixture.Tick();
	TestFalse(TEXT("until the bridge answers it"), Fixture.Domain->IsBusy());
	return true;
}

// A game's end is said once per ending, in retail's words, on the status line over the board it ended on; a new game
// takes it away, and a later game left with no new ending never says the old one again. While the window is hidden
// (a resign hides retail's) it is said centre-screen, once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMiniGameOutcomeOnceTest,
	"Mattekar.UI.MiniGame.OutcomeOncePerEnding",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMiniGameOutcomeOnceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMiniGameTests;
	FMiniGameFixture Fixture;
	Fixture.StartGame(0);
	MovePiece(Fixture.Session.Board, 4, 1, 4, 3);
	Fixture.Publish();
	Fixture.EndGame(AC_MINIGAME_OUTCOME_WON);
	TestEqual(TEXT("a win"), Fixture.Turn(), FString(TEXT("You are victorious!")));
	TestEqual(TEXT("its board stays"), Fixture.Domain->GetSquare(Square(4, 3)), static_cast<uint8>(AC_MINIGAME_PIECE_PAWN));
	FMemory::Memzero(Fixture.Session.Board, sizeof(Fixture.Session.Board));
	Fixture.Publish();
	TestEqual(TEXT("even should the published board empty"), Fixture.Domain->GetSquare(Square(4, 3)),
		static_cast<uint8>(AC_MINIGAME_PIECE_PAWN));
	TestFalse(TEXT("Resign and the stalemate offer are off"), Fixture.Window->GetResignButton()->GetIsEnabled() ||
		Fixture.Window->GetStalemateButton()->GetIsEnabled());
	TestEqual(TEXT("nothing centre-screen while the window says it"), Fixture.LineCount(), 0);

	Fixture.StartGame(0, AC_MINIGAME_STATE_WAITING_TO_START);
	TestEqual(TEXT("a new game takes it away"), Fixture.Turn(), FString(TEXT("Waiting for an opponent...")));
	Fixture.Session.bInGame = false;
	Fixture.Session.GameId = 0u;
	Fixture.Session.State = AC_MINIGAME_STATE_NOT_PLAYING;
	Fixture.Publish();
	TestEqual(TEXT("left with no new ending, the old one is not said again"), Fixture.Turn(),
		FString(TEXT("No game is in progress.")));

	Fixture.StartGame(0);
	Fixture.EndGame(AC_MINIGAME_OUTCOME_LOST);
	TestEqual(TEXT("a loss"), Fixture.Turn(), FString(TEXT("You have been defeated!")));
	Fixture.StartGame(0);
	Fixture.EndGame(AC_MINIGAME_OUTCOME_STALEMATE);
	TestEqual(TEXT("a stalemate"), Fixture.Turn(), FString(TEXT("The game has ended in a stalemate.")));

	Fixture.StartGame(0);
	Fixture.Session.bShown = false;
	Fixture.EndGame(AC_MINIGAME_OUTCOME_RESIGNED);
	TestEqual(TEXT("a resign hides retail's window, so it is said centre-screen"), Fixture.LineCount(), 1);
	Fixture.Publish();
	TestEqual(TEXT("once"), Fixture.LineCount(), 1);

	// #5793: a refused join is said by the client already (in chat), so not again centre-screen.
	Fixture.Session.bShown = false;
	Fixture.EndGame(AC_MINIGAME_OUTCOME_JOIN_REFUSED);
	TestEqual(TEXT("a refused join adds nothing centre-screen"), Fixture.LineCount(), 1);
	return true;
}

// Resign asks retail's question first; No (or Escape) sends nothing, Yes sends RESIGN.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMiniGameResignAsksTest,
	"Mattekar.UI.MiniGame.ResignAsksFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMiniGameResignAsksTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMiniGameTests;
	FMiniGameFixture Fixture;
	Fixture.Publish();
	Fixture.Session.bShown = true;
	Fixture.Publish();
	TestFalse(TEXT("off while no game"), Fixture.Window->GetResignButton()->GetIsEnabled());

	Fixture.StartGame(0, AC_MINIGAME_STATE_OPPONENT_TURN);
	UAcUiConfirmation* Prompt = Fixture.Window->GetResignPrompt();
	Fixture.Click(TEXT("MiniGameResign"));
	TestTrue(TEXT("Resign asks first"), Prompt->IsPending() && Fixture.Sent.IsEmpty());
	TestEqual(TEXT("retail's question"), Prompt->GetQuestion().ToString(), FString(TEXT(
		"If a game is in progress, resigning will be recorded as your loss. Are you sure you want to resign?")));
	Fixture.PressEscape();
	TestTrue(TEXT("Escape answers no first, the window stays"), !Prompt->IsPending() && Fixture.IsShown());
	TestTrue(TEXT("and sends nothing"), Fixture.Sent.IsEmpty());

	Fixture.Click(TEXT("MiniGameResign"));
	Fixture.Click(TEXT("MiniGameResignPrompt/Cancel"));
	TestTrue(TEXT("No sends nothing"), !Prompt->IsPending() && Fixture.Sent.IsEmpty());
	Fixture.Click(TEXT("MiniGameResign"));
	Fixture.Click(TEXT("MiniGameResignPrompt/Confirm"));
	TestEqual(TEXT("Yes sends RESIGN"), Fixture.LastOperation(), static_cast<uint32>(AC_MINIGAME_OP_RESIGN));
	TestEqual(TEXT("for this game"), Fixture.Sent.Last().GameGeneration, Fixture.Session.GameGeneration);
	return true;
}

// The stalemate button offers one and, once offered, takes the offer back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMiniGameStalemateTest,
	"Mattekar.UI.MiniGame.StalemateOfferAndWithdraw",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMiniGameStalemateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMiniGameTests;
	FMiniGameFixture Fixture;
	Fixture.StartGame(0);
	Fixture.Click(TEXT("MiniGameStalemate"));
	TestTrue(TEXT("an offer"), Fixture.LastOperation() == AC_MINIGAME_OP_STALEMATE && Fixture.Sent.Last().Request.Stalemate == 1u);
	Fixture.Answer();
	Fixture.Session.bStalemateOffered = true;
	Fixture.Publish();
	TestEqual(TEXT("then it reads as taking it back"), Fixture.Window->GetStalemateButton()->GetLabel().ToString(),
		FString(TEXT("Withdraw stalemate offer")));
	Fixture.Click(TEXT("MiniGameStalemate"));
	TestTrue(TEXT("a withdrawal"), Fixture.LastOperation() == AC_MINIGAME_OP_STALEMATE && Fixture.Sent.Last().Request.Stalemate == 0u);
	return true;
}

// The window's close (the frame's, Escape, the window hook ac_ui uses) sends CLOSE and hides it at once: the game goes
// on, and using the board again shows it. A close retail never carries out brings it back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMiniGameCloseTest,
	"Mattekar.UI.MiniGame.CloseSendsClose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMiniGameCloseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMiniGameTests;
	FMiniGameFixture Fixture;
	FAcUiControlOutcome Outcome;
	TestFalse(TEXT("with no window the close hook declines"), Fixture.WindowManager->RunWindowHook(
		TEXT("MiniGame"), EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));
	const auto RetailHides = [&Fixture]()
	{
		Fixture.Answer();
		Fixture.Session.bShown = false;
		Fixture.Publish();
	};
	const auto UseBoardAgain = [&Fixture]()
	{
		Fixture.Session.bShown = true;
		Fixture.Publish();
	};

	Fixture.StartGame(0);
	if (const UAcUiWindowFrame* Frame = Fixture.Window->GetWindowFrame(); Frame && Frame->GetCloseButton())
	{
		Frame->GetCloseButton()->OnClicked.Broadcast();
	}
	TestEqual(TEXT("the frame's close sends CLOSE"), Fixture.LastOperation(), static_cast<uint32>(AC_MINIGAME_OP_CLOSE));
	TestFalse(TEXT("and hides the window at once"), Fixture.IsShown());
	RetailHides();
	TestFalse(TEXT("retail's window hid"), Fixture.IsShown());
	TestTrue(TEXT("the game goes on"), Fixture.Domain->IsInGame());
	UseBoardAgain();
	TestTrue(TEXT("using the board again shows it"), Fixture.IsShown());

	TestEqual(TEXT("Escape closes it"), Fixture.PressEscape(), FString(TEXT("MiniGame (close)")));
	TestTrue(TEXT("the same way"), !Fixture.IsShown() && Fixture.LastOperation() == AC_MINIGAME_OP_CLOSE);
	RetailHides();
	UseBoardAgain();

	TestTrue(TEXT("the window hook (ac_ui) closes it"), Fixture.WindowManager->RunWindowHook(TEXT("MiniGame"),
		EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));
	TestEqual(TEXT("through the domain"), Outcome.Via, FString(TEXT("UAcMiniGameDomain::Close")));
	TestFalse(TEXT("hidden"), Fixture.IsShown());

	// Retail's window never hides: the window comes back to say so.
	Fixture.Answer();
	Fixture.Tick(6.0f);
	TestTrue(TEXT("a close retail never carries out brings it back"), Fixture.IsShown());
	TestEqual(TEXT("saying so"), Fixture.Footer(), FString(TEXT("The board didn't close. Try again.")));
	return true;
}

// Requests carry the game they were asked for; one still waiting for a busy bridge when a new game starts is never
// sent to it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMiniGameIndicatorToggleTest,
	"Mattekar.UI.MiniGame.IndicatorReopensActiveGame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMiniGameIndicatorToggleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AcMiniGameTests::FMiniGameFixture Fixture;
	Fixture.Publish();
	Fixture.Domain->ToggleGameCenter();
	Fixture.Tick();
	TestFalse(TEXT("The inactive indicator cannot open an idle game"), Fixture.IsShown());
	Fixture.StartGame();
	Fixture.Domain->ToggleGameCenter();
	TestFalse(TEXT("The active page toggles closed"), Fixture.Domain->IsWindowShown());
	Fixture.Answer();
	Fixture.Session.bShown = false;
	Fixture.Publish();
	const int32 SentBefore = Fixture.Sent.Num();
	Fixture.Domain->ToggleGameCenter();
	Fixture.Tick();
	TestTrue(TEXT("The same active game reopens"), Fixture.IsShown() && Fixture.Domain->IsInGame());
	TestTrue(TEXT("Its board and move eligibility remain authoritative"), Fixture.Domain->CanMove());
	TestEqual(TEXT("Reopening sends no join or game mutation"), Fixture.Sent.Num(), SentBefore);
	Fixture.Domain->ToggleGameCenter();
	Fixture.Tick();
	TestFalse(TEXT("A locally reopened page toggles closed"), Fixture.IsShown());
	Fixture.Domain->ToggleGameCenter();
	Fixture.EndGame(AC_MINIGAME_OUTCOME_WON);
	TestFalse(TEXT("The reopen does not survive the game's end"), Fixture.Domain->IsWindowShown());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMiniGameStaleRequestTest,
	"Mattekar.UI.MiniGame.StaleRequestNotSent",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMiniGameStaleRequestTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMiniGameTests;
	FMiniGameFixture Fixture;
	Fixture.StartGame(0);
	Fixture.bBridgeFree = false;
	Fixture.Click(TEXT("MiniGameStalemate"));
	TestTrue(TEXT("waiting for the bridge"), Fixture.Sent.IsEmpty() && Fixture.Domain->IsBusy());
	Fixture.StartGame(0);
	Fixture.bBridgeFree = true;
	Fixture.Tick();
	TestTrue(TEXT("a new game drops what was asked for the last one"), Fixture.Sent.IsEmpty() && !Fixture.Domain->IsBusy());

	Fixture.ClickSquare(4, 1);
	Fixture.ClickSquare(4, 3);
	TestTrue(TEXT("this game's move goes for this game"), Fixture.Sent.Num() == 1 &&
		Fixture.Sent[0].GameGeneration == Fixture.Session.GameGeneration);
	return true;
}

// The last move shows: the squares it changed (its from and to) are washed apart from the rest; a new game clears it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMiniGameLastMoveTest,
	"Mattekar.UI.MiniGame.LastMoveShown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMiniGameLastMoveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMiniGameTests;
	FMiniGameFixture Fixture;
	Fixture.StartGame(0, AC_MINIGAME_STATE_OPPONENT_TURN);
	TestFalse(TEXT("a new game shows no last move"), Fixture.Domain->IsLastMoveSquare(Square(4, 1)));
	MovePiece(Fixture.Session.Board, 6, 7, 5, 5);
	Fixture.Session.State = AC_MINIGAME_STATE_MY_TURN;
	Fixture.Publish();
	TestTrue(TEXT("their g8-f6: from and to"), Fixture.Domain->IsLastMoveSquare(Square(6, 7)) &&
		Fixture.Domain->IsLastMoveSquare(Square(5, 5)));
	TestFalse(TEXT("nothing else"), Fixture.Domain->IsLastMoveSquare(Square(4, 1)) ||
		Fixture.Domain->IsLastMoveSquare(Square(3, 6)));
	// The washed squares read clearly apart from their own kind on both colours (a wash toward horn barely showed on
	// the vellum): g8 (6,7) is light like h7 (7,6); f6 (5,5) is dark like f8 (5,7). Compared in sRGB, as seen.
	const auto Ground = [&Fixture](int32 X, int32 Y) { return Fixture.Window->GetSquare(X, Y)->GetArt().BackdropColor; };
	TestTrue(TEXT("the washed light square reads apart"), ReadsApart(Ground(6, 7), Ground(7, 6)));
	TestTrue(TEXT("the washed dark square reads apart"), ReadsApart(Ground(5, 5), Ground(5, 7)));
	Fixture.StartGame(0);
	TestFalse(TEXT("a new game clears it"), Fixture.Domain->IsLastMoveSquare(Square(5, 5)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceMiniGameTest,
	"Mattekar.UI.Kit.Conformance.MiniGame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceMiniGameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMiniGameTests;
	FMiniGameFixture Fixture;
	TSet<FString> Walked;
	const auto Report = [this, &Fixture, &Walked](const FString& When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Fixture.Window, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: Chess %s: %s"), *When, *Finding.Widget, *Finding.Rule.ToString()));
		}
		TestEqual(FString::Printf(TEXT("%s: the Chess window has no conformance finding"), *When), Findings.Num(), 0);
		AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Fixture.Window->WidgetTree,
			[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	};
	Fixture.StartGame(0);
	Report(TEXT("my turn"));
	Fixture.Click(TEXT("MiniGameResign"));
	Report(TEXT("asking to resign"));
	for (const TCHAR* Expected : {TEXT("MiniGameSquareA1"), TEXT("MiniGameSquareH8"), TEXT("MiniGameStalemate"),
		TEXT("MiniGameResign"), TEXT("MiniGameResignPrompt/Confirm"), TEXT("WindowClose")})
	{
		TestTrue(FString::Printf(TEXT("the conformance walk reaches %s"), Expected), Walked.Contains(Expected));
	}
	return true;
}

// The window's words read clean on a turn, after a refusal, asking to resign and after a game: no developer text, ids,
// jargon or shouted capitals.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMiniGameTextCheckCleanTest,
	"Mattekar.UI.MiniGame.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMiniGameTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMiniGameTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FMiniGameFixture Fixture;
	const auto Check = [this, &Fixture](const TCHAR* When)
	{
		Fixture.Paint();
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Fixture.Window->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		for (const FAcUiTextRun& Run : Runs)
		{
			for (const FAcUiTextFinding& Finding : Run.Findings)
			{
				AddError(FString::Printf(TEXT("%s: '%s' is flagged %s ('%s')"), When, *Run.Text,
					*Finding.Rule.ToString(), *Finding.Match));
			}
		}
		TestTrue(FString::Printf(TEXT("%s: the check read the window (%d runs)"), When, Runs.Num()), Runs.Num() >= 3);
	};
	Fixture.StartGame(0);
	Fixture.Session.bCheck = true;
	Fixture.Publish();
	Check(TEXT("my turn, in check"));
	Fixture.ClickSquare(4, 1);
	Fixture.ClickSquare(4, 4);
	Fixture.Answer(AC_MINIGAME_RESULT_REFUSED, AC_MINIGAME_REFUSAL_ILLEGAL_MOVE, -101);
	Check(TEXT("a refused move"));
	Fixture.Click(TEXT("MiniGameResign"));
	Check(TEXT("asking to resign"));
	Fixture.EndGame(AC_MINIGAME_OUTCOME_WON);
	Check(TEXT("won"));
	return true;
}

// The window opens at its registry size and its grip stops at the registry minimum.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMiniGameResizableAtRegistryMinimumTest,
	"Mattekar.UI.MiniGame.ResizableAtRegistryMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMiniGameResizableAtRegistryMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcMiniGameTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("MiniGame"));
	if (!TestNotNull(TEXT("the Chess window has a registry row"), Descriptor))
	{
		return false;
	}
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted resize checks are skipped"));
		return true;
	}
	FMiniGameFixture Fixture;
	Fixture.StartGame(0);
	Fixture.Paint();
	FAcHudPanelResizeFacts Facts;
	TSharedPtr<SWidget> Target;
	if (!TestTrue(TEXT("its frame shows a grip"), Fixture.Window->FindLayoutResizePoint(Facts, Target)))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("a resize stops at the registry minimum (%s)"), *Facts.MinimumSize.ToString()),
		Facts.MinimumSize.Equals(Descriptor->MinSize, 0.5));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
