#include "AcPreWorldScreen.h"
#include "AcAppearanceEditor.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "AcTooltipWidget.h"

#include "AcPreWorldArt.h"
#include "AcHudPanel.h"
#include "AcAudioDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcTextStyle.h"
#include "Kit/AcUiTabStrip.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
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
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Input/Reply.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInterface.h"
#include "MattekarSettingsSubsystem.h"

#include "AcPreWorldScreenInternal.h"
#include "AcBrightnessCalibrationLayer.h"
#include "AcInputActionCatalog.h"
#include "AcKeybindPresetLayer.h"
#include "AcUiTheme.h"
#include "AcUiThemePickerLayer.h"
#include "AcRetailKeymap.h"
#include "AcSettingsModel.h"
#include "Misc/App.h"
#include "MattekarPlayerSettings.h"

namespace
{
	// Alias the AcTextStyle button role rather than importing its names; the creation context
	// below styles the page tabs by role. The widget-tree construction (AcPreWorldScreenLayout.cpp)
	// and the roster refresh (AcPreWorldScreenStates.cpp) qualify the role enums in full.
}

void UAcPreWorldTownMarkerButton::Configure(
	UAcPreWorldScreen* InOwner, int32 InStartArea)
{
	OwnerScreen = InOwner;
	StartArea = InStartArea;
	OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldTownMarkerButton::HandleClicked);
	// Markers are rebuilt after the screen is constructed; each binds its own cue (#2424).
	UAcAudioDomain::BindInterfaceControlInWorld(*this);
}

void UAcPreWorldTownMarkerButton::HandleClicked()
{
	if (OwnerScreen.IsValid())
	{
		OwnerScreen->ActivateStartArea(StartArea);
	}
}

void UAcPreWorldRosterButton::Configure(
	UAcPreWorldScreen* InOwner, int64 InGid)
{
	OwnerScreen = InOwner;
	Gid = InGid;
	OnClicked.AddUniqueDynamic(
		this, &UAcPreWorldRosterButton::HandleClicked);
	// Roster rows are added after the screen is constructed; each binds its own cue (#2424).
	UAcAudioDomain::BindInterfaceControlInWorld(*this);
}

void UAcPreWorldRosterButton::HandleClicked()
{
	if (OwnerScreen.IsValid())
	{
		OwnerScreen->ActivateRosterIdentity(Gid);
	}
}

void UAcPreWorldScreen::SetPreWorldDomain(
	UAcPreWorldDomain* InDomain)
{
	if (Domain != nullptr && Domain->GetModel() != nullptr)
	{
		Domain->GetModel()->OnPreWorldChanged.RemoveDynamic(
			this, &UAcPreWorldScreen::HandleModelChanged);
	}
	Domain = InDomain;
	if (Domain != nullptr && Domain->GetModel() != nullptr)
	{
		Domain->GetModel()->OnPreWorldChanged.AddUniqueDynamic(
			this, &UAcPreWorldScreen::HandleModelChanged);
	}
	if (ServerListButton != nullptr)
	{
		ServerListButton->SetVisibility(Domain != nullptr && Domain->IsServerListOffered()
			? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	Refresh();
}

void UAcPreWorldScreen::HandleLoadDecalChanged(UAcUiCheckBox& CheckBox, bool bIsChecked, const FAcUiPayload& Payload)
{
	// A failed save keeps the saved choice: the box goes back to it.
	if (Domain == nullptr || !Domain->SetLoadDecal(bIsChecked))
	{
		CheckBox.SetIsChecked(Domain != nullptr && Domain->IsLoadDecalChosen());
	}
}

void UAcPreWorldScreen::RefreshLoadDecal(bool bRosterPage)
{
	if (LoadDecalCheck == nullptr)
	{
		return;
	}
	const bool bOffered = bRosterPage && Domain != nullptr && Domain->IsLoadDecalOffered();
	LoadDecalCheck->SetVisibility(bOffered ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	if (bOffered && LoadDecalCheck->IsChecked() != Domain->IsLoadDecalChosen())
	{
		LoadDecalCheck->SetIsChecked(Domain->IsLoadDecalChosen());
	}
}

void UAcPreWorldScreen::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	bIsFocusable = true;
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		PreWorldArt = GameInstance->GetSubsystem<UAcPreWorldArtSubsystem>();
		if (PreWorldArt)
		{
			PreWorldArt->OnArtChanged().AddUObject(
				this, &UAcPreWorldScreen::RefreshRenditionArt);
		}
	}
	BuildLayout();
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UMattekarSettingsSubsystem* Settings =
			GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
		{
			Settings->RegisterEscapeDismissable(this);
		}
	}
	Refresh();
}

void UAcPreWorldScreen::NativeConstruct()
{
	Super::NativeConstruct();
	// The screen is native UI over the whole game viewport: world input must leave its presses alone,
	// as it does a HUD window's. Otherwise a left drag past the camera-orbit threshold (the preview's
	// turn, the lore's scroll bar) is taken by the world camera's raw-input capture (review 15).
	UAcHudPanel::RegisterHudPointerBlocker(this);
	BindInterfaceAudio();
}

void UAcPreWorldScreen::NativeDestruct()
{
	UAcHudPanel::UnregisterHudPointerBlocker(this);
	if (PreWorldArt)
	{
		PreWorldArt->OnArtChanged().RemoveAll(this);
	}
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UMattekarSettingsSubsystem* Settings =
			GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
		{
			Settings->UnregisterEscapeDismissable(this);
		}
	}
	if (Domain != nullptr && Domain->GetModel() != nullptr)
	{
		Domain->GetModel()->OnPreWorldChanged.RemoveDynamic(
			this, &UAcPreWorldScreen::HandleModelChanged);
	}
	Super::NativeDestruct();
}

void UAcPreWorldScreen::BindInterfaceAudio()
{
	// Once, for the controls the screen was built with (a plain UButton or USlider included). A kit
	// control or roster row or town marker added later binds its own cue as it is built (#2424).
	if (UAcAudioDomain* Audio = UAcAudioDomain::FindInterfaceAudio(*this))
	{
		Audio->BindInterfaceControls(this);
	}
}

void UAcPreWorldScreen::NativeTick(
	const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	RestoreTownMarkerFocus();
	ApplyCreationSkillAnchor();
	UpdateFocusStyles();
	OfferBrightnessCalibrationIfDue();
	OfferKeybindPresetIfDue();
	OfferThemePickerIfDue();
	if (BrightnessCalibration)
	{
		BrightnessCalibration->Tick();
	}
}

void UAcPreWorldScreen::OfferBrightnessCalibrationIfDue()
{
	if (bBrightnessCalibrationOffered || !BrightnessCalibration)
	{
		return;
	}
	const UAcPreWorldModel* Model = Domain ? Domain->GetModel() : nullptr;
	UGameInstance* GameInstance = GetGameInstance();
	const UMattekarSettingsSubsystem* Settings =
		GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	if (!Model || !Settings)
	{
		return;
	}
	AcBrightnessCalibration::FGate Gate;
	Gate.Mode = Model->GetMode();
	Gate.bRosterReady = !IsWaitingState(Model) && !Model->IsStale() && !bDeleteConfirmationOpen;
	Gate.bCalibrated = GetDefault<UMattekarPlayerSettings>()->IsBrightnessCalibrated();
	Gate.bSettingsIdle = Settings->IsDraftSettled();
	// The editor's settings are the developer's, and automation runs unattended: only a player's
	// character select offers it by itself (tooling opens it anywhere).
	Gate.bAutoOpenAllowed = !GIsEditor && !FApp::IsUnattended();
	if (AcBrightnessCalibration::ShouldOffer(Gate))
	{
		OpenBrightnessCalibration();
	}
}

bool UAcPreWorldScreen::OpenBrightnessCalibration()
{
	if (!BrightnessCalibration || IsKeybindPresetOpen() || IsThemePickerOpen())
	{
		return false;
	}
	bBrightnessCalibrationOffered = true;
	if (BrightnessCalibration->IsOpen())
	{
		return true;
	}
	// It starts from the saved brightness (the draft's committed half); without settings, neutral.
	float StartEV = 0.0f;
	UGameInstance* GameInstance = GetGameInstance();
	if (const UMattekarSettingsSubsystem* Settings =
		GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr)
	{
		if (const UAcSettingsModel* SettingsModel = Settings->GetSettingsModel())
		{
			StartEV = SettingsModel->GetCommitted().BrightnessEV;
		}
	}
	BrightnessCalibration->Open(StartEV);
	return BrightnessCalibration->IsOpen();
}

bool UAcPreWorldScreen::SetBrightnessCalibrationValue(float BrightnessEV)
{
	if (!IsBrightnessCalibrationOpen())
	{
		return false;
	}
	BrightnessCalibration->SetValue(BrightnessEV);
	return true;
}

bool UAcPreWorldScreen::AnswerBrightnessCalibration(bool bContinue)
{
	if (!IsBrightnessCalibrationOpen())
	{
		return false;
	}
	BrightnessCalibration->Answer(bContinue);
	return true;
}

bool UAcPreWorldScreen::IsBrightnessCalibrationOpen() const
{
	return BrightnessCalibration && BrightnessCalibration->IsOpen();
}

FString UAcPreWorldScreen::DescribeBrightnessCalibration() const
{
	return BrightnessCalibration ? BrightnessCalibration->Describe() : FString();
}

void UAcPreWorldScreen::OfferKeybindPresetIfDue()
{
	if (bKeybindPresetOffered || !KeybindPreset)
	{
		return;
	}
	const UAcPreWorldModel* Model = Domain ? Domain->GetModel() : nullptr;
	UGameInstance* GameInstance = GetGameInstance();
	const UMattekarSettingsSubsystem* Settings =
		GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	if (!Model || !Settings)
	{
		return;
	}
	const UMattekarPlayerSettings* PlayerSettings = GetDefault<UMattekarPlayerSettings>();
	AcKeybindPresetPrompt::FGate Gate;
	Gate.Mode = Model->GetMode();
	Gate.bRosterReady = !IsWaitingState(Model) && !Model->IsStale() && !bDeleteConfirmationOpen;
	Gate.bChosen = PlayerSettings->IsKeybindPresetChosen();
	Gate.bSettingsIdle = Settings->IsDraftSettled();
	// As the calibration's: only a player's character select offers it by itself (tooling opens it anywhere).
	Gate.bAutoOpenAllowed = !GIsEditor && !FApp::IsUnattended();
	Gate.bBrightnessCalibrationDone = PlayerSettings->IsBrightnessCalibrated() && !IsBrightnessCalibrationOpen();
	if (AcKeybindPresetPrompt::ShouldOffer(Gate))
	{
		OpenKeybindPreset();
	}
}

bool UAcPreWorldScreen::OpenKeybindPreset()
{
	if (!KeybindPreset || IsBrightnessCalibrationOpen() || IsThemePickerOpen())
	{
		return false;
	}
	bKeybindPresetOffered = true;
	if (KeybindPreset->IsOpen())
	{
		return true;
	}
	// Keep is offered for this account's own bindings; without settings, none are.
	bool bCustomized = false;
	UGameInstance* GameInstance = GetGameInstance();
	if (const UMattekarSettingsSubsystem* Settings =
		GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr)
	{
		if (const UAcSettingsModel* SettingsModel = Settings->GetSettingsModel())
		{
			bCustomized = AcKeybindPresetPrompt::IsCustomized(SettingsModel->GetCommittedBindings());
		}
	}
	// #3700: Import is offered for the player's retail keymap (the active one, or the first) when it parses.
	KeybindImportPath.Reset();
	const TArray<AcRetailKeymap::FKeymapFile> Keymaps = AcRetailKeymap::FindKeymaps();
	AcRetailKeymap::FKeymap Keymap;
	FString KeymapError;
	if (!Keymaps.IsEmpty() && AcRetailKeymap::LoadFile(Keymaps[0].Path, Keymap, KeymapError))
	{
		KeybindImportPath = Keymaps[0].Path;
	}
	KeybindPreset->Open(bCustomized, KeybindImportPath.IsEmpty() ? FString() : Keymaps[0].Name);
	return KeybindPreset->IsOpen();
}

bool UAcPreWorldScreen::AnswerKeybindPreset(AcKeybindPresetPrompt::EAnswer Answer)
{
	return IsKeybindPresetOpen() && KeybindPreset->Answer(Answer);
}

bool UAcPreWorldScreen::IsKeybindPresetOpen() const
{
	return KeybindPreset && KeybindPreset->IsOpen();
}

FString UAcPreWorldScreen::DescribeKeybindPreset() const
{
	return KeybindPreset ? KeybindPreset->Describe() : FString();
}

void UAcPreWorldScreen::OfferThemePickerIfDue()
{
	if (bThemePickerOffered || !ThemePicker || !AcUiTheme::AreThemesEnabled())
	{
		return;
	}
	const UAcPreWorldModel* Model = Domain ? Domain->GetModel() : nullptr;
	UGameInstance* GameInstance = GetGameInstance();
	const UMattekarSettingsSubsystem* Settings =
		GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	if (!Model || !Settings)
	{
		return;
	}
	const UMattekarPlayerSettings* PlayerSettings = GetDefault<UMattekarPlayerSettings>();
	AcUiThemePicker::FGate Gate;
	Gate.Mode = Model->GetMode();
	Gate.bRosterReady = !IsWaitingState(Model) && !Model->IsStale() && !bDeleteConfirmationOpen;
	Gate.bChosen = PlayerSettings->IsUiStyleChosen();
	Gate.bSettingsIdle = Settings->IsDraftSettled();
	// As the calibration's: only a player's character select offers it by itself (tooling opens it anywhere).
	Gate.bAutoOpenAllowed = !GIsEditor && !FApp::IsUnattended();
	Gate.bKeybindPromptDone = PlayerSettings->IsKeybindPresetChosen() && !IsKeybindPresetOpen()
		&& !IsBrightnessCalibrationOpen();
	if (AcUiThemePicker::ShouldOffer(Gate))
	{
		OpenThemePicker();
	}
}

bool UAcPreWorldScreen::OpenThemePicker()
{
	if (!ThemePicker || IsBrightnessCalibrationOpen() || IsKeybindPresetOpen() || !AcUiTheme::AreThemesEnabled())
	{
		return false;
	}
	bThemePickerOffered = true;
	if (!ThemePicker->IsOpen())
	{
		// It opens on the theme in effect (the saved one, or a tooling override).
		ThemePicker->Open(AcUiTheme::GetStyle());
	}
	return ThemePicker->IsOpen();
}

bool UAcPreWorldScreen::SelectThemePickerStyle(EAcUiStyle Style)
{
	return IsThemePickerOpen() && ThemePicker->Select(Style);
}

bool UAcPreWorldScreen::AnswerThemePicker(bool bContinue)
{
	return IsThemePickerOpen() && ThemePicker->Answer(bContinue);
}

bool UAcPreWorldScreen::IsThemePickerOpen() const
{
	return ThemePicker && ThemePicker->IsOpen();
}

FString UAcPreWorldScreen::DescribeThemePicker() const
{
	return ThemePicker ? ThemePicker->Describe() : FString();
}

void UAcPreWorldScreen::UpdateFocusStyles()
{
	auto Apply = [](UButton* Button)
	{
		if (IsValid(Button))
		{
			AcTextStyle::ApplyFocus(Button, Button->HasKeyboardFocus());
		}
	};
	// The other controls draw the shell focus edge on their own plates (the kit's shell-focusable
	// buttons, arrows and page tabs; AcTextStyle::BindShellFocus for the roster rows); a town marker is textured art with no plate edge, so it keeps
	// the scale-and-tint cue.
	for (UAcPreWorldTownMarkerButton* Button : TownMarkerButtons) { Apply(Button); }
}

void UAcPreWorldScreen::RestoreTownMarkerFocus()
{
	// Activating a marker makes the operation pending, and the pending rebuild
	// recreates every marker disabled -- so the marker that owned focus is gone
	// before a focusable replacement exists. Retry until one is usable, and only
	// while nothing else holds focus, so this can never pull focus off a stepper,
	// an action, or the name field.
	if (FocusedStartArea == INDEX_NONE || MapBlock == nullptr ||
		MapBlock->GetVisibility() == ESlateVisibility::Collapsed)
	{
		return;
	}
	// Only step in when no control of ours owns focus at all, which is exactly the
	// window between the activated marker being destroyed and its replacement
	// becoming usable. Any named control holding focus keeps it.
	if (!GetFocusedControlName().IsEmpty())
	{
		return;
	}
	for (UAcPreWorldTownMarkerButton* Marker : TownMarkerButtons)
	{
		if (IsValid(Marker) && Marker->GetStartArea() == FocusedStartArea &&
			Marker->GetIsEnabled())
		{
			FocusControl(Marker);
			return;
		}
	}
}

void UAcPreWorldScreen::HandleModelChanged()
{
	Refresh();
}

void UAcPreWorldScreen::RefreshRenditionArt()
{
	if (!PreWorldArt)
	{
		return;
	}
	if (BackdropArt)
	{
		const bool bHasBackdrop = AcPreWorldScreenPrivate::ApplyArtTexture(
			BackdropArt, PreWorldArt, PreWorldArt->GetMap().Image);
		BackdropArt->SetVisibility(bHasBackdrop
			? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	}
	if (MapImage)
	{
		AcPreWorldScreenPrivate::ApplyArtTexture(MapImage, PreWorldArt, PreWorldArt->GetMap().Image);
	}
	RefreshCreationContext();
}

void UAcPreWorldScreen::ActivateRosterIdentity(int64 Gid)
{
	if (Domain != nullptr && Gid > 0 && Gid <= MAX_uint32)
	{
		RosterFocusGid = Gid;
		if (!Domain->RequestSelect(static_cast<uint32>(Gid)))
		{
			AnnounceContext(TEXT(
				"Selection is not available until the roster is current."));
		}
		else
		{
			Refresh();
		}
	}
}

bool UAcPreWorldScreen::IsPublishedOption(
	uint32 Kind, int32 NativeIndex, uint32 HeritageKey, uint32 GenderKey) const
{
	const UAcPreWorldModel* Model =
		Domain != nullptr ? Domain->GetModel() : nullptr;
	if (Model == nullptr || NativeIndex < 0 || !Model->HasCreationCatalog())
	{
		return false;
	}
	// ADR 0020: never present an option the client's own catalog does not offer.
	// The imported art is fixed retail material; the catalog is authoritative. The
	// scope test matches the stepper's (AdjustCreationField), so presentation can
	// never offer what the stepper omits and the client would refuse.
	for (const FAcPreWorldCreationOptionState& Option :
		 Model->GetCreationCatalog().Options)
	{
		if (Option.Kind == Kind &&
			static_cast<int32>(Option.NativeIndex) == NativeIndex &&
			Option.HeritageKey == HeritageKey &&
			Option.GenderKey == GenderKey &&
			(Option.Flags &
			 AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT) == 0u)
		{
			return true;
		}
	}
	return false;
}

bool UAcPreWorldScreen::IsPublishedStartArea(int32 StartArea) const
{
	// A start area is catalogued unscoped by both heritage and gender.
	return IsPublishedOption(
		AC_PREWORLD_CREATION_OPTION_START_AREA, StartArea, 0u, 0u);
}

void UAcPreWorldScreen::ActivateStartArea(int32 StartArea)
{
	if (Domain == nullptr || Domain->GetModel() == nullptr ||
		StartArea < 0)
	{
		return;
	}
	UAcPreWorldModel* Model = Domain->GetModel();
	if (!Model->HasCreationCatalog() || !Model->HasCreationState() ||
		Model->GetMode() != EAcPreWorldPresentationMode::Creating ||
		!IsPublishedStartArea(StartArea))
	{
		return;
	}
	// The start area is a client-owned proposal field like any other; the marker
	// only names which value the user asked for.
	AcPreWorldCreationProposal Proposal = Domain->GetPresentedCreation();
	if (static_cast<int32>(Proposal.start_area) == StartArea)
	{
		return;
	}
	Proposal.start_area = static_cast<uint32>(StartArea);
	Domain->RequestApplyCreation(Proposal);
}

void UAcPreWorldScreen::HandleEnter()
{
	UAcPreWorldModel* Model =
		Domain != nullptr ? Domain->GetModel() : nullptr;
	if (Domain != nullptr && Model != nullptr &&
		AcPreWorldCanUseFocusedIdentityActions(
			static_cast<uint64>(RosterFocusGid),
			static_cast<uint64>(Model->GetSelectedGid()),
			Model->GetOperationStatus() ==
				EAcPreWorldOperationStatus::Pending))
	{
		Domain->RequestEnter();
	}
}

void UAcPreWorldScreen::HandleQuit()
{
	if (Domain != nullptr)
	{
		Domain->RequestShutdown();
	}
}

void UAcPreWorldScreen::HandleServerList()
{
	if (Domain != nullptr)
	{
		Domain->RequestServerList();
	}
}

void UAcPreWorldScreen::HandleSettings()
{
	if (UGameInstance* GameInstance = GetGameInstance())
	{
		if (UMattekarSettingsSubsystem* Settings =
			GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
		{
			Settings->OpenSettings(NAME_None, NAME_None);
		}
	}
}

void UAcPreWorldScreen::HandleDelete()
{
	if (Domain == nullptr || Domain->GetModel() == nullptr)
	{
		return;
	}
	UAcPreWorldModel* Model = Domain->GetModel();
	FAcPreWorldIdentityValue Identity;
	if (!Model->IsValid() || Model->IsStale() ||
		!AcPreWorldCanUseFocusedIdentityActions(
			static_cast<uint64>(RosterFocusGid),
			static_cast<uint64>(Model->GetSelectedGid()),
			Model->GetOperationStatus() ==
				EAcPreWorldOperationStatus::Pending) ||
		Model->GetMode() !=
			EAcPreWorldPresentationMode::CharacterList ||
		!Model->CanDelete() ||
		!Model->FindIdentity(
			Model->GetSelectedGid(), Identity) ||
		!Identity.bDeleteEligible ||
		Identity.bSoftDeleted || Identity.bDeletedSet ||
		Identity.GreyedSeconds != 0)
	{
		return;
	}
	bDeleteConfirmationOpen = true;
	DeleteConfirmationBridgeEpoch = Model->GetBridgeEpoch();
	DeleteConfirmationGid = Identity.Gid;
	DeleteConfirmationGeneration = Model->GetGeneration();
	DeleteConfirmationName = Identity.DisplayName;
	DeleteConfirmationDraft.Reset();
	DeleteNameBox->SetText(FText());
	Refresh();
	AnnounceContext(FString::Printf(
		TEXT("Delete confirmation. Type %s exactly, then confirm or cancel."),
		*DeleteConfirmationName));
	FocusControl(DeleteNameBox);
}

void UAcPreWorldScreen::HandleRestore()
{
	if (Domain && !Domain->RequestRestoreSelectedCharacter())
	{
		AnnounceContext(TEXT("Restore is unavailable. Review the current roster and try again."));
	}
}

void UAcPreWorldScreen::HandleConfirmDelete()
{
	if (!bDeleteConfirmationOpen || Domain == nullptr ||
		DeleteConfirmationBridgeEpoch == 0u ||
		DeleteConfirmationGid <= 0 ||
		DeleteConfirmationGid > MAX_uint32 ||
		DeleteConfirmationGeneration < 0 ||
		!DeleteConfirmationDraft.Equals(DeleteConfirmationName, ESearchCase::CaseSensitive))
	{
		return;
	}
	if (Domain->RequestDelete(
		static_cast<uint32>(DeleteConfirmationGid),
		DeleteConfirmationDraft,
		DeleteConfirmationBridgeEpoch,
		static_cast<uint64>(DeleteConfirmationGeneration)))
	{
		bDeleteConfirmationOpen = false;
		DeleteConfirmationBridgeEpoch = 0u;
		DeleteConfirmationGid = 0;
		DeleteConfirmationGeneration = 0;
		DeleteConfirmationName.Reset();
		DeleteConfirmationDraft.Reset();
		DeleteNameBox->SetText(FText());
		Refresh();
		FocusAfterDeleteConfirmation();
	}
}

void UAcPreWorldScreen::HandleCancelDelete()
{
	bDeleteConfirmationOpen = false;
	DeleteConfirmationBridgeEpoch = 0u;
	DeleteConfirmationGid = 0;
	DeleteConfirmationGeneration = 0;
	DeleteConfirmationName.Reset();
	DeleteConfirmationDraft.Reset();
	DeleteNameBox->SetText(FText());
	Refresh();
	FocusAfterDeleteConfirmation();
}

void UAcPreWorldScreen::HandleDeletionNameChanged(
	const FText& Text)
{
	DeleteConfirmationDraft = Text.ToString();
	if (ConfirmDeleteButton != nullptr)
	{
		ConfirmDeleteButton->SetIsEnabled(
			bDeleteConfirmationOpen &&
			DeleteConfirmationDraft ==
				DeleteConfirmationName);
	}
}

void UAcPreWorldScreen::HandleCreate()
{
	if (Domain != nullptr)
	{
		Domain->RequestBeginCreation();
	}
}

void UAcPreWorldScreen::HandleRandomize()
{
	if (Domain != nullptr)
	{
		Domain->RequestRandomizeCreation();
	}
}

void UAcPreWorldScreen::HandleSubmitCreate()
{
	if (Domain != nullptr)
	{
		Domain->RequestSubmitCreation(DraftName);
	}
}

void UAcPreWorldScreen::HandleConfirmAttributes()
{
	if (Domain != nullptr)
	{
		Domain->RequestConfirmUnusedAttributes(DraftName);
	}
}

void UAcPreWorldScreen::HandleCancelCreate()
{
	if (Domain != nullptr)
	{
		Domain->RequestCancelCreation();
	}
}

void UAcPreWorldScreen::HandlePreviewLeft()
{
	if (Domain != nullptr)
	{
		Domain->RotatePreview(-15.0f);
	}
}

void UAcPreWorldScreen::HandlePreviewRight()
{
	if (Domain != nullptr)
	{
		Domain->RotatePreview(15.0f);
	}
}

void UAcPreWorldScreen::HandlePreviewZoomIn()
{
	if (Domain != nullptr)
	{
		// A zoom button press is one wheel notch.
		Domain->ZoomPreview(1.0f);
	}
}

void UAcPreWorldScreen::HandlePreviewZoomOut()
{
	if (Domain != nullptr)
	{
		Domain->ZoomPreview(-1.0f);
	}
}

void UAcPreWorldScreen::HandlePreviewReset()
{
	if (Domain != nullptr)
	{
		Domain->ResetPreviewView();
	}
}

void UAcPreWorldScreen::HandleNameChanged(const FText& Text)
{
	DraftName = Text.ToString();
	if (Domain && Domain->NativeCreation)
	{
		Domain->NativeCreationName = DraftName;
	}
	RefreshCreation();
}

void UAcPreWorldScreen::SetPreviewFigure(
	UMaterialInterface* Figure)
{
	PreviewFigure = Figure;
	if (PreviewImage != nullptr)
	{
		PreviewImage->SetBrushResourceObject(Figure);
	}
}

void UAcPreWorldScreen::SetCreationPage(int32 Page)
{
	const int32 PreviousPage = CreationPage;
	CreationPage = FMath::Clamp(
		Page, 0, AC_PREWORLD_CREATION_PAGE_COUNT - 1);
	if (Domain && Domain->NativeCreation)
	{
		Domain->NativeCreationPage = CreationPage;
	}
	if (CreationPage != PreviousPage)
	{
		// Leaving the map gives up the marker focus memory.
		FocusedStartArea = INDEX_NONE;
	}
	if (AppearanceEditor != nullptr)
	{
		AppearanceEditor->ForgetFocus();
	}
	RebuildCreationControls();
	RefreshCreationContext();
	RefreshCreationTabs();
	static const TCHAR* FallbackPageNames[
		AC_PREWORLD_CREATION_PAGE_COUNT] = {
		TEXT("Heritage"), TEXT("Profession"), TEXT("Skills"),
		TEXT("Appearance"), TEXT("Town"), TEXT("Summary")
	};
	const TArray<FAcPreWorldArtPage>* ArtPages =
		PreWorldArt ? &PreWorldArt->GetPages() : nullptr;
	const FString PageName = ArtPages && ArtPages->IsValidIndex(CreationPage)
		? (*ArtPages)[CreationPage].Name
		: FString(FallbackPageNames[CreationPage]);
	AnnounceContext(FString::Printf(
		TEXT("%s page, %d of %d."), *PageName, CreationPage + 1,
		AC_PREWORLD_CREATION_PAGE_COUNT));
}

void UAcPreWorldScreen::RefreshCreationContext()
{
	RequestLayoutSettle();
	if (PreviewBlock == nullptr || IllustrationBlock == nullptr ||
		MapBlock == nullptr || LorePanel == nullptr ||
		Domain == nullptr || Domain->GetModel() == nullptr)
	{
		return;
	}
	const UAcPreWorldModel* Model = Domain->GetModel();
	const bool bCreating =
		Model->GetMode() == EAcPreWorldPresentationMode::Creating;
	// A short Skills page puts its detail box where the preview would be (#2192).
	UpdateCreatorCompactLayout();
	// The Appearance page frames the face, as retail's zooms in on it, for the heritage shown; every other page the
	// whole body. The preview shows with or without the art.
	Domain->SetPreviewFraming(bCreating && CreationPage == 3
		? EAcCharacterPreviewFraming::Face : EAcCharacterPreviewFraming::Body,
		Domain->GetPresentedCreation().heritage_key);
	if (!PreWorldArt)
	{
		if (PageTipText) { PageTipText->SetVisibility(ESlateVisibility::Collapsed); }
		IllustrationBlock->SetVisibility(ESlateVisibility::Collapsed);
		MapBlock->SetVisibility(ESlateVisibility::Collapsed);
		PreviewBlock->SetVisibility(
			bCreating && !bCompactCreatorSkills ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		LorePanel->SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	// Every picture the creator can show starts loading as it opens, so flipping through choices finds
	// them resident (review 16); the art cache keeps them.
	if (bCreating && !bCreatorArtPreloaded)
	{
		bCreatorArtPreloaded = true;
		PreWorldArt->PreloadCreatorArt();
	}
	else if (!bCreating)
	{
		bCreatorArtPreloaded = false;
	}
	const UAcPreWorldArtSubsystem& Art = *PreWorldArt;
	const AcPreWorldCreationProposal& Echo = Domain->GetPresentedCreation();
	const bool bHasEcho = Model->HasCreationState();

	// The page's own guidance follows the page, so it is refreshed here rather than
	// only when the authoritative model changes.
	if (PageTipText != nullptr)
	{
		const TArray<FAcPreWorldArtPage>& ArtPages = Art.GetPages();
		const bool bHasTip = bCreating &&
			ArtPages.IsValidIndex(CreationPage) &&
			!ArtPages[CreationPage].Tooltip.IsEmpty();
		PageTipText->SetVisibility(
			bHasTip ? ESlateVisibility::Visible
					: ESlateVisibility::Collapsed);
		if (bHasTip)
		{
			PageTipText->SetText(
				FText::FromString(ArtPages[CreationPage].Tooltip));
		}
	}

	// Which context the page wants: the client's illustration for heritage and
	// profession, the map of Dereth for the start town, the live 3D preview for
	// everything that shapes the character's own appearance.
	const bool bHeritagePage = bCreating && CreationPage == 0;
	const bool bProfessionPage = bCreating && CreationPage == 1;
	const bool bTownPage = bCreating && CreationPage == 4;
	// Art is only presented for an option the client's own catalog currently
	// publishes. The echo and the catalog are independently validated, so a valid
	// draft can name an option an incomplete catalog does not list -- presenting art
	// for it would be presenting something the client is not offering (ADR 0020).
	const FAcPreWorldArtOption* Option =
		!bHasEcho
			? nullptr
			: bHeritagePage
				? (IsPublishedOption(
						AC_PREWORLD_CREATION_OPTION_HERITAGE,
						static_cast<int32>(Echo.heritage_key),
						Echo.heritage_key, 0u)
					? Art.FindHeritage(static_cast<int32>(Echo.heritage_key))
					: nullptr)
				: bProfessionPage
					? (IsPublishedOption(
							AC_PREWORLD_CREATION_OPTION_TEMPLATE,
							Echo.template_index, Echo.heritage_key, 0u)
						? Art.FindProfession(Echo.template_index)
						: nullptr)
					: nullptr;
	const FAcPreWorldArtTown* Town =
		bTownPage && bHasEcho &&
		IsPublishedStartArea(static_cast<int32>(Echo.start_area))
			? Art.FindTown(static_cast<int32>(Echo.start_area))
			: nullptr;
	// A picture shows only once its texture resolved (an image with no resource paints a white box);
	// while the chosen illustration still loads, the one already showing stays rather than the 3D
	// preview flashing in as a fallback (AcPreWorldChooseContextPicture). Without the map the town
	// page keeps the character preview and the starting-town selector in the controls column.
	const bool bChoiceHasIllustration = Option != nullptr && Option->Illustration.IsValid();
	UTexture2D* const IllustrationTexture = bChoiceHasIllustration
		? AcPreWorldScreenPrivate::LoadArtTexture(PreWorldArt, Option->Illustration) : nullptr;
	const bool bIllustrationShowing = IllustrationImage &&
		IllustrationBlock->GetVisibility() != ESlateVisibility::Collapsed &&
		IllustrationImage->GetBrush().GetResourceObject() != nullptr;
	const bool bMapReady = bTownPage && Art.GetMap().IsValid() &&
		AcPreWorldScreenPrivate::ApplyArtTexture(MapImage, PreWorldArt, Art.GetMap().Image);
	const bool bIllustrationLoading = bChoiceHasIllustration && !IllustrationTexture &&
		PreWorldArt->IsTextureLoading(Option->Illustration);
	const EAcPreWorldContextPicture Picture = AcPreWorldChooseContextPicture(bTownPage, bMapReady,
		bChoiceHasIllustration, IllustrationTexture != nullptr, bIllustrationLoading, bIllustrationShowing);
	const bool bShowIllustration = Picture == EAcPreWorldContextPicture::Illustration;
	const bool bShowMap = Picture == EAcPreWorldContextPicture::Map;
	if (bShowIllustration && IllustrationTexture && IllustrationImage)
	{
		IllustrationImage->SetBrushResourceObject(IllustrationTexture);
	}

	IllustrationBlock->SetVisibility(
		bShowIllustration
			? ESlateVisibility::SelfHitTestInvisible
			: ESlateVisibility::Collapsed);
	MapBlock->SetVisibility(
		bShowMap ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	PreviewBlock->SetVisibility(
		bCreating && !bShowIllustration && !bShowMap && !bCompactCreatorSkills
			? ESlateVisibility::Visible
			: ESlateVisibility::Collapsed);

	FString LoreTitle;
	FString Lore;
	if (Option != nullptr)
	{
		LoreTitle = Option->DisplayName;
		Lore = Option->Lore;
	}
	else if (Town != nullptr)
	{
		LoreTitle = Town->Name;
		Lore = Town->Lore;
	}
	const bool bShowLore = bCreating && !Lore.IsEmpty();
	// The lore page passes the pointer through; its scroll box still takes the wheel and the bar.
	LorePanel->SetVisibility(
		bShowLore ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (bShowLore)
	{
		LoreTitleText->SetText(FText::FromString(LoreTitle));
		LoreText->SetText(FText::FromString(Lore));
		AcPreWorldScreenPrivate::SetPreWorldAccessibleText(
			LoreText, FText::FromString(
				FString::Printf(TEXT("%s. %s"), *LoreTitle, *Lore)));
	}

	if (bShowMap)
	{
		RebuildTownMarkers();
	}
}

void UAcPreWorldScreen::RefreshCreationTabs()
{
	if (CreationNav != nullptr)
	{
		CreationNav->SetSelectedIndex(CreationPage);
	}
}
