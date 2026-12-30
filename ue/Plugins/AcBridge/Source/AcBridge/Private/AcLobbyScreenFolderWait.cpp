#include "AcLobbyScreen.h"

#include "AcCharacterScreenStyle.h"
#include "AcLobbyDomain.h"
#include "AcLobbyStore.h"
#include "AcPreWorldScreenInternal.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcWaitingFolders.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ProgressBar.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "InputCoreTypes.h"

#define LOCTEXT_NAMESPACE "MattekarLobby"

// #10296: a login to a server whose game data folder is not ready waits here. Cancel ends the login only; Setup goes
// on. It lies over the whole lobby and keeps the keyboard, the pad and the pointer while it is up.

static constexpr float DialogWidth = 680.0f;
static constexpr float DialogPadding = 32.0f;
static constexpr float DialogButtonWidth = 172.0f;
static constexpr float DialogButtonHeight = 44.0f;
static constexpr float DialogBarHeight = 15.0f;
static constexpr float DialogShade = 0.6f;

/** The dialog and its buttons grow with the text, within what a small screen holds. */
static float FindDialogScale()
{
	return FMath::Clamp(AcUiPresentation::GetTextScale(), 1.0f, 1.3f);
}

void UAcLobbyScreen::BuildFolderWait()
{
	using namespace AcCharacterScreenStyle;
	UWidgetTree& Tree = *WidgetTree;
	UOverlay* Layer = Tree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("LobbyWaitLayer"));
	Layer->SetVisibility(ESlateVisibility::Collapsed);
	FolderWaitLayer = Layer;
	UOverlaySlot* LayerSlot = CastChecked<UOverlay>(CastChecked<UBorder>(Tree.FindWidget(TEXT("LobbyBackdrop")))->GetContent())
		->AddChildToOverlay(Layer);
	LayerSlot->SetHorizontalAlignment(HAlign_Fill);
	LayerSlot->SetVerticalAlignment(VAlign_Fill);
	// The layout without a scene stands in a little from the edges; the shade does not.
	LayerSlot->SetPadding(Stage ? FMargin(0.0f) : FMargin(-8.0f));

	UBorder* Shade = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("LobbyWaitShade"));
	Shade->SetBrushColor(FLinearColor(0.0f, 0.0f, 0.0f, DialogShade));
	UOverlaySlot* ShadeSlot = Layer->AddChildToOverlay(Shade);
	ShadeSlot->SetHorizontalAlignment(HAlign_Fill);
	ShadeSlot->SetVerticalAlignment(VAlign_Fill);

	FolderWaitWidth = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LobbyWaitWidth"));
	UOverlaySlot* PanelSlot = Layer->AddChildToOverlay(FolderWaitWidth);
	PanelSlot->SetHorizontalAlignment(HAlign_Center);
	PanelSlot->SetVerticalAlignment(VAlign_Center);
	FolderWaitPanel = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("LobbyWaitPanel"));
	FolderWaitPanel->SetPadding(FMargin(DialogPadding, DialogPadding * 0.75f));
	FolderWaitWidth->SetContent(FolderWaitPanel);
	UVerticalBox* Column = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("LobbyWaitColumn"));
	FolderWaitPanel->SetContent(Column);

	UTextBlock* Note = nullptr;
	Column->AddChildToVerticalBox(MakeHeading(Tree, TEXT("LobbyWaitHeading"), FText::GetEmpty(), Note));
	Note->SetVisibility(ESlateVisibility::Collapsed);
	FolderWaitTitle = CastChecked<UTextBlock>(Tree.FindWidget(TEXT("LobbyWaitHeadingTitle")));
	FolderWaitTitle->SetAutoWrapText(true);

	const auto MakeText = [&Tree](const TCHAR* Name, AcTextStyle::EAcTextRole Role, int32 Size)
	{
		return AcTextStyle::MakeText(&Tree, FName(Name), FText::GetEmpty(), Role, AcTextStyle::EAcTextSurface::Shell, Size);
	};
	FolderWaitText = MakeText(TEXT("LobbyWaitText"), AcTextStyle::EAcTextRole::Body, BodySize);
	FolderWaitText->SetAutoWrapText(true);
	Column->AddChildToVerticalBox(FolderWaitText)->SetPadding(FMargin(0.0f, 14.0f, 0.0f, 0.0f));

	UVerticalBox* Progress = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("LobbyWaitProgress"));
	FolderWaitProgress = Progress;
	Column->AddChildToVerticalBox(Progress)->SetPadding(FMargin(0.0f, 24.0f, 0.0f, 0.0f));
	USizeBox* BarHeight = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LobbyWaitBarHeight"));
	BarHeight->SetHeightOverride(DialogBarHeight);
	FolderWaitBar = Tree.ConstructWidget<UProgressBar>(UProgressBar::StaticClass(), TEXT("LobbyWaitBar"));
	FolderWaitBar->SetFillColorAndOpacity(FLinearColor::White);
	FolderWaitBar->SetBorderPadding(FVector2D(1.0, 1.0));
	BarHeight->SetContent(FolderWaitBar);
	Progress->AddChildToVerticalBox(BarHeight);
	UHorizontalBox* Line = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("LobbyWaitLine"));
	Progress->AddChildToVerticalBox(Line)->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 0.0f));
	FolderWaitStep = MakeText(TEXT("LobbyWaitStep"), AcTextStyle::EAcTextRole::Caption, CaptionSize);
	AcTextStyle::RegisterTextColor(FolderWaitStep, AcTextStyle::EAcPaletteRole::TextMuted);
	Line->AddChildToHorizontalBox(FolderWaitStep)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	FolderWaitPercent = MakeText(TEXT("LobbyWaitPercent"), AcTextStyle::EAcTextRole::Caption, CaptionSize);
	FolderWaitPercent->SetAutoWrapText(false);
	AcTextStyle::RegisterTextColor(FolderWaitPercent, AcTextStyle::EAcPaletteRole::Text);
	Line->AddChildToHorizontalBox(FolderWaitPercent)->SetPadding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));

	UHorizontalBox* Buttons = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("LobbyWaitButtons"));
	UVerticalBoxSlot* ButtonsSlot = Column->AddChildToVerticalBox(Buttons);
	ButtonsSlot->SetHorizontalAlignment(HAlign_Right);
	ButtonsSlot->SetPadding(FMargin(0.0f, 32.0f, 0.0f, 0.0f));
	const auto AddButton = [&Tree, Buttons](const TCHAR* Name, const FText& Label, EAcUiButtonRole Role, UAcUiButton*& OutButton)
	{
		OutButton = AcPreWorldScreenPrivate::MakeShellButton(Tree, FName(Name), Label, Role);
		USizeBox* Box = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(FString(Name) + TEXT("Box")));
		Box->SetContent(OutButton);
		Buttons->AddChildToHorizontalBox(Box)->SetPadding(
			FMargin(Buttons->GetChildrenCount() > 1 ? 12.0f : 0.0f, 0.0f, 0.0f, 0.0f));
		return Box;
	};
	UAcUiButton* Close = nullptr;
	AddButton(TEXT("LobbyWaitClose"), LOCTEXT("CancelLogin", "Cancel"), EAcUiButtonRole::Secondary, Close);
	Close->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleFolderWaitClose);
	FolderWaitClose = Close;
	UAcUiButton* Retry = nullptr;
	FolderWaitRetryBox = AddButton(TEXT("LobbyWaitRetry"), LOCTEXT("FolderWaitRetry", "Try Again"), EAcUiButtonRole::Primary, Retry);
	Retry->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleFolderWaitRetry);
	FolderWaitRetry = Retry;

	PaintFolderWait();
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(FolderWaitPanel.Get(), [this]() { PaintFolderWait(); });
}

void UAcLobbyScreen::PaintFolderWait()
{
	AcCharacterScreenStyle::PaintPanel(*FolderWaitPanel);
	// Over a screen full of words it lets nothing through.
	FSlateBrush Backing = FolderWaitPanel->Background;
	Backing.TintColor = FSlateColor(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Panel).CopyWithNewOpacity(1.0f));
	FolderWaitPanel->SetBrush(Backing);
	FolderWaitBar->SetWidgetStyle(AcUiKitStyle::MakeProgressStyle(DialogBarHeight, AcUiPresentation::IsHighContrast()));
	for (const UAcUiButton* Button : {FolderWaitClose.Get(), FolderWaitRetry.Get()})
	{
		USizeBox* const Box = CastChecked<USizeBox>(Button->GetParent());
		Box->SetWidthOverride(DialogButtonWidth * FindDialogScale());
		Box->SetHeightOverride(DialogButtonHeight * FindDialogScale());
	}
}

void UAcLobbyScreen::PresentFolderWait(float ViewWidth)
{
	const FAcFolderWait* const Wait = Domain ? Domain->GetFolderWait() : nullptr;
	if (!Wait)
	{
		if (FolderWaitShown)
		{
			FolderWaitShown.Reset();
			FolderWaitLayer->SetVisibility(ESlateVisibility::Collapsed);
			bFocusPending = true;
		}
		return;
	}
	const float Width = DialogWidth * FindDialogScale();
	FolderWaitWidth->SetWidthOverride(FMath::Min(Width, FMath::Max(1.0f, ViewWidth - 2.0f * AcCharacterScreenStyle::SmallMargin)));
	const FAcFolderStatus& Status = Wait->Status;
	const bool bFailed = Status.State == EAcFolderState::Failed;
	const bool bWasFailed = FolderWaitShown && FolderWaitShown->Status.State == EAcFolderState::Failed;
	if (FolderWaitShown && bFailed == bWasFailed && Status.Percent == FolderWaitShown->Status.Percent &&
		Status.Step == FolderWaitShown->Status.Step && Status.Reason == FolderWaitShown->Status.Reason &&
		Wait->ServerName == FolderWaitShown->ServerName)
	{
		return;
	}
	if (!FolderWaitShown || bFailed != bWasFailed)
	{
		StopTurningFigure();
		FolderWaitLayer->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		// Hidden, not gone, so that the dialog keeps its size.
		FolderWaitProgress->SetVisibility(bFailed ? ESlateVisibility::Hidden : ESlateVisibility::HitTestInvisible);
		FolderWaitClose->SetLabel(bFailed ? LOCTEXT("FolderWaitClose", "Close") : LOCTEXT("CancelLogin", "Cancel"));
		FolderWaitRetryBox->SetVisibility(bFailed ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		bFocusPending = true;
	}
	const FText Server = Wait->ServerName.IsEmpty() ? LOCTEXT("FolderWaitUnnamed", "Your Server") : FText::FromString(Wait->ServerName);
	FolderWaitTitle->SetText(FText::Format(bFailed ? LOCTEXT("FolderWaitFailedTitle", "Couldn't Prepare {0}")
		: LOCTEXT("FolderWaitTitle", "Preparing {0}"), Server));
	FolderWaitText->SetText(bFailed
		? FText::Format(LOCTEXT("FolderWaitFailedText", "{0}\nYour other servers still work."), Status.Reason.IsEmpty()
			? LOCTEXT("FolderWaitNoReason", "Mattekar Setup couldn't prepare its world data.") : FText::FromString(Status.Reason))
		: LOCTEXT("FolderWaitText", "This server has its own world data.\nYou'll join as soon as it's ready."));
	FolderWaitBar->SetPercent(Status.Percent / 100.0f);
	FolderWaitStep->SetText(Status.Step.IsEmpty() ? LOCTEXT("FolderWaitStarting", "Starting") : FText::FromString(Status.Step));
	FolderWaitPercent->SetText(FText::AsPercent(Status.Percent / 100.0));
	FolderWaitShown = MakeShared<FAcFolderWait>(*Wait);
}

bool UAcLobbyScreen::FocusFolderWait(EFocusCause Cause)
{
	if (!FolderWaitShown)
	{
		return false;
	}
	FocusControl(FolderWaitShown->Status.State == EAcFolderState::Failed ? FolderWaitRetry : FolderWaitClose, Cause);
	return true;
}

bool UAcLobbyScreen::HandleFolderWaitKey(const FKeyEvent& KeyEvent)
{
	const FKey Key = KeyEvent.GetKey();
	if (Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right)
	{
		return DismissForEscape();
	}
	const bool bOnButton = FolderWaitClose->HasKeyboardFocus() || FolderWaitRetry->HasKeyboardFocus();
	if (Key == EKeys::Enter || Key == EKeys::SpaceBar || Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		// The button itself takes it; from anywhere else it only leads there.
		return !bOnButton && FocusFolderWait(EFocusCause::Navigation);
	}
	const FIntPoint Way = Key == EKeys::Left || Key == EKeys::Up ? FIntPoint(-1, 0)
		: Key == EKeys::Right || Key == EKeys::Down || Key == EKeys::Tab ? FIntPoint(1, 0) : AcShellGamepad::FindDirection(Key);
	if (Way != FIntPoint::ZeroValue)
	{
		if (!bOnButton || FolderWaitShown->Status.State != EAcFolderState::Failed)
		{
			return FocusFolderWait(EFocusCause::Navigation);
		}
		FocusControl(FolderWaitClose->HasKeyboardFocus() ? FolderWaitRetry : FolderWaitClose, EFocusCause::Navigation);
		return true;
	}
	// Nothing behind the dialog hears the page keys.
	return Key == EKeys::PageUp || Key == EKeys::PageDown || Key == EKeys::Gamepad_LeftShoulder || Key == EKeys::Gamepad_RightShoulder;
}

void UAcLobbyScreen::HandleFolderWaitClose()
{
	if (Domain)
	{
		Domain->CancelFolderWait();
	}
}

void UAcLobbyScreen::HandleFolderWaitRetry()
{
	if (Domain)
	{
		Domain->RetryFolderWait();
	}
}

void UAcLobbyScreen::PresentFolderNote(UAcUiListRow& Row, const FAcLobbyServer& Server) const
{
	if (!PlayRows.Contains(&Row))
	{
		return;
	}
	const FAcFolderStatus Status = Domain->FindServerFolder(Server);
	const int32 Column = bStackPlayRows ? 1 : 0;
	switch (Status.State)
	{
	case EAcFolderState::Preparing:
		Row.SetNote(Column, LOCTEXT("FolderPreparing", "Preparing"), EAcUiTone::Accent, Status.Percent / 100.0f);
		break;
	case EAcFolderState::Waiting:
		Row.SetNote(Column, LOCTEXT("FolderWaiting", "Not prepared yet"), EAcUiTone::Muted);
		break;
	case EAcFolderState::Failed:
		Row.SetNote(Column, LOCTEXT("FolderFailed", "Couldn't be prepared"), EAcUiTone::Negative);
		break;
	default:
		Row.SetNote(Column, FText::GetEmpty(), EAcUiTone::Muted);
		break;
	}
}

#undef LOCTEXT_NAMESPACE
