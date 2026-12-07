#include "AcRetailMiniGameDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcUiCanvas.h"
#include "AcCore/AcUiDialog.h"
#include "AcMiniGameDomain.h"
#include "AcMiniGameRetailLayout.h"
#include "AcNotificationsDomain.h"
#include "AcOriginalViewRetailArt.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "Misc/AutomationTest.h"

// #5403: retail's Game Center page on Original View's retail UI host (re/wire/ui-minigame.md): the board as retail's
// redraw lays it out for each seat, the click-click selection rules and the buttons, driven through the mini-game
// domain with no bridge (requests go to a recorder), and the page as the player's DATs build it.

namespace AcRetailMiniGameTests
{
	constexpr uint32 Epoch = 4u;

	inline int32 Square(int32 X, int32 Y) { return X * 8 + Y; }

	/** Retail's piece art, [team * 6 + kind - 1], as GameBoardGrid loads it. */
	constexpr uint32 PieceIcons[AC_MINIGAME_PIECE_ICONS] = {0x06004CFDu, 0x06004D00u, 0x06004CFFu, 0x06004CFEu,
		0x06004D01u, 0x06004D02u, 0x06004D03u, 0x06004D06u, 0x06004D05u, 0x06004D04u, 0x06004D07u, 0x06004D08u};

	/** The page as the domain sets it: each element's last visibility and state, and the board list's rows. */
	class FPageWindow final : public IAcOriginalViewRetailWindow
	{
	public:
		void SetMeterValue(uint32 ElementId, float Value) override {}
		void SetText(uint32 ElementId, const FString& Text) override {}
		void SetState(uint32 ElementId, uint32 State) override { States.Add(ElementId, State); }
		void SetVisible(uint32 ElementId, bool bVisible) override { Visible.Add(ElementId, bVisible); }
		void SetLayoutList(uint32 ListElementId, uint32 EntryLayoutId, const TArray<FAcRetailListRow>& InRows,
			int32 Selected) override
		{
			if (ListElementId == AcMiniGameRetail::PieceList && EntryLayoutId == AcMiniGameRetail::LayoutId)
			{
				Rows = InRows;
			}
		}
		const FSlateBrush& GetBrush() override { return Brush; }

		/** The field ElementId of cell Cell, or null. */
		const FAcRetailListField* FindField(int32 Cell, uint32 ElementId) const
		{
			return Rows.IsValidIndex(Cell) ? Rows[Cell].Fields.FindByPredicate(
				[ElementId](const FAcRetailListField& Field) { return Field.ElementId == ElementId; }) : nullptr;
		}
		/** The icon a cell shows; 0 for none. */
		uint32 IconAt(int32 Cell) const
		{
			const FAcRetailListField* Field = FindField(Cell, AcMiniGameRetail::PieceTemplate);
			return Field && Field->SurfaceId ? *Field->SurfaceId : 0u;
		}
		/** The cells whose selection frame shows. */
		TArray<int32> FramedCells() const
		{
			TArray<int32> Cells;
			for (int32 Cell = 0; Cell < Rows.Num(); ++Cell)
			{
				const FAcRetailListField* Field = FindField(Cell, AcMiniGameRetail::SelectedFrame);
				if (Field && Field->bVisible.Get(true))
				{
					Cells.Add(Cell);
				}
			}
			return Cells;
		}

		TMap<uint32, uint32> States;
		TMap<uint32, bool> Visible;
		TArray<FAcRetailListRow> Rows;

	private:
		FSlateBrush Brush;
	};
}

/** The mini-game domain with a request recorder, retail's page domain over it, and a session to publish. */
struct FAcRetailMiniGamePageFixture
{
	UAcMiniGameDomain* MiniGame = NewObject<UAcMiniGameDomain>();
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>();
	UAcRetailMiniGameDomain* Page = NewObject<UAcRetailMiniGameDomain>();
	TSharedRef<AcRetailMiniGameTests::FPageWindow> Window = MakeShared<AcRetailMiniGameTests::FPageWindow>();
	TArray<FAcMiniGameRequest> Sent;
	uint32 NextSeq = 10u;
	TArray<uint32> Seqs;
	FAcMiniGameSessionState Session;

	/** Using the board seated on Team: the page shows at the starting position, State says whose move it is. */
	void StartGame(int32 Team, uint32 State = AC_MINIGAME_STATE_MY_TURN)
	{
		Session.bValid = true;
		Session.BridgeEpoch = AcRetailMiniGameTests::Epoch;
		Session.bShown = true;
		Session.bInGame = true;
		Session.GameId = 0x77C66000u;
		Session.State = State;
		Session.Team = Team;
		++Session.GameGeneration;
		FMemory::Memcpy(Session.PieceIcons, AcRetailMiniGameTests::PieceIcons, sizeof(Session.PieceIcons));
		FMemory::Memzero(Session.Board, sizeof(Session.Board));
		const uint8 BackRank[8] = {AC_MINIGAME_PIECE_ROOK, AC_MINIGAME_PIECE_KNIGHT, AC_MINIGAME_PIECE_BISHOP,
			AC_MINIGAME_PIECE_QUEEN, AC_MINIGAME_PIECE_KING, AC_MINIGAME_PIECE_BISHOP, AC_MINIGAME_PIECE_KNIGHT,
			AC_MINIGAME_PIECE_ROOK};
		for (int32 X = 0; X < 8; ++X)
		{
			Session.Board[AcRetailMiniGameTests::Square(X, 0)] = BackRank[X];
			Session.Board[AcRetailMiniGameTests::Square(X, 1)] = AC_MINIGAME_PIECE_PAWN;
			Session.Board[AcRetailMiniGameTests::Square(X, 6)] = AC_MINIGAME_PIECE_PAWN | AC_MINIGAME_PIECE_TEAM_ONE;
			Session.Board[AcRetailMiniGameTests::Square(X, 7)] = BackRank[X] | AC_MINIGAME_PIECE_TEAM_ONE;
		}
		Publish();
	}

	FAcRetailMiniGamePageFixture()
	{
		MiniGame->ConnectForTesting(nullptr, Notifications,
			[this](uint32 BridgeEpoch, uint32 Generation, const FAcMiniGameRequest& Request, uint32& OutSeq)
			{
				OutSeq = ++NextSeq;
				Sent.Add(Request);
				Seqs.Add(OutSeq);
				return true;
			});
		Page->MiniGame = MiniGame;
		Page->Notifications = Notifications;
		Page->Window = Window;
		Page->ShowPage();
	}

	/** The session as the bridge publishes it this frame, then the page's redraw. */
	void Publish()
	{
		MiniGame->ApplyForTesting(&Session, true);
		Page->Refresh();
	}

	/** The bridge took the newest request with Result (and Refusal and the client's move code). */
	void Answer(uint32 Result = AC_MINIGAME_RESULT_SENT, uint32 Refusal = AC_MINIGAME_REFUSAL_NONE, int32 MoveCode = 0)
	{
		Session.LastRequestSeq = Seqs.Last();
		Session.LastResult = Result;
		Session.LastRefusal = Refusal;
		Session.LastMoveCode = MoveCode;
		Publish();
	}

	/** A press on the cell that shows the square (X, Y) for the seat the page faces, then the next redraw. */
	void PressSquare(int32 X, int32 Y)
	{
		Page->PressCell(AcMiniGameRetail::CellForSquare(AcRetailMiniGameTests::Square(X, Y), MiniGame->GetViewTeam()));
		Page->Refresh();
	}

	/** A click on one of the page's buttons. */
	void Click(uint32 ElementId) { Page->HandleButton(ElementId); }
	/** Resign's question is up, and the player's answer to it. */
	bool IsResignAsked() const { return Page->bResignAsked; }
	void AnswerResign(uint32 Button) { Page->AnswerResignQuestion(Button); }
	/** Draws the page on Real, a window the player's DATs built. */
	void UseWindow(const TSharedPtr<IAcOriginalViewRetailWindow>& Real)
	{
		Page->Window = Real;
		Page->ShowPage();
	}

	void Move(int32 FromX, int32 FromY, int32 ToX, int32 ToY)
	{
		Session.Board[AcRetailMiniGameTests::Square(ToX, ToY)] = Session.Board[AcRetailMiniGameTests::Square(FromX, FromY)];
		Session.Board[AcRetailMiniGameTests::Square(FromX, FromY)] = AC_MINIGAME_PIECE_EMPTY;
	}

	int32 CellOf(int32 X, int32 Y) const
	{
		return AcMiniGameRetail::CellForSquare(AcRetailMiniGameTests::Square(X, Y), MiniGame->GetViewTeam());
	}

	FString LastLine() const
	{
		const TArray<FAcNotificationLine>& Lines = Notifications->GetStack().GetLines();
		return Lines.IsEmpty() ? FString() : Lines.Last().Text.ToString();
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailMiniGamePageTest,
	"Mattekar.UI.OriginalView.RetailUiHost.MiniGame.Board",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailMiniGamePageTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcRetailMiniGameTests;
	namespace Retail = AcMiniGameRetail;
	TestTrue(TEXT("The Chess window is retail's Game Center page on the host"),
		UAcRetailUiDomain::HostsPanel(TEXT("MiniGame")));

	// The redraw's cells: white sees rank 8 on top and file a on the left; any other seat (black, or none yet) sees the
	// board turned 180 degrees.
	TestEqual(TEXT("White: a1 bottom left"), Retail::CellForSquare(Square(0, 0), 0), 56);
	TestEqual(TEXT("White: h8 top right"), Retail::CellForSquare(Square(7, 7), 0), 7);
	TestEqual(TEXT("White: e2"), Retail::CellForSquare(Square(4, 1), 0), 52);
	TestEqual(TEXT("Black: a1 top right"), Retail::CellForSquare(Square(0, 0), 1), 7);
	TestEqual(TEXT("Black: h8 bottom left"), Retail::CellForSquare(Square(7, 7), 1), 56);
	TestEqual(TEXT("No seat turns it as black's"), Retail::CellForSquare(Square(4, 1), -1),
		Retail::CellForSquare(Square(4, 1), 1));
	bool bRoundTrips = true;
	for (const int32 Team : {0, 1, -1})
	{
		for (int32 Index = 0; Index < Retail::Cells; ++Index)
		{
			bRoundTrips &= Retail::SquareForCell(Retail::CellForSquare(Index, Team), Team) == Index;
		}
	}
	TestTrue(TEXT("Every cell maps back to its square, for each seat"), bRoundTrips);
	TestEqual(TEXT("Off the list"), Retail::SquareForCell(64, 0), static_cast<int32>(INDEX_NONE));

	FAcRetailMiniGamePageFixture Fixture;
	// PostInit: Pass hidden, Resign and Stalemate in their normal state.
	TestTrue(TEXT("The page shows"), Fixture.Window->Visible.FindRef(Retail::RootKey));
	TestTrue(TEXT("Pass is hidden"), Fixture.Window->Visible.Contains(Retail::PassButton) &&
		!Fixture.Window->Visible.FindRef(Retail::PassButton));
	TestTrue(TEXT("Resign and Stalemate in state 1"),
		Fixture.Window->States.FindRef(Retail::ResignButton) == Retail::ButtonNormalState &&
		Fixture.Window->States.FindRef(Retail::StalemateButton) == Retail::ButtonNormalState);

	// White seated: each cell its square's piece icon from the session's art, the empty cells blank.
	Fixture.StartGame(0);
	if (!TestEqual(TEXT("64 cells"), Fixture.Window->Rows.Num(), Retail::Cells))
	{
		return false;
	}
	TestTrue(TEXT("Every cell is the piece template"), Fixture.Window->Rows.FindByPredicate(
		[](const FAcRetailListRow& Row) { return Row.TemplateKey != Retail::PieceTemplate; }) == nullptr);
	TestEqual(TEXT("White's a1 rook bottom left"), Fixture.Window->IconAt(56), PieceIcons[1]);
	TestEqual(TEXT("White's e1 king"), Fixture.Window->IconAt(60), PieceIcons[5]);
	TestEqual(TEXT("White's c1 bishop"), Fixture.Window->IconAt(58), PieceIcons[3]);
	TestEqual(TEXT("Black's a8 rook top left"), Fixture.Window->IconAt(0), PieceIcons[7]);
	TestEqual(TEXT("Black's d8 queen"), Fixture.Window->IconAt(3), PieceIcons[10]);
	TestEqual(TEXT("An empty cell draws nothing"), Fixture.Window->IconAt(27), 0u);
	TestTrue(TEXT("and no frame shows yet"), Fixture.Window->FramedCells().IsEmpty());

	// Black seated: the board turned.
	Fixture.StartGame(1);
	TestEqual(TEXT("Black sees white's h1 rook top left"), Fixture.Window->IconAt(0), PieceIcons[1]);
	TestEqual(TEXT("and its own a8 rook bottom right"), Fixture.Window->IconAt(63), PieceIcons[7]);
	TestEqual(TEXT("its own e8 king at the bottom, fourth from the left"), Fixture.Window->IconAt(59), PieceIcons[11]);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailMiniGameMovesTest,
	"Mattekar.UI.OriginalView.RetailUiHost.MiniGame.SelectAndMove",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailMiniGameMovesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcRetailMiniGameTests;
	FAcRetailMiniGamePageFixture Fixture;
	const auto Framed = [&Fixture]() { return Fixture.Window->FramedCells(); };

	// Nothing moves off the player's turn.
	Fixture.StartGame(0, AC_MINIGAME_STATE_OPPONENT_TURN);
	Fixture.PressSquare(4, 1);
	TestTrue(TEXT("Off your turn a press selects nothing"), Framed().IsEmpty());

	Fixture.Session.State = AC_MINIGAME_STATE_MY_TURN;
	Fixture.Publish();
	Fixture.PressSquare(4, 6);
	TestTrue(TEXT("Their piece is not selected"), Framed().IsEmpty());
	Fixture.PressSquare(4, 3);
	TestTrue(TEXT("Nor an empty square"), Framed().IsEmpty());
	Fixture.PressSquare(4, 1);
	TestTrue(TEXT("Your e2 pawn is: its cell framed alone"), Framed() == TArray<int32>{Fixture.CellOf(4, 1)});
	Fixture.PressSquare(4, 1);
	TestTrue(TEXT("The selected square again lets go"), Framed().IsEmpty());
	TestTrue(TEXT("and nothing was sent"), Fixture.Sent.IsEmpty());

	// Another of your pieces does not take the selection: retail tries the move, which its rules refuse.
	Fixture.PressSquare(4, 1);
	Fixture.PressSquare(3, 1);
	if (!TestEqual(TEXT("A press on d2 tries e2-d2"), Fixture.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("as a move"), Fixture.Sent[0].Operation == AC_MINIGAME_OP_MOVE && Fixture.Sent[0].FromX == 4u &&
		Fixture.Sent[0].FromY == 1u && Fixture.Sent[0].ToX == 3u && Fixture.Sent[0].ToY == 1u);
	Fixture.Answer(AC_MINIGAME_RESULT_REFUSED, AC_MINIGAME_REFUSAL_ILLEGAL_MOVE, -105);
	TestTrue(TEXT("The refusal lets go"), Framed().IsEmpty());

	// A legal move: the frame follows the piece to e4 while the server weighs it, and goes once it agrees.
	Fixture.PressSquare(4, 1);
	Fixture.PressSquare(4, 3);
	TestEqual(TEXT("e2-e4 sent"), Fixture.Sent.Num(), 2);
	TestTrue(TEXT("Until the client moves it the frame stays on the pawn"),
		Framed() == TArray<int32>{Fixture.CellOf(4, 1)});
	Fixture.PressSquare(3, 1);
	TestEqual(TEXT("A press while the move is on its way does nothing"), Fixture.Sent.Num(), 2);
	Fixture.Move(4, 1, 4, 3);
	Fixture.Session.State = AC_MINIGAME_STATE_MOVING;
	Fixture.Answer();
	TestTrue(TEXT("The frame follows the pawn to e4"), Framed() == TArray<int32>{Fixture.CellOf(4, 3)});
	TestEqual(TEXT("which shows there"), Fixture.Window->IconAt(Fixture.CellOf(4, 3)), PieceIcons[0]);
	Fixture.Session.State = AC_MINIGAME_STATE_OPPONENT_TURN;
	Fixture.Publish();
	TestTrue(TEXT("The server took it: the frame goes"), Framed().IsEmpty());

	// A move the server refuses: the pieces go back and the selection stays on the emptied square, unframed (retail
	// hides an empty cell). The next press elsewhere tries to move nothing, says so and lets go.
	Fixture.Move(3, 6, 3, 4);
	Fixture.Session.State = AC_MINIGAME_STATE_MY_TURN;
	Fixture.Publish();
	Fixture.PressSquare(3, 1);
	Fixture.PressSquare(3, 3);
	Fixture.Move(3, 1, 3, 3);
	Fixture.Session.State = AC_MINIGAME_STATE_MOVING;
	Fixture.Answer();
	TestTrue(TEXT("d2-d4 on its way, framed"), Framed() == TArray<int32>{Fixture.CellOf(3, 3)});
	Fixture.Move(3, 3, 3, 1);
	Fixture.Session.State = AC_MINIGAME_STATE_MY_TURN;
	Fixture.Publish();
	TestTrue(TEXT("Refused by the server: the pawn back, no frame on the empty square"), Framed().IsEmpty() &&
		Fixture.Window->IconAt(Fixture.CellOf(3, 1)) == PieceIcons[0]);
	const int32 SentBefore = Fixture.Sent.Num();
	Fixture.PressSquare(3, 1);
	TestEqual(TEXT("The press after tries to move nothing: nothing sent"), Fixture.Sent.Num(), SentBefore);
	TestEqual(TEXT("retail's reason said"), Fixture.LastLine(), FString(TEXT("You tried to move an empty square")));
	Fixture.PressSquare(3, 1);
	TestTrue(TEXT("and the next press selects afresh"), Framed() == TArray<int32>{Fixture.CellOf(3, 1)});

	// The game's end lets go and the board stays up.
	Fixture.Session.bInGame = false;
	Fixture.Session.State = AC_MINIGAME_STATE_NOT_PLAYING;
	Fixture.Session.Outcome = AC_MINIGAME_OUTCOME_LOST;
	++Fixture.Session.OutcomeGeneration;
	Fixture.Publish();
	TestTrue(TEXT("The game's end lets go"), Framed().IsEmpty());
	TestEqual(TEXT("and the final position stays up"), Fixture.Window->IconAt(Fixture.CellOf(4, 3)), PieceIcons[0]);

	// A new game that opens on the player's turn starts with nothing selected: a selection from the game before does
	// not carry into it, so a press there does not try a move from the old square.
	Fixture.StartGame(0);
	Fixture.PressSquare(4, 1);
	TestTrue(TEXT("Selected in this game"), Framed() == TArray<int32>{Fixture.CellOf(4, 1)});
	Fixture.StartGame(0);
	TestTrue(TEXT("A new game, still your turn: nothing selected"), Framed().IsEmpty());
	const int32 SentBeforeNewGame = Fixture.Sent.Num();
	Fixture.PressSquare(4, 3);
	TestEqual(TEXT("and a press on an empty square tries no move"), Fixture.Sent.Num(), SentBeforeNewGame);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailMiniGameButtonsTest,
	"Mattekar.UI.OriginalView.RetailUiHost.MiniGame.Buttons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailMiniGameButtonsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcRetailMiniGameTests;
	namespace Retail = AcMiniGameRetail;
	FAcRetailMiniGamePageFixture Fixture;
	Fixture.StartGame(0);
	const auto LastOperation = [&Fixture]() { return Fixture.Sent.IsEmpty() ? 0u : Fixture.Sent.Last().Operation; };

	// Stalemate offers, then (offered) takes the offer back.
	Fixture.Click(Retail::StalemateButton);
	TestTrue(TEXT("Stalemate offers one"),
		LastOperation() == AC_MINIGAME_OP_STALEMATE && Fixture.Sent.Last().Stalemate == 1u);
	Fixture.Session.bStalemateOffered = true;
	Fixture.Answer();
	Fixture.Click(Retail::StalemateButton);
	TestTrue(TEXT("and again takes it back"), Fixture.Sent.Num() == 2 && Fixture.Sent.Last().Stalemate == 0u);
	Fixture.Answer();

	// Resign asks retail's question first: No sends nothing, Yes resigns.
	Fixture.Click(Retail::ResignButton);
	TestTrue(TEXT("Resign asks"), Fixture.IsResignAsked());
	TestEqual(TEXT("and sends nothing yet"), Fixture.Sent.Num(), 2);
	Fixture.AnswerResign(AcCore::UiDialogNo);
	TestFalse(TEXT("No puts the question away"), Fixture.IsResignAsked());
	TestEqual(TEXT("and resigns nothing"), Fixture.Sent.Num(), 2);
	Fixture.Click(Retail::ResignButton);
	Fixture.AnswerResign(AcCore::UiDialogYes);
	TestEqual(TEXT("Yes resigns"), LastOperation(), static_cast<uint32>(AC_MINIGAME_OP_RESIGN));
	Fixture.Answer();

	// A question left open when its game ends and another begins is put away, and its Yes resigns nothing.
	Fixture.StartGame(0);
	Fixture.Click(Retail::ResignButton);
	TestTrue(TEXT("Resign asks in this game"), Fixture.IsResignAsked());
	Fixture.Session.bInGame = false;
	Fixture.Session.State = AC_MINIGAME_STATE_NOT_PLAYING;
	Fixture.Publish();
	Fixture.StartGame(0);
	TestFalse(TEXT("A new game puts the old question away"), Fixture.IsResignAsked());
	const int32 SentBeforeStaleYes = Fixture.Sent.Num();
	Fixture.AnswerResign(AcCore::UiDialogYes);
	TestEqual(TEXT("and its Yes resigns nothing"), Fixture.Sent.Num(), SentBeforeStaleYes);

	// After the game: the board stays up, and Stalemate says there is no game.
	Fixture.Session.bInGame = false;
	Fixture.Session.State = AC_MINIGAME_STATE_NOT_PLAYING;
	Fixture.Publish();
	const int32 SentBefore = Fixture.Sent.Num();
	Fixture.Click(Retail::StalemateButton);
	TestEqual(TEXT("Stalemate with no game sends nothing"), Fixture.Sent.Num(), SentBefore);
	TestEqual(TEXT("and says so"), Fixture.LastLine(), FString(TEXT("You are not currently playing a game.")));

	// The close button hides the page (the game's window); the game goes on.
	Fixture.Click(Retail::CloseButton);
	TestEqual(TEXT("Close hides retail's window"), LastOperation(), static_cast<uint32>(AC_MINIGAME_OP_CLOSE));
	TestFalse(TEXT("and the page with it"), Fixture.MiniGame->IsWindowShown());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailMiniGameClientLinesTest,
	"Mattekar.UI.OriginalView.RetailUiHost.MiniGame.ClientLines",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailMiniGameClientLinesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Under retail's page the client (or the native session) says a game's lines in chat; Mattekar adds none of its own.
	FAcRetailMiniGamePageFixture Fixture;
	const auto LineCount = [&Fixture]() { return Fixture.Notifications->GetStack().GetLines().Num(); };
	const auto EndHidden = [&Fixture](uint32 Outcome)
	{
		Fixture.Session.bShown = false;
		Fixture.Session.bInGame = false;
		Fixture.Session.State = AC_MINIGAME_STATE_NOT_PLAYING;
		Fixture.Session.Outcome = Outcome;
		++Fixture.Session.OutcomeGeneration;
		Fixture.Publish();
	};

	Fixture.MiniGame->SetRetailPageHostedForTesting(true);
	Fixture.StartGame(0);
	int32 Before = LineCount();
	Fixture.PressSquare(4, 1);
	Fixture.PressSquare(4, 3);
	Fixture.Answer(AC_MINIGAME_RESULT_REFUSED, AC_MINIGAME_REFUSAL_NOT_YOUR_TURN);
	TestEqual(TEXT("A move refused as off-turn says nothing more under the page"), LineCount(), Before);
	EndHidden(AC_MINIGAME_OUTCOME_RESIGNED);
	TestEqual(TEXT("A resign that hides the window adds no centre-screen line under the page"), LineCount(), Before);
	Fixture.StartGame(0);
	EndHidden(AC_MINIGAME_OUTCOME_JOIN_REFUSED);
	TestEqual(TEXT("Nor does a refused join"), LineCount(), Before);

	// Without retail's page (Remastered) the hidden window's ending is still said centre-screen.
	Fixture.MiniGame->SetRetailPageHostedForTesting(false);
	Fixture.StartGame(0);
	Before = LineCount();
	EndHidden(AC_MINIGAME_OUTCOME_RESIGNED);
	TestEqual(TEXT("Remastered: the resign is said"), LineCount(), Before + 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailMiniGameLayoutTest,
	"Mattekar.UI.OriginalView.RetailUiHost.MiniGame.GameCenterPage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailMiniGameLayoutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcRetailMiniGameTests;
	namespace Retail = AcMiniGameRetail;
	const TSharedRef<const IAcOriginalViewUiAppearance> Appearance = IAcOriginalViewUiAppearance::GetRetail();
	if (&Appearance.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the Game Center page is not checked"));
		return true;
	}
	const TSharedPtr<IAcOriginalViewRetailWindow> Window =
		Appearance->CreateRetailWindow(Retail::LayoutId, Retail::RootKey);
	if (!TestTrue(TEXT("The installed Game Center page builds"), Window.IsValid()))
	{
		return false;
	}
	FAcRetailMiniGamePageFixture Fixture;
	Fixture.UseWindow(Window);
	Fixture.StartGame(0);
	Window->GetBrush();
	TestEqual(TEXT("The page fills the panels window's container"), FVector2D(Window->GetBrush().ImageSize),
		FVector2D(300.0, 362.0));

	FIntRect Rect;
	TestTrue(TEXT("The close button at the top right"),
		Window->FindElementRect(Retail::CloseButton, Rect) && Rect == FIntRect(276, 0, 300, 25));
	FIntRect Board;
	TestTrue(TEXT("The board's list in its wooden frame, 256 x 256"),
		Window->FindElementRect(Retail::PieceList, Board) && Board == FIntRect(22, 47, 278, 303));
	TestTrue(TEXT("Resign below it"), Window->FindElementRect(Retail::ResignButton, Rect) &&
		Rect == FIntRect(5, 325, 99, 347));
	TestTrue(TEXT("Stalemate at the right"), Window->FindElementRect(Retail::StalemateButton, Rect) &&
		Rect == FIntRect(201, 325, 295, 347));
	TestFalse(TEXT("Pass is hidden"), Window->FindElementRect(Retail::PassButton, Rect));

	// 64 cells of 32 x 32, eight to a row, each found under the pointer at its place.
	int32 Found = 0;
	for (int32 Cell = 0; Cell < Retail::Cells; ++Cell)
	{
		const FIntPoint Centre = Board.Min + FIntPoint((Cell % 8) * 32 + 16, (Cell / 8) * 32 + 16);
		uint32 ListId = 0;
		int32 Index = INDEX_NONE;
		Found += Window->FindItemSlotAt(Centre, ListId, Index) && ListId == Retail::PieceList && Index == Cell ? 1 : 0;
	}
	TestEqual(TEXT("64 cells on the board, in order"), Found, Retail::Cells);
	TestTrue(TEXT("The last cell at the bottom right"),
		Window->FindListRowFieldRect(Retail::PieceList, 63, Retail::PieceTemplate, Rect) &&
		Rect == FIntRect(Board.Max - FIntPoint(32, 32), Board.Max));

	// The board image tiles under the cells (an empty light and dark square differ), and a piece draws on its cell.
	Window->GetBrush();
	const AcCore::FUiCanvas& Canvas = static_cast<FAcRetailWindow*>(Window.Get())->GetCanvas();
	const auto CellPixels = [&Canvas, &Board](int32 Cell)
	{
		uint64 Sum = 0;
		const FIntPoint Corner = Board.Min + FIntPoint((Cell % 8) * 32, (Cell / 8) * 32);
		for (int32 Y = Corner.Y; Y < Corner.Y + 32; ++Y)
		{
			for (int32 X = Corner.X; X < Corner.X + 32; ++X)
			{
				const uint32 Pixel = Canvas.Pixels[static_cast<size_t>(Y) * Canvas.Width + X];
				Sum += (Pixel & 0xFFu) + ((Pixel >> 8) & 0xFFu) + ((Pixel >> 16) & 0xFFu);
			}
		}
		return Sum;
	};
	// Rows 2 to 5 are empty at the start: cells 16 (light) and 17 (dark), 40 (dark) beside 56 (a1's rook, dark).
	TestNotEqual(TEXT("The board's light and dark squares"), CellPixels(16), CellPixels(17));
	TestNotEqual(TEXT("White's a1 rook draws over its dark square"), CellPixels(56), CellPixels(40));
	return true;
}

#endif
