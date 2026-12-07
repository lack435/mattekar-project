#pragma once

#include "AcDomain.h"
#include "Templates/SharedPointer.h"
#include "AcRetailMiniGameDomain.generated.h"

class IAcOriginalViewRetailWindow;
class IAcOriginalViewUiAppearance;
class UAcBridgeSubsystem;
class UAcMiniGameDomain;
class UAcNotificationsDomain;
class UAcRetailDialogSurface;
class UAcRetailUiDomain;
class UAcRetailWindowSurface;
class UWorld;

/**
 * #5403: retail's Game Center page (gmMiniGameUI, the panels window's page 9) on Original View's retail UI host, drawn
 * from the player's DATs (re/wire/ui-minigame.md): the chess board as retail draws it, its click-click moves and its
 * Resign and Stalemate buttons. It shows while the mini-game domain's window does (using a game board shows it; its
 * close button, a resign or a game ended before play hides it) and plays through that domain's requests, which judge
 * nothing themselves. The Chess window stands down meanwhile. Registered after the mini-game domain it reads and the
 * retail UI host (ADR 0010).
 */
UCLASS()
class ACBRIDGE_API UAcRetailMiniGameDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	/** Whether the Game Center page shows on the host this frame. */
	bool IsPageShown() const { return bPageShown; }

private:
	friend struct FAcRetailMiniGamePageFixture;

	void Release();
	UAcRetailWindowSurface* EnsureSurface(UWorld& World);
	/** The page as PostInit leaves it: shown, Pass hidden, Resign and Stalemate in their normal state. */
	void ShowPage();
	/** The selection as retail keeps it, then the board drawn (the redraw). */
	void Refresh();
	/**
	 * The selection follows a move the client made to its square; it lets go when the move was refused before it was
	 * sent, or once it is no longer the player's move (the server took it, or the game ended). A move the server refused
	 * leaves it set, as retail's undo does.
	 */
	void SyncSelection();
	/** The 64 cells: each square's piece icon on its cell, empty cells blank, the frame on the selected piece's cell. */
	void DrawBoard();
	/** GameBoardGrid::HandleMousePresses: a press on the list's cell Cell. */
	void PressCell(int32 Cell);
	void HandleButton(uint32 ElementId);
	void SyncResignQuestion(UAcRetailUiDomain& Host, const IAcOriginalViewUiAppearance& Appearance);
	void AnswerResignQuestion(uint32 Button);

	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcMiniGameDomain> MiniGame = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcNotificationsDomain> Notifications = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailWindowSurface> Surface = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcRetailDialogSurface> ResignQuestion = nullptr;
	TSharedPtr<IAcOriginalViewRetailWindow> Window;
	/** The appearance the page was drawn from; a new one draws it again. */
	TWeakPtr<const IAcOriginalViewUiAppearance> WindowAppearance;
	/** The square (x * 8 + y) selected, or INDEX_NONE. */
	int32 SelectedSquare = INDEX_NONE;
	/** The square a move sent from the selection goes to, until the client has moved the piece there. */
	int32 MovingTo = INDEX_NONE;
	/** The mini-game domain's refused-move count when the selection was last checked. */
	uint32 SeenRefusedMoves = 0u;
	/** The game (UAcMiniGameDomain::GetGameKey) the selection was made in. */
	uint64 SeenGameKey = 0u;
	/** The game Resign's question was asked in: its Yes resigns only that one. */
	uint64 ResignGameKey = 0u;
	/** Resign's question is up (one at a time). */
	bool bResignAsked = false;
	bool bPageShown = false;
};
