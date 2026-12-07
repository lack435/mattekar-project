#include "AcMiniGameDomain.h"

#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeMiniGame.h"
#include "AcMiniGameWidget.h"
#include "AcNativeSessionTypes.h"
#include "AcNotificationsDomain.h"
#include "AcRetailUiDomain.h"
#include "AcUiWindowManager.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"

#define LOCTEXT_NAMESPACE "MattekarMiniGame"

/** The registry's id for the Chess window. */
static const FName GAcMiniGamePanelId(TEXT("MiniGame"));
/** A request the bridge has not answered in this long is said to be slow (it stays in flight). */
static constexpr float GAcMiniGameInFlightTimeoutSeconds = 3.0f;
/** The player's close hides the window this long at most, waiting for retail's window to hide. */
static constexpr float GAcMiniGameCloseWaitSeconds = 5.0f;
/** Retail's piece kinds per team (pawn .. king). */
static constexpr int32 GAcMiniGamePieceKinds = 6;

/** The art slot of a square's piece, [team * 6 + kind - 1]; INDEX_NONE for an empty square. */
static int32 PieceArtIndex(uint8 Piece)
{
	const int32 Kind = Piece & AC_MINIGAME_PIECE_KIND_MASK;
	if (Kind < AC_MINIGAME_PIECE_PAWN || Kind > AC_MINIGAME_PIECE_KING)
	{
		return INDEX_NONE;
	}
	const int32 Team = (Piece & AC_MINIGAME_PIECE_TEAM_ONE) != 0u ? 1 : 0;
	return Team * GAcMiniGamePieceKinds + Kind - 1;
}

static bool IsBoardEmpty(const uint8* Board)
{
	for (uint32 Square = 0u; Square < AC_MINIGAME_BOARD_SQUARES; ++Square)
	{
		if (Board[Square] != AC_MINIGAME_PIECE_EMPTY)
		{
			return false;
		}
	}
	return true;
}

void UAcMiniGameDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// Both register before this domain (AcBridgeSubsystem.cpp).
	InventoryDomain = Owner.GetDomain<UAcInventoryDomain>();
	Notifications = Owner.GetDomain<UAcNotificationsDomain>();
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		RegisterWindowHooks(*WindowManager);
	}
}

void UAcMiniGameDomain::Deinitialize()
{
	OnBridgeLost();
	TeardownWindow();
	InventoryDomain = nullptr;
	Notifications = nullptr;
	Subsystem = nullptr;
}

void UAcMiniGameDomain::OnBridgeLost()
{
	// A new bridge publishes its own session; this one's game went with it.
	Session = FAcMiniGameSessionState();
	bHaveSession = false;
	LastSessionSeq = 0u;
	Pending.Reset();
	InFlight.Reset();
	bPlayerClosing = false;
	bGameCenterReopened = false;
	FMemory::Memzero(ShownBoard, sizeof(ShownBoard));
	FMemory::Memzero(bChangedInLastMove, sizeof(bChangedInLastMove));
	++BoardRevision;
	ViewTeam = 0;
	Outcome = FText::GetEmpty();
	OutcomeKind = AC_MINIGAME_OUTCOME_NONE;
	LastOutcomeGeneration = 0u;
	PieceArt.Reset();
	SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
	RefreshWindow();
}

void UAcMiniGameDomain::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	// Opened only by the game; the frame's close, Escape and ac_ui all close it here, at once (ac_ui: closed).
	const TWeakObjectPtr<UAcMiniGameDomain> Weak(this);
	FAcUiWindowHooks Hooks;
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcMiniGameDomain* Domain = Weak.Get();
		if (!Domain || !Domain->Close())
		{
			return false;
		}
		Outcome.Via = TEXT("UAcMiniGameDomain::Close");
		return true;
	};
	WindowManager.RegisterWindowHooks(GAcMiniGamePanelId, MoveTemp(Hooks));
}

void UAcMiniGameDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	if (!Subsystem)
	{
		return;
	}
	bInWorld = Ctx.bInWorld;
	// The session is read through the frame reader, which also maps the gallery's synthetic section; requests go
	// through the input writer, which never opens one (#2110).
	FAcMiniGameSessionState NewSession;
	const FAcBridgeReader* Reader = Subsystem->GetReader();
	const bool bRead = Reader && Reader->ReadMiniGameSession(LastSessionSeq, NewSession);
	Advance(bRead ? &NewSession : nullptr, Dt);
}

void UAcMiniGameDomain::Advance(const FAcMiniGameSessionState* InSession, float Dt)
{
	if (InSession)
	{
		ApplySession(*InSession);
	}
	Pump(Dt);
	if (bPlayerClosing)
	{
		if (!bHaveSession || !Session.bValid || !Session.bShown)
		{
			// Retail's window hid: what the player asked for. Using the board again shows it.
			bPlayerClosing = false;
		}
		else
		{
			PlayerClosingSeconds += Dt;
			if (PlayerClosingSeconds >= GAcMiniGameCloseWaitSeconds)
			{
				// Retail's window never hid: the window comes back to say so, and a close still waiting for the
				// bridge never goes after it.
				Pending.RemoveAll([](const FMiniGameRequest& Request)
				{
					return Request.Request.Operation == AC_MINIGAME_OP_CLOSE;
				});
				bPlayerClosing = false;
				Say(LOCTEXT("CloseNoAnswer", "The board didn't close. Try again."), EAcUiTone::Warning);
			}
		}
	}
	RefreshPieceArt();
	RefreshWindow();
}

void UAcMiniGameDomain::ApplySession(const FAcMiniGameSessionState& InSession)
{
	const FAcMiniGameSessionState Previous = Session;
	const bool bHadSession = bHaveSession;
	Session = InSession;
	bHaveSession = true;
	const bool bNewBridge = !bHadSession || Session.BridgeEpoch != Previous.BridgeEpoch;
	const bool bGameChanged = bNewBridge || Session.GameGeneration != Previous.GameGeneration;
	if (bGameChanged)
	{
		bGameCenterReopened = false;
		// Nothing asked for an earlier game goes to this one (a CLOSE names no game).
		const uint32 Epoch = Session.BridgeEpoch;
		const uint32 Generation = Session.GameGeneration;
		Pending.RemoveAll([Epoch, Generation](const FMiniGameRequest& Request)
		{
			return Request.Request.Operation != AC_MINIGAME_OP_CLOSE &&
				(Request.BridgeEpoch != Epoch || Request.GameGeneration != Generation);
		});
		if (bHadSession)
		{
			// A new game: the last one's ending and the footer's line have been read.
			Outcome = FText::GetEmpty();
			OutcomeKind = AC_MINIGAME_OUTCOME_NONE;
			SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
		}
	}
	if (Session.Team >= 0)
	{
		ViewTeam = Session.Team;
	}
	ApplyBoard(bHadSession, bGameChanged);

	// A game's end is said once per ending (the bridge bumps outcome_generation each time a game ends).
	bool bAnnounce = false;
	if (bNewBridge)
	{
		// The first look at this bridge: an ending from before is shown only on the finished game's own window.
		LastOutcomeGeneration = Session.OutcomeGeneration;
		if (Session.bValid && Session.bShown && !Session.bInGame && Session.Outcome != AC_MINIGAME_OUTCOME_NONE)
		{
			OutcomeKind = Session.Outcome;
			Outcome = OutcomeText(OutcomeKind);
		}
	}
	else if (Session.OutcomeGeneration != LastOutcomeGeneration)
	{
		LastOutcomeGeneration = Session.OutcomeGeneration;
		OutcomeKind = Session.Outcome;
		Outcome = OutcomeText(OutcomeKind);
		bAnnounce = !Outcome.IsEmpty();
	}
	// Under retail's page the client (or the native session, in its words) has said the ending in its own chat line. A
	// refused join is said by the client in chat already (#5793), whatever the page.
	if (bAnnounce && !IsWindowShown() && Notifications && !IsRetailPageHosted() &&
		OutcomeKind != AC_MINIGAME_OUTCOME_JOIN_REFUSED)
	{
		Notifications->Post(Outcome, EAcNotificationSeverity::Info);
	}
}

void UAcMiniGameDomain::ApplyBoard(bool bHadSession, bool bGameChanged)
{
	// A game that ended keeps its last board, as retail's window does, should the published one empty.
	const bool bKeep = bHadSession && !bGameChanged && !Session.bInGame && IsBoardEmpty(Session.Board);
	if (bKeep)
	{
		return;
	}
	const bool bChanged = FMemory::Memcmp(ShownBoard, Session.Board, sizeof(ShownBoard)) != 0;
	if (bChanged)
	{
		// The last move is what changed since the board shown before, within one game (a castle changes four squares).
		const bool bDiff = bHadSession && !bGameChanged && !IsBoardEmpty(ShownBoard);
		for (uint32 Square = 0u; Square < AC_MINIGAME_BOARD_SQUARES; ++Square)
		{
			bChangedInLastMove[Square] = bDiff && ShownBoard[Square] != Session.Board[Square];
		}
		FMemory::Memcpy(ShownBoard, Session.Board, sizeof(ShownBoard));
		++BoardRevision;
	}
	else if (bGameChanged)
	{
		FMemory::Memzero(bChangedInLastMove, sizeof(bChangedInLastMove));
		++BoardRevision;
	}
}

bool UAcMiniGameDomain::IsWindowShown() const
{
	return bInWorld && bHaveSession && Session.bValid &&
		(Session.bShown || (Session.bInGame && bGameCenterReopened)) && !bPlayerClosing;
}

bool UAcMiniGameDomain::IsInGame() const
{
	return bInWorld && bHaveSession && Session.bValid && Session.bInGame;
}

bool UAcMiniGameDomain::CanMove() const
{
	return IsInGame() && Session.State == AC_MINIGAME_STATE_MY_TURN && Session.Team >= 0 && !IsBusy();
}

bool UAcMiniGameDomain::IsOwnPiece(int32 Square) const
{
	if (!IsInGame() || Session.Team < 0 || Square < 0 || Square >= static_cast<int32>(AC_MINIGAME_BOARD_SQUARES))
	{
		return false;
	}
	const uint8 Piece = ShownBoard[Square];
	const int32 Owner = (Piece & AC_MINIGAME_PIECE_TEAM_ONE) != 0u ? 1 : 0;
	return (Piece & AC_MINIGAME_PIECE_KIND_MASK) != AC_MINIGAME_PIECE_EMPTY && Owner == Session.Team;
}

uint8 UAcMiniGameDomain::GetSquare(int32 Square) const
{
	return Square >= 0 && Square < static_cast<int32>(AC_MINIGAME_BOARD_SQUARES) ? ShownBoard[Square]
		: static_cast<uint8>(AC_MINIGAME_PIECE_EMPTY);
}

bool UAcMiniGameDomain::IsLastMoveSquare(int32 Square) const
{
	return Square >= 0 && Square < static_cast<int32>(AC_MINIGAME_BOARD_SQUARES) && bChangedInLastMove[Square];
}

bool UAcMiniGameDomain::HasPieceArt(uint8 Piece) const
{
	return GetPieceIconId(Piece) != 0u;
}

uint32 UAcMiniGameDomain::GetPieceIconId(uint8 Piece) const
{
	const int32 Index = PieceArtIndex(Piece);
	return Index != INDEX_NONE && bHaveSession ? Session.PieceIcons[Index] : 0u;
}

UTexture2D* UAcMiniGameDomain::ResolvePieceIcon(uint8 Piece) const
{
	const int32 Index = PieceArtIndex(Piece);
	return PieceArt.IsValidIndex(Index) ? PieceArt[Index].Get() : nullptr;
}

void UAcMiniGameDomain::RefreshPieceArt()
{
	// Retail's own 0x06 icons from the player's DATs, through the path the Inventory draws its items with (which
	// keeps them, follows the art rendition and streams what is not loaded yet): asked again each tick the window
	// shows, so art that lands, or a rendition change, shows on the next refresh.
	PieceArt.SetNum(AC_MINIGAME_PIECE_ICONS);
	for (int32 Index = 0; Index < static_cast<int32>(AC_MINIGAME_PIECE_ICONS); ++Index)
	{
		const uint32 Did = bHaveSession ? Session.PieceIcons[Index] : 0u;
		PieceArt[Index] = Did != 0u && InventoryDomain && IsKitWindowShown()
			? InventoryDomain->ResolveItemIcon(Did, false) : nullptr;
	}
}

bool UAcMiniGameDomain::Move(int32 FromX, int32 FromY, int32 ToX, int32 ToY)
{
	const auto OnBoard = [](int32 Coordinate) { return Coordinate >= 0 && Coordinate < 8; };
	if (!CanMove() || !OnBoard(FromX) || !OnBoard(FromY) || !OnBoard(ToX) || !OnBoard(ToY) ||
		(FromX == ToX && FromY == ToY) || !IsOwnPiece(FromX * 8 + FromY))
	{
		return false;
	}
	FAcMiniGameRequest Request;
	Request.Operation = AC_MINIGAME_OP_MOVE;
	Request.FromX = static_cast<uint32>(FromX);
	Request.FromY = static_cast<uint32>(FromY);
	Request.ToX = static_cast<uint32>(ToX);
	Request.ToY = static_cast<uint32>(ToY);
	Queue(Request);
	return true;
}

void UAcMiniGameDomain::SetStalemateOffer(bool bOffer)
{
	if (!IsInGame())
	{
		return;
	}
	FAcMiniGameRequest Request;
	Request.Operation = AC_MINIGAME_OP_STALEMATE;
	Request.Stalemate = bOffer ? 1u : 0u;
	Queue(Request);
}

void UAcMiniGameDomain::Resign()
{
	if (!IsInGame())
	{
		return;
	}
	FAcMiniGameRequest Request;
	Request.Operation = AC_MINIGAME_OP_RESIGN;
	Queue(Request);
}

bool UAcMiniGameDomain::Close()
{
	if (!IsWindowShown())
	{
		return false;
	}
	bGameCenterReopened = false;
	if (!Session.bShown)
	{
		return true;
	}
	// The window goes at once; retail's is hidden too, and the game goes on (using the board again shows it).
	bPlayerClosing = true;
	PlayerClosingSeconds = 0.0f;
	FAcMiniGameRequest Request;
	Request.Operation = AC_MINIGAME_OP_CLOSE;
	Queue(Request);
	return true;
}

void UAcMiniGameDomain::ToggleGameCenter()
{
	// The stock indicator is ghosted outside a game, even though its raw input action can open an idle page.
	if (!IsInGame())
	{
		return;
	}
	if (IsWindowShown())
	{
		Close();
	}
	else
	{
		bPlayerClosing = false;
		bGameCenterReopened = true;
	}
}

void UAcMiniGameDomain::Queue(const FAcMiniGameRequest& Request)
{
	// A new request: the footer's last line has been read.
	SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
	FMiniGameRequest& Queued = Pending.AddDefaulted_GetRef();
	Queued.Request = Request;
	Queued.BridgeEpoch = Session.BridgeEpoch;
	Queued.GameGeneration = Session.GameGeneration;
	Pump(0.0f);
	RefreshWindow();
}

void UAcMiniGameDomain::Pump(float Dt)
{
	if (InFlight.IsSet())
	{
		InFlight->Seconds += Dt;
		if (bHaveSession && Session.LastRequestSeq == InFlight->Seq)
		{
			const FMiniGameRequest Answered = InFlight.GetValue();
			InFlight.Reset();
			Resolve(Answered, Session.LastResult, Session.LastRefusal, Session.LastMoveCode);
		}
		else if (InFlight->Seconds >= GAcMiniGameInFlightTimeoutSeconds && !InFlight->bSaidLate)
		{
			// Published, so the bridge may still apply it: it stays in flight (nothing else is sent behind it) until the
			// bridge answers or goes away (OnBridgeLost), and the player is told it is slow.
			InFlight->bSaidLate = true;
			Say(LOCTEXT("NoAnswer", "The game hasn't answered yet."), EAcUiTone::Warning);
		}
	}
	while (!InFlight.IsSet() && !Pending.IsEmpty())
	{
		FMiniGameRequest Next = Pending[0];
		if (!Send(Next))
		{
			// The bridge has not taken the last request yet (or is gone): try again next tick.
			break;
		}
		Pending.RemoveAt(0);
		InFlight = Next;
	}
}

bool UAcMiniGameDomain::Send(FMiniGameRequest& Request)
{
	// Sent for the game it was asked for, never the current one: the bridge refuses it as stale for any other.
#if WITH_DEV_AUTOMATION_TESTS
	if (RequestSinkForTesting)
	{
		return RequestSinkForTesting(Request.BridgeEpoch, Request.GameGeneration, Request.Request, Request.Seq);
	}
#endif
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (Lobby && Lobby->IsNativeBackend())
	{
		Request.Seq = ++NativeRequestSequence;
		AcMiniGameRequest NativeRequest{};
		NativeRequest.publish_seq = Request.Seq;
		NativeRequest.bridge_epoch = Request.BridgeEpoch;
		NativeRequest.game_generation = Request.GameGeneration;
		NativeRequest.operation = Request.Request.Operation;
		NativeRequest.from_x = Request.Request.FromX;
		NativeRequest.from_y = Request.Request.FromY;
		NativeRequest.to_x = Request.Request.ToX;
		NativeRequest.to_y = Request.Request.ToY;
		NativeRequest.stalemate = Request.Request.Stalemate;
		return AcLobbyNativeMiniGame::RequestChess(*Lobby, NativeRequest) == EAcNativeGameplayResult::Queued;
	}
	FAcBridgeInputWriter* Writer = Subsystem ? Subsystem->GetInputWriter() : nullptr;
	return Writer && Writer->EnsureOpen() &&
		Writer->SubmitMiniGameRequest(Request.BridgeEpoch, Request.GameGeneration, Request.Request, Request.Seq);
}

void UAcMiniGameDomain::Resolve(const FMiniGameRequest& Request, uint32 Result, uint32 Refusal, int32 MoveCode)
{
	if (Result != AC_MINIGAME_RESULT_REFUSED)
	{
		return;
	}
	if (Request.Request.Operation == AC_MINIGAME_OP_CLOSE)
	{
		if (!Session.bValid || !Session.bShown)
		{
			// Hidden already: what the player asked for.
			return;
		}
		// Retail's window is still up: this one comes back to say so.
		bPlayerClosing = false;
	}
	if (Request.Request.Operation == AC_MINIGAME_OP_MOVE)
	{
		++RefusedMoveCount;
		// Under retail's page the client (or the native session, in its words) has said a refused move's reason itself,
		// in its chat line, and says nothing for a move asked for off its turn.
		if ((Refusal == AC_MINIGAME_REFUSAL_ILLEGAL_MOVE || Refusal == AC_MINIGAME_REFUSAL_NOT_YOUR_TURN) &&
			IsRetailPageHosted())
		{
			return;
		}
	}
	Say(RefusalText(Request.Request.Operation, Refusal, MoveCode), EAcUiTone::Warning);
}

FText UAcMiniGameDomain::MoveRefusalText(int32 MoveCode)
{
	// Retail's words for CChessLogic::Move's reasons (gmMiniGameUI's move result line), its spelling kept.
	switch (MoveCode)
	{
	case -3: return LOCTEXT("MoveNotYourTurn", "Its not your turn, please wait for your opponents move.");
	case -100: return LOCTEXT("MoveDirection", "The selected piece cannot move that direction");
	case -101: return LOCTEXT("MoveFar", "The selected piece cannot move that far");
	case -102: return LOCTEXT("MoveEmpty", "You tried to move an empty square");
	case -103: return LOCTEXT("MoveNotYours", "The selected piece is not yours");
	case -104: return LOCTEXT("MoveOffBoard", "You cannot move off the board");
	case -105: return LOCTEXT("MoveOwnPiece", "You cannot attack your own pieces");
	case -106: return LOCTEXT("MoveIntoCheck", "That move would put you in check");
	case -107: return LOCTEXT("MoveThrough", "You can only move through empty squares");
	case -108: return LOCTEXT("MoveCastleOutOfCheck", "You cannot castle out of check");
	case -109: return LOCTEXT("MoveCastleThroughCheck", "You cannot castle through check");
	case -110: return LOCTEXT("MoveCastleAfterMoving", "You cannot castle after moving the King or Rook");
	default: return LOCTEXT("MoveInvalid", "That move is invalid");
	}
}

FText UAcMiniGameDomain::RefusalText(uint32 Operation, uint32 Refusal, int32 MoveCode)
{
	(void)Operation;
	switch (Refusal)
	{
	case AC_MINIGAME_REFUSAL_ILLEGAL_MOVE:
		return MoveRefusalText(MoveCode);
	case AC_MINIGAME_REFUSAL_OFF_BOARD:
		return MoveRefusalText(-104);
	case AC_MINIGAME_REFUSAL_NOT_YOUR_TURN:
		return LOCTEXT("NotYourTurn", "It isn't your turn yet.");
	case AC_MINIGAME_REFUSAL_NOT_YOUR_PIECE:
		return LOCTEXT("NotYourPiece", "That isn't your piece.");
	case AC_MINIGAME_REFUSAL_STALE:
		return LOCTEXT("Stale", "The game changed. Try again.");
	case AC_MINIGAME_REFUSAL_NOT_PLAYING:
		return LOCTEXT("NotPlaying", "No game is in progress.");
	default:
		return LOCTEXT("Unavailable", "The game board isn't available right now.");
	}
}

FText UAcMiniGameDomain::OutcomeText(uint32 InOutcome)
{
	// Retail's words (gmMiniGameUI::RecvNotice_GameOver), and ours for what retail says nothing about.
	switch (InOutcome)
	{
	case AC_MINIGAME_OUTCOME_WON: return LOCTEXT("Won", "You are victorious!");
	case AC_MINIGAME_OUTCOME_LOST: return LOCTEXT("Lost", "You have been defeated!");
	case AC_MINIGAME_OUTCOME_STALEMATE: return LOCTEXT("Stalemate", "The game has ended in a stalemate.");
	case AC_MINIGAME_OUTCOME_ENDED: return LOCTEXT("Ended", "The game has ended.");
	case AC_MINIGAME_OUTCOME_RESIGNED: return LOCTEXT("Resigned", "You resigned.");
	case AC_MINIGAME_OUTCOME_JOIN_REFUSED: return LOCTEXT("JoinRefused", "You could not join that game.");
	default: return FText::GetEmpty();
	}
}

FText UAcMiniGameDomain::GetTurnText() const
{
	const FText Waiting = LOCTEXT("Waiting", "Waiting for an opponent...");
	if (!bHaveSession || !Session.bValid)
	{
		return LOCTEXT("Unavailable", "The game board isn't available right now.");
	}
	if (!Session.bInGame)
	{
		if (!Outcome.IsEmpty())
		{
			return Outcome;
		}
		return Session.State == AC_MINIGAME_STATE_JOINING ? Waiting : LOCTEXT("NoGame", "No game is in progress.");
	}
	switch (Session.State)
	{
	case AC_MINIGAME_STATE_JOINING:
	case AC_MINIGAME_STATE_WAITING_TO_START:
		return Waiting;
	case AC_MINIGAME_STATE_MY_TURN:
		return Session.bCheck ? LOCTEXT("MyTurnCheck", "Your move - you are in check") : LOCTEXT("MyTurn", "Your move");
	case AC_MINIGAME_STATE_MOVING:
		return LOCTEXT("Moving", "Sending your move...");
	case AC_MINIGAME_STATE_OPPONENT_TURN:
		return LOCTEXT("OpponentTurn", "Your opponent is thinking...");
	default:
		return LOCTEXT("NoGame", "No game is in progress.");
	}
}

EAcUiTone UAcMiniGameDomain::GetTurnTone() const
{
	if (!bHaveSession || !Session.bValid)
	{
		return EAcUiTone::Muted;
	}
	if (!Session.bInGame)
	{
		switch (Outcome.IsEmpty() ? AC_MINIGAME_OUTCOME_NONE : OutcomeKind)
		{
		case AC_MINIGAME_OUTCOME_WON: return EAcUiTone::Positive;
		case AC_MINIGAME_OUTCOME_LOST: return EAcUiTone::Negative;
		case AC_MINIGAME_OUTCOME_JOIN_REFUSED: return EAcUiTone::Warning;
		case AC_MINIGAME_OUTCOME_NONE: return EAcUiTone::Muted;
		default: return EAcUiTone::Normal;
		}
	}
	if (Session.State == AC_MINIGAME_STATE_MY_TURN)
	{
		return Session.bCheck ? EAcUiTone::Warning : EAcUiTone::Accent;
	}
	return EAcUiTone::Normal;
}

void UAcMiniGameDomain::Say(const FText& Text, EAcUiTone Tone)
{
	if (IsKitWindowShown())
	{
		SetStatus(Text, Tone);
		RefreshWindow();
	}
	else if (Notifications)
	{
		Notifications->Post(Text, EAcNotificationSeverity::Warning);
	}
}

void UAcMiniGameDomain::SetStatus(const FText& Text, EAcUiTone Tone)
{
	Status = Text;
	StatusTone = Tone;
}

bool UAcMiniGameDomain::IsRetailPageHosted() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (bRetailPageHostedForTesting)
	{
		return true;
	}
#endif
	const UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	return Host && Host->IsHosting();
}

void UAcMiniGameDomain::RefreshWindow()
{
	if (IsKitWindowShown())
	{
		EnsureWindow();
	}
	if (Window)
	{
		Window->Refresh();
	}
	if (!IsKitWindowShown())
	{
		TeardownWindow();
	}
}

void UAcMiniGameDomain::EnsureWindow()
{
	if (Window)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !GEngine || !GEngine->GameViewport)
	{
		return;
	}
	Window = CreateWidget<UAcMiniGameWidget>(World, UAcMiniGameWidget::StaticClass());
	if (Window)
	{
		Window->SetMiniGameDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, Window);
	}
}

void UAcMiniGameDomain::TeardownWindow()
{
	if (Window && !bWindowInjected)
	{
		Window->RemoveFromParent();
		Window->SetMiniGameDomain(nullptr);
		Window = nullptr;
	}
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcMiniGameDomain::ConnectForTesting(UAcMiniGameWidget* InWindow, UAcNotificationsDomain* InNotifications,
	TFunction<bool(uint32 BridgeEpoch, uint32 GameGeneration, const FAcMiniGameRequest& Request,
		uint32& OutPublishSeq)> RequestSink)
{
	Window = InWindow;
	bWindowInjected = InWindow != nullptr;
	if (Window)
	{
		Window->SetMiniGameDomain(this);
	}
	Notifications = InNotifications;
	RequestSinkForTesting = MoveTemp(RequestSink);
}

void UAcMiniGameDomain::ApplyForTesting(const FAcMiniGameSessionState* InSession, bool bInWorldNow, float Dt)
{
	bInWorld = bInWorldNow;
	Advance(InSession, Dt);
}
#endif

#undef LOCTEXT_NAMESPACE
