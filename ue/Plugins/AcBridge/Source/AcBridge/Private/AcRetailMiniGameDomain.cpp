#include "AcRetailMiniGameDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcCore/AcUiDialog.h"
#include "AcFrameContext.h"
#include "AcLegacyViewDomain.h"
#include "AcMiniGameDomain.h"
#include "AcMiniGameRetailLayout.h"
#include "AcNotificationsDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailDialogSurface.h"
#include "AcRetailUiDomain.h"
#include "AcRetailWindowSurface.h"
#include "Blueprint/UserWidget.h"
#include "Engine/World.h"

#define LOCTEXT_NAMESPACE "MattekarRetailMiniGame"

namespace MiniGameRetail = AcMiniGameRetail;

void UAcRetailMiniGameDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// Both register before this domain (AcBridgeSubsystem.cpp).
	MiniGame = Owner.GetDomain<UAcMiniGameDomain>();
	Notifications = Owner.GetDomain<UAcNotificationsDomain>();
}

void UAcRetailMiniGameDomain::Deinitialize()
{
	Release();
	Surface = nullptr;
	ResignQuestion = nullptr;
	MiniGame = nullptr;
	Notifications = nullptr;
	Subsystem = nullptr;
}

void UAcRetailMiniGameDomain::OnBridgeLost()
{
	Release();
}

void UAcRetailMiniGameDomain::Release()
{
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (Surface)
	{
		if (Host)
		{
			Host->ReleaseWindow(*Surface);
		}
		Surface->Bind(nullptr);
	}
	if (ResignQuestion)
	{
		ResignQuestion->HideDialog();
	}
	Window.Reset();
	WindowAppearance.Reset();
	SelectedSquare = INDEX_NONE;
	MovingTo = INDEX_NONE;
	bResignAsked = false;
	bPageShown = false;
}

void UAcRetailMiniGameDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Legacy && Host && Host->IsHosting() && Ctx.bInWorld ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	bPageShown = false;
	if (!Appearance || !MiniGame)
	{
		if (Window || (Surface && Host && Host->IsHosted(*Surface)))
		{
			Release();
		}
		return;
	}
	// The page shows while the game's window does: from using a board until its close, a resign or a game ended before
	// play hides it. A game that ended keeps its last board up, as retail's does.
	if (!MiniGame->IsWindowShown())
	{
		if (Surface)
		{
			Host->ReleasePanelPage(*Surface);
		}
		if (ResignQuestion)
		{
			ResignQuestion->HideDialog();
		}
		SelectedSquare = INDEX_NONE;
		MovingTo = INDEX_NONE;
		bResignAsked = false;
		return;
	}
	if (!Window || WindowAppearance.Pin() != Appearance)
	{
		Release();
		Window = Appearance->CreateRetailWindow(MiniGameRetail::LayoutId, MiniGameRetail::RootKey);
		WindowAppearance = Appearance;
		if (!Window)
		{
			return;
		}
		ShowPage();
	}
	UWorld* World = Subsystem->GetWorld();
	UAcRetailWindowSurface* PageSurface = World ? EnsureSurface(*World) : nullptr;
	if (!PageSurface)
	{
		return;
	}
	PageSurface->Bind(Window);
	Refresh();
	PageSurface->Present();
	// The panels window shows this page; another page opened over it hides it, as its close button does (the game goes
	// on, and using the board shows it again).
	const TWeakObjectPtr<UAcRetailMiniGameDomain> Weak(this);
	FAcRetailPanelPageActions Actions;
	Actions.Close = [Weak]()
	{
		UAcRetailMiniGameDomain* Domain = Weak.Get();
		if (Domain && Domain->MiniGame)
		{
			Domain->MiniGame->Close();
		}
	};
	Host->HostPanelPage(*PageSurface, Window, MoveTemp(Actions));
	bPageShown = true;
	SyncResignQuestion(*Host, *Appearance);
}

UAcRetailWindowSurface* UAcRetailMiniGameDomain::EnsureSurface(UWorld& World)
{
	if (Surface)
	{
		return Surface;
	}
	Surface = CreateWidget<UAcRetailWindowSurface>(&World, UAcRetailWindowSurface::StaticClass());
	if (!Surface)
	{
		return nullptr;
	}
	const TWeakObjectPtr<UAcRetailMiniGameDomain> Weak(this);
	Surface->OnButtonClicked = [Weak](uint32 ElementId)
	{
		if (UAcRetailMiniGameDomain* Domain = Weak.Get())
		{
			Domain->HandleButton(ElementId);
		}
	};
	// The board acts on the left press, as the list's element message does.
	Surface->OnSlotPressed = [Weak](uint32 ListId, int32 Index)
	{
		UAcRetailMiniGameDomain* Domain = Weak.Get();
		if (Domain && ListId == MiniGameRetail::PieceList)
		{
			Domain->PressCell(Index);
		}
	};
	return Surface;
}

void UAcRetailMiniGameDomain::ShowPage()
{
	Window->SetVisible(MiniGameRetail::RootKey, true);
	Window->SetVisible(MiniGameRetail::PassButton, false);
	Window->SetState(MiniGameRetail::ResignButton, MiniGameRetail::ButtonNormalState);
	Window->SetState(MiniGameRetail::StalemateButton, MiniGameRetail::ButtonNormalState);
}

void UAcRetailMiniGameDomain::Refresh()
{
	SyncSelection();
	DrawBoard();
}

void UAcRetailMiniGameDomain::SyncSelection()
{
	const uint32 RefusedMoves = MiniGame->GetRefusedMoveCount();
	// A new game (or a new bridge) starts with nothing selected, even when it is already the player's turn; a Resign
	// question asked in the game before is dismissed, so its Yes cannot resign this one.
	const uint64 GameKey = MiniGame->GetGameKey();
	if (GameKey != SeenGameKey)
	{
		SeenGameKey = GameKey;
		SelectedSquare = INDEX_NONE;
		MovingTo = INDEX_NONE;
		bResignAsked = false;
	}
	if (SelectedSquare != INDEX_NONE)
	{
		const uint32 State = MiniGame->GetGameState();
		const bool bRefused = RefusedMoves != SeenRefusedMoves;
		const bool bMyMove = MiniGame->IsInGame() &&
			(State == AC_MINIGAME_STATE_MY_TURN || State == AC_MINIGAME_STATE_MOVING);
		if (bRefused || !bMyMove)
		{
			SelectedSquare = INDEX_NONE;
			MovingTo = INDEX_NONE;
		}
		else if (MovingTo != INDEX_NONE && State == AC_MINIGAME_STATE_MOVING)
		{
			// The client moved the piece and sent the move: the frame follows it until the server answers.
			SelectedSquare = MovingTo;
			MovingTo = INDEX_NONE;
		}
	}
	SeenRefusedMoves = RefusedMoves;
}

void UAcRetailMiniGameDomain::DrawBoard()
{
	const int32 Team = MiniGame->GetViewTeam();
	TArray<FAcRetailListRow> Rows;
	Rows.Reserve(MiniGameRetail::Cells);
	for (int32 Cell = 0; Cell < MiniGameRetail::Cells; ++Cell)
	{
		const int32 Square = MiniGameRetail::SquareForCell(Cell, Team);
		const uint8 Piece = MiniGame->GetSquare(Square);
		const bool bOccupied = (Piece & AC_MINIGAME_PIECE_KIND_MASK) != AC_MINIGAME_PIECE_EMPTY;
		FAcRetailListRow& Row = Rows.AddDefaulted_GetRef();
		Row.TemplateKey = MiniGameRetail::PieceTemplate;
		// A piece's icon on its cell (drawn as retail's SetMediaImage draws it); an empty cell draws nothing.
		FAcRetailListField& Icon = Row.Fields.AddDefaulted_GetRef();
		Icon.ElementId = MiniGameRetail::PieceTemplate;
		if (const uint32 IconId = MiniGame->GetPieceIconId(Piece))
		{
			Icon.SurfaceId = IconId;
		}
		// The frame shows on the selected square's cell; retail hides an empty cell, its frame with it.
		FAcRetailListField& Frame = Row.Fields.AddDefaulted_GetRef();
		Frame.ElementId = MiniGameRetail::SelectedFrame;
		Frame.bVisible = bOccupied && Square == SelectedSquare;
	}
	Window->SetLayoutList(MiniGameRetail::PieceList, MiniGameRetail::LayoutId, Rows, INDEX_NONE);
}

void UAcRetailMiniGameDomain::PressCell(int32 Cell)
{
	// Only on the player's turn (and with no request of theirs on its way).
	if (!MiniGame || !MiniGame->CanMove())
	{
		return;
	}
	const int32 Square = MiniGameRetail::SquareForCell(Cell, MiniGame->GetViewTeam());
	if (Square == INDEX_NONE)
	{
		return;
	}
	MovingTo = INDEX_NONE;
	if (SelectedSquare == INDEX_NONE)
	{
		// Nothing selected: one of the player's pieces is; any other square is ignored.
		if (MiniGame->IsOwnPiece(Square))
		{
			SelectedSquare = Square;
		}
		return;
	}
	if (Square == SelectedSquare)
	{
		SelectedSquare = INDEX_NONE;
		return;
	}
	// Any other square, another of the player's pieces too, tries the move: retail never moves the selection there.
	// Once the client has moved the piece the frame follows it (SyncSelection). Promotion is always to a queen (the
	// client's own rule).
	const int32 From = SelectedSquare;
	if (MiniGame->Move(From / MiniGameRetail::BoardSize, From % MiniGameRetail::BoardSize, Square / MiniGameRetail::BoardSize,
		Square % MiniGameRetail::BoardSize))
	{
		MovingTo = Square;
	}
	else
	{
		// The selection left on a square the server's refusal emptied tries to move nothing: retail's reason, and it
		// lets go.
		SelectedSquare = INDEX_NONE;
		if (Notifications)
		{
			Notifications->Post(UAcMiniGameDomain::MoveRefusalText(-102), EAcNotificationSeverity::Warning);
		}
	}
}

void UAcRetailMiniGameDomain::HandleButton(uint32 ElementId)
{
	if (!MiniGame)
	{
		return;
	}
	if (ElementId == MiniGameRetail::CloseButton)
	{
		// Hides the page; the game goes on.
		MiniGame->Close();
	}
	else if (ElementId == MiniGameRetail::ResignButton)
	{
		bResignAsked = true;
		ResignGameKey = MiniGame->GetGameKey();
	}
	else if (ElementId == MiniGameRetail::StalemateButton)
	{
		// Offers a stalemate or takes the offer back; the button keeps its look either way.
		if (MiniGame->IsInGame())
		{
			MiniGame->SetStalemateOffer(!MiniGame->IsStalemateOffered());
		}
		else if (Notifications)
		{
			Notifications->Post(LOCTEXT("NotPlaying", "You are not currently playing a game."));
		}
	}
}

void UAcRetailMiniGameDomain::SyncResignQuestion(UAcRetailUiDomain& Host, const IAcOriginalViewUiAppearance& Appearance)
{
	if (!ResignQuestion && bResignAsked && Subsystem && Subsystem->GetWorld())
	{
		ResignQuestion = CreateWidget<UAcRetailDialogSurface>(Subsystem->GetWorld(), UAcRetailDialogSurface::StaticClass());
		const TWeakObjectPtr<UAcRetailMiniGameDomain> Weak(this);
		ResignQuestion->OnClicked = [Weak](uint32 Button)
		{
			if (UAcRetailMiniGameDomain* Domain = Weak.Get())
			{
				Domain->AnswerResignQuestion(Button);
			}
		};
	}
	if (ResignQuestion)
	{
		const FText Question = LOCTEXT("ResignQuestion",
			"If a game is in progress, resigning will be recorded as your loss. Are you sure you want to resign?");
		ResignQuestion->Sync(&Host, &Appearance, bResignAsked, AcCore::UiConfirmationDialogRoot,
			bResignAsked ? Question.ToString() : FString());
	}
}

void UAcRetailMiniGameDomain::AnswerResignQuestion(uint32 Button)
{
	if (Button != AcCore::UiDialogYes && Button != AcCore::UiDialogNo)
	{
		return;
	}
	const bool bAsked = bResignAsked;
	bResignAsked = false;
	// Only the game the question was asked in: a question left open across games resigns nothing.
	if (Button == AcCore::UiDialogYes && bAsked && MiniGame && MiniGame->GetGameKey() == ResignGameKey)
	{
		MiniGame->Resign();
	}
}

#undef LOCTEXT_NAMESPACE
