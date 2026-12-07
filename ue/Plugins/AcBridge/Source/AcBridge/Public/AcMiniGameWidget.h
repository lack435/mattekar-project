#pragma once

#include "AcHudPanel.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitTypes.h"
#include "AcMiniGameWidget.generated.h"

class UAcMiniGameDomain;
class UAcUiButton;
class UAcUiConfirmation;
class UAcUiItemSlot;
class UAcUiWindowFrame;
class USizeBox;
class UTextBlock;
class UTexture2D;
class UUniformGridPanel;

/**
 * #3225: the Chess window on the kit (ADR 0046), centred on screen while retail's chess board is up. The frame's title
 * ("Chess") and close (the window hook: it hides retail's window too, and the game goes on); a status line (whose turn,
 * or how the game ended, in retail's words); the 8x8 board seen from the player's side (team 1 sees it turned 180
 * degrees, as retail's), its squares light and dark from the theme's document tokens, each piece retail's own icon. On
 * the player's turn a square that takes a click washes a lighter blue under the pointer, a click on one of their
 * pieces selects it (the kit's selected ring over a blue wash), a click on
 * another square moves it there, a click on it again lets go; the squares the last move changed are washed green. The
 * footer holds "Offer stalemate" ("Withdraw stalemate offer" once offered) and "Resign", which asks retail's question first; its line
 * says a refused move in retail's words.
 *
 * It holds no authority: every request goes to the mini-game domain (UAcMiniGameDomain), which owns it and refreshes it.
 */
UCLASS()
class ACBRIDGE_API UAcMiniGameWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcMiniGameWidget(const FObjectInitializer& ObjectInitializer);

	/** Send the window's requests to Domain (null detaches). */
	void SetMiniGameDomain(UAcMiniGameDomain* InDomain) { Domain = InDomain; }
	/** Show the board, or collapse while the domain hides the window. */
	void Refresh();

	/** The square at board coordinates (x the file, y the rank, 0-7); tooling names it MiniGameSquareE2. */
	UAcUiItemSlot* GetSquare(int32 X, int32 Y) const;
	/** Where the square at (X, Y) is drawn: its row (0 at the top) and column (0 at the left). */
	FIntPoint GetDisplayCell(int32 X, int32 Y) const;
	/** The selected square (x * 8 + y), or INDEX_NONE. */
	int32 GetSelectedSquare() const { return SelectedSquare; }
	/** A square was clicked (tests, tooling): as the pointer's click on it. */
	void ClickSquare(int32 X, int32 Y);
	FText GetTurnLine() const;
	UAcUiButton* GetStalemateButton() const { return StalemateButton; }
	UAcUiButton* GetResignButton() const { return ResignButton; }
	UAcUiConfirmation* GetResignPrompt() const { return ResignPrompt; }

	/** The square at display row and column for a player of ViewTeam: board coordinates (x, y). */
	static FIntPoint BoardSquareAt(int32 Row, int32 Column, int32 ViewTeam);

protected:
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeConstruct() override;
	void NativeDestruct() override;

private:
	/** Put each square at its place for the side the board is seen from. */
	void ApplyOrientation(int32 ViewTeam);
	void ApplySquares();
	void ApplyFooter();
	/** A dark square (a1 is dark). */
	static bool IsDarkSquare(int32 X, int32 Y) { return ((X + Y) % 2) == 0; }
	void HandleSquareClicked(UAcUiItemSlot& Square, const FAcUiPayload& Payload);
	void HandleSquareHovered(UAcUiItemSlot& Square, const FAcUiPayload& Payload);
	void HandleSquareUnhovered(UAcUiItemSlot& Square, const FAcUiPayload& Payload);
	void HandleStalemateClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleResignClicked(UAcUiButton& Button, const FAcUiPayload& Payload);
	void HandleResignConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload);

	UPROPERTY(Transient) TObjectPtr<UAcMiniGameDomain> Domain = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> Frame = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiWindowFrame> WindowChrome = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> TurnText = nullptr;
	UPROPERTY(Transient) TObjectPtr<UUniformGridPanel> Board = nullptr;
	/** The 64 squares, [x * 8 + y], named by place (MiniGameSquareA1 .. MiniGameSquareH8). */
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiItemSlot>> Squares;
	UPROPERTY(Transient) TObjectPtr<USizeBox> FooterBox = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiConfirmation> ResignPrompt = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> StalemateButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> ResignButton = nullptr;
	/** The art each square shows now, so an unchanged square is not repainted. */
	TArray<FAcUiItemArt> ShownArt;
	int32 SelectedSquare = INDEX_NONE;
	/** The square under the pointer (x * 8 + y), or INDEX_NONE; washed while a click on it would do something. */
	int32 HoveredSquare = INDEX_NONE;
	/** The board revision the selection was made on: a new board lets go of it. */
	uint32 SelectionRevision = 0u;
	/** The side the squares are placed for (INDEX_NONE: not placed yet). */
	int32 PlacedViewTeam = INDEX_NONE;
	bool bShownBefore = false;
};
