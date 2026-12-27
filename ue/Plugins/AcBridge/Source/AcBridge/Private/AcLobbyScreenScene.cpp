// The server list over the last character's place (#9476). UAcLobbyScreen builds its controls once, as ever
// (AcLobbyScreenLayout.cpp); with ac.CharacterScreens on, this file moves them onto UAcLobbyStage and lets the scene
// show through. With the switch off nothing here runs.

#include "AcLobbyScreen.h"

#include "AcBridgeSubsystem.h"
#include "AcCharacterSceneDomain.h"
#include "AcCharacterScreenStyle.h"
#include "AcLobbyDomain.h"
#include "AcLobbyServerStatus.h"
#include "AcLobbyStage.h"
#include "AcPreWorldScreen.h"
#include "AcTextStyle.h"
#include "AcHudPanel.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/ScaleBox.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WidgetSwitcher.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"

#define LOCTEXT_NAMESPACE "MattekarLobby"

static UAcCharacterSceneDomain* AcLobbyFindScene(const UWorld* World)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetDomain<UAcCharacterSceneDomain>() : nullptr;
}

static UVerticalBoxSlot* AcLobbyPut(UVerticalBox& Column, UWidget* Widget, const FMargin& Around, EHorizontalAlignment Across)
{
	UVerticalBoxSlot* Line = Column.AddChildToVerticalBox(Widget);
	Line->SetPadding(Around);
	Line->SetHorizontalAlignment(Across);
	return Line;
}

static void AcLobbySetShown(UWidget& Widget, bool bShown, ESlateVisibility Shown = ESlateVisibility::Visible)
{
	Widget.SetVisibility(bShown ? Shown : ESlateVisibility::Collapsed);
}

void UAcLobbyScreen::DressForScene()
{
	if (!UAcPreWorldScreen::WantsSceneLayout(GetWorld()))
	{
		return;
	}
	using namespace AcCharacterScreenStyle;
	UBorder* Backdrop = CastChecked<UBorder>(WidgetTree->FindWidget(TEXT("LobbyBackdrop")));
	Backdrop->SetPadding(FMargin(0.0f));
	UWidget* OldFrame = WidgetTree->FindWidget(TEXT("LobbyFrame"));
	Stage = NewObject<UAcLobbyStage>(this);
	Stage->Build(*WidgetTree, *CastChecked<UOverlay>(Backdrop->GetContent()));
	const UAcCharacterSceneDomain* Scene = AcLobbyFindScene(GetWorld());
	Ground = Scene && Scene->IsStageInView() ? 0.0f : 1.0f;

	// The large title: the brand column as it is, its emblem off the plate.
	WidgetTree->FindWidget(TEXT("LobbyEmblemPlate"))->SetVisibility(ESlateVisibility::Collapsed);
	UScaleBox* Wordmark = CastChecked<UScaleBox>(WidgetTree->FindWidget(TEXT("LobbyBrandFit")));
	Wordmark->SetStretch(EStretch::ScaleToFitX);
	Wordmark->SetStretchDirection(EStretchDirection::Both);
	for (const TCHAR* Name : {TEXT("LobbyBrandKicker"), TEXT("LobbyBrand"), TEXT("LobbyBrandTagline")})
	{
		ShadeOverScene(*CastChecked<UTextBlock>(WidgetTree->FindWidget(Name)));
	}
	AcLobbyPut(Stage->GetTitleColumn(), WidgetTree->FindWidget(TEXT("LobbyBrandColumn")), FMargin(0.0f), HAlign_Fill);
	// Centred at its own width, a wrapped strip would never be given the room to unwrap again.
	Tabs->SetKeepsOneLine(true);
	AcLobbyPut(Stage->GetTabsSlot(), Tabs, FMargin(0.0f), HAlign_Center);
	DressPlayForScene();
	Stage->GetPagesPanel().SetContent(Pages);
	OldFrame->RemoveFromParent();
	Stage->ShowPlay(true, true);
	Stage->SetGround(Ground);
	Stage->Tick(0.0f);
}

void UAcLobbyScreen::DressPlayForScene()
{
	using namespace AcCharacterScreenStyle;
	const auto Find = [this](const TCHAR* Name) { return WidgetTree->FindWidget(Name); };

	// The saved servers, and what the chosen one says of itself: as tall as it needs, up to a few lines.
	UVerticalBox& List = Stage->GetListColumn();
	UTextBlock* Note = nullptr;
	AcLobbyPut(List, MakeHeading(*WidgetTree, TEXT("LobbyStageListHeading"), LOCTEXT("PlayHeading", "My Servers"), Note),
		FMargin(0.0f, 0.0f, 0.0f, 8.0f), HAlign_Fill);
	AcLobbyPut(List, Find(TEXT("LobbyPlayServersStack")), FMargin(0.0f), HAlign_Fill)
		->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	bStackPlayRows = true;
	static constexpr float DescriptionHeight = 170.0f;
	USizeBox* About = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LobbyStageAbout"));
	About->SetMaxDesiredHeight(DescriptionHeight);
	UScrollBox* AboutScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("LobbyStageAboutScroll"));
	About->SetContent(AboutScroll);
	AboutScroll->AddChild(PlayDescription);
	LobbyScrolls.Add(AboutScroll);
	AcLobbyPut(List, About, FMargin(0.0f, GroupGap, 0.0f, 0.0f), HAlign_Fill);
	AcLobbyPut(List, Find(TEXT("LobbyPlayLinks")), FMargin(0.0f, 10.0f, 0.0f, 0.0f), HAlign_Fill);

	// The chosen server and Play, where the character and Enter World will be.
	UVerticalBox& Centre = Stage->GetCentreColumn();
	AcTextStyle::RegisterText(PlayName, AcTextStyle::EAcTextRole::Identity, AcTextStyle::EAcTextSurface::Shell, NameSize);
	AcTextStyle::RegisterText(PlayEndpoint, AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell, BodySize);
	UTextBlock* Caption = CastChecked<UTextBlock>(Find(TEXT("LobbyPlayAccountCaption")));
	for (UTextBlock* Text : {PlayName.Get(), PlayAccountNote.Get(), PlayReason.Get(), Caption})
	{
		Text->SetJustification(ETextJustify::Center);
		ShadeOverScene(*Text);
	}
	AcLobbyPut(Centre, PlayName, FMargin(0.0f), HAlign_Fill);
	Stage->PlaceLine(Centre, *PlayEndpoint, *StatusText);
	AcLobbyPut(Centre, PrepareDatFolderButton, FMargin(0.0f, 10.0f, 0.0f, 0.0f), HAlign_Center);
	AcLobbyPut(Centre, Caption, FMargin(0.0f, 12.0f, 0.0f, 3.0f), HAlign_Fill);
	USizeBox* Account = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LobbyStageAccount"));
	Account->SetWidthOverride(PrimaryWidth);
	PlayAccount->SetTextSize(BodySize);
	Account->SetContent(PlayAccount);
	AcLobbyPut(Centre, Account, FMargin(0.0f), HAlign_Center);
	AcLobbyPut(Centre, PlayAccountNote, FMargin(0.0f, 6.0f, 0.0f, 0.0f), HAlign_Fill);
	AcLobbyPut(Centre, PlayReason, FMargin(0.0f, 6.0f, 0.0f, 0.0f), HAlign_Fill);
	AcLobbyPut(Centre, FramePrimary(*WidgetTree, *PlayButton), FMargin(0.0f, 14.0f, 0.0f, 0.0f), HAlign_Center);

	// The quiet rest, in character select's places and order.
	UVerticalBox& Quiet = Stage->GetUtilityColumn();
	AcLobbyPut(Quiet, SkippedUpdateText, FMargin(0.0f, 0.0f, 0.0f, GroupGap), HAlign_Left);
	const FMargin Tick(AcUiKitMetrics::ShellFocusOutset, 0.0f, 0.0f, 10.0f);
	AcLobbyPut(Quiet, PlayDecal, Tick, HAlign_Left);
	AcLobbyPut(Quiet, PlayDecalNote, Tick, HAlign_Left);
	AcLobbyPut(Quiet, PlayRynthCore, Tick, HAlign_Left);
	for (UTextBlock* Text : {SkippedUpdateText.Get(), PlayDecalNote.Get()})
	{
		Text->SetAutoWrapText(false);
		Text->SetWrapTextAt(TipWidth);
		ShadeOverScene(*Text);
	}
	UHorizontalBox* Actions = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("LobbyStageActions"));
	for (UAcUiButton* Button : {SettingsButton.Get(), CheckForUpdatesButton.Get(), QuitButton.Get()})
	{
		Actions->AddChildToHorizontalBox(Button)->SetPadding(FMargin(0.0f, 0.0f, RowGap, 0.0f));
	}
	Quiet.AddChildToVerticalBox(Actions);
}

void UAcLobbyScreen::PaintStagePanels()
{
	if (AcUiPresentation::IsHighContrast())
	{
		return;
	}
	for (const TCHAR* Name : {TEXT("LobbyBrowseDetailPanel"), TEXT("LobbyServersDetailPanel"), TEXT("LobbyAccountsDetailPanel")})
	{
		// A shade of its own on the one panel, not a second frame.
		UBorder* Panel = CastChecked<UBorder>(WidgetTree->FindWidget(Name));
		FSlateBrush Brush;
		Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
		Brush.TintColor = FSlateColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.22f));
		Brush.OutlineSettings.Width = 0.0f;
		Brush.OutlineSettings.CornerRadii = FVector4(3.0f, 3.0f, 3.0f, 3.0f);
		Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
		Panel->SetBrush(Brush);
	}
}

EAcLobbyPlayStep UAcLobbyScreen::FindPlayStep(int32 ServerCount, int32 AccountCount, bool bHasPassword)
{
	return ServerCount == 0 ? EAcLobbyPlayStep::FindServer
		: AccountCount == 0 ? EAcLobbyPlayStep::AddAccount
		: bHasPassword ? EAcLobbyPlayStep::Play : EAcLobbyPlayStep::SetPassword;
}

EAcLobbyPlayStep UAcLobbyScreen::GetPlayStep() const
{
	const FAcLobbyState& State = Domain->GetState();
	return FindPlayStep(State.Servers.Num(), State.Accounts.Num(), Domain->HasSavedPassword(GetPlayAccountId()));
}

void UAcLobbyScreen::PresentStageServer()
{
	const FAcLobbyServer* Server = Domain->GetState().FindServer(PlayServerId);
	if (!Server)
	{
		PlayEndpoint->SetText(LOCTEXT("StageWelcomeLine", "Choose a server to begin."));
		AcTextStyle::RegisterTextColor(PlayEndpoint, AcTextStyle::EAcPaletteRole::Text);
		return;
	}
	// What it runs and whether it is up. Its address is on My Servers.
	const EAcLobbyServerStatus Status = Domain->GetServerStatus(Server->Host, Server->Port);
	const FText Word = Status == EAcLobbyServerStatus::Up ? LOCTEXT("ServerUp", "Up")
		: Status == EAcLobbyServerStatus::Down ? LOCTEXT("ServerDown", "Down") : LOCTEXT("ServerChecking", "Checking");
	PlayEndpoint->SetText(FText::Format(INVTEXT("{0}  \u00B7  {1}"),
		FText::FromString(AcLobbyStore::EmulatorKey(Server->Emulator)), Word));
	AcTextStyle::RegisterTextColor(PlayEndpoint, Status == EAcLobbyServerStatus::Down
		? AcTextStyle::EAcPaletteRole::Negative : AcTextStyle::EAcPaletteRole::Text);
}

void UAcLobbyScreen::PresentStagePlay(bool bLoginShown)
{
	PresentStageServer();
	AcLobbySetShown(*WidgetTree->FindWidget(TEXT("LobbyStageAbout")), PlayDescription->IsVisible());
	AcLobbySetShown(*WidgetTree->FindWidget(TEXT("LobbyPlayLinks")),
		PlayWebsiteButton->IsVisible() || PlayDiscordButton->IsVisible(), ESlateVisibility::SelfHitTestInvisible);
	const FAcLobbyState& State = Domain->GetState();
	const EAcLobbyPlayStep Step = bLoginShown ? EAcLobbyPlayStep::Play : GetPlayStep();
	AcLobbySetShown(*WidgetTree->FindWidget(TEXT("LobbyPlayAccountCaption")), !State.Accounts.IsEmpty(),
		ESlateVisibility::HitTestInvisible);
	AcLobbySetShown(*WidgetTree->FindWidget(TEXT("LobbyStageAccount")), !State.Accounts.IsEmpty(),
		ESlateVisibility::SelfHitTestInvisible);
	if (State.Servers.IsEmpty())
	{
		PlayName->SetText(LOCTEXT("StageWelcome", "Welcome to Dereth"));
	}
	if (Step == EAcLobbyPlayStep::Play)
	{
		return;
	}
	PlayButton->SetIsEnabled(true);
	PlayReason->SetText(FText::GetEmpty());
	PlayReason->SetVisibility(ESlateVisibility::Collapsed);
	FText Note = PlayAccountNote->GetText();
	switch (Step)
	{
	case EAcLobbyPlayStep::FindServer:
		PlayButton->SetLabel(LOCTEXT("PlayEmptyAction", "Browse Servers"));
		Note = LOCTEXT("StageOwnServer", "Have a server's address already? Add it under My Servers.");
		break;
	case EAcLobbyPlayStep::AddAccount:
		PlayButton->SetLabel(LOCTEXT("AccountAdd", "Add Account"));
		Note = LOCTEXT("StageAddAccount", "Next, add the account you log in with.");
		break;
	default:
		PlayButton->SetLabel(LOCTEXT("StageSetPassword", "Set Password"));
		break;
	}
	PlayAccountNote->SetText(Note);
	AcLobbySetShown(*PlayAccountNote, !Note.IsEmpty(), ESlateVisibility::HitTestInvisible);
	if (Step != EAcLobbyPlayStep::SetPassword)
	{
		AcTextStyle::RegisterTextColor(PlayAccountNote, AcTextStyle::EAcPaletteRole::TextMuted);
	}
}

bool UAcLobbyScreen::TakePlayStep()
{
	const EAcLobbyPhase Phase = Domain ? Domain->GetPhase() : EAcLobbyPhase::LoggingIn;
	const EAcLobbyPlayStep Step = Phase == EAcLobbyPhase::LoggingIn || Phase == EAcLobbyPhase::NativeInWorld
		? EAcLobbyPlayStep::Play : GetPlayStep();
	switch (Step)
	{
	case EAcLobbyPlayStep::FindServer:
		ShowPage(EAcLobbyPage::Browse);
		FocusPage();
		return true;
	case EAcLobbyPlayStep::AddAccount:
		ShowPage(EAcLobbyPage::Accounts);
		HandleNewAccount();
		return true;
	case EAcLobbyPlayStep::SetPassword:
		ShowPage(EAcLobbyPage::Accounts);
		LoadAccountForm(GetPlayAccountId());
		RefreshAccounts();
		FocusControl(AccountPasswordField);
		return true;
	default:
		return false;
	}
}

void UAcLobbyScreen::FinishPlayStep(EAcLobbyPlayStep Before)
{
	if (!Stage || Before == EAcLobbyPlayStep::Play)
	{
		return;
	}
	RefreshPlay();
	if (GetPlayStep() != Before)
	{
		ShowPage(EAcLobbyPage::Play);
		bFocusPending = true;
	}
}

bool UAcLobbyScreen::LeaveOverScene()
{
	if (!Stage)
	{
		return false;
	}
	bLeavingOverScene = true;
	bFocusPending = false;
	StopPad();
	UAcHudPanel::UnregisterHudPointerBlocker(this);
	if (const UGameInstance* GameInstance = GetGameInstance())
	{
		if (UMattekarSettingsSubsystem* Settings = GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
		{
			Settings->UnregisterEscapeDismissable(this);
		}
	}
	SetLobbyDomain(nullptr);
	SetVisibility(ESlateVisibility::HitTestInvisible);
	return true;
}

void UAcLobbyScreen::TickScene(const FVector2D& ViewSize, float DeltaSeconds)
{
	if (!Stage)
	{
		return;
	}
	using namespace AcCharacterScreenStyle;
	UAcCharacterSceneDomain* Scene = AcLobbyFindScene(GetWorld());
	Ground = FMath::FInterpConstantTo(Ground, Scene && Scene->IsStageInView() ? 0.0f : 1.0f, DeltaSeconds,
		1.0f / SceneFadeSeconds);
	const float Shown = FMath::SmoothStep(0.0f, 1.0f, Ground) * Stage->GetPresence();
	CastChecked<UBorder>(WidgetTree->FindWidget(TEXT("LobbyBackdrop")))
		->SetBrushColor(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Backdrop, Shown));
	BackdropArt->SetVisibility(ESlateVisibility::Collapsed);
	Stage->SetGround(Shown);
	PlaceShare = FMath::FInterpConstantTo(PlaceShare, Scene && Scene->IsPlaceInView() ? 1.0f : 0.0f, DeltaSeconds,
		1.0f / SceneFadeSeconds);
	Stage->SetPlaceShare(PlaceShare);
	if (bLeavingOverScene)
	{
		if (Stage->TickLeaving(DeltaSeconds))
		{
			RemoveFromParent();
		}
		return;
	}

	// The one title or the other waits a moment for word of who was played last, so that it need not change.
	static constexpr float LongestLookWait = 2.0f;
	LookWait += DeltaSeconds;
	const TOptional<bool> LastPlayed = Scene ? Scene->FindLastPlayed() : TOptional<bool>();
	if (LastPlayed.IsSet() || LookWait > LongestLookWait)
	{
		Stage->SetLook(LastPlayed.Get(false) ? EAcLobbyStageLook::Character : EAcLobbyStageLook::Place);
	}
	bool bShortEnding = false;
	if (Domain)
	{
		const bool bQuiet = Domain->GetStatusTone() == EAcUiTone::Muted;
		// While the last session closes, the line over Play says so.
		const bool bEnding = Domain->GetPhase() == EAcLobbyPhase::ClientEnding;
		const bool bSaidBelow = bQuiet && bEnding;
		static constexpr float ShortEnding = 0.5f;
		EndingSeconds = bEnding ? EndingSeconds + DeltaSeconds : 0.0f;
		bShortEnding = bEnding && EndingSeconds < ShortEnding;
		PlayReason->SetVisibility(PlayReason->GetText().IsEmpty() || bShortEnding
			? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
		Stage->PresentStatus(bSaidBelow ? FText::GetEmpty() : StatusText->GetText(), bQuiet && !Domain->IsBusy());
		Stage->GetPagesStatus().SetColorAndOpacity(StatusText->GetColorAndOpacity());
		Stage->ShowPlay(Page == EAcLobbyPage::Play, !Domain->GetState().Servers.IsEmpty());
	}
	Stage->Fit(ViewSize);
	const bool bPlayReady = PlayButton->GetIsEnabled();
	// Back from character select it comes up once Play holds the keyboard, not first with the tab lit in its place.
	Stage->Tick(bShortEnding || (bPlayReady && !bPlayWasReady) ? 0.0f : DeltaSeconds);
	if (bPlayReady && !bPlayWasReady && Page == EAcLobbyPage::Play)
	{
		// The tab held the keyboard only while Play could not take it.
		const UWidget* Tab = Tabs->GetTabButton(static_cast<int32>(EAcLobbyPage::Play));
		if (Tab && Tab->HasKeyboardFocus())
		{
			FocusPage();
		}
	}
	bPlayWasReady = bPlayReady;
	if (Scene)
	{
		Scene->SetFigureFraction(Stage->GetFigureFraction());
		Scene->SetCover(0.0f, Stage->GetFootCover());
	}
}

#undef LOCTEXT_NAMESPACE
