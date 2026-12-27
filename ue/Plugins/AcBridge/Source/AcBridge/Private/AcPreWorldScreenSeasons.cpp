// #8196: character select's Seasons touches -- the one-time notice, and Winter's snowfall and emblem hat.

#include "AcPreWorldScreen.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterScreenStyle.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldScreenInternal.h"
#include "AcPreWorldSeasons.h"
#include "AcPreWorldSnowfall.h"
#include "AcSeasonDomain.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiBrandImage.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitMetrics.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"
#include "Misc/App.h"

void UAcPreWorldScreen::BuildSeasonsNotice(UVerticalBox* ControlsColumn)
{
	const bool bScene = SelectStage != nullptr;
	UTextBlock* Label = AcTextStyle::MakeText(WidgetTree, TEXT("PreWorldSeasonsNoticeLabel"),
		NSLOCTEXT("MattekarPreWorld", "SeasonsNoticeLabel", "New"), AcTextStyle::EAcTextRole::Caption, 14);
	AcTextStyle::RegisterTextColor(Label, AcTextStyle::EAcPaletteRole::Accent);
	UTextBlock* Text = AcTextStyle::MakeText(WidgetTree, TEXT("PreWorldSeasonsNoticeText"),
		NSLOCTEXT("MattekarPreWorld", "SeasonsNotice", "Seasons are here! Adjust them in options."),
		AcTextStyle::EAcTextRole::Body, bScene ? AcCharacterScreenStyle::CaptionSize + 1 : 18);
	if (bScene)
	{
		static constexpr float SceneNoticePaddingX = 14.0f;
		Text->SetAutoWrapText(false);
		Text->SetWrapTextAt(AcCharacterScreenStyle::TipWidth - SceneNoticePaddingX * 2.0f);
	}
	else
	{
		Text->SetAutoWrapText(true);
	}
	AcPreWorldScreenPrivate::SetPreWorldAccessibleText(Text, Text->GetText());

	SeasonsNoticeOptionsButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree,
		TEXT("PreWorldSeasonsNoticeOptions"),
		NSLOCTEXT("MattekarPreWorld", "SeasonsNoticeOptions", "Season Options"), EAcUiButtonRole::Secondary);
	SeasonsNoticeOptionsButton->OnClicked.AddUniqueDynamic(this, &UAcPreWorldScreen::HandleSeasonsNoticeOptions);
	UAcTooltipWidget::Apply(SeasonsNoticeOptionsButton, NSLOCTEXT("MattekarPreWorld", "SeasonsNoticeOptionsTooltip",
		"Open Settings at the Season Options."));
	SeasonsNoticeDismissButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree,
		TEXT("PreWorldSeasonsNoticeDismiss"),
		NSLOCTEXT("MattekarPreWorld", "SeasonsNoticeDismiss", "Got It"), EAcUiButtonRole::Ghost);
	SeasonsNoticeDismissButton->OnClicked.AddUniqueDynamic(this, &UAcPreWorldScreen::HandleSeasonsNoticeDismiss);

	UHorizontalBox* Buttons = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("PreWorldSeasonsNoticeButtons"));
	UHorizontalBoxSlot* OptionsSlot = Buttons->AddChildToHorizontalBox(SeasonsNoticeOptionsButton);
	OptionsSlot->SetPadding(FMargin(0.0f, 0.0f, 6.0f, 0.0f));
	if (bScene)
	{
		OptionsSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	Buttons->AddChildToHorizontalBox(SeasonsNoticeDismissButton);

	UVerticalBox* Words = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("PreWorldSeasonsNoticeWords"));
	Words->AddChildToVerticalBox(Label)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 2.0f));
	Words->AddChildToVerticalBox(Text);

	UBorder* Panel = nullptr;
	if (bScene)
	{
		// On the character scene, keep the notice to the tip column's width with buttons under the text so showing or
		// dismissing it never pushes the figure horizontally (#9909).
		static constexpr float SceneNoticePaddingX = 14.0f;
		Words->AddChildToVerticalBox(Buttons)->SetPadding(FMargin(0.0f, 8.0f, 0.0f, 0.0f));
		USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(
			USizeBox::StaticClass(), TEXT("PreWorldSeasonsNoticeSize"));
		Box->SetWidthOverride(AcCharacterScreenStyle::TipWidth - SceneNoticePaddingX * 2.0f);
		Box->SetContent(Words);
		Panel = AcCharacterScreenStyle::MakePanel(*WidgetTree, TEXT("PreWorldSeasonsNotice"));
		Panel->SetPadding(FMargin(SceneNoticePaddingX, 10.0f));
		Panel->SetContent(Box);
	}
	else
	{
		// The label and the line beside the buttons: the card is one row, so the roster above keeps its height.
		UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(
			UHorizontalBox::StaticClass(), TEXT("PreWorldSeasonsNoticeRow"));
		UHorizontalBoxSlot* WordsSlot = Row->AddChildToHorizontalBox(Words);
		WordsSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		WordsSlot->SetVerticalAlignment(VAlign_Center);
		WordsSlot->SetPadding(FMargin(0.0f, 0.0f, 12.0f, 0.0f));
		UHorizontalBoxSlot* ButtonsSlot = Row->AddChildToHorizontalBox(Buttons);
		ButtonsSlot->SetVerticalAlignment(VAlign_Center);
		Panel = AcTextStyle::MakePanel(
			WidgetTree, TEXT("PreWorldSeasonsNotice"), AcTextStyle::PanelRaised(), FMargin(16.0f, 10.0f));
		Panel->SetContent(Row);
	}
	Panel->SetVisibility(ESlateVisibility::Collapsed);
	SeasonsNotice = Panel;
	UVerticalBoxSlot* NoticeSlot = ControlsColumn->AddChildToVerticalBox(Panel);
	NoticeSlot->SetHorizontalAlignment(bScene ? HAlign_Left : HAlign_Fill);
	// In by the buttons' focus edge, which is drawn outside them, as the Load Decal tick is.
	NoticeSlot->SetPadding(bScene
		? FMargin(0.0f, 0.0f, 0.0f, AcCharacterScreenStyle::GroupGap)
		: FMargin(AcUiKitMetrics::ShellFocusOutset, 0.0f, AcUiKitMetrics::ShellFocusOutset, 10.0f));
}

UWidget* UAcPreWorldScreen::BuildEmblemWithHat(UImage& Emblem, float EmblemSize)
{
	FSlateBrush HatBrush;
	const AcPreWorldSeasons::FHatSocket Socket = AcPreWorldSeasons::HatSocket();
	const float HatSize = Socket.WidthShare * EmblemSize;
	if (!AcUiBrandImage::MakeWinterHatBrush(AcUiBrandImage::BrandDirectory(), HatSize, HatBrush))
	{
		return &Emblem;
	}
	UOverlay* Stack = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("PreWorldEmblemStack"));
	Stack->AddChildToOverlay(&Emblem);
	WinterHat = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("PreWorldEmblemWinterHat"));
	WinterHat->SetBrush(HatBrush);
	WinterHat->SetVisibility(ESlateVisibility::Collapsed);
	// Turned about its pivot (the brim's middle), which sits on the socket's anchor.
	WinterHat->SetRenderTransformPivot(Socket.Pivot);
	WinterHat->SetRenderTransformAngle(Socket.RotationDegrees);
	UOverlaySlot* HatSlot = Stack->AddChildToOverlay(WinterHat);
	HatSlot->SetHorizontalAlignment(HAlign_Left);
	HatSlot->SetVerticalAlignment(VAlign_Top);
	const FVector2D Offset = AcPreWorldSeasons::HatOffset(Socket, EmblemSize);
	HatSlot->SetPadding(FMargin(static_cast<float>(Offset.X), static_cast<float>(Offset.Y), 0.0f, 0.0f));
	return Stack;
}

void UAcPreWorldScreen::RefreshSeasons()
{
	if (IsChangingStage())
	{
		return;
	}
	const UAcPreWorldModel* Model = Domain ? Domain->GetModel() : nullptr;
	UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcSeasonDomain* Season = Bridge ? Bridge->GetDomain<UAcSeasonDomain>() : nullptr;
	const bool bCreating = Model && Model->GetMode() == EAcPreWorldPresentationMode::Creating;
	const bool bRosterPage = Model && !bCreating && !IsWaitingState(Model);

	// For the holiday period, show the winter decorations regardless of the Season setting or availability.
	const bool bShowWinterDecorations = !bCreating;
	const UMattekarPlayerSettings* PlayerSettings = GetDefault<UMattekarPlayerSettings>();
	const bool bAnimateWinterDecorations = bShowWinterDecorations && !PlayerSettings->GetReduceEnvironmentalMotion();
	if (Snowfall)
	{
		Snowfall->SetVisibility(bAnimateWinterDecorations ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
	if (WinterHat)
	{
		WinterHat->SetVisibility(bShowWinterDecorations ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
		// A little silly: the hat wobbles about its brim, and holds still under Reduce Environmental Motion.
		const float Wobble = bAnimateWinterDecorations && World
			? AcPreWorldSeasons::HatWobbleDegrees(World->GetRealTimeSeconds()) : 0.0f;
		WinterHat->SetRenderTransformAngle(AcPreWorldSeasons::HatSocket().RotationDegrees + Wobble);
	}

	if (!SeasonsNotice)
	{
		return;
	}
	AcPreWorldSeasons::FNoticeGate Gate;
	// A first-run prompt collapses the frame: the card is first shown only once the player can see it, and a card
	// already up waits out a later prompt hidden rather than being lost.
	const bool bPromptOpen = IsBrightnessCalibrationOpen() || IsKeybindPresetOpen() || IsThemePickerOpen();
	Gate.bRosterReady = bRosterPage && !Model->IsStale() && !bDeleteConfirmationOpen
		&& (bSeasonsNoticeShowing || !bPromptOpen) && !bSeasonsNoticeAnswered;
	Gate.bSeasonsAvailable = AcSeason::IsAvailable();
	Gate.bOriginalView = Season && Season->GetInputs().bOriginalView;
	Gate.bSeen = PlayerSettings->IsSeasonsNoticeSeen();
	Gate.bShowing = bSeasonsNoticeShowing;
	// As the first-run prompts: the editor's settings are the developer's, and automation runs unattended.
	Gate.bAutoShowAllowed = !GIsEditor && !FApp::IsUnattended();
	UGameInstance* GameInstance = GetGameInstance();
	const UMattekarSettingsSubsystem* SettingsSubsystem =
		GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	Gate.bSettingsIdle = SettingsSubsystem && SettingsSubsystem->IsDraftSettled();
	Gate.Override = AcPreWorldSeasons::NoticeOverride();
	const bool bShow = AcPreWorldSeasons::ShouldShowNotice(Gate);
	bSeasonsNoticeShowing = bShow;
	const ESlateVisibility NoticeVisibility =
		bShow && !bPromptOpen ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
	if (SeasonsNotice->GetVisibility() != NoticeVisibility)
	{
		SeasonsNotice->SetVisibility(NoticeVisibility);
		RequestLayoutSettle();
	}
}

void UAcPreWorldScreen::HandleSeasonsNoticeOptions()
{
	UGameInstance* GameInstance = GetGameInstance();
	UMattekarSettingsSubsystem* Settings =
		GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	if (Settings && !Settings->OpenSettings(TEXT("Presentation"), TEXT("Season")))
	{
		// The Season control moved or is hidden: Settings itself still helps more than nothing.
		Settings->OpenSettings(NAME_None, NAME_None);
	}
}

void UAcPreWorldScreen::HandleSeasonsNoticeDismiss()
{
	bSeasonsNoticeAnswered = true;
	if (SeasonsNotice && bSeasonsNoticeShowing)
	{
		UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
		UGameInstance* GameInstance = GetGameInstance();
		const UMattekarSettingsSubsystem* SettingsSubsystem =
			GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
		AcPreWorldSeasons::FNoticeAnswerGate AnswerGate;
		AnswerGate.bAcknowledged = true;
		AnswerGate.bShowing = bSeasonsNoticeShowing;
		AnswerGate.bSeen = PlayerSettings->IsSeasonsNoticeSeen();
		// As the first-run prompts: the editor's settings are the developer's, and automation runs unattended.
		AnswerGate.bAutoShowAllowed = !GIsEditor && !FApp::IsUnattended();
		AnswerGate.bSettingsIdle = SettingsSubsystem && SettingsSubsystem->IsDraftSettled();
		AnswerGate.Override = AcPreWorldSeasons::NoticeOverride();
		if (AcPreWorldSeasons::ShouldRecordNoticeAnswer(AnswerGate))
		{
			// #8231: only "Got it" records the notice as seen, so it returns across sessions until acknowledged.
			PlayerSettings->SetSeasonsNoticeSeen(true);
			FString Error;
			if (!PlayerSettings->SaveValidated(Error))
			{
				UE_LOG(LogAcUi, Log, TEXT("Seasons notice: its flag was not saved (%s); it shows again next session"),
					*Error);
			}
		}
		// The keyboard was on the card: it goes to Enter world rather than nowhere.
		const bool bHadFocus = (SeasonsNoticeOptionsButton && SeasonsNoticeOptionsButton->HasKeyboardFocus())
			|| (SeasonsNoticeDismissButton && SeasonsNoticeDismissButton->HasKeyboardFocus());
		if (bHadFocus && EnterButton)
		{
			FocusControl(EnterButton);
		}
		bSeasonsNoticeShowing = false;
		SeasonsNotice->SetVisibility(ESlateVisibility::Collapsed);
		RequestLayoutSettle();
	}
}
