// Pre-world screen widget-tree construction. UAcPreWorldScreen is declared once in the public header
// and implemented across several translation units; this file carries the one-time layout build
// (BuildLayout and the builders it calls in tree order: BuildFrame, BuildTitleBlock, BuildCreationNav,
// BuildRosterBrand, BuildCreationPreview, BuildCreationContext, BuildCreationHeader, BuildRosterPanel,
// BuildRosterActions, BuildDeleteConfirmation, BuildCreationActions) and the start-town marker rebuild
// (RebuildTownMarkers).

#include "AcPreWorldScreen.h"
#include "AcPreWorldSnowfall.h"
#include "AcAppearanceEditor.h"
#include "AcTooltipWidget.h"

#include "AcPreWorldArt.h"
#include "AcAudioDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcTextStyle.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/BorderSlot.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/SafeZone.h"
#include "Components/ScaleBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Input/Reply.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/TextureRenderTarget2D.h"
#include "MattekarSettingsSubsystem.h"
#include "Styling/SlateTypes.h"

#include "AcPreWorldScreenInternal.h"
#include "AcCharacterCreateStage.h"
#include "AcPreWorldTownMap.h"
#include "AcPreWorldTownMarker.h"
#include "AcCharacterScreenStyle.h"
#include "AcCharacterSelectStage.h"
#include "AcBrightnessCalibrationLayer.h"
#include "AcKeybindPresetLayer.h"
#include "AcUiPresentation.h"
#include "AcUiThemePickerLayer.h"
#include "AcRetailKeymap.h"
#include "Misc/Paths.h"
#include "AcBridgeLog.h"
#include "AcUiBrandImage.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiLabelFit.h"
#include "Kit/AcUiPage.h"
#include "Kit/AcUiTabStrip.h"

/** A glyph action (the preview's rotate and zoom): Compact, with the accessible label it needs, also its tooltip. */
static UAcUiButton* MakeShellGlyphButton(UWidgetTree& Tree, FName Name, const TCHAR* Glyph, const FText& AccessibleLabel)
{
	UAcUiButton* Button = AcPreWorldScreenPrivate::MakeShellButton(Tree, Name, FText::FromString(Glyph), EAcUiButtonRole::Compact);
	Button->SetAccessibleLabel(AccessibleLabel);
	return Button;
}

/** The edge the map is mounted in. */
static constexpr float MapMountPadding = 4.0f;

void UAcPreWorldScreen::BuildLayout()
{
	if (WidgetTree == nullptr || WidgetTree->RootWidget != nullptr)
	{
		return;
	}
	UVerticalBox* Root = BuildFrame();
	RootBox = Root;
	BuildTitleBlock(Root);
	BuildCreationNav(Root);

	UHorizontalBox* MainContent =
		WidgetTree->ConstructWidget<UHorizontalBox>(
			UHorizontalBox::StaticClass(), TEXT("PreWorldMainContent"));
	UVerticalBoxSlot* MainContentSlot =
		Root->AddChildToVerticalBox(MainContent);
	MainContentSlot->SetSize(
		FSlateChildSize(ESlateSizeRule::Fill));
	UVerticalBox* ControlsColumn =
		WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("PreWorldControlsColumn"));
	ControlsPanel = ControlsColumn;
	UHorizontalBoxSlot* ControlsSlot =
		MainContent->AddChildToHorizontalBox(ControlsColumn);
	ControlsSlot->SetSize(
		FSlateChildSize(ESlateSizeRule::Fill));
	ControlsSlot->SetPadding(FMargin(0.0f, 0.0f, 12.0f, 0.0f));

	CreationPreviewColumn =
		WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("PreWorldPreviewColumn"));
	CreationPreviewColumn->SetVisibility(ESlateVisibility::Collapsed);
	// Fill, not auto: the lore prose wraps to this column, and an auto-sized slot
	// would let its desired width starve the controls column beside it. It fills its
	// share across too (its pictures centre themselves): a centred column took its
	// widest child's width, so the lore page shrank to whatever its prose last wrapped
	// at, down to the illustration's width (#2163 review).
	UHorizontalBoxSlot* PreviewColumnSlot =
		MainContent->AddChildToHorizontalBox(CreationPreviewColumn);
	PreviewColumnSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	PreviewColumnSlot->SetHorizontalAlignment(HAlign_Fill);

	BuildRosterBrand(MainContent);
	BuildCreationPreview();

	BuildCreationContext();

	BuildCreationHeader(ControlsColumn);
	BuildRosterPanel(ControlsColumn);
	BuildCreationSkillDetail(ControlsColumn);
	if (SelectStage)
	{
		PlaceSceneControls();
	}
	else
	{
		BuildSeasonsNotice(ControlsColumn);
		BuildRosterActions(ControlsColumn);
		BuildDeleteConfirmation(ControlsColumn);
	}
	BuildCreationActions(Root);
	if (CreateStage)
	{
		PlaceCreateControls();
	}

	PaintCodexSurfaces();
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { PaintCodexSurfaces(); });
}

void UAcPreWorldScreen::PaintCodexSurfaces()
{
	// The dimmed map of Dereth takes the vellum's ground as a sepia ghost (ADR 0046 section 3: the
	// pre-world may use the full vellum Codex).
	if (BackdropArt != nullptr)
	{
		BackdropArt->SetColorAndOpacity(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::DocumentGround, 0.11f));
	}
	// Snow in the theme's text colour: near white on the dark ground, white in high contrast.
	if (Snowfall)
	{
		Snowfall->SetFlakeColor(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Text));
	}
	if (LoreScroll != nullptr)
	{
		AcUiKitStyle::ApplyScrollBar(*LoreScroll, AcUiPresentation::IsHighContrast(), EAcUiSurface::Vellum);
	}
	// The kicker is tracked wider than the wordmark (the website's 0.3 em). A Text Scale change restyles it
	// from its role first, so its tracking is set again after every refresh.
	if (RosterBrandKicker != nullptr)
	{
		FSlateFontInfo KickerFont = RosterBrandKicker->GetFont();
		KickerFont.LetterSpacing = 300;
		RosterBrandKicker->SetFont(KickerFont);
	}
	ApplyScrollBarTheme();
	if (AppearanceEditor != nullptr)
	{
		AppearanceEditor->RefreshChoiceRowSizing();
	}
	// Any presentation refresh (theme, contrast, Text Scale) can change brand/text metrics and needs a settle pass.
	bLayoutSettlePending = true;
	ApplyActionSpacing();
}

void UAcPreWorldScreen::ApplyActionSpacing()
{
	const float ThemeGap = AcUiTheme::Get().Refs.Size.ButtonGap;
	const bool bUseTheme = ThemeGap > 0.0f;
	const float BottomExtra = bUseTheme ? 8.0f : 0.0f;
	if (RosterActions)
	{
		const float Gap = bUseTheme ? ThemeGap : 6.0f;
		const int32 Count = RosterActions->GetChildrenCount();
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (UWidget* Child = RosterActions->GetChildAt(Index))
			{
				if (UHorizontalBoxSlot* ActionSlot = Cast<UHorizontalBoxSlot>(Child->Slot))
				{
					const bool bLast = bUseTheme && Index == Count - 1;
					ActionSlot->SetPadding(FMargin(0.0f, 0.0f, bLast ? 0.0f : Gap, 0.0f));
				}
			}
		}
		if (UVerticalBoxSlot* RowSlot = Cast<UVerticalBoxSlot>(RosterActions->GetParent()->Slot))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomExtra));
		}
	}
	if (CreationActions)
	{
		const float HalfGap = bUseTheme ? ThemeGap * 0.5f : 3.0f;
		for (int32 Index = 0; Index < CreationActions->GetChildrenCount(); ++Index)
		{
			if (UWidget* Child = CreationActions->GetChildAt(Index))
			{
				if (UHorizontalBoxSlot* ActionSlot = Cast<UHorizontalBoxSlot>(Child->Slot))
				{
					ActionSlot->SetPadding(FMargin(HalfGap, 3.0f));
				}
			}
		}
		if (UVerticalBoxSlot* RowSlot = Cast<UVerticalBoxSlot>(CreationActions->Slot))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomExtra));
		}
	}
	if (DeleteConfirmationActions && !UsesSceneLayout()) // the scene's dialog spaces its own
	{
		const float HalfGap = bUseTheme ? ThemeGap * 0.5f : 4.0f;
		for (int32 Index = 0; Index < DeleteConfirmationActions->GetChildrenCount(); ++Index)
		{
			if (UWidget* Child = DeleteConfirmationActions->GetChildAt(Index))
			{
				if (UHorizontalBoxSlot* ActionSlot = Cast<UHorizontalBoxSlot>(Child->Slot))
				{
					ActionSlot->SetPadding(FMargin(HalfGap, 4.0f));
				}
			}
		}
	}
}

bool UAcPreWorldScreen::ApplyScrollBarTheme()
{
	bool bChanged = false;
	const auto SyncScroll = [&bChanged](UScrollBox* Scroll, bool& bSkinned)
	{
		if (!Scroll)
		{
			return;
		}
		if (AcUiKitStyle::ApplyScrollBarSkin(*Scroll, EAcUiScrollLook::Standard))
		{
			bChanged |= !bSkinned;
			bSkinned = true;
			return;
		}
		if (!bSkinned)
		{
			return;
		}
		bSkinned = false;
		bChanged = true;
		const UScrollBox* Defaults = GetDefault<UScrollBox>();
		Scroll->SetWidgetBarStyle(Defaults->GetWidgetBarStyle());
		Scroll->SetScrollbarThickness(Defaults->GetScrollbarThickness());
	};
	SyncScroll(RosterScroll, bRosterScrollSkinned);
	if (SelectStage && RosterListScroll)
	{
		const FVector2D Thickness = RosterListScroll->GetScrollbarThickness();
		AcCharacterScreenStyle::StyleScroll(*RosterListScroll);
		bChanged |= !Thickness.Equals(RosterListScroll->GetScrollbarThickness());
	}
	SyncScroll(CreationSkillDetailScroll, bSkillDetailScrollSkinned);
	if (CreateStage)
	{
		CreateStage->ApplyTheme(*RosterScroll);
	}
	return bChanged;
}

UVerticalBox* UAcPreWorldScreen::BuildFrame()
{
	USafeZone* SafeRoot = WidgetTree->ConstructWidget<USafeZone>(
		USafeZone::StaticClass(), TEXT("PreWorldSafeZone"));
	WidgetTree->RootWidget = SafeRoot;
	Backdrop = WidgetTree->ConstructWidget<UBorder>(
		UBorder::StaticClass(), TEXT("PreWorldBackdrop"));
	AcTextStyle::RegisterBackdrop(Backdrop);
	Backdrop->SetBrushColor(AcTextStyle::Backdrop());
	Backdrop->SetPadding(FMargin(8.0f));
	Backdrop->SetHorizontalAlignment(HAlign_Center);
	Backdrop->SetVerticalAlignment(VAlign_Center);
	SafeRoot->SetContent(Backdrop);

	// The retail map of Dereth, heavily dimmed, gives the screens a common ground
	// without putting any retail branding on a player-facing surface (ADR 0007).
	UOverlay* BackdropStack = WidgetTree->ConstructWidget<UOverlay>(
		UOverlay::StaticClass(), TEXT("PreWorldBackdropStack"));
	Backdrop->SetContent(BackdropStack);
	BackdropArt = WidgetTree->ConstructWidget<UImage>(
		UImage::StaticClass(), TEXT("PreWorldBackdropArt"));
	// Its tint is the palette's (PaintCodexSurfaces).
	BackdropArt->SetVisibility(ESlateVisibility::Collapsed);
	if (UOverlaySlot* ArtSlot =
			BackdropStack->AddChildToOverlay(BackdropArt))
	{
		ArtSlot->SetHorizontalAlignment(HAlign_Fill);
		ArtSlot->SetVerticalAlignment(VAlign_Fill);
	}
	if (PreWorldArt && AcPreWorldScreenPrivate::ApplyArtTexture(
			BackdropArt, PreWorldArt, PreWorldArt->GetMap().Image))
	{
		BackdropArt->SetVisibility(ESlateVisibility::HitTestInvisible);
	}
	// #8196: a few snowflakes over the map while it is Winter (RefreshSeasons shows it), under the frame.
	Snowfall = WidgetTree->ConstructWidget<UAcPreWorldSnowfall>(
		UAcPreWorldSnowfall::StaticClass(), TEXT("PreWorldSnowfall"));
	Snowfall->SetVisibility(ESlateVisibility::Collapsed);
	if (UOverlaySlot* SnowSlot = BackdropStack->AddChildToOverlay(Snowfall))
	{
		SnowSlot->SetHorizontalAlignment(HAlign_Fill);
		SnowSlot->SetVerticalAlignment(VAlign_Fill);
	}

	Frame = WidgetTree->ConstructWidget<USizeBox>(
		USizeBox::StaticClass(), TEXT("PreWorldFrame"));
	Frame->SetWidthOverride(1600.0f);
	Frame->SetHeightOverride(900.0f);
	if (UOverlaySlot* FrameSlot = BackdropStack->AddChildToOverlay(Frame))
	{
		FrameSlot->SetHorizontalAlignment(HAlign_Center);
		FrameSlot->SetVerticalAlignment(VAlign_Center);
	}

	UVerticalBox* Root = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("PreWorldRoot"));
	// Root keeps the margin the backdrop and the frame give it without a scene.
	static constexpr float SceneRootMargin = 16.0f;
	if (WantsSceneLayout(GetWorld()))
	{
		// The scene shows to the view's edges: no border of the backdrop round it.
		UBorderSlot* Ground = CastChecked<UBorderSlot>(BackdropStack->Slot);
		Ground->SetPadding(FMargin(0.0f));
		Ground->SetHorizontalAlignment(HAlign_Fill);
		Ground->SetVerticalAlignment(VAlign_Fill);
		UOverlay* FrameStack = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("PreWorldFrameStack"));
		Frame->SetContent(FrameStack);
		UOverlaySlot* RootSlot = FrameStack->AddChildToOverlay(Root);
		RootSlot->SetHorizontalAlignment(HAlign_Fill);
		RootSlot->SetVerticalAlignment(VAlign_Fill);
		RootSlot->SetPadding(FMargin(SceneRootMargin));
		BuildSceneLayer(*FrameStack);
	}
	else
	{
		Frame->SetContent(Root);
	}

	// The first-run brightness calibration: a layer over the frame, in this tree (#1961 part 2). An answer
	// saves through the settings subsystem (ApplyDraft); the focus goes back to the roster.
	FAcBrightnessCalibrationHost CalibrationHost;
	CalibrationHost.NamePrefix = TEXT("PreWorldCalibration");
	CalibrationHost.DeclineName = TEXT("Skip");
	CalibrationHost.DeclineLabel = NSLOCTEXT("MattekarPreWorld", "CalibrationSkip", "Skip");
	CalibrationHost.DeclineTooltip = NSLOCTEXT("MattekarPreWorld", "CalibrationSkipTip",
		"Keep your current brightness. You can change it any time in Settings, under Graphics.");
	CalibrationHost.Answer = [WeakScreen = TWeakObjectPtr<UAcPreWorldScreen>(this)](bool bContinue, float BrightnessEV)
	{
		UAcPreWorldScreen* Screen = WeakScreen.Get();
		UGameInstance* GameInstance = Screen ? Screen->GetGameInstance() : nullptr;
		UMattekarSettingsSubsystem* Settings =
			GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
		const bool bSaved = Settings && Settings->AnswerBrightnessCalibration(bContinue, BrightnessEV);
		if (!bSaved)
		{
			// Nothing was saved (no settings, or a settings change is under way): it is offered again next session.
			UE_LOG(LogAcUi, Log, TEXT("Brightness calibration: %s was not saved; it is offered again next session"),
				bContinue ? TEXT("continue") : TEXT("skip"));
		}
		return bSaved;
	};
	CalibrationHost.OnClosed = [WeakScreen = TWeakObjectPtr<UAcPreWorldScreen>(this)]()
	{
		if (UAcPreWorldScreen* Screen = WeakScreen.Get())
		{
			Screen->RestoreFocusAfterModal();
		}
	};
	BrightnessCalibration = NewObject<UAcBrightnessCalibrationLayer>(this);
	BrightnessCalibration->Build(*this, *WidgetTree, *BackdropStack, *Frame, MoveTemp(CalibrationHost));

	// The first-run keybind prompt (#3699), after the calibration and the same way: an answer saves through the
	// settings subsystem, and the focus goes back to the roster.
	FAcKeybindPresetHost KeybindHost;
	KeybindHost.NamePrefix = TEXT("PreWorldKeybinds");
	KeybindHost.Answer = [WeakScreen = TWeakObjectPtr<UAcPreWorldScreen>(this)](AcKeybindPresetPrompt::EAnswer Answer)
	{
		UAcPreWorldScreen* Screen = WeakScreen.Get();
		UGameInstance* GameInstance = Screen ? Screen->GetGameInstance() : nullptr;
		UMattekarSettingsSubsystem* Settings =
			GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
		bool bSaved = false;
		if (Settings && Answer == AcKeybindPresetPrompt::EAnswer::Import)
		{
			// #3700: the keymap it offered, imported over Classic for this account.
			AcRetailKeymap::FKeymap Keymap;
			FString Error;
			FAcInputBindingSet Imported;
			AcRetailKeymap::FImportResult Result;
			if (AcRetailKeymap::LoadFile(Screen->KeybindImportPath, Keymap, Error))
			{
				AcRetailKeymap::Import(Keymap, Imported, Result);
				UE_LOG(LogAcUi, Log, TEXT("Keybind prompt: %s"), *AcRetailKeymap::DescribeResult(Result,
					FPaths::GetCleanFilename(Screen->KeybindImportPath)).ToString());
				bSaved = Settings->AnswerKeybindPreset(Answer, Imported);
			}
		}
		else if (Settings)
		{
			bSaved = Settings->AnswerKeybindPreset(Answer);
		}
		if (!bSaved)
		{
			UE_LOG(LogAcUi, Log, TEXT("Keybind prompt: the answer was not saved; it is offered again next session"));
		}
		return bSaved;
	};
	KeybindHost.OnClosed = [WeakScreen = TWeakObjectPtr<UAcPreWorldScreen>(this)]()
	{
		if (UAcPreWorldScreen* Screen = WeakScreen.Get())
		{
			Screen->RestoreFocusAfterModal();
		}
	};
	KeybindPreset = NewObject<UAcKeybindPresetLayer>(this);
	KeybindPreset->Build(*this, *WidgetTree, *BackdropStack, *Frame, MoveTemp(KeybindHost));

	// The first-run theme picker (#7636), after the keybind prompt and the same way. A card's theme shows through the
	// session override (never saved); an answer saves through the settings subsystem, which ends the override.
	FAcUiThemePickerHost ThemeHost;
	ThemeHost.NamePrefix = TEXT("PreWorldTheme");
	ThemeHost.DeclineName = TEXT("Skip");
	ThemeHost.DeclineLabel = NSLOCTEXT("MattekarPreWorld", "ThemeSkip", "Skip");
	ThemeHost.Preview = [](EAcUiStyle Style) { AcUiPresentation::SetUiStyleOverride(Style); };
	ThemeHost.Answer = [WeakScreen = TWeakObjectPtr<UAcPreWorldScreen>(this)](bool bContinue, EAcUiStyle Style)
	{
		UAcPreWorldScreen* Screen = WeakScreen.Get();
		UGameInstance* GameInstance = Screen ? Screen->GetGameInstance() : nullptr;
		UMattekarSettingsSubsystem* Settings =
			GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
		const bool bSaved = Settings && Settings->AnswerUiStyle(bContinue, Style);
		if (!bSaved)
		{
			// Nothing was saved: the saved theme comes back, and the picker is offered again next session.
			AcUiPresentation::SetUiStyleOverride(TOptional<EAcUiStyle>());
			UE_LOG(LogAcUi, Log, TEXT("Theme picker: the answer was not saved; it is offered again next session"));
		}
		return bSaved;
	};
	ThemeHost.OnClosed = [WeakScreen = TWeakObjectPtr<UAcPreWorldScreen>(this)]()
	{
		if (UAcPreWorldScreen* Screen = WeakScreen.Get())
		{
			Screen->RestoreFocusAfterModal();
		}
	};
	ThemePicker = NewObject<UAcUiThemePickerLayer>(this);
	ThemePicker->Build(*this, *WidgetTree, *BackdropStack, *Frame, MoveTemp(ThemeHost));
	return Root;
}

void UAcPreWorldScreen::BuildTitleBlock(UVerticalBox* Root)
{
	TitleText = AcTextStyle::MakeText(
		WidgetTree, TEXT("PreWorldTitle"),
		FText::FromString(TEXT("Choose a Character")),
		AcTextStyle::EAcTextRole::Title);
	UHorizontalBox* Header = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("PreWorldHeader"));
	Header->AddChildToHorizontalBox(TitleText)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	BuildStamp = AcPreWorldScreenPrivate::AddBuildStamp(*WidgetTree, *Header, TEXT("PreWorldBuildStamp"));
	Root->AddChildToVerticalBox(Header)->SetPadding(
		FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	AcPreWorldScreenPrivate::SetPreWorldAccessibleText(
		TitleText, FText::FromString(
			TEXT("Project Mattekar character selection")));
	TitleRule = AcTextStyle::MakeRule(WidgetTree, TEXT("PreWorldTitleRule"));
	Root->AddChildToVerticalBox(TitleRule)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 10.0f));

	StatusText = AcPreWorldScreenPrivate::MakePreWorldText(
		WidgetTree, TEXT("PreWorldStatus"), FText(), 16);
	Root->AddChildToVerticalBox(StatusText)->SetPadding(
		FMargin(0.0f, 0.0f, 0.0f, 4.0f));

	CapacityText = AcTextStyle::MakeText(
		WidgetTree, TEXT("PreWorldCapacity"), FText(),
		AcTextStyle::EAcTextRole::Caption);
	Root->AddChildToVerticalBox(CapacityText)->SetPadding(
		FMargin(0.0f, 0.0f, 0.0f, 10.0f));
}

void UAcPreWorldScreen::BuildRosterBrand(UHorizontalBox* MainContent)
{
	RosterBrandColumn =
		WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(), TEXT("PreWorldRosterBrandColumn"));
	// Clip to its own column share so oversized brand or character text can never paint across Quit or off-screen.
	RosterBrandColumn->SetClipping(EWidgetClipping::ClipToBounds);
	UHorizontalBoxSlot* RosterBrandSlot =
		MainContent->AddChildToHorizontalBox(RosterBrandColumn);
	// The brand is decoration; give the character-select controls (and their five-button
	// action row) the larger share of the width. Fill horizontally so children wrap within the column rather than
	// overhanging symmetrically from HAlign_Center.
	FSlateChildSize BrandSize(ESlateSizeRule::Fill);
	BrandSize.Value = 0.5f;
	RosterBrandSlot->SetSize(BrandSize);
	RosterBrandSlot->SetHorizontalAlignment(HAlign_Fill);
	RosterBrandSlot->SetVerticalAlignment(VAlign_Center);
	// The Codex block (ADR 0046 section 3, ADR 0007): the emblem on a vellum plate (its ink hooves
	// would vanish on the dark ground), the wordmark over a gilt double rule, the tagline, then the
	// selection -- or, while the screen waits, what it is waiting for.
	BuildBrandEmblem();
	// The player-facing name is "Project Mattekar" (ADR 0007): "PROJECT" rides over the wordmark as a
	// small kicker in the eye's red, as on the website, so the mark still reads MATTEKAR. On the dark
	// ground the eye itself is too dark to read, so the kicker takes the theme's red for dark grounds.
	RosterBrandKicker = AcTextStyle::MakeText(
		WidgetTree, TEXT("PreWorldRosterBrandKicker"),
		FText::FromString(TEXT("PROJECT")), AcTextStyle::EAcTextRole::Brand, 16);
	RosterBrandKicker->SetJustification(ETextJustify::Center);
	AcTextStyle::RegisterTextColor(RosterBrandKicker, AcTextStyle::EAcPaletteRole::Negative);
	UTextBlock* BrandText = AcTextStyle::MakeText(
		WidgetTree, TEXT("PreWorldRosterBrand"),
		FText::FromString(TEXT("MATTEKAR")), AcTextStyle::EAcTextRole::Brand);
	BrandText->SetJustification(ETextJustify::Center);
	UVerticalBox* BrandLockup = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("PreWorldRosterBrandLockup"));
	BrandLockup->AddChildToVerticalBox(RosterBrandKicker)->SetHorizontalAlignment(HAlign_Center);
	BrandLockup->AddChildToVerticalBox(BrandText)->SetHorizontalAlignment(HAlign_Center);
	// A display-face title: it keeps its size while it fits the column and shrinks to fit when Text
	// Scale or a small screen would cut it off (the kit labels' rule; #2074). Its scale comes from the
	// settle pass's room (FitRosterBrand, #2495), so it fits on its first paint. The kicker scales with it.
	RosterBrandFit = WidgetTree->ConstructWidget<UScaleBox>(
		UScaleBox::StaticClass(), TEXT("PreWorldRosterBrandFit"));
	RosterBrandFit->SetStretch(EStretch::UserSpecified);
	RosterBrandFit->SetStretchDirection(EStretchDirection::DownOnly);
	RosterBrandFit->SetUserSpecifiedScale(1.0f);
	RosterBrandFit->SetContent(BrandLockup);
	RosterBrandColumn->AddChildToVerticalBox(RosterBrandFit)->
		SetHorizontalAlignment(HAlign_Fill);
	BrandRuleWidth = WidgetTree->ConstructWidget<USizeBox>(
		USizeBox::StaticClass(), TEXT("PreWorldBrandRuleWidth"));
	BrandRuleWidth->SetWidthOverride(260.0f);
	BrandRuleWidth->SetContent(AcPreWorldScreenPrivate::MakeBrandDoubleRule(*WidgetTree, TEXT("PreWorldBrandRule")));
	UVerticalBoxSlot* BrandRuleSlot = RosterBrandColumn->AddChildToVerticalBox(BrandRuleWidth);
	BrandRuleSlot->SetHorizontalAlignment(HAlign_Center);
	BrandRuleSlot->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));
	BrandTagline = AcTextStyle::MakeText(
		WidgetTree, TEXT("PreWorldRosterBrandTagline"),
		FText::FromString(TEXT("A familiar world, seen anew.")),
		AcTextStyle::EAcTextRole::Caption, 18);
	BrandTagline->SetJustification(ETextJustify::Center);
	BrandTagline->SetAutoWrapText(true);
	RosterBrandColumn->AddChildToVerticalBox(BrandTagline)->SetPadding(
		FMargin(0.0f, 10.0f, 0.0f, 0.0f));
	RosterBrandSelectionText = AcTextStyle::MakeText(
		WidgetTree, TEXT("PreWorldRosterBrandSelection"), FText(),
		AcTextStyle::EAcTextRole::Identity, 26);
	RosterBrandSelectionText->SetJustification(ETextJustify::Center);
	RosterBrandSelectionText->SetAutoWrapText(true);
	RosterBrandSelectionText->SetWrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping);
	RosterBrandColumn->AddChildToVerticalBox(
		RosterBrandSelectionText)->SetPadding(
			FMargin(0.0f, 22.0f, 0.0f, 0.0f));
	BrandStatusText = AcTextStyle::MakeText(
		WidgetTree, TEXT("PreWorldBrandStatus"), FText(),
		AcTextStyle::EAcTextRole::Body, 20);
	BrandStatusText->SetJustification(ETextJustify::Center);
	BrandStatusText->SetAutoWrapText(true);
	BrandStatusText->SetVisibility(ESlateVisibility::Collapsed);
	RosterBrandColumn->AddChildToVerticalBox(BrandStatusText)->SetPadding(
		FMargin(0.0f, 22.0f, 0.0f, 0.0f));
	if (!SelectStage)
	{
		BuildTipCard(*RosterBrandColumn);
	}
}

void UAcPreWorldScreen::BuildTipCard(UVerticalBox& Column)
{
	UTextBlock* TipLabel = AcTextStyle::MakeText(
		WidgetTree, TEXT("PreWorldTipLabel"), NSLOCTEXT("MattekarPreWorld", "TipLabel", "Tip"),
		AcTextStyle::EAcTextRole::Caption, 14);
	AcTextStyle::RegisterTextColor(TipLabel, AcTextStyle::EAcPaletteRole::Accent);
	TipText = AcTextStyle::MakeText(
		WidgetTree, TEXT("PreWorldTipText"), FText(), AcTextStyle::EAcTextRole::Body, 18);
	TipText->SetAutoWrapText(true);
	UVerticalBox* TipContent = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("PreWorldTipContent"));
	TipContent->AddChildToVerticalBox(TipLabel)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 4.0f));
	TipContent->AddChildToVerticalBox(TipText);
	UBorder* TipPanel = AcTextStyle::MakePanel(
		WidgetTree, TEXT("PreWorldTipPanel"), AcTextStyle::PanelRaised(), FMargin(16.0f, 12.0f));
	TipPanel->SetContent(TipContent);
	// At most a short paragraph wide: the column is as wide as its widest part, and a long tip must wrap
	// rather than widen the Codex block past the wordmark.
	TipCard = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldTipCard"));
	TipCard->SetMaxDesiredWidth(380.0f);
	TipCard->SetContent(TipPanel);
	TipCard->SetVisibility(ESlateVisibility::Collapsed);
	UVerticalBoxSlot* TipSlot = Column.AddChildToVerticalBox(TipCard);
	TipSlot->SetHorizontalAlignment(HAlign_Center);
	TipSlot->SetPadding(FMargin(0.0f, 28.0f, 0.0f, 0.0f));
}

void UAcPreWorldScreen::BuildBrandEmblem()
{
	constexpr float EmblemSize = 220.0f;
	BrandEmblemPlate = WidgetTree->ConstructWidget<UAcUiPage>(
		UAcUiPage::StaticClass(), TEXT("PreWorldEmblemPlate"));
	BrandEmblem = WidgetTree->ConstructWidget<UImage>(
		UImage::StaticClass(), TEXT("PreWorldEmblem"));
	BrandEmblem->SetVisibility(ESlateVisibility::HitTestInvisible);
	UVerticalBoxSlot* PlateSlot = RosterBrandColumn->AddChildToVerticalBox(BrandEmblemPlate);
	PlateSlot->SetHorizontalAlignment(HAlign_Center);
	PlateSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 18.0f));
	FSlateBrush EmblemBrush;
	if (AcUiBrandImage::MakeEmblemBrush(AcUiBrandImage::BrandDirectory(), EmblemSize, EmblemBrush))
	{
		bHasBrandEmblem = true;
		BrandEmblem->SetBrush(EmblemBrush);
		// In Winter the mattekar wears a hat (#8196); without the hat's file it is the emblem alone.
		BrandEmblemPlate->SetContent(BuildEmblemWithHat(*BrandEmblem, EmblemSize));
		AcPreWorldScreenPrivate::SetPreWorldAccessibleText(
			BrandEmblem, FText::FromString(TEXT("The Project Mattekar emblem")));
	}
	else
	{
		bHasBrandEmblem = false;
		// Without its file only the plate goes; the wordmark still names the game.
		BrandEmblemPlate->SetVisibility(ESlateVisibility::Collapsed);
	}
}

void UAcPreWorldScreen::BuildCreationPreview()
{
	// The character being made, named over its picture (the controls column keeps its height for the
	// choice rows, #2078).
	CreationSummaryText = AcTextStyle::MakeText(
		WidgetTree, TEXT("PreWorldCreationSummary"), FText(),
		AcTextStyle::EAcTextRole::Caption);
	CreationSummaryText->SetJustification(ETextJustify::Center);
	CreationSummaryText->SetAutoWrapText(true);
	CreationSummaryText->SetVisibility(ESlateVisibility::Collapsed);
	CreationPreviewColumn->AddChildToVerticalBox(CreationSummaryText)->SetPadding(
		FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	PreviewBlock = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("PreWorldPreviewBlock"));
	CreationPreviewColumn->AddChildToVerticalBox(PreviewBlock)->
		SetHorizontalAlignment(HAlign_Center);
	PreviewImage = WidgetTree->ConstructWidget<UImage>(
		UImage::StaticClass(), TEXT("PreWorldCreationPreview"));
	PreviewImage->SetDesiredSizeOverride(FVector2D(420.0f, 420.0f));
	PreviewImage->SetVisibility(ESlateVisibility::Collapsed);
	PreviewFrame = WidgetTree->ConstructWidget<USizeBox>(
		USizeBox::StaticClass(), TEXT("PreWorldCreationPreviewFrame"));
	PreviewFrame->SetWidthOverride(420.0f);
	PreviewFrame->SetHeightOverride(420.0f);
	// The figure stands straight on the page, with no plate or box around it (#2911).
	PreviewFrame->SetContent(PreviewImage);
	PreviewBlock->AddChildToVerticalBox(
		PreviewFrame)->SetHorizontalAlignment(HAlign_Center);
	AcPreWorldScreenPrivate::SetPreWorldAccessibleText(
		PreviewImage, FText::FromString(
			TEXT("Interactive three dimensional character preview. Drag to rotate, right drag to pan, and use the mouse wheel to zoom.")));
	UHorizontalBox* PreviewControls =
		WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("PreWorldPreviewControls"));
	PreviewBlock->AddChildToVerticalBox(
		PreviewControls)->SetHorizontalAlignment(HAlign_Center);
	// Shell-focusable (Tab reaches them), outside the arrow keys' navigation, as before.
	UAcUiButton* PreviewLeft = MakeShellGlyphButton(*WidgetTree, TEXT("PreviewRotateLeft"), TEXT("<"),
		NSLOCTEXT("MattekarPreWorld", "PreviewRotateLeft", "Rotate Preview Left"));
	UAcUiButton* PreviewRight = MakeShellGlyphButton(*WidgetTree, TEXT("PreviewRotateRight"), TEXT(">"),
		NSLOCTEXT("MattekarPreWorld", "PreviewRotateRight", "Rotate Preview Right"));
	UAcUiButton* PreviewZoomIn = MakeShellGlyphButton(*WidgetTree, TEXT("PreviewZoomIn"), TEXT("+"),
		NSLOCTEXT("MattekarPreWorld", "PreviewZoomIn", "Zoom Preview In"));
	UAcUiButton* PreviewZoomOut = MakeShellGlyphButton(*WidgetTree, TEXT("PreviewZoomOut"), TEXT("-"),
		NSLOCTEXT("MattekarPreWorld", "PreviewZoomOut", "Zoom Preview Out"));
	// A word, so a word role: it reads as its label.
	UAcUiButton* PreviewReset = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree, TEXT("PreviewReset"),
		NSLOCTEXT("MattekarPreWorld", "PreviewReset", "Reset View"), EAcUiButtonRole::Secondary);
	for (UAcUiButton* Button :
		{PreviewLeft, PreviewRight, PreviewZoomIn,
		 PreviewZoomOut, PreviewReset})
	{
		PreviewControls->AddChildToHorizontalBox(Button)->SetPadding(
			FMargin(2.0f));
	}
	PreviewLeft->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandlePreviewLeft);
	PreviewRight->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandlePreviewRight);
	PreviewZoomIn->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandlePreviewZoomIn);
	PreviewZoomOut->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandlePreviewZoomOut);
	PreviewReset->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandlePreviewReset);
}

void UAcPreWorldScreen::BuildCreationHeader(UVerticalBox* ControlsColumn)
{
	PageTipText = AcTextStyle::MakeText(
		WidgetTree, TEXT("PreWorldCreationPageTip"), FText(),
		AcTextStyle::EAcTextRole::Caption);
	PageTipText->SetVisibility(ESlateVisibility::Collapsed);
	ControlsColumn->AddChildToVerticalBox(PageTipText)->SetPadding(
		FMargin(0.0f, 0.0f, 0.0f, 8.0f));

	NameBox = WidgetTree->ConstructWidget<UEditableTextBox>(
		UEditableTextBox::StaticClass(), TEXT("CreationName"));
	NameBox->SetHintText(FText::FromString(
		TEXT("Character name")));
	AcTextStyle::StyleTextBox(NameBox);
	UAcTooltipWidget::Apply(NameBox, NSLOCTEXT("MattekarPreWorld",
		"CreationNameTooltip",
		"Your name is checked when you create the character."));
	NameBox->SetVisibility(ESlateVisibility::Collapsed);
	NameBox->OnTextChanged.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandleNameChanged);
	ControlsColumn->AddChildToVerticalBox(NameBox)->SetPadding(
		FMargin(0.0f, 0.0f, 0.0f, 8.0f));
}

void UAcPreWorldScreen::BuildRosterPanel(UVerticalBox* ControlsColumn)
{
	RosterScroll = WidgetTree->ConstructWidget<UScrollBox>(
		UScrollBox::StaticClass(), TEXT("PreWorldRosterScroll"));
	RosterScroll->SetScrollBarVisibility(
		ESlateVisibility::Visible);
	RosterScroll->OnUserScrolled.AddDynamic(this, &UAcPreWorldScreen::HandleRosterUserScrolled);
	RosterBox = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("PreWorldRoster"));
	RosterListScroll = SelectStage ? &SelectStage->GetListScroll() : RosterScroll.Get();
	RosterListScroll->AddChild(RosterBox);
	// The creator's page shares the scroll box: its note, then its choice rows (RebuildCreationControls).
	CreationNoteText = AcTextStyle::MakeText(WidgetTree, TEXT("PreWorldCreationNote"), FText(),
		AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell);
	CreationNoteText->SetAutoWrapText(true);
	CreationNoteText->SetVisibility(ESlateVisibility::Collapsed);
	RosterScroll->AddChild(CreationNoteText);
	CreationStepsBox = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("PreWorldCreationSteps"));
	CreationStepsBox->SetVisibility(ESlateVisibility::Collapsed);
	RosterScroll->AddChild(CreationStepsBox);
	// The choice rows in it are the appearance editor's (#2903); their steps and clicks go to the draft.
	AppearanceEditor = NewObject<UAcAppearanceEditor>(this);
	AppearanceEditor->Initialize(*WidgetTree, *CreationStepsBox);
	AppearanceEditor->OnStepRequested().BindUObject(this, &UAcPreWorldScreen::HandleAppearanceStep);
	AppearanceEditor->OnChooseRequested().BindUObject(this, &UAcPreWorldScreen::HandleAppearanceChoose);
	AppearanceEditor->OnShadeRequested().BindUObject(this, &UAcPreWorldScreen::HandleAppearanceShade);
	AppearanceEditor->OnFocusRequested().BindWeakLambda(this, [this](UWidget& Target) { FocusControl(&Target); });
	// #8332: the credits left, pinned over the list where they are spent (RefreshCreationPoints): the label, then the
	// number at the panel's right edge, large, in a tone that says whether points are left, spent or overspent.
	UVerticalBox* RosterPanelContent = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("PreWorldRosterPanelContent"));
	CreationPointsRow = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("PreWorldCreationPoints"));
	CreationPointsLabel = AcTextStyle::MakeText(WidgetTree, TEXT("PreWorldCreationPointsLabel"), FText(),
		AcTextStyle::EAcTextRole::Heading, AcTextStyle::EAcTextSurface::Shell);
	// The body face, large: its lining figures read as a count (the display face's old-style 0 reads as a letter o).
	CreationPointsValue = AcTextStyle::MakeText(WidgetTree, TEXT("PreWorldCreationPointsValue"), FText(),
		AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell, 26);
	UHorizontalBoxSlot* PointsLabelSlot = CreationPointsRow->AddChildToHorizontalBox(CreationPointsLabel);
	PointsLabelSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	PointsLabelSlot->SetVerticalAlignment(VAlign_Center);
	CreationPointsRow->AddChildToHorizontalBox(CreationPointsValue)->SetVerticalAlignment(VAlign_Center);
	CreationPointsRow->SetVisibility(ESlateVisibility::Collapsed);
	RosterPanelContent->AddChildToVerticalBox(CreationPointsRow)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	RosterPanelContent->AddChildToVerticalBox(RosterScroll)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	UBorder* RosterPanel = AcTextStyle::MakePanel(
		WidgetTree, TEXT("PreWorldRosterPanel"),
		AcTextStyle::Panel(), FMargin(12.0f, 10.0f));
	RosterPanel->SetContent(RosterPanelContent);
	UVerticalBoxSlot* RosterSlot =
		ControlsColumn->AddChildToVerticalBox(RosterPanel);
	RosterSlot->SetSize(
		FSlateChildSize(ESlateSizeRule::Fill));
	RosterSlot->SetPadding(
		FMargin(0.0f, 0.0f, 0.0f, 14.0f));
}

void UAcPreWorldScreen::BuildPluginChoices(UVerticalBox& Column)
{
	// #5934: the lobby's saved Load Decal choice, offered here too (a launcher login never shows the lobby).
	LoadDecalCheck = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("PreWorldLoadDecal"));
	LoadDecalCheck->SetShellFocusable(true);
	LoadDecalCheck->SetLabel(NSLOCTEXT("MattekarPreWorld", "LoadDecal", "Load Decal Plugins"));
	LoadDecalCheck->SetVisibility(ESlateVisibility::Collapsed);
	LoadDecalCheck->OnPayloadCheckChanged().AddUObject(this, &UAcPreWorldScreen::HandleLoadDecalChanged);
	UAcTooltipWidget::Apply(LoadDecalCheck, NSLOCTEXT("MattekarPreWorld", "LoadDecalTooltip",
		"Run your Decal plugins when you enter the world. The choice is saved for later logins."));
	UVerticalBoxSlot* DecalSlot = Column.AddChildToVerticalBox(LoadDecalCheck);
	DecalSlot->SetHorizontalAlignment(HAlign_Left);
	// In by its focus edge's outset: the edge is drawn outside the box, and the column clips at its own edge.
	DecalSlot->SetPadding(FMargin(AcUiKitMetrics::ShellFocusOutset, 0.0f, 0.0f, 10.0f));

	// The lobby's saved Load RynthCore choice, likewise (ThwargLaunch's direct login skips the lobby).
	LoadRynthCoreCheck =
		WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("PreWorldLoadRynthCore"));
	LoadRynthCoreCheck->SetShellFocusable(true);
	LoadRynthCoreCheck->SetLabel(NSLOCTEXT("MattekarPreWorld", "LoadRynthCore", "Load RynthCore Plugins"));
	LoadRynthCoreCheck->SetVisibility(ESlateVisibility::Collapsed);
	LoadRynthCoreCheck->OnPayloadCheckChanged().AddUObject(this, &UAcPreWorldScreen::HandleLoadRynthCoreChanged);
	UAcTooltipWidget::Apply(LoadRynthCoreCheck, NSLOCTEXT("MattekarPreWorld", "LoadRynthCoreTooltip",
		"Start RynthHost and run your RynthCore plugins. The choice is saved for later logins."));
	UVerticalBoxSlot* RynthCoreSlot = Column.AddChildToVerticalBox(LoadRynthCoreCheck);
	RynthCoreSlot->SetHorizontalAlignment(HAlign_Left);
	RynthCoreSlot->SetPadding(FMargin(AcUiKitMetrics::ShellFocusOutset, 0.0f, 0.0f, 10.0f));
}

void UAcPreWorldScreen::BuildRosterActions(UVerticalBox* ControlsColumn)
{
	BuildPluginChoices(*ControlsColumn);
	MakeRosterControls();

	// Each button asks for its label and plate padding. If the column is narrower than
	// their combined width, fit the whole row so the labels keep a common scale.
	UAcUiLabelFit* ActionFit = WidgetTree->ConstructWidget<UAcUiLabelFit>(
		UAcUiLabelFit::StaticClass(), TEXT("PreWorldActions"));
	ControlsColumn->AddChildToVerticalBox(ActionFit);
	RosterActions = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("PreWorldActionButtons"));
	ActionFit->SetContent(RosterActions);
	for (UAcUiButton* Button :
		{EnterButton, CreateButton, DeleteButton, RestoreButton, SettingsButton, ServerListButton, QuitButton})
	{
		RosterActions->AddChildToHorizontalBox(Button);
	}
}

void UAcPreWorldScreen::MakeRosterControls()
{
	EnterButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree, TEXT("PreWorldEnter"),
		NSLOCTEXT("MattekarPreWorld", "Enter", "Enter World"), EAcUiButtonRole::Primary);
	CreateButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree, TEXT("PreWorldCreate"),
		NSLOCTEXT("MattekarPreWorld", "Create", "Create Character"), EAcUiButtonRole::Secondary);
	DeleteButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree, TEXT("PreWorldDelete"),
		NSLOCTEXT("MattekarPreWorld", "Delete", "Delete Character"), EAcUiButtonRole::Destructive);
	RestoreButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree, TEXT("PreWorldRestore"),
		NSLOCTEXT("MattekarPreWorld", "Restore", "Restore Character"), EAcUiButtonRole::Secondary);
	RestoreButton->SetVisibility(ESlateVisibility::Collapsed);
	QuitButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree, TEXT("PreWorldQuit"),
		NSLOCTEXT("MattekarPreWorld", "Quit", "Quit"), EAcUiButtonRole::Secondary);
	SettingsButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree, TEXT("PreWorldSettings"),
		NSLOCTEXT("MattekarPreWorld", "Settings", "Settings"), EAcUiButtonRole::Secondary);
	ServerListButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree, TEXT("PreWorldServerList"),
		NSLOCTEXT("MattekarPreWorld", "ServerList", "Server List"), EAcUiButtonRole::Secondary);
	ServerListButton->SetVisibility(ESlateVisibility::Collapsed);
	EnterButton->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandleEnter);
	QuitButton->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandleQuit);
	ServerListButton->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandleServerList);
	UAcTooltipWidget::Apply(ServerListButton, NSLOCTEXT("MattekarPreWorld",
		"ServerListTooltip", "Close the game and choose another server or account."));
	SettingsButton->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandleSettings);
	CreateButton->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandleCreate);
	DeleteButton->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandleDelete);
	RestoreButton->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandleRestore);
	// Tooltips, not accessible labels: an accessible label would replace them (the buttons read as their labels).
	ApplyCreateTooltip();
	UAcTooltipWidget::Apply(DeleteButton, NSLOCTEXT("MattekarPreWorld",
		"DeleteTooltip", "Delete the selected character."));
}

void UAcPreWorldScreen::BuildDeleteConfirmation(UVerticalBox* ControlsColumn)
{
	// The kit confirmation's plate (raised, in a 1 px horn edge) around the prompt. The kit's own
	// UAcUiConfirmation is a window's (a window-manager claim, no typed-name guard), so the pre-world
	// keeps its own prompt on the same paint.
	DeleteConfirmationPanel =
		WidgetTree->ConstructWidget<UBorder>(
			UBorder::StaticClass(),
			TEXT("PreWorldDeleteConfirmation"));
	DeleteConfirmationPanel->SetPadding(FMargin(12.0f, 10.0f));
	DeleteConfirmationPanel->SetVisibility(
		ESlateVisibility::Collapsed);
	ControlsColumn->AddChildToVerticalBox(
		DeleteConfirmationPanel)->SetPadding(
			FMargin(0.0f, 12.0f, 0.0f, 8.0f));
	UVerticalBox* DeleteConfirmationBox =
		WidgetTree->ConstructWidget<UVerticalBox>(
			UVerticalBox::StaticClass(),
			TEXT("PreWorldDeleteConfirmationBox"));
	DeleteConfirmationPanel->SetContent(DeleteConfirmationBox);
	PaintDeleteConfirmation();
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { PaintDeleteConfirmation(); });
	// The question in body text, then what happens in muted text (orange is for warnings).
	DeleteTitleText = AcTextStyle::MakeText(
		WidgetTree, TEXT("PreWorldDeleteTitle"), FText(),
		AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell);
	DeleteConfirmationBox->AddChildToVerticalBox(
		DeleteTitleText)->SetPadding(
			FMargin(0.0f, 0.0f, 0.0f, 4.0f));
	DeleteWarningText = AcTextStyle::MakeText(
		WidgetTree, TEXT("PreWorldDeleteWarning"), FText(),
		AcTextStyle::EAcTextRole::Caption, 15);
	DeleteWarningText->SetAutoWrapText(true);
	AcTextStyle::RegisterTextColor(DeleteWarningText, AcTextStyle::EAcPaletteRole::TextMuted);
	DeleteConfirmationBox->AddChildToVerticalBox(
		DeleteWarningText)->SetPadding(
			FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	DeleteNameBox =
		WidgetTree->ConstructWidget<UEditableTextBox>(
			UEditableTextBox::StaticClass(),
			TEXT("PreWorldDeleteName"));
	DeleteNameBox->SetHintText(NSLOCTEXT("MattekarPreWorld",
		"DeleteNameHint", "Character Name"));
	AcTextStyle::StyleTextBox(DeleteNameBox);
	DeleteNameBox->OnTextChanged.AddUniqueDynamic(
		this,
		&UAcPreWorldScreen::HandleDeletionNameChanged);
	DeleteConfirmationBox->AddChildToVerticalBox(
		DeleteNameBox)->SetPadding(
			FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	DeleteConfirmationActions =
		WidgetTree->ConstructWidget<UHorizontalBox>(
			UHorizontalBox::StaticClass(),
			TEXT("PreWorldDeleteConfirmationActions"));
	DeleteConfirmationBox->AddChildToVerticalBox(
		DeleteConfirmationActions);
	ConfirmDeleteButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree, TEXT("PreWorldConfirmDelete"),
		NSLOCTEXT("MattekarPreWorld", "ConfirmDelete", "Delete"), EAcUiButtonRole::Destructive);
	CancelDeleteButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree, TEXT("PreWorldCancelDelete"),
		NSLOCTEXT("MattekarPreWorld", "CancelDelete", "Cancel"), EAcUiButtonRole::Secondary);
	DeleteConfirmationActions->AddChildToHorizontalBox(
		ConfirmDeleteButton)->SetPadding(FMargin(4.0f));
	DeleteConfirmationActions->AddChildToHorizontalBox(
		CancelDeleteButton)->SetPadding(FMargin(4.0f));
	ConfirmDeleteButton->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandleConfirmDelete);
	CancelDeleteButton->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandleCancelDelete);
}

void UAcPreWorldScreen::PaintDeleteConfirmation()
{
	if (DeleteConfirmationPanel != nullptr)
	{
		DeleteConfirmationPanel->SetBrush(AcUiKitStyle::MakeConfirmationPlate(
			AcUiKitStyle::ResolveConfirmation(AcUiPresentation::IsHighContrast())));
	}
}

void UAcPreWorldScreen::BuildCreationActions(UVerticalBox* Root)
{
	CreationActions =
		WidgetTree->ConstructWidget<UHorizontalBox>(
			UHorizontalBox::StaticClass(),
			TEXT("PreWorldCreationActions"));
	CreationActions->SetVisibility(ESlateVisibility::Collapsed);
	Root->AddChildToVerticalBox(CreationActions);
	RandomizeButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree, TEXT("CreationRandomize"),
		NSLOCTEXT("MattekarPreWorld", "Randomize", "Randomize"), EAcUiButtonRole::Secondary);
	SubmitCreateButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree, TEXT("CreationSubmit"),
		NSLOCTEXT("MattekarPreWorld", "SubmitCreate", "Create Character"), EAcUiButtonRole::Primary);
	ConfirmAttributesButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree, TEXT("CreationConfirmAttributes"),
		NSLOCTEXT("MattekarPreWorld", "ConfirmAttributes", "Create with Unused Attributes"), EAcUiButtonRole::Primary);
	CancelCreateButton = AcPreWorldScreenPrivate::MakeShellButton(*WidgetTree, TEXT("CreationCancel"),
		NSLOCTEXT("MattekarPreWorld", "CancelCreate", "Cancel"), EAcUiButtonRole::Secondary);
	for (UAcUiButton* Button :
		{RandomizeButton, SubmitCreateButton,
		 ConfirmAttributesButton, CancelCreateButton})
	{
		UHorizontalBoxSlot* ActionSlot =
			CreationActions->AddChildToHorizontalBox(Button);
		ActionSlot->SetPadding(FMargin(3.0f));
		// Fill, like the roster actions (an auto slot let the long label widen the row past the frame);
		// the create action takes half the frame's width, so "Create with unused attributes" keeps its
		// size at Text Scale 1.5 on a 1280x720 screen at UI Scale 1.25 (#2078).
		FSlateChildSize ActionSize(ESlateSizeRule::Fill);
		ActionSize.Value = Button == SubmitCreateButton || Button == ConfirmAttributesButton ? 2.0f : 1.0f;
		ActionSlot->SetSize(ActionSize);
	}
	RandomizeButton->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandleRandomize);
	SubmitCreateButton->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandleSubmitCreate);
	ConfirmAttributesButton->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandleConfirmAttributes);
	CancelCreateButton->OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldScreen::HandleCancelCreate);
}

void UAcPreWorldScreen::BuildCreationNav(UVerticalBox* Root)
{
	// The kit's page tabs, one row across the frame over both columns (#2078), built shell-focusable
	// (ADR 0046 section 6): each takes the keyboard and shows the shell focus edge. Short of room
	// they compress, then wrap whole tabs onto a second line. The screen owns the arrow keys.
	CreationNav = WidgetTree->ConstructWidget<UAcUiTabStrip>(
		UAcUiTabStrip::StaticClass(), TEXT("PreWorldCreationNav"));
	CreationNav->SetShellFocusable(true);
	CreationNav->SetStyle(EAcUiTabStripStyle::Tabs);
	CreationNav->SetVisibility(ESlateVisibility::Collapsed);
	Root->AddChildToVerticalBox(CreationNav)->SetPadding(
		FMargin(0.0f, 0.0f, 0.0f, 10.0f));
	// The tab set is the client's own page taxonomy; the retail names come from the
	// imported art manifest and fall back to the same fixed order without it.
	const TArray<FAcPreWorldArtPage>* ArtPages =
		PreWorldArt ? &PreWorldArt->GetPages() : nullptr;
	static const TCHAR* FallbackPageNames[AC_PREWORLD_CREATION_PAGE_COUNT] = {
		TEXT("Heritage"), TEXT("Profession"), TEXT("Skills"),
		TEXT("Appearance"), TEXT("Town"), TEXT("Summary")};
	TArray<FText> Labels;
	for (int32 Page = 0; Page < AC_PREWORLD_CREATION_PAGE_COUNT; ++Page)
	{
		const bool bHasArtPage = ArtPages && ArtPages->IsValidIndex(Page);
		Labels.Add(FText::FromString(bHasArtPage ? (*ArtPages)[Page].Name : FallbackPageNames[Page]));
	}
	CreationNav->SetLabels(Labels);
	CreationNav->OnTabSelected.AddUniqueDynamic(this, &UAcPreWorldScreen::HandleCreationTabSelected);
	// The strip makes its tabs as it is built: build it now so each tab can take its art tooltip.
	CreationNav->TakeWidget();
	for (int32 Page = 0; Page < AC_PREWORLD_CREATION_PAGE_COUNT; ++Page)
	{
		UButton* Tab = CreationNav->GetTabButton(Page);
		if (Tab != nullptr && ArtPages && ArtPages->IsValidIndex(Page) && !(*ArtPages)[Page].Tooltip.IsEmpty())
		{
			UAcTooltipWidget::Apply(Tab, FText::FromString((*ArtPages)[Page].Tooltip));
		}
	}
}

void UAcPreWorldScreen::BuildCreationContext()
{
	if (WidgetTree == nullptr || CreationPreviewColumn == nullptr)
	{
		return;
	}
	// Heritage and profession pages show the client's own illustration for the
	// current choice, exactly as the retail pages do.
	IllustrationBlock = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("PreWorldIllustrationBlock"));
	IllustrationBlock->SetVisibility(ESlateVisibility::Collapsed);
	CreationPreviewColumn->AddChildToVerticalBox(IllustrationBlock)->
		SetHorizontalAlignment(HAlign_Center);
	IllustrationImage = WidgetTree->ConstructWidget<UImage>(
		UImage::StaticClass(), TEXT("PreWorldIllustration"));
	IllustrationFrame = WidgetTree->ConstructWidget<USizeBox>(
		USizeBox::StaticClass(), TEXT("PreWorldIllustrationFrame"));
	IllustrationFrame->SetWidthOverride(265.0f);
	IllustrationFrame->SetHeightOverride(451.0f);
	UBorder* IllustrationMount = AcTextStyle::MakePanel(
		WidgetTree, TEXT("PreWorldIllustrationMount"),
		AcTextStyle::PanelRaised(), FMargin(4.0f));
	IllustrationMount->SetContent(IllustrationImage);
	IllustrationFrame->SetContent(IllustrationMount);
	IllustrationBlock->AddChildToVerticalBox(IllustrationFrame)->
		SetHorizontalAlignment(HAlign_Center);

	// The start-town page presents the retail map of Dereth with the client's own
	// marker positions; each marker is a real focusable control.
	MapBlock = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("PreWorldMapBlock"));
	MapBlock->SetVisibility(ESlateVisibility::Collapsed);
	CreationPreviewColumn->AddChildToVerticalBox(MapBlock)->
		SetHorizontalAlignment(HAlign_Center);
	MapFrame = WidgetTree->ConstructWidget<USizeBox>(
		USizeBox::StaticClass(), TEXT("PreWorldMapFrame"));
	MapFrame->SetWidthOverride(420.0f);
	MapFrame->SetHeightOverride(420.0f);
	UBorder* MapMount = AcTextStyle::MakePanel(
		WidgetTree, TEXT("PreWorldMapMount"),
		AcTextStyle::PanelRaised(), FMargin(MapMountPadding));
	MapFrame->SetContent(MapMount);
	MapBlock->AddChildToVerticalBox(MapFrame)->
		SetHorizontalAlignment(HAlign_Center);
	UOverlay* MapStack = WidgetTree->ConstructWidget<UOverlay>(
		UOverlay::StaticClass(), TEXT("PreWorldMapStack"));
	MapMount->SetContent(MapStack);
	MapImage = WidgetTree->ConstructWidget<UImage>(
		UImage::StaticClass(), TEXT("PreWorldMapImage"));
	if (PreWorldArt)
	{
		AcPreWorldScreenPrivate::ApplyArtTexture(MapImage, PreWorldArt, PreWorldArt->GetMap().Image);
	}
	if (UOverlaySlot* MapImageSlot = MapStack->AddChildToOverlay(MapImage))
	{
		MapImageSlot->SetHorizontalAlignment(HAlign_Fill);
		MapImageSlot->SetVerticalAlignment(VAlign_Fill);
	}
	TownMap = WidgetTree->ConstructWidget<UAcPreWorldTownMap>(UAcPreWorldTownMap::StaticClass(), TEXT("PreWorldTownMap"));
	TownMap->SetVisibility(ESlateVisibility::HitTestInvisible);
	if (UOverlaySlot* LandSlot = MapStack->AddChildToOverlay(TownMap))
	{
		LandSlot->SetHorizontalAlignment(HAlign_Fill);
		LandSlot->SetVerticalAlignment(VAlign_Fill);
	}
	MapCanvas = WidgetTree->ConstructWidget<UCanvasPanel>(
		UCanvasPanel::StaticClass(), TEXT("PreWorldMapCanvas"));
	if (UOverlaySlot* CanvasSlot = MapStack->AddChildToOverlay(MapCanvas))
	{
		CanvasSlot->SetHorizontalAlignment(HAlign_Fill);
		CanvasSlot->SetVerticalAlignment(VAlign_Fill);
	}
	AcPreWorldScreenPrivate::SetPreWorldAccessibleText(
		MapImage, FText::FromString(
			TEXT("Map of Dereth. Choose a starting town by activating one of its markers.")));

	// One shared lore page serves whichever context block is showing: lore is a document, so it is
	// set on vellum (ADR 0046 section 3), at the shell's prose size.
	LorePanel = WidgetTree->ConstructWidget<UAcUiPage>(
		UAcUiPage::StaticClass(), TEXT("PreWorldLorePanel"));
	UVerticalBox* LoreBox = WidgetTree->ConstructWidget<UVerticalBox>(
		UVerticalBox::StaticClass(), TEXT("PreWorldLoreBox"));
	LorePanel->SetContent(LoreBox);
	LoreTitleText = UAcUiPage::MakeText(*WidgetTree, TEXT("PreWorldLoreTitle"), FText(),
		AcTextStyle::EAcTextRole::Heading, false, true, AcTextStyle::EAcTextSurface::Shell);
	LoreBox->AddChildToVerticalBox(LoreTitleText)->SetPadding(
		FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	LoreBox->AddChildToVerticalBox(UAcUiPage::MakeRule(*WidgetTree, TEXT("PreWorldLoreRule")))->SetPadding(
		FMargin(0.0f, 0.0f, 0.0f, 8.0f));
	LoreScroll = WidgetTree->ConstructWidget<UScrollBox>(
		UScrollBox::StaticClass(), TEXT("PreWorldLoreScroll"));
	LoreScroll->SetScrollBarVisibility(ESlateVisibility::Visible);
	// Keep the more-text hints, but shrink the default 8-unit shadows so they
	// read as page edges rather than horizontal scrollbars on vellum.
	FScrollBoxStyle LoreScrollStyle = LoreScroll->GetWidgetStyle();
	LoreScrollStyle.TopShadowBrush.ImageSize.Y = 3.0f;
	LoreScrollStyle.BottomShadowBrush.ImageSize.Y = 3.0f;
	LoreScroll->SetWidgetStyle(LoreScrollStyle);
	LoreText = UAcUiPage::MakeText(*WidgetTree, TEXT("PreWorldLoreText"), FText(),
		AcTextStyle::EAcTextRole::Lore, false, true, AcTextStyle::EAcTextSurface::Shell);
	LoreScroll->AddChild(LoreText);
	UVerticalBoxSlot* LoreScrollSlot =
		LoreBox->AddChildToVerticalBox(LoreScroll);
	LoreScrollSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	UVerticalBoxSlot* LorePanelSlot =
		CreationPreviewColumn->AddChildToVerticalBox(LorePanel);
	LorePanelSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	LorePanelSlot->SetPadding(FMargin(0.0f, 10.0f, 0.0f, 0.0f));
	LorePanel->SetVisibility(ESlateVisibility::Collapsed);
}

void UAcPreWorldScreen::RebuildTownMarkers()
{
	if (MapCanvas == nullptr || MapFrame == nullptr ||
		Domain == nullptr || Domain->GetModel() == nullptr)
	{
		return;
	}
	if (!PreWorldArt)
	{
		return;
	}
	const FAcPreWorldArtMap& Map = PreWorldArt->GetMap();
	if (!Map.IsValid())
	{
		return;
	}
	const UAcPreWorldModel* Model = Domain->GetModel();
	const int32 SelectedStartArea = Model->HasCreationState()
		? static_cast<int32>(Domain->GetPresentedCreation().start_area)
		: INDEX_NONE;
	const bool bEnabled =
		Model->GetOperationStatus() !=
			EAcPreWorldOperationStatus::Pending &&
		!Model->IsStale() && Model->HasCreationCatalog() &&
		Model->HasCreationState();
	const FVector2D Presented(
		MapFrame->WidthOverride, MapFrame->HeightOverride);
	const FVector2D Drawn = Presented - FVector2D(MapMountPadding * 2.0f);
	bMarkersOnLand = TownMap && TownMap->HasLand();

	// This rebuild destroys the focused marker, so note which town owned focus. The
	// memory is only taken here, and only given up when the user deliberately goes
	// elsewhere (MoveCreationFocus, the action-row hand-off, a page change, leaving
	// creation). Inferring "something else has focus" here would clear it during the
	// pending rebuild, when the activated marker is already destroyed and focus is
	// briefly nowhere -- which is exactly the window it exists to cover.
	for (const UAcPreWorldTownMarkerButton* Marker : TownMarkerButtons)
	{
		if (IsValid(Marker) && Marker->HasKeyboardFocus())
		{
			FocusedStartArea = Marker->GetStartArea();
			break;
		}
	}

	MapCanvas->ClearChildren();
	TownMarkerButtons.Reset();
	for (const FAcPreWorldArtTown& Town : Map.Towns)
	{
		// A town the client's catalog does not currently offer is not presented at
		// all, rather than presented and refused on activation (ADR 0020).
		if (!IsPublishedStartArea(Town.StartArea))
		{
			continue;
		}
		const bool bSelected = Town.StartArea == SelectedStartArea;
		UAcPreWorldTownMarkerButton* Marker =
			WidgetTree->ConstructWidget<UAcPreWorldTownMarkerButton>(
				UAcPreWorldTownMarkerButton::StaticClass());
		// The button is only the place to click; the marker in it draws how it stands.
		FSlateBrush Bare;
		Bare.DrawAs = ESlateBrushDrawType::NoDrawType;
		FButtonStyle Style;
		Style.SetNormal(Bare).SetHovered(Bare).SetPressed(Bare).SetDisabled(Bare);
		Style.SetNormalPadding(FMargin(0.0f)).SetPressedPadding(FMargin(0.0f));
		Marker->SetStyle(Style);
		UAcPreWorldTownMarker* const Look =
			WidgetTree->ConstructWidget<UAcPreWorldTownMarker>(UAcPreWorldTownMarker::StaticClass());
		Look->SetVisibility(ESlateVisibility::HitTestInvisible);
		Look->SetChosen(bSelected);
		Look->SetPointerLeads(bPointerLeads);
		Marker->SetMarker(*Look);
		Marker->Configure(this, Town.StartArea);
		Marker->SetIsEnabled(bEnabled);
		UAcTooltipWidget::Apply(Marker, FText::FromString(Town.Name));
		AcPreWorldScreenPrivate::SetPreWorldAccessibleText(
			Marker, FText::FromString(FString::Printf(
				TEXT("%s starting town%s"), *Town.Name,
				bSelected ? TEXT(", selected") : TEXT(""))));
		TownMarkerButtons.Add(Marker);

		// On the Map's drawing a town stands where the Map has it; retail's own spots were set by eye on its picture.
		FVector2D Spot(Town.Marker);
		if (FVector2D Share = FVector2D::ZeroVector; bMarkersOnLand && TownMap->FindTown(Town.Name, Share))
		{
			Spot = Share * FVector2D(Map.Size);
		}
		const FAcPreWorldMapPlacement Placement = AcPreWorldMapMarkerPlacement(Map.Size.X, Map.Size.Y,
			FMath::RoundToInt32(Spot.X), FMath::RoundToInt32(Spot.Y), Map.MarkerSize, static_cast<float>(Drawn.X),
			static_cast<float>(Drawn.Y));
		if (UCanvasPanelSlot* MarkerSlot =
				Cast<UCanvasPanelSlot>(MapCanvas->AddChild(Marker)))
		{
			MarkerSlot->SetAnchors(FAnchors(0.0f, 0.0f));
			MarkerSlot->SetAutoSize(false);
			MarkerSlot->SetOffsets(FMargin(
				Placement.OffsetX, Placement.OffsetY,
				Placement.Size, Placement.Size));
		}
	}
	// Restoration is never done from here: this rebuild also runs for unrelated
	// refreshes (typing in the name field rebuilds the map), and restoring on those
	// would take focus off whatever the user is actually using. RestoreTownMarkerFocus
	// on tick owns it, and only steps in when nothing of ours holds focus.
	LastMapPresentedSize = Presented;
}
