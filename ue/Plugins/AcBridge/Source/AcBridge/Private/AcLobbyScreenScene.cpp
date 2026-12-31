// The server list over the last character's place (#9476). UAcLobbyScreen builds its controls once, as ever
// (AcLobbyScreenLayout.cpp); with ac.CharacterScreens on, this file moves them onto UAcLobbyStage and lets the scene
// show through. With the switch off nothing here runs.

#include "AcLobbyScreen.h"

#include "AcBridgeSubsystem.h"
#include "AcCharacterSceneDomain.h"
#include "AcCharacterSceneFraming.h"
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
#include "Brushes/SlateNoResource.h"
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
#include "Components/WrapBox.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"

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

static AcTextStyle::EAcPaletteRole AcStageStatusToneRole(EAcUiTone Tone)
{
	switch (Tone)
	{
	case EAcUiTone::Negative: return AcTextStyle::EAcPaletteRole::Negative;
	case EAcUiTone::Positive: return AcTextStyle::EAcPaletteRole::Positive;
	case EAcUiTone::Muted: return AcTextStyle::EAcPaletteRole::TextMuted;
	default: return AcTextStyle::EAcPaletteRole::Text;
	}
}

/** Word-wrapped line count of Text at MaxWidth using Slate's font measure service when available. */
static int32 AcCountWrappedStatusLines(const FString& Text, const FSlateFontInfo& Font, float MaxWidth)
{
	if (Text.IsEmpty())
	{
		return 0;
	}
	const float Limit = FMath::Max(80.0f, MaxWidth);
	TSharedPtr<FSlateFontMeasure> Measure;
	if (FSlateApplication::IsInitialized())
	{
		if (FSlateRenderer* Renderer = FSlateApplication::Get().GetRenderer())
		{
			Measure = Renderer->GetFontMeasureService();
		}
	}
	const float FallbackCharWidth = FMath::Max(6.0f, static_cast<float>(Font.Size) * 0.62f);
	const auto MeasureWidth = [&Measure, &Font, FallbackCharWidth](const FString& Segment) -> float
	{
		if (Measure.IsValid())
		{
			return static_cast<float>(Measure->Measure(Segment, Font).X);
		}
		return static_cast<float>(Segment.Len()) * FallbackCharWidth;
	};
	const float SpaceWidth = MeasureWidth(TEXT(" "));
	TArray<FString> Paragraphs;
	Text.ParseIntoArrayLines(Paragraphs, false);
	int32 TotalLines = 0;
	for (const FString& Paragraph : Paragraphs)
	{
		if (Paragraph.IsEmpty())
		{
			++TotalLines;
			continue;
		}
		TArray<FString> Words;
		Paragraph.ParseIntoArrayWS(Words);
		if (Words.IsEmpty())
		{
			++TotalLines;
			continue;
		}
		int32 Lines = 1;
		float LineWidth = 0.0f;
		for (const FString& Word : Words)
		{
			const float WordWidth = MeasureWidth(Word);
			if (LineWidth > 0.0f && LineWidth + SpaceWidth + WordWidth > Limit)
			{
				++Lines;
				LineWidth = WordWidth;
			}
			else
			{
				LineWidth = LineWidth > 0.0f ? (LineWidth + SpaceWidth + WordWidth) : WordWidth;
			}
			if (WordWidth > Limit)
			{
				const int32 Extra = FMath::Max(0, FMath::CeilToInt(WordWidth / Limit) - 1);
				Lines += Extra;
				LineWidth = FMath::Fmod(WordWidth, Limit);
			}
		}
		TotalLines += Lines;
	}
	return TotalLines;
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

	// Structured status block (#9910): compact centered <= 2 lines, left-aligned scrolling panel past that.
	AcTextStyle::RegisterText(StatusText, AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell, BodySize);
	StatusText->SetAutoWrapText(true);
	StatusText->SetVisibility(ESlateVisibility::HitTestInvisible);
	StageStatusPanel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("LobbyStageStatusPanel"));
	StageStatusPanel->SetVisibility(ESlateVisibility::Collapsed);
	StageStatusPanel->SetPadding(FMargin(0.0f));
	StageStatusPanel->SetBrush(FSlateNoResource());
	UVerticalBox* StatusBox = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("LobbyStageStatusBox"));
	StageStatusPanel->SetContent(StatusBox);

	StageStatusScrollFrame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("LobbyStageStatusScrollFrame"));
	StageStatusScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("LobbyStageStatusScroll"));
	StageStatusScroll->SetConsumeMouseWheel(EConsumeMouseWheel::WhenScrollingPossible);
	StageStatusScrollFrame->SetContent(StageStatusScroll);
	LobbyScrolls.Add(StageStatusScroll);
	UVerticalBox* StatusTexts = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("LobbyStageStatusTexts"));
	StageStatusScroll->AddChild(StatusTexts);
	AcLobbyPut(*StatusTexts, StatusText, FMargin(0.0f), HAlign_Fill);
	StageStatusDetail = AcTextStyle::MakeText(WidgetTree, TEXT("LobbyStageStatusDetail"), FText(),
		AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell, BodySize);
	StageStatusDetail->SetAutoWrapText(true);
	StageStatusDetail->SetVisibility(ESlateVisibility::Collapsed);
	AcLobbyPut(*StatusTexts, StageStatusDetail, FMargin(0.0f, 3.0f, 0.0f, 0.0f), HAlign_Fill);
	StageStatusServerText = AcTextStyle::MakeText(WidgetTree, TEXT("LobbyStageStatusServerText"), FText(),
		AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell, CaptionSize);
	StageStatusServerText->SetAutoWrapText(true);
	StageStatusServerText->SetJustification(ETextJustify::Left);
	AcTextStyle::RegisterTextColor(StageStatusServerText, AcTextStyle::EAcPaletteRole::TextMuted);
	StageStatusServerText->SetVisibility(ESlateVisibility::Collapsed);
	AcLobbyPut(*StatusTexts, StageStatusServerText, FMargin(0.0f, 8.0f, 0.0f, 0.0f), HAlign_Fill);
	AcLobbyPut(*StatusBox, StageStatusScrollFrame, FMargin(0.0f), HAlign_Fill);

	StageStatusActions = WidgetTree->ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), TEXT("LobbyStageStatusActions"));
	StageStatusActions->SetInnerSlotPadding(FVector2D(8.0, 6.0));
	StageStatusActions->SetHorizontalAlignment(HAlign_Center);
	StageStatusActions->SetVisibility(ESlateVisibility::Collapsed);
	StatusActionButton = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("LobbyStageStatusAction"));
	StatusActionButton->SetRole(EAcUiButtonRole::Secondary);
	StatusActionButton->SetShellFocusable(true);
	StatusActionButton->SetVisibility(ESlateVisibility::Collapsed);
	StatusActionButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleStatusAction);
	ServerSaidToggleButton = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("LobbyStageServerSaidToggle"));
	ServerSaidToggleButton->SetRole(EAcUiButtonRole::Ghost);
	ServerSaidToggleButton->SetShellFocusable(true);
	ServerSaidToggleButton->SetLabel(LOCTEXT("WhatServerSaid", "What the Server Said"));
	ServerSaidToggleButton->SetVisibility(ESlateVisibility::Collapsed);
	ServerSaidToggleButton->OnClicked.AddUniqueDynamic(this, &UAcLobbyScreen::HandleToggleServerSaid);
	StageStatusActions->AddChildToWrapBox(StatusActionButton);
	StageStatusActions->AddChildToWrapBox(PrepareDatFolderButton);
	StageStatusActions->AddChildToWrapBox(ServerSaidToggleButton);
	AcLobbyPut(*StatusBox, StageStatusActions, FMargin(0.0f, 10.0f, 0.0f, 0.0f), HAlign_Fill);

	Stage->PlaceLine(Centre, *PlayEndpoint, *StageStatusPanel, *StatusText);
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
	PaintStageStatusSurface();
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

void UAcLobbyScreen::PaintStageStatusSurface()
{
	if (!StageStatusPanel)
	{
		return;
	}
	if (bStageStatusPanelStyle)
	{
		AcCharacterScreenStyle::PaintPanel(*StageStatusPanel);
		StageStatusPanel->SetPadding(FMargin(14.0f, 10.0f));
	}
	else
	{
		StageStatusPanel->SetBrush(FSlateNoResource());
		StageStatusPanel->SetPadding(FMargin(0.0f));
	}
}

void UAcLobbyScreen::PresentStageStatus()
{
	if (!Domain || !Stage || !StageStatusPanel || !StatusText || !StageStatusDetail || !StageStatusServerText)
	{
		return;
	}
	const FAcLobbyStatusMessage& Message = Domain->GetStatusMessage();
	const EAcUiTone Tone = Domain->GetStatusTone();
	const bool bBusy = Domain->IsBusy();
	const bool bCanPrepare = Domain->CanPrepareDatFolder();
	const float CentreWidth = Stage->GetCentreWidth();
	const float TextScale = AcUiPresentation::GetTextScale();
	const float MaxHeight = Stage->GetStatusScrollMaxHeight();

	FString HeadlineText = Message.Headline.ToString();
	if (bBusy && !HeadlineText.IsEmpty())
	{
		while (HeadlineText.EndsWith(TEXT(".")))
		{
			HeadlineText.LeftChopInline(1, EAllowShrinking::No);
		}
		const int32 Dots = 1 + static_cast<int32>(FPlatformTime::Seconds() * 2.0) % 3;
		HeadlineText += FString::ChrN(Dots, TEXT('.'));
	}
	const bool bMessageChanged = Message != ShownStageStatus;
	if (bMessageChanged)
	{
		bServerSaidExpanded = false;
		if (StageStatusScroll)
		{
			StageStatusScroll->ScrollToStart();
		}
	}
	const FString StateKey = HeadlineText + TEXT("|") + Message.Detail.ToString() + TEXT("|")
		+ Message.ServerSaid.ToString() + TEXT("|") + FString::FromInt(static_cast<int32>(Message.Action))
		+ TEXT("|") + FString::FromInt(static_cast<int32>(Tone))
		+ TEXT("|") + (bCanPrepare ? TEXT("1") : TEXT("0"))
		+ TEXT("|") + (bServerSaidExpanded ? TEXT("1") : TEXT("0"));
	if (!bMessageChanged
		&& StateKey == ShownStatus
		&& FMath::IsNearlyEqual(CentreWidth, LastStageStatusWidth, 1.0f)
		&& FMath::IsNearlyEqual(TextScale, LastStageStatusTextScale, 0.01f)
		&& FMath::IsNearlyEqual(MaxHeight, LastStageStatusMaxHeight, 1.0f))
	{
		return;
	}
	ShownStageStatus = Message;
	ShownStageStatusTone = Tone;
	ShownStatus = StateKey;
	LastStageStatusWidth = CentreWidth;
	LastStageStatusTextScale = TextScale;
	LastStageStatusMaxHeight = MaxHeight;

	const bool bHadStatusButtonFocus =
		(StatusActionButton && StatusActionButton->HasKeyboardFocus())
		|| (PrepareDatFolderButton && PrepareDatFolderButton->HasKeyboardFocus())
		|| (ServerSaidToggleButton && ServerSaidToggleButton->HasKeyboardFocus());

	StatusText->SetText(FText::FromString(HeadlineText));
	AcTextStyle::RegisterTextColor(StatusText, AcStageStatusToneRole(Tone));
	const FString DetailText = Message.Detail.ToString();
	StageStatusDetail->SetText(Message.Detail);
	AcLobbySetShown(*StageStatusDetail, !DetailText.IsEmpty(), ESlateVisibility::HitTestInvisible);

	const bool bHasServerSaid = !Message.ServerSaid.IsEmpty();
	const bool bShowServerSaid = bHasServerSaid && bServerSaidExpanded;
	StageStatusServerText->SetText(Message.ServerSaid);
	AcLobbySetShown(*StageStatusServerText, bShowServerSaid, ESlateVisibility::HitTestInvisible);

	const float WrapWidth = FMath::Max(220.0f, CentreWidth - 28.0f);
	const int32 TotalLines = AcCountWrappedStatusLines(HeadlineText, StatusText->GetFont(), WrapWidth)
		+ AcCountWrappedStatusLines(DetailText, StageStatusDetail->GetFont(), WrapWidth);
	const bool bUsePanel = bShowServerSaid || TotalLines > 2;
	bStageStatusPanelStyle = bUsePanel;
	PaintStageStatusSurface();

	const ETextJustify::Type Justify = bUsePanel ? ETextJustify::Left : ETextJustify::Center;
	StatusText->SetJustification(Justify);
	StageStatusDetail->SetJustification(Justify);
	AcTextStyle::RegisterTextColor(StageStatusDetail,
		bUsePanel ? AcTextStyle::EAcPaletteRole::Text : AcTextStyle::EAcPaletteRole::TextMuted);
	for (UTextBlock* Text : {StatusText.Get(), StageStatusDetail.Get()})
	{
		if (bUsePanel)
		{
			Text->SetShadowOffset(FVector2D::ZeroVector);
			Text->SetShadowColorAndOpacity(FLinearColor::Transparent);
		}
		else
		{
			AcCharacterScreenStyle::ShadeOverScene(*Text);
		}
	}
	if (bUsePanel)
	{
		StageStatusScrollFrame->SetMaxDesiredHeight(MaxHeight);
	}
	else
	{
		StageStatusScrollFrame->ClearMaxDesiredHeight();
	}

	const bool bShowPrimaryAction = Message.Action == EAcLobbyStatusAction::ChooseDataFolder
		|| Message.Action == EAcLobbyStatusAction::ServerSettings || Message.Action == EAcLobbyStatusAction::TryAgain;
	if (bShowPrimaryAction)
	{
		StatusActionButton->SetLabel(Message.Action == EAcLobbyStatusAction::ChooseDataFolder
			? LOCTEXT("StatusChooseDataFolder", "Choose Data Folder")
			: Message.Action == EAcLobbyStatusAction::TryAgain ? LOCTEXT("StatusTryAgain", "Try Again")
			: LOCTEXT("StatusServerSettings", "Server Settings"));
	}
	AcLobbySetShown(*StatusActionButton, bShowPrimaryAction);
	AcLobbySetShown(*PrepareDatFolderButton, bCanPrepare);
	if (bHasServerSaid)
	{
		ServerSaidToggleButton->SetLabel(bShowServerSaid
			? LOCTEXT("HideServerSaid", "Hide Server Message")
			: LOCTEXT("WhatServerSaid", "What the Server Said"));
	}
	AcLobbySetShown(*ServerSaidToggleButton, bHasServerSaid);

	const bool bAnyAction = bShowPrimaryAction || bCanPrepare || bHasServerSaid;
	AcLobbySetShown(*StageStatusActions, bAnyAction, ESlateVisibility::SelfHitTestInvisible);
	StageStatusActions->SetHorizontalAlignment(bUsePanel ? HAlign_Left : HAlign_Center);
	// If a focused status button just vanished (e.g. status cleared), return focus to Play.
	if (bHadStatusButtonFocus && Page == EAcLobbyPage::Play)
	{
		const bool bStillFocused =
			(StatusActionButton && StatusActionButton->IsVisible() && StatusActionButton->HasKeyboardFocus())
			|| (PrepareDatFolderButton && PrepareDatFolderButton->IsVisible() && PrepareDatFolderButton->HasKeyboardFocus())
			|| (ServerSaidToggleButton && ServerSaidToggleButton->IsVisible() && ServerSaidToggleButton->HasKeyboardFocus());
		if (!bStillFocused)
		{
			FocusPage();
		}
	}
}

void UAcLobbyScreen::HandleStatusAction()
{
	if (!Domain)
	{
		return;
	}
	const EAcLobbyStatusAction Action = Domain->GetStatusMessage().Action;
	if (Action == EAcLobbyStatusAction::TryAgain)
	{
		if (Domain->RequestPlay(Domain->FindStatusServerId(PlayServerId), GetPlayAccountId()))
		{
			RefreshPlay();
		}
		return;
	}
	if (Action != EAcLobbyStatusAction::ChooseDataFolder && Action != EAcLobbyStatusAction::ServerSettings)
	{
		return;
	}
	const FString TargetId = Domain->FindStatusServerId(PlayServerId);
	bForceShowDataFolder = (Action == EAcLobbyStatusAction::ChooseDataFolder);
	ShowPage(EAcLobbyPage::Servers);
	LoadServerForm(TargetId);
	RefreshServers();
	UWidget* FocusTarget = Action == EAcLobbyStatusAction::ChooseDataFolder
		? static_cast<UWidget*>(ServerDataFolder)
		: static_cast<UWidget*>(ServerEmulator);
	if (ServersFormScroll && FocusTarget)
	{
		AcCharacterScreenStyle::ScrollIntoView(*ServersFormScroll, *FocusTarget, false);
	}
	FocusControl(FocusTarget);
}

void UAcLobbyScreen::HandleToggleServerSaid()
{
	if (!Stage || !Domain || Domain->GetStatusMessage().ServerSaid.IsEmpty())
	{
		return;
	}
	bServerSaidExpanded = !bServerSaidExpanded;
	if (StageStatusScroll)
	{
		StageStatusScroll->ScrollToStart();
	}
	PresentStageStatus();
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
	StopTurningFigure();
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

UAcCharacterSceneDomain* UAcLobbyScreen::FindSceneToTurn() const
{
	UAcCharacterSceneDomain* Scene = Stage && !bLeavingOverScene ? AcLobbyFindScene(GetWorld()) : nullptr;
	return FAcCharacterFigureTurn::IsPossible(Scene) && Scene->FindLastPlayed().Get(false) ? Scene : nullptr;
}

bool UAcLobbyScreen::MayTurnFigureFrom(const FVector2D& ScreenPosition) const
{
	return Stage && !bLeavingOverScene && !FolderWaitShown && !Stage->IsOverPanels(ScreenPosition, bStageStatusPanelStyle);
}

void UAcLobbyScreen::StopTurningFigure()
{
	if (FigureTurn.IsDragging())
	{
		FigureTurn.Cancel();
		if (HasMouseCapture())
		{
			FSlateApplication::Get().ReleaseAllPointerCapture();
		}
	}
}

FReply UAcLobbyScreen::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (FolderWaitShown)
	{
		// The dialog keeps the keyboard, wherever the player clicks.
		bFocusPending = true;
		return FReply::Handled();
	}
	if (MayTurnFigureFrom(InMouseEvent.GetScreenSpacePosition()) && FindSceneToTurn() &&
		FigureTurn.Start(InGeometry, InMouseEvent))
	{
		return FReply::Handled().CaptureMouse(TakeWidget());
	}
	return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

FReply UAcLobbyScreen::NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (FigureTurn.Finish(InMouseEvent))
	{
		return FReply::Handled().ReleaseMouseCapture();
	}
	return Super::NativeOnMouseButtonUp(InGeometry, InMouseEvent);
}

FReply UAcLobbyScreen::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (FigureTurn.IsDragging())
	{
		if (UAcCharacterSceneDomain* Scene = FindSceneToTurn())
		{
			Scene->TurnFigure(FigureTurn.Step(InGeometry, InMouseEvent));
		}
		else
		{
			StopTurningFigure();
		}
		return FReply::Handled();
	}
	return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

void UAcLobbyScreen::NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	FigureTurn.Cancel();
	Super::NativeOnMouseCaptureLost(CaptureLostEvent);
}

void UAcLobbyScreen::ShowStagePage()
{
	if (Stage && Domain)
	{
		Stage->ShowPlay(Page == EAcLobbyPage::Play, !Domain->GetState().Servers.IsEmpty());
	}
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
	const bool bSomeone = LastPlayed.Get(false);
	// The large title stands where a figure would, so it waits for one from the screen before to be gone.
	const bool bFigureInTheWay = !bSomeone && Scene && Scene->IsFigureLeaving();
	if ((LastPlayed.IsSet() || LookWait > LongestLookWait) && !bFigureInTheWay)
	{
		Stage->SetLook(bSomeone ? EAcLobbyStageLook::Character : EAcLobbyStageLook::Place);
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
		Stage->PresentStatus(bSaidBelow ? FAcLobbyStatusMessage() : Domain->GetStatusMessage(),
			bQuiet && !Domain->IsBusy());
		Stage->GetPagesStatus().SetColorAndOpacity(StatusText->GetColorAndOpacity());
	}
	ShowStagePage();
	Stage->Fit(ViewSize);
	PresentStageStatus();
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
		Scene->SetCover(Stage->GetHeadCover(), Stage->GetFootCover());
		Scene->SetCloseUp(AcCharacterSceneFraming::FullFigure);
	}
}

#undef LOCTEXT_NAMESPACE
