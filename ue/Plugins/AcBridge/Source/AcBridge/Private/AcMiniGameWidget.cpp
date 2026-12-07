#include "AcMiniGameWidget.h"

#include "AcInventoryHelpers.h"
#include "AcMiniGameDomain.h"
#include "AcTextStyle.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScaleBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/UniformGridPanel.h"
#include "Components/UniformGridSlot.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

#define LOCTEXT_NAMESPACE "MattekarMiniGame"

static const FName GAcMiniGameWidgetPanelId(TEXT("MiniGame"));
/** The registry's sizes when its row is missing (never in practice). */
static const FVector2D GAcMiniGameFallbackSize(440.0, 540.0);
static const FVector2D GAcMiniGameFallbackMinimum(360.0, 460.0);
/** A square at the board's own size: retail's 32 px piece art at the loot window's slot size. The board scales with the
 * window (a scale box), so a resize grows or shrinks every square together. */
static constexpr int32 GAcMiniGameSquareSize = 48;
static constexpr int32 GAcMiniGameFiles = 8;
static constexpr float GAcMiniGameTurnGap = 8.0f;
/**
 * The last move's squares: their own colour, this far toward green (color.positive), the usual chess last-move tint.
 * Horn is too close to the vellum to read on a light square.
 */
static constexpr float GAcMiniGameLastMoveMix = 0.55f;
/**
 * The picked-up piece's square: its own colour, this far toward the page's selection (document.selection, a vivid blue),
 * a hue apart from the last move's green. The piece covers most of its square, so only a strong colour reads in the
 * margin left: the kit's horn ring alone, and a pale blue (color.info) wash, were both lost on the vellum.
 */
static constexpr float GAcMiniGameSelectedMix = 0.75f;
/**
 * The square under the pointer, while a click on it would do something: the same blue, lighter than the held piece's,
 * so the two stay apart. The kit's own hover wash (slot.hoverWash, a faint light veil) is lost on the vellum.
 */
static constexpr float GAcMiniGameHoveredMix = 0.45f;
/** The footer's prompt takes the frame's whole footer while it asks (the window frame clamps it). */
static constexpr float GAcMiniGamePromptMinWidth = 4096.0f;

UAcMiniGameWidget::UAcMiniGameWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = GAcMiniGameWidgetPanelId;
}

FIntPoint UAcMiniGameWidget::BoardSquareAt(int32 Row, int32 Column, int32 ViewTeam)
{
	// White's view: file a on the left, rank 1 at the bottom. Black's (team 1) is the same board turned 180 degrees,
	// as retail's GameBoardGrid flips it for the player's side.
	return ViewTeam == 1 ? FIntPoint(GAcMiniGameFiles - 1 - Column, Row)
		: FIntPoint(Column, GAcMiniGameFiles - 1 - Row);
}

TSharedRef<SWidget> UAcMiniGameWidget::RebuildWidget()
{
	if (!WidgetTree->RootWidget)
	{
		UWidgetTree& Tree = *WidgetTree;
		UCanvasPanel* Canvas = Tree.ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("MiniGameCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Tree.RootWidget = Canvas;
		// ADR 0046 P3: the registry gives the window's outer size and its minimum.
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(GAcMiniGameWidgetPanelId);
		const FVector2D DefaultSize = Descriptor && Descriptor->DefaultSize.X > 0.0
			? Descriptor->DefaultSize : GAcMiniGameFallbackSize;
		const FVector2D MinSize = Descriptor && Descriptor->MinSize.X > 0.0 ? Descriptor->MinSize : GAcMiniGameFallbackMinimum;
		Frame = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("MiniGameFrame"));
		Frame->SetWidthOverride(static_cast<float>(DefaultSize.X));
		Frame->SetHeightOverride(static_cast<float>(DefaultSize.Y));
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Only where the window manager has no placement for it (it opens centred on screen).
			FrameSlot->SetAnchors(FAnchors(0.5f, 0.5f));
			FrameSlot->SetAlignment(FVector2D(0.5, 0.5));
			FrameSlot->SetAutoSize(true);
		}
		SetHudLayoutRoot(Frame);
		SetHudResizableRoot(Frame, MinSize);
		WindowChrome = Tree.ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(), TEXT("MiniGameWindowFrame"));
		WindowChrome->SetTitle(LOCTEXT("WindowTitle", "Chess"));
		Frame->AddChild(WindowChrome);

		UVerticalBox* Body = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("MiniGameBody"));
		WindowChrome->AddChild(Body);
		TurnText = AcInventoryHelpers::MakeInventoryText(&Tree, TEXT("MiniGameStatus"), FText::GetEmpty(), 0,
			AcTextStyle::Text(), AcTextStyle::EAcTextRole::Heading);
		TurnText->SetAutoWrapText(true);
		if (UVerticalBoxSlot* TurnSlot = Body->AddChildToVerticalBox(TurnText))
		{
			TurnSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcMiniGameTurnGap));
		}
		// The board at its own size, scaled to the room the window gives it.
		UScaleBox* Scale = Tree.ConstructWidget<UScaleBox>(UScaleBox::StaticClass(), TEXT("MiniGameBoardScale"));
		Scale->SetStretch(EStretch::ScaleToFit);
		Scale->SetStretchDirection(EStretchDirection::Both);
		if (UVerticalBoxSlot* ScaleSlot = Body->AddChildToVerticalBox(Scale))
		{
			ScaleSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			ScaleSlot->SetHorizontalAlignment(HAlign_Center);
			ScaleSlot->SetVerticalAlignment(VAlign_Center);
		}
		USizeBox* BoardBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("MiniGameBoardBox"));
		BoardBox->SetWidthOverride(static_cast<float>(GAcMiniGameSquareSize * GAcMiniGameFiles));
		BoardBox->SetHeightOverride(static_cast<float>(GAcMiniGameSquareSize * GAcMiniGameFiles));
		Scale->AddChild(BoardBox);
		Board = Tree.ConstructWidget<UUniformGridPanel>(UUniformGridPanel::StaticClass(), TEXT("MiniGameBoard"));
		Board->SetSlotPadding(FMargin(0.0f));
		BoardBox->AddChild(Board);
		Squares.Reset();
		for (int32 X = 0; X < GAcMiniGameFiles; ++X)
		{
			for (int32 Y = 0; Y < GAcMiniGameFiles; ++Y)
			{
				// Named by place, as the player reads it: MiniGameSquareE2.
				const FString Name = FString::Printf(TEXT("MiniGameSquare%c%c"), TEXT('A') + X, TEXT('1') + Y);
				UAcUiItemSlot* Square = Tree.ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(), *Name);
				Square->SetTileSize(GAcMiniGameSquareSize);
				FAcUiPayload Payload;
				Payload.Id = X * GAcMiniGameFiles + Y;
				Square->SetPayload(Payload);
				Square->OnSlotClicked().AddUObject(this, &UAcMiniGameWidget::HandleSquareClicked);
				Square->OnSlotHovered().AddUObject(this, &UAcMiniGameWidget::HandleSquareHovered);
				Square->OnSlotUnhovered().AddUObject(this, &UAcMiniGameWidget::HandleSquareUnhovered);
				Squares.Add(Square);
			}
		}
		ShownArt.Reset();
		ShownArt.SetNum(Squares.Num());
		PlacedViewTeam = INDEX_NONE;
		ApplyOrientation(0);

		// The footer: the stalemate offer and Resign, which asks retail's question in their place.
		FooterBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("MiniGameFooter"));
		ResignPrompt = Tree.ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(), TEXT("MiniGameResignPrompt"));
		ResignPrompt->SetCancelLabel(LOCTEXT("ResignNo", "No"));
		ResignPrompt->OnPayloadConfirmed().AddUObject(this, &UAcMiniGameWidget::HandleResignConfirmed);
		FooterBox->AddChild(ResignPrompt);
		UHorizontalBox* Actions = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("MiniGameFooterActions"));
		ResignPrompt->AddChild(Actions);
		StalemateButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("MiniGameStalemate"));
		StalemateButton->SetRole(EAcUiButtonRole::Secondary);
		StalemateButton->SetLabel(LOCTEXT("OfferStalemate", "Offer stalemate"));
		StalemateButton->OnPayloadClicked().AddUObject(this, &UAcMiniGameWidget::HandleStalemateClicked);
		if (UHorizontalBoxSlot* StalemateSlot = Actions->AddChildToHorizontalBox(StalemateButton))
		{
			StalemateSlot->SetPadding(FMargin(0.0f, 0.0f, AcUiKitMetrics::ConfirmationButtonGap, 0.0f));
			StalemateSlot->SetVerticalAlignment(VAlign_Center);
		}
		ResignButton = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("MiniGameResign"));
		ResignButton->SetRole(EAcUiButtonRole::Secondary);
		ResignButton->SetLabel(LOCTEXT("Resign", "Resign"));
		ResignButton->OnPayloadClicked().AddUObject(this, &UAcMiniGameWidget::HandleResignClicked);
		if (UHorizontalBoxSlot* ResignSlot = Actions->AddChildToHorizontalBox(ResignButton))
		{
			ResignSlot->SetVerticalAlignment(VAlign_Center);
		}
		WindowChrome->SetFooterActions(FooterBox);
		SelectedSquare = INDEX_NONE;
		bShownBefore = false;
	}
	return Super::RebuildWidget();
}

void UAcMiniGameWidget::NativeConstruct()
{
	Super::NativeConstruct();
	// The squares' colours and the status line follow the theme and contrast.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]()
	{
		for (FAcUiItemArt& Art : ShownArt)
		{
			Art = FAcUiItemArt();
		}
		Refresh();
	});
	Refresh();
}

void UAcMiniGameWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	Super::NativeDestruct();
}

void UAcMiniGameWidget::ApplyOrientation(int32 ViewTeam)
{
	if (!Board || PlacedViewTeam == ViewTeam)
	{
		return;
	}
	PlacedViewTeam = ViewTeam;
	Board->ClearChildren();
	for (int32 Row = 0; Row < GAcMiniGameFiles; ++Row)
	{
		for (int32 Column = 0; Column < GAcMiniGameFiles; ++Column)
		{
			const FIntPoint Square = BoardSquareAt(Row, Column, ViewTeam);
			if (UUniformGridSlot* GridSlot = Board->AddChildToUniformGrid(Squares[Square.X * GAcMiniGameFiles + Square.Y],
				Row, Column))
			{
				GridSlot->SetHorizontalAlignment(HAlign_Fill);
				GridSlot->SetVerticalAlignment(VAlign_Fill);
			}
		}
	}
}

void UAcMiniGameWidget::Refresh()
{
	if (!Domain || !Domain->IsWindowShown())
	{
		SetVisibility(ESlateVisibility::Collapsed);
		bShownBefore = false;
		return;
	}
	// The widget owns a viewport-sized canvas: it stays out of the hit-test path outside the painted frame.
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	if (!WindowChrome || !TurnText || Squares.Num() != GAcMiniGameFiles * GAcMiniGameFiles)
	{
		return;
	}
	const FText Turn = Domain->GetTurnText();
	if (!TurnText->GetText().EqualTo(Turn))
	{
		TurnText->SetText(Turn);
		// #2475: a status line that wraps differently lays the window out on its next paint.
		RequestLayoutSettle();
	}
	TurnText->SetColorAndOpacity(FSlateColor(AcUiKitStyle::ToneColor(Domain->GetTurnTone(),
		AcUiPresentation::IsHighContrast())));
	ApplyOrientation(Domain->GetViewTeam());
	ApplySquares();
	ApplyFooter();
	if (!bShownBefore)
	{
		RequestLayoutSettle();
		bShownBefore = true;
	}
}

void UAcMiniGameWidget::ApplySquares()
{
	// A new board (a move, the opponent's answer, a new game) lets go of the selection, and so does the turn passing.
	if (SelectedSquare != INDEX_NONE && (SelectionRevision != Domain->GetBoardRevision() || !Domain->CanMove() ||
		!Domain->IsOwnPiece(SelectedSquare)))
	{
		SelectedSquare = INDEX_NONE;
	}
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const FAcUiResolvedTheme& Theme = AcUiTheme::Get();
	// The board is a document: vellum and its rule's brown, both readable under retail's white and black pieces.
	const FLinearColor Light = Theme.Get(TEXT("document.ground"), bHighContrast);
	const FLinearColor Dark = Theme.Get(TEXT("document.rule"), bHighContrast);
	const FLinearColor LastMoveTint = Theme.Get(TEXT("color.positive"), bHighContrast);
	const FLinearColor SelectedTint = Theme.Get(TEXT("document.selection"), bHighContrast);
	const bool bCanMove = Domain->CanMove();
	for (int32 X = 0; X < GAcMiniGameFiles; ++X)
	{
		for (int32 Y = 0; Y < GAcMiniGameFiles; ++Y)
		{
			const int32 Index = X * GAcMiniGameFiles + Y;
			UAcUiItemSlot& Square = *Squares[Index];
			const uint8 Piece = Domain->GetSquare(Index);
			FAcUiItemArt Art;
			const FLinearColor Ground = IsDarkSquare(X, Y) ? Dark : Light;
			// On the player's turn: their own pieces, and with one picked up every square (where it goes, or itself to
			// let go of it). Otherwise nothing on the board takes a click.
			const bool bActionable = bCanMove && (SelectedSquare != INDEX_NONE || Domain->IsOwnPiece(Index));
			// The picked-up piece's square wins over the hovered one, and both over the last move's.
			Art.BackdropColor = Index == SelectedSquare ? FMath::Lerp(Ground, SelectedTint, GAcMiniGameSelectedMix)
				: Index == HoveredSquare && bActionable ? FMath::Lerp(Ground, SelectedTint, GAcMiniGameHoveredMix)
				: Domain->IsLastMoveSquare(Index) ? FMath::Lerp(Ground, LastMoveTint, GAcMiniGameLastMoveMix) : Ground;
			Art.BackdropColor.A = 1.0f;
			if ((Piece & AC_MINIGAME_PIECE_KIND_MASK) != AC_MINIGAME_PIECE_EMPTY)
			{
				Art.Base = Domain->ResolvePieceIcon(Piece);
				// A piece is never invisible: with no art yet it shows the kit's missing-art mark.
				Art.bMissingBase = !Art.Base;
			}
			FAcUiItemArt& Shown = ShownArt[Index];
			if (Shown.Base != Art.Base || Shown.bMissingBase != Art.bMissingBase || !Shown.BackdropColor.Equals(Art.BackdropColor) ||
				Square.IsEmpty())
			{
				Square.SetArt(Art);
				Shown = Art;
			}
			Square.SetSelected(Index == SelectedSquare);
			if (Square.GetIsEnabled() != bActionable)
			{
				Square.SetIsEnabled(bActionable);
			}
		}
	}
}

void UAcMiniGameWidget::ApplyFooter()
{
	const bool bInGame = Domain->IsInGame();
	const bool bBusy = Domain->IsBusy();
	const bool bAsking = ResignPrompt && ResignPrompt->IsPending();
	if (bAsking && !bInGame)
	{
		// The game ended under the question: nothing is left to resign.
		ResignPrompt->Dismiss();
	}
	const bool bOffered = Domain->IsStalemateOffered();
	StalemateButton->SetLabel(bOffered ? LOCTEXT("WithdrawStalemate", "Withdraw stalemate offer")
		: LOCTEXT("OfferStalemate", "Offer stalemate"));
	StalemateButton->SetIsEnabled(bInGame && !bBusy);
	StalemateButton->SetTooltip(!bInGame ? LOCTEXT("NoGameTooltip", "No game is in progress.")
		: bBusy ? LOCTEXT("Busy", "Waiting for the game.")
		: bOffered ? LOCTEXT("WithdrawTooltip", "Take back your stalemate offer.")
		: LOCTEXT("OfferTooltip", "Offer to end the game in a stalemate. It ends that way if your opponent offers one too."),
		true);
	ResignButton->SetIsEnabled(bInGame && !bBusy);
	ResignButton->SetTooltip(!bInGame ? LOCTEXT("NoGameTooltip", "No game is in progress.")
		: bBusy ? LOCTEXT("Busy", "Waiting for the game.")
		: LOCTEXT("ResignTooltip", "Leave the game. A game in progress is recorded as your loss."), true);
	if (FooterBox)
	{
		if (ResignPrompt && ResignPrompt->IsPending())
		{
			FooterBox->SetMinDesiredWidth(GAcMiniGamePromptMinWidth);
		}
		else
		{
			FooterBox->ClearMinDesiredWidth();
		}
	}
	WindowChrome->SetStatus(Domain->GetStatus(), Domain->GetStatusTone());
}

UAcUiItemSlot* UAcMiniGameWidget::GetSquare(int32 X, int32 Y) const
{
	const int32 Index = X * GAcMiniGameFiles + Y;
	return X >= 0 && X < GAcMiniGameFiles && Y >= 0 && Y < GAcMiniGameFiles && Squares.IsValidIndex(Index)
		? Squares[Index].Get() : nullptr;
}

FIntPoint UAcMiniGameWidget::GetDisplayCell(int32 X, int32 Y) const
{
	const UAcUiItemSlot* Square = GetSquare(X, Y);
	const UUniformGridSlot* GridSlot = Square ? Cast<UUniformGridSlot>(Square->Slot) : nullptr;
	return GridSlot ? FIntPoint(GridSlot->GetRow(), GridSlot->GetColumn()) : FIntPoint(INDEX_NONE, INDEX_NONE);
}

FText UAcMiniGameWidget::GetTurnLine() const
{
	return TurnText ? TurnText->GetText() : FText::GetEmpty();
}

void UAcMiniGameWidget::ClickSquare(int32 X, int32 Y)
{
	if (UAcUiItemSlot* Square = GetSquare(X, Y); Square && Square->GetIsEnabled())
	{
		HandleSquareClicked(*Square, Square->GetPayload());
	}
}

void UAcMiniGameWidget::HandleSquareClicked(UAcUiItemSlot& Square, const FAcUiPayload& Payload)
{
	(void)Square;
	const int32 Index = static_cast<int32>(Payload.Id);
	if (!Domain || !Domain->CanMove() || Index < 0 || Index >= GAcMiniGameFiles * GAcMiniGameFiles)
	{
		return;
	}
	if (SelectedSquare == Index)
	{
		// The picked-up piece again: let go of it.
		SelectedSquare = INDEX_NONE;
	}
	else if (Domain->IsOwnPiece(Index))
	{
		// One of yours: pick it up (instead of the one held, if any).
		SelectedSquare = Index;
		SelectionRevision = Domain->GetBoardRevision();
	}
	else if (SelectedSquare != INDEX_NONE)
	{
		// Anywhere else: move the held piece there; the client's rules judge it.
		const int32 From = SelectedSquare;
		SelectedSquare = INDEX_NONE;
		Domain->Move(From / GAcMiniGameFiles, From % GAcMiniGameFiles, Index / GAcMiniGameFiles,
			Index % GAcMiniGameFiles);
	}
	Refresh();
}

void UAcMiniGameWidget::HandleSquareHovered(UAcUiItemSlot& Square, const FAcUiPayload& Payload)
{
	(void)Square;
	HoveredSquare = static_cast<int32>(Payload.Id);
	Refresh();
}

void UAcMiniGameWidget::HandleSquareUnhovered(UAcUiItemSlot& Square, const FAcUiPayload& Payload)
{
	(void)Square;
	if (HoveredSquare == static_cast<int32>(Payload.Id))
	{
		HoveredSquare = INDEX_NONE;
		Refresh();
	}
}

void UAcMiniGameWidget::HandleStalemateClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	if (Domain)
	{
		Domain->SetStalemateOffer(!Domain->IsStalemateOffered());
	}
}

void UAcMiniGameWidget::HandleResignClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	(void)Payload;
	if (!Domain || !Domain->IsInGame() || !ResignPrompt)
	{
		return;
	}
	// Retail's question first (gmMiniGameUI's resign dialog), Yes and No.
	ResignPrompt->Ask(LOCTEXT("ResignQuestion",
		"If a game is in progress, resigning will be recorded as your loss. Are you sure you want to resign?"),
		LOCTEXT("ResignYes", "Yes"), EAcUiButtonRole::Destructive, FAcUiPayload(), EAcUiClaim::Confirmation);
	Refresh();
}

void UAcMiniGameWidget::HandleResignConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	(void)Prompt;
	(void)Payload;
	if (Domain)
	{
		Domain->Resign();
	}
}

#undef LOCTEXT_NAMESPACE
