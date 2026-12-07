#pragma once

#include "AcBridgeInputWriter.h"
#include "AcMiniGameSessionState.h"
#include "AcDomain.h"
#include "Kit/AcUiKitTypes.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "AcMiniGameDomain.generated.h"

class UAcBridgeSubsystem;
class UAcInventoryDomain;
class UAcMiniGameWidget;
class UAcNotificationsDomain;
class UAcUiWindowManager;
class UTexture2D;

/**
 * #3225 (protocol v147): the chess board. Using a game board in the world opens retail's mini-game window
 * (gmMiniGameUI) and joins its game; the hidden client stays authoritative, its own chess rules judge every move, and
 * the bridge publishes the window (AcMiniGameSession, re/offsets/minigame.md). This domain shows the Chess window
 * (UAcMiniGameWidget) while retail's window is shown in world, and sends the player's requests through the mini-game
 * request (FAcBridgeInputWriter::SubmitMiniGameRequest): a move, a stalemate offer or its withdrawal, resigning, and
 * the window's close (the frame, Escape, ac_ui), which hides retail's window while the game goes on (using the board
 * again shows it). While Original View hosts retail's UI the Chess window stands down for retail's own Game Center
 * page (UAcRetailMiniGameDomain, re/wire/ui-minigame.md), which plays through the same requests.
 *
 * One request is in flight at a time; the rest wait in order. Each carries the bridge epoch and the game it was asked
 * for, and a new game drops what was still waiting for an earlier one. A request the bridge is slow to answer stays in
 * flight (once published, the bridge may still apply it) with a line saying so, until it answers or the bridge goes
 * away. A refused move is said in retail's words in the window's footer; a game's end is said once per ending
 * on the window's status line (centre-screen while the window is hidden). The board keeps its last state after a game
 * ends, as retail's does.
 *
 * Registered after the Inventory domain (the piece art resolves through its icon path), Notifications and the window
 * manager.
 */
UCLASS()
class ACBRIDGE_API UAcMiniGameDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** The window's close, Escape and ac_ui all close it through here (the registry's MiniGame row is close-only). */
	void RegisterWindowHooks(UAcUiWindowManager& WindowManager);

	/** The Chess window shows: retail's window is shown, in world, and the player has not just closed it. */
	bool IsWindowShown() const;
	/** A game is in progress (the window has one). */
	bool IsInGame() const;
	/** The player may pick up one of their pieces now: their turn, and no request on its way. */
	bool CanMove() const;
	/** The square (x * 8 + y) holds one of the player's own pieces. */
	bool IsOwnPiece(int32 Square) const;
	/** You have offered a stalemate. */
	bool IsStalemateOffered() const { return IsInGame() && Session.bStalemateOffered; }
	/** A request is on its way to the game (the footer's buttons wait for it). */
	bool IsBusy() const { return InFlight.IsSet() || !Pending.IsEmpty(); }
	/** Retail's game state (AcMiniGameState) as the session has it: whose turn, or a move of yours the server weighs. */
	uint32 GetGameState() const { return bHaveSession ? Session.State : static_cast<uint32>(AC_MINIGAME_STATE_NOT_PLAYING); }
	/** Bumps each time a move the player asked for is refused before it was sent (the client's rules or the bridge's). */
	uint32 GetRefusedMoveCount() const { return RefusedMoveCount; }
	/** Which game the session shows: its bridge epoch and game generation together, 0 with no session. A page's own
	 * state (a selection, a question it asked) belongs to the game it was made in. */
	uint64 GetGameKey() const
	{
		return bHaveSession ? (static_cast<uint64>(Session.BridgeEpoch) << 32) | Session.GameGeneration : 0u;
	}

	/** The board as the window shows it, [x * 8 + y]: the session's, or the last one seen once a game has ended. */
	uint8 GetSquare(int32 Square) const;
	/** Bumps each time the shown board changes (the window clears its selection then). */
	uint32 GetBoardRevision() const { return BoardRevision; }
	/** The square changed in the last move shown (its from and to squares; a castle's four). */
	bool IsLastMoveSquare(int32 Square) const;
	/** The player's side, for the board's orientation: the seat the server gave (team 1 sees it rotated), else 0. */
	int32 GetViewTeam() const { return ViewTeam; }
	/** Retail's art for a piece (a square's value), through the Inventory's icon path; null while it loads or with none. */
	UTexture2D* ResolvePieceIcon(uint8 Piece) const;
	/** The piece has retail art to show (its icon DID is published). */
	bool HasPieceArt(uint8 Piece) const;
	/** Retail's icon for a piece (a square's value): the 0x06 DID the session publishes, 0 for an empty square or none. */
	uint32 GetPieceIconId(uint8 Piece) const;

	/**
	 * Move the piece on From to To (board coordinates, 0-7): sent once, for this game; the client's rules judge it.
	 * False, sending nothing, when it is not the player's turn or From is not their piece.
	 */
	bool Move(int32 FromX, int32 FromY, int32 ToX, int32 ToY);
	/** Offer a stalemate (true) or take the offer back (false). */
	void SetStalemateOffer(bool bOffer);
	/** Leave the game; recorded as your loss when one is in progress (the window asks first). */
	void Resign();
	/** The player closes the window: it hides at once and retail's window is hidden; the game goes on. */
	bool Close();
	/** The enabled small-bar button: hide or reopen the current game without joining another game. */
	void ToggleGameCenter();

	/** The status line: whose turn it is, or how the last game ended. */
	FText GetTurnText() const;
	EAcUiTone GetTurnTone() const;
	/** The footer's line: a refused move in retail's words, or a request that went unanswered; empty for none. */
	const FText& GetStatus() const { return Status; }
	EAcUiTone GetStatusTone() const { return StatusTone; }

	/** Retail's words for a refused move's ChessMoveResult (CChessLogic::Move's negative reasons). */
	static FText MoveRefusalText(int32 MoveCode);

#if WITH_DEV_AUTOMATION_TESTS
	/** Tests: no bridge; requests go to RequestSink (false: the bridge is busy). Window and Notifications may be null. */
	void ConnectForTesting(UAcMiniGameWidget* InWindow, UAcNotificationsDomain* InNotifications,
		TFunction<bool(uint32 BridgeEpoch, uint32 GameGeneration, const FAcMiniGameRequest& Request,
			uint32& OutPublishSeq)> RequestSink);
	/** Tests: one tick as the bridge's publication would drive it (null: unchanged since the last read). */
	void ApplyForTesting(const FAcMiniGameSessionState* InSession, bool bInWorldNow, float Dt = 0.0f);
	/** Tests: whether Original View hosts retail's page, with no subsystem to ask. */
	void SetRetailPageHostedForTesting(bool bHosted) { bRetailPageHostedForTesting = bHosted; }
#endif

private:
	struct FMiniGameRequest
	{
		FAcMiniGameRequest Request;
		/** The game it was asked for: it is sent for that one, so the bridge refuses it for any other. */
		uint32 BridgeEpoch = 0;
		uint32 GameGeneration = 0;
		/** The request's publish_seq once sent, and seconds since. */
		uint32 Seq = 0;
		float Seconds = 0.0f;
		/** The player has been told it is slow to answer (once). */
		bool bSaidLate = false;
	};

	/** Take this tick's session, move the requests on and show the outcome. */
	void Advance(const FAcMiniGameSessionState* InSession, float Dt);
	void ApplySession(const FAcMiniGameSessionState& InSession);
	/** The board the window shows, and the last move's squares, from this session. */
	void ApplyBoard(bool bHadSession, bool bGameChanged);
	void Queue(const FAcMiniGameRequest& Request);
	/** Resolve the request in flight, send what is due. */
	void Pump(float Dt);
	bool Send(FMiniGameRequest& Request);
	void Resolve(const FMiniGameRequest& Request, uint32 Result, uint32 Refusal, int32 MoveCode);
	/** A refusal in the player's words (a refused move in retail's). */
	static FText RefusalText(uint32 Operation, uint32 Refusal, int32 MoveCode);
	/** How a game ended, in retail's words. */
	static FText OutcomeText(uint32 Outcome);
	/** The window's footer while it shows, else centre-screen (a warning). */
	void Say(const FText& Text, EAcUiTone Tone);
	/**
	 * Original View hosts retail's UI: retail's own Game Center page (UAcRetailMiniGameDomain) shows the game, and the
	 * Chess window stands down.
	 */
	bool IsRetailPageHosted() const;
	/** The Chess window shows: the game's window is shown and retail's page does not take its place. */
	bool IsKitWindowShown() const { return IsWindowShown() && !IsRetailPageHosted(); }
	void SetStatus(const FText& Text, EAcUiTone Tone);
	/** Resolve the piece art the window draws this tick. */
	void RefreshPieceArt();
	void RefreshWindow();
	void EnsureWindow();
	void TeardownWindow();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcInventoryDomain> InventoryDomain = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcNotificationsDomain> Notifications = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcMiniGameWidget> Window = nullptr;
	/** The piece art resolved this tick, [team * 6 + kind - 1]. */
	UPROPERTY(Transient) TArray<TObjectPtr<UTexture2D>> PieceArt;

	FAcMiniGameSessionState Session;
	bool bHaveSession = false;
	bool bInWorld = false;
	uint32 LastSessionSeq = 0u;
	uint32 NativeRequestSequence = 0u;
	/** The board the window shows, and whether each square changed in the last move. */
	uint8 ShownBoard[AC_MINIGAME_BOARD_SQUARES] = {};
	bool bChangedInLastMove[AC_MINIGAME_BOARD_SQUARES] = {};
	uint32 BoardRevision = 0u;
	/** The side the board is seen from: the last seat the server gave. */
	int32 ViewTeam = 0;
	/** Moves refused before they were sent (GetRefusedMoveCount). */
	uint32 RefusedMoveCount = 0u;
	/** Requests not yet sent, oldest first. */
	TArray<FMiniGameRequest> Pending;
	/** The request the bridge has not answered yet. */
	TOptional<FMiniGameRequest> InFlight;
	FText Status;
	EAcUiTone StatusTone = EAcUiTone::Normal;
	/** How the last game ended, in retail's words, until the next one starts; and the ending it says. */
	FText Outcome;
	uint32 OutcomeKind = AC_MINIGAME_OUTCOME_NONE;
	uint32 LastOutcomeGeneration = 0u;
	/** The player closed the window; it stays hidden until retail's window hides (or the close goes unanswered). */
	bool bPlayerClosing = false;
	/** Reopening a still-active game is presentation only; the session continues to own its board and requests. */
	bool bGameCenterReopened = false;
	/** Seconds since that close; past GAcMiniGameCloseWaitSeconds with retail's window still shown, it comes back. */
	float PlayerClosingSeconds = 0.0f;

	/** Tests own the window: the domain neither creates nor removes it. */
	bool bWindowInjected = false;
#if WITH_DEV_AUTOMATION_TESTS
	TFunction<bool(uint32, uint32, const FAcMiniGameRequest&, uint32&)> RequestSinkForTesting;
	bool bRetailPageHostedForTesting = false;
#endif
};
