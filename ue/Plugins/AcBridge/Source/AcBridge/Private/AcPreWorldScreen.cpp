#include "AcPreWorldScreen.h"
#include "AcAppearanceEditor.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "AcTooltipWidget.h"

#include "AcPreWorldArt.h"
#include "AcHudPanel.h"
#include "AcAudioDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterSceneFraming.h"
#include "AcCharacterScreenStyle.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcPreWorldPresentationPolicy.h"
#include "AcServerFeatures.h"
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
#include "AcCharacterCreateStage.h"
#include "AcPreWorldTownMarker.h"
#include "AcCharacterLeaveQuestion.h"
#include "AcCharacterScreens.h"
#include "AcShellGamepad.h"
#include "AcKeybindPresetLayer.h"
#include "AcUiTheme.h"
#include "AcUiPresentation.h"
#include "AcUiSkin.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#include "AcUiThemePickerLayer.h"
#include "Components/ButtonSlot.h"
#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiPadLight.h"
#include "Kit/AcUiQuietRow.h"
#include "Widgets/Input/SButton.h"
#include "AcRetailKeymap.h"
#include "AcPreWorldTips.h"
#include "AcSettingsModel.h"
#include "MattekarFeedbackSubsystem.h"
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

void UAcPreWorldTownMarkerButton::SetMarker(UAcPreWorldTownMarker& InMarker)
{
	Marker = &InMarker;
	UButtonSlot* const Place = CastChecked<UButtonSlot>(SetContent(&InMarker));
	Place->SetPadding(FMargin(0.0f));
	Place->SetHorizontalAlignment(HAlign_Fill);
	Place->SetVerticalAlignment(VAlign_Fill);
}

/** The marker's ring is its only focus mark (#10350). */
class SAcPreWorldTownButton final : public SButton
{
	const FSlateBrush* GetFocusBrush() const override { return nullptr; }
};

TSharedRef<SWidget> UAcPreWorldTownMarkerButton::RebuildWidget()
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	SButton::FArguments Args;
	Args.OnClicked(BIND_UOBJECT_DELEGATE(FOnClicked, SlateHandleClicked))
		.OnPressed(BIND_UOBJECT_DELEGATE(FSimpleDelegate, SlateHandlePressed))
		.OnReleased(BIND_UOBJECT_DELEGATE(FSimpleDelegate, SlateHandleReleased))
		.OnHovered_UObject(this, &ThisClass::SlateHandleHovered)
		.OnUnhovered_UObject(this, &ThisClass::SlateHandleUnhovered)
		.OnReceivedFocus_UObject(this, &ThisClass::SlateHandleOnReceivedFocus)
		.OnLostFocus_UObject(this, &ThisClass::SlateHandleOnLostFocus)
		.ButtonStyle(&WidgetStyle)
		.ClickMethod(ClickMethod)
		.TouchMethod(TouchMethod)
		.PressMethod(PressMethod)
		.IsFocusable(IsFocusable);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	const TSharedRef<SAcPreWorldTownButton> TownSlate = SArgumentNew(Args, SAcPreWorldTownButton);
	MyButton = TownSlate;
	if (GetChildrenCount() > 0)
	{
		CastChecked<UButtonSlot>(GetContentSlot())->BuildSlot(TownSlate);
	}
	return TownSlate;
}

void UAcPreWorldTownMarkerButton::HandleClicked()
{
	if (OwnerScreen.IsValid())
	{
		OwnerScreen->ActivateStartArea(StartArea);
	}
}

namespace
{
	/**
	 * #8689: Slate button for UAcPreWorldRosterButton. While bSkinRow is false (Mattekar, Classic), paints identically
	 * to SButton. Under ACUI, draws the skin's `row` pieces (ready/hover/held/selected) at the skin's density and maps
	 * shell keyboard focus to `hover` rather than painting a white focus box over the bevel.
	 */
	class SAcPreWorldRosterButton final : public SButton
	{
	public:
		/** Whether the player last used the pointer, asked at each paint: a quiet row is volatile. */
		void SetPointerLeads(TAttribute<bool> InPointerLeads) { PointerLeads = MoveTemp(InPointerLeads); }

		void SetQuiet(bool bInQuiet)
		{
			bQuiet = bInQuiet;
			UpdateVolatile();
		}

		void SetSkinRowState(bool bInSkinRow, bool bInSelected, bool bInShellFocused)
		{
			if (bSkinRow != bInSkinRow || bSelected != bInSelected || bShellFocused != bInShellFocused)
			{
				bSkinRow = bInSkinRow;
				bSelected = bInSelected;
				bShellFocused = bInShellFocused;
				UpdateVolatile();
				Invalidate(EInvalidateWidgetReason::Paint);
			}
		}

		/** A quiet row's focus edge says where the keyboard is, as the kit's buttons do: a click shows none (#7714). */
		bool IsQuietEdgeShown() const { return bShellFocused && !PointerLeads.Get(false); }

		/** The kit's edge is its only focus mark (#10350): the quiet light's, the style's, or OnPaint's over a skin's row. */
		const FSlateBrush* GetFocusBrush() const override { return nullptr; }

		int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
			FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
			bool bParentEnabled) const override
		{
			if (bQuiet)
			{
				const bool bEnabled = ShouldBeEnabled(bParentEnabled);
				QuietLight.Paint(OutDrawElements, LayerId, AllottedGeometry,
					{bEnabled && IsHovered(), bEnabled && IsPressed(), bSelected, IsQuietEdgeShown(),
						FAcUiPadLight::IsOn(*this), FAcUiPadLight::IsElsewhere(*this)}, Args.GetCurrentTime(),
					InWidgetStyle.GetColorAndOpacityTint().A);
				return SButton::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 2,
					InWidgetStyle, bParentEnabled);
			}
			if (bSelected && FAcUiPadLight::IsElsewhere(*this))
			{
				PadLight.PaintChoice(OutDrawElements, LayerId, AllottedGeometry, InWidgetStyle);
				return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 2,
					InWidgetStyle, ShouldBeEnabled(bParentEnabled));
			}
			if (!bSkinRow)
			{
				return SButton::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId,
					InWidgetStyle, bParentEnabled);
			}
			static const FName RowFamily(TEXT("row"));
			static const FName SelectedState(TEXT("selected"));
			const bool bEnabled = ShouldBeEnabled(bParentEnabled);
			AcUiKitSkin::EInteraction Interaction = AcUiKitSkin::GetInteraction(bEnabled, IsPressed(), IsHovered());
			if (bShellFocused && Interaction == AcUiKitSkin::EInteraction::Ready)
			{
				Interaction = AcUiKitSkin::EInteraction::Hover;
			}
			const FName State = bSelected ? SelectedState : AcUiKitSkin::HeldState(Interaction);
			if (const AcUiSkin::FPiece* Piece = AcUiSkin::Find(RowFamily, State))
			{
				AcUiSkin::Draw(*Piece, OutDrawElements, LayerId, AllottedGeometry, FVector2f::ZeroVector,
					FVector2f(AllottedGeometry.GetLocalSize()), ESlateDrawEffect::None,
					InWidgetStyle.GetColorAndOpacityTint());
			}
			const int32 Layer = SButton::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 1,
				InWidgetStyle, bParentEnabled);
			if (!AcShellGamepad::ShowsFocus(*this))
			{
				return Layer;
			}
			FocusOutline = AcUiKitStyle::MakeShellFocusOutline(AcUiPresentation::IsHighContrast());
			FSlateDrawElement::MakeBox(OutDrawElements, Layer + 1, AllottedGeometry.ToPaintGeometry(), &FocusOutline,
				ESlateDrawEffect::None, FocusOutline.GetTint(InWidgetStyle));
			return Layer + 1;
		}

	private:
		/** A quiet row's light moves, and the chosen row dims as the pad takes over, with no focus of its own to tell. */
		void UpdateVolatile() { ForceVolatile(bQuiet || bSelected); }

		bool bQuiet = false;
		bool bSkinRow = false;
		bool bSelected = false;
		bool bShellFocused = false;
		TAttribute<bool> PointerLeads;
		FAcUiQuietRow QuietLight;
		FAcUiPadLight PadLight;
		mutable FSlateBrush FocusOutline;
	};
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

void UAcPreWorldRosterButton::SetNameTextBlock(UTextBlock* InNameText)
{
	NameText = InNameText;
}

void UAcPreWorldRosterButton::SetSkinRowState(bool bInSkinRow, bool bInSelected, bool bInUnavailable,
	bool bInShellFocused)
{
	bSkinRow = bInSkinRow;
	bSkinSelected = bInSelected;
	bSkinUnavailable = bInUnavailable;
	bSkinShellFocused = bInShellFocused;
	if (MyButton.IsValid())
	{
		const TSharedPtr<SAcPreWorldRosterButton> Row = StaticCastSharedPtr<SAcPreWorldRosterButton>(MyButton);
		Row->SetQuiet(IsPaintedQuiet());
		Row->SetSkinRowState(bSkinRow, bSkinSelected, bSkinShellFocused);
	}
	if (UTextBlock* Text = NameText.Get())
	{
		const bool bGold = bSkinRow && bSkinSelected && !bSkinUnavailable;
		Text->SetColorAndOpacity(FSlateColor(
			bSkinUnavailable ? AcTextStyle::TextMuted()
			: bGold ? AcTextStyle::Accent()
			: AcTextStyle::Text()));
		Text->SetShadowOffset(FVector2D(0.0, 1.0));
		Text->SetShadowColorAndOpacity(bGold ? FLinearColor(0.0f, 0.0f, 0.0f, 0.85f) : FLinearColor::Transparent);
	}
}

bool UAcPreWorldRosterButton::IsPaintedQuiet() const
{
	return bQuiet && AcUiTheme::GetStyle() == EAcUiStyle::Mattekar && !AcUiPresentation::IsHighContrast();
}

bool UAcPreWorldRosterButton::IsPointerLeading() const
{
	return OwnerScreen.IsValid() && OwnerScreen->IsPointerLeading();
}

bool UAcPreWorldRosterButton::IsShowingFocusEdge() const
{
	return IsPaintedQuiet() && MyButton
		? StaticCastSharedPtr<SAcPreWorldRosterButton>(MyButton)->IsQuietEdgeShown() : bSkinShellFocused;
}

TSharedRef<SWidget> UAcPreWorldRosterButton::RebuildWidget()
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	SButton::FArguments Args;
	Args.OnClicked(BIND_UOBJECT_DELEGATE(FOnClicked, SlateHandleClicked))
		.OnPressed(BIND_UOBJECT_DELEGATE(FSimpleDelegate, SlateHandlePressed))
		.OnReleased(BIND_UOBJECT_DELEGATE(FSimpleDelegate, SlateHandleReleased))
		.OnHovered_UObject(this, &ThisClass::SlateHandleHovered)
		.OnUnhovered_UObject(this, &ThisClass::SlateHandleUnhovered)
		.OnReceivedFocus_UObject(this, &ThisClass::SlateHandleOnReceivedFocus)
		.OnLostFocus_UObject(this, &ThisClass::SlateHandleOnLostFocus)
		.ButtonStyle(&WidgetStyle)
		.ClickMethod(ClickMethod)
		.TouchMethod(TouchMethod)
		.PressMethod(PressMethod)
		.IsFocusable(IsFocusable);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	TSharedRef<SAcPreWorldRosterButton> RosterSlate = SArgumentNew(Args, SAcPreWorldRosterButton);
	RosterSlate->SetPointerLeads(TAttribute<bool>::Create(
		TAttribute<bool>::FGetter::CreateUObject(this, &UAcPreWorldRosterButton::IsPointerLeading)));
	RosterSlate->SetQuiet(IsPaintedQuiet());
	RosterSlate->SetSkinRowState(bSkinRow, bSkinSelected, bSkinShellFocused);
	MyButton = RosterSlate;
	if (GetChildrenCount() > 0)
	{
		CastChecked<UButtonSlot>(GetContentSlot())->BuildSlot(MyButton.ToSharedRef());
	}
	return MyButton.ToSharedRef();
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

void UAcPreWorldScreen::HandleLoadRynthCoreChanged(UAcUiCheckBox& CheckBox, bool bIsChecked, const FAcUiPayload& Payload)
{
	// A failed save keeps the saved choice: the box goes back to it.
	if (Domain == nullptr || !Domain->SetLoadRynthCore(bIsChecked))
	{
		CheckBox.SetIsChecked(Domain != nullptr && Domain->IsLoadRynthCoreChosen());
	}
}

void UAcPreWorldScreen::RefreshPluginChoices(bool bRosterPage)
{
	if (LoadDecalCheck != nullptr)
	{
		const bool bOffered = bRosterPage && Domain != nullptr && Domain->IsLoadDecalOffered();
		LoadDecalCheck->SetVisibility(bOffered ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		if (bOffered && LoadDecalCheck->IsChecked() != Domain->IsLoadDecalChosen())
		{
			LoadDecalCheck->SetIsChecked(Domain->IsLoadDecalChosen());
		}
	}
	if (LoadRynthCoreCheck != nullptr)
	{
		const bool bOffered = bRosterPage && Domain != nullptr && Domain->IsLoadRynthCoreOffered();
		LoadRynthCoreCheck->SetVisibility(bOffered ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		if (bOffered && LoadRynthCoreCheck->IsChecked() != Domain->IsLoadRynthCoreChosen())
		{
			LoadRynthCoreCheck->SetIsChecked(Domain->IsLoadRynthCoreChosen());
		}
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
	ApplyScrollBarTheme();
	// The screen is native UI over the whole game viewport: world input must leave its presses alone,
	// as it does a HUD window's. Otherwise a left drag past the camera-orbit threshold (the preview's
	// turn, the lore's scroll bar) is taken by the world camera's raw-input capture (review 15).
	UAcHudPanel::RegisterHudPointerBlocker(this);
	BindInterfaceAudio();
	SelectCloseness = AcCharacterSceneFraming::FullFigure;
	StartPad();
}

void UAcPreWorldScreen::NativeDestruct()
{
	UAcTooltipWidget::ShowForFocus(*this, nullptr);
	StopPad();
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
	if (AppearanceEditor)
	{
		AppearanceEditor->ApplyHeldSlider();
		UAcTooltipWidget::ShowForFocus(*this, AppearanceEditor->FindFocusedHelp());
	}
	RestoreTownMarkerFocus();
	HoldCreationSkillScroll();
	UpdateFocusStyles();
	OfferBrightnessCalibrationIfDue();
	OfferKeybindPresetIfDue();
	OfferThemePickerIfDue();
	RefreshTip();
	RefreshSeasons();
	TickScene(InDeltaTime);
	TickPad(InDeltaTime);
	if (BrightnessCalibration)
	{
		BrightnessCalibration->Tick();
	}
}

void UAcPreWorldScreen::RefreshTip()
{
	if (!TipText)
	{
		return;
	}
	UGameInstance* GameInstance = GetGameInstance();
	const UMattekarSettingsSubsystem* Settings =
		GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	const UAcSettingsModel* SettingsModel = Settings ? Settings->GetSettingsModel() : nullptr;
	const UMattekarFeedbackSubsystem* Feedback =
		GameInstance ? GameInstance->GetSubsystem<UMattekarFeedbackSubsystem>() : nullptr;
	const uint64 BindingsRevision = SettingsModel ? SettingsModel->GetBindingsRevision() : 0;
	const bool bFeedbackAvailable = Feedback && Feedback->IsAvailable();
	const UAcPreWorldModel* Model = SelectStage && Domain ? Domain->GetModel() : nullptr;
	const bool bNewcomer = Model && !IsWaitingState(Model) && Model->GetIdentities().IsEmpty();
	if (TipChoice != INDEX_NONE && BindingsRevision == TipBindingsRevision && bFeedbackAvailable == bTipFeedbackAvailable &&
		bNewcomer == bTipForNewcomer && AcShellGamepad::IsLeading() == bTipForGamepad)
	{
		return;
	}
	TipBindingsRevision = BindingsRevision;
	bTipFeedbackAvailable = bFeedbackAvailable;
	bTipForNewcomer = bNewcomer;
	bTipForGamepad = AcShellGamepad::IsLeading();
	AcPreWorldTips::FContext Context;
	Context.Bindings = SettingsModel ? &SettingsModel->GetCommittedBindings() : nullptr;
	Context.bFeedbackAvailable = bFeedbackAvailable;
	Context.bOverScene = SelectStage != nullptr;
	Context.bGamepad = bTipForGamepad;
	const TArray<AcPreWorldTips::ETip> Tips = AcPreWorldTips::Applicable(Context);
	// One tip for the screen's life, chosen at random among those that apply; another only when it stops applying.
	if (!Tips.Contains(static_cast<AcPreWorldTips::ETip>(TipChoice)))
	{
		TipChoice = Tips.IsEmpty() ? static_cast<int32>(AcPreWorldTips::ETip::Count)
			: static_cast<int32>(Tips[FMath::RandRange(0, Tips.Num() - 1)]);
	}
	const TArray<FText> Steps = bNewcomer ? AcPreWorldTips::DescribeFirstSteps(Context)
		: TArray<FText>({AcPreWorldTips::Describe(static_cast<AcPreWorldTips::ETip>(TipChoice), Context)});
	const FText Text = Steps[0];
	if (SelectStage)
	{
		PresentTipSteps(MakeArrayView(Steps).RightChop(1));
		// Wrapped, the steps end a little short of their room, and the middle would follow them after the first paint.
		if (bNewcomer)
		{
			TipCard->SetWidthOverride(AcCharacterScreenStyle::TipWidth);
		}
		else
		{
			TipCard->ClearWidthOverride();
		}
	}
	if (UTextBlock* Label = SelectStage ? WidgetTree->FindWidget<UTextBlock>(TEXT("PreWorldTipLabel")) : nullptr)
	{
		Label->SetText(bNewcomer ? NSLOCTEXT("MattekarPreWorld", "FirstStepsLabel", "First Steps")
			: NSLOCTEXT("MattekarPreWorld", "TipLabel", "Tip"));
	}
	TipText->SetText(Text);
	AcPreWorldScreenPrivate::SetPreWorldAccessibleText(TipText, Text);
	UpdateTipVisibility();
	RequestLayoutSettle();
}

void UAcPreWorldScreen::UpdateTipVisibility()
{
	if (TipCard)
	{
		const bool bShown = !bTipWaiting && !bTipNoRoom && !(SelectStage && bSeasonsNoticeShowing) && TipText && !TipText->GetText().IsEmpty();
		TipCard->SetVisibility(bShown ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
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
	if (bThemePickerOffered || !ThemePicker)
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
	if (!ThemePicker || IsBrightnessCalibrationOpen() || IsKeybindPresetOpen())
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
	// The other controls draw the shell focus edge on their own plates (the kit's shell-focusable
	// buttons, arrows and page tabs; AcTextStyle::BindShellFocus for the roster rows); a town marker draws it as a ring.
	for (const UAcPreWorldTownMarkerButton* Button : TownMarkerButtons)
	{
		if (IsValid(Button) && Button->GetMarker())
		{
			Button->GetMarker()->SetPointerLeads(bPointerLeads);
		}
	}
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
	if (Domain->IsChangingAttributesOnly() && bWasCreating && !bRefreshHeld && !IsChangingStage())
	{
		// An attribute shows in its page's numbers, arrows and points: the rest of the page, its layout and the figure
		// stand (#10297).
		RefreshCreationCredits();
		ShowCreationControls();
		return;
	}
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
		// Over the scene the whole character is always in sight, so it rolls what its page is about.
		Domain->RequestRandomizeCreation(!CreateStage ? EAcPreWorldCreationRandomScope::Face
			: CreationPage == 3 ? EAcPreWorldCreationRandomScope::Appearance
			: CreationPage == 0 ? EAcPreWorldCreationRandomScope::Character
			: CreationPage == 1 ? EAcPreWorldCreationRandomScope::Profession : EAcPreWorldCreationRandomScope::Skills);
	}
}

void UAcPreWorldScreen::HandleSubmitCreate()
{
	if (Domain != nullptr)
	{
		AnsweredRefusal.Reset();
		Domain->RequestSubmitCreation(DraftName);
	}
}

void UAcPreWorldScreen::HandleConfirmAttributes()
{
	if (Domain != nullptr)
	{
		AnsweredRefusal.Reset();
		Domain->RequestConfirmUnusedAttributes(DraftName);
	}
}

void UAcPreWorldScreen::HandleCancelCreate()
{
	if (Domain != nullptr)
	{
		const bool bCharacterScreens = AcCharacterScreens::IsEnabled();
		if (bCharacterScreens && LeaveQuestion && Domain->HasCreationChanged())
		{
			LeaveQuestion->Ask(DraftName.TrimStartAndEnd());
			return;
		}
		Domain->RequestCancelCreation(bCharacterScreens && CreateStage != nullptr);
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
	if (const UAcPreWorldModel* Model = Domain ? Domain->GetModel() : nullptr;
		Model && Model->GetOperationStatus() == EAcPreWorldOperationStatus::Rejected)
	{
		AnsweredRefusal = Model->GetStatusMessage();
	}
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
		bCreationShowsClothing = false;
		if (Domain)
		{
			Domain->SetCreationBareHeaded(false);
		}
		if (CreateStage && CreateStage->HasFocusInMovedParts())
		{
			// Slate holds the focused control's whole tree. Moved with it, the rows would keep that tree and never show
			// another number (#10118), so the step's own tab takes the keyboard first.
			FocusCreationPage();
		}
	}
	for (UAcAppearanceEditor* Editor : {AppearanceEditor.Get(), ClothingEditor.Get()})
	{
		if (Editor)
		{
			Editor->ForgetFocus();
		}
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

void UAcPreWorldScreen::TurnCreationPage(int32 Page, bool bPad)
{
	const UAcPreWorldModel* Model = Domain ? Domain->GetModel() : nullptr;
	if (!Model || Model->GetMode() != EAcPreWorldPresentationMode::Creating)
	{
		// The creator closed while the press waited.
		return;
	}
	if (CreateStage &&
		CreationPageTurn.DeferWhileRoutingInput(*this, [this, Page, bPad]() { TurnCreationPage(Page, bPad); }))
	{
		return;
	}
	SetCreationPage(Page);
	if (bPad)
	{
		FocusPadStep();
	}
	else
	{
		FocusCreationPage();
	}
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
	if (CreateStage && bCreating && ClothingEditor)
	{
		PresentCreateStage();
	}
	// The Appearance page frames the face, as retail's zooms in on it, for the heritage shown; every other page the
	// whole body. The preview shows with or without the art.
	Domain->SetPreviewFraming(bCreating && CreationPage == 3 && !bCreationShowsClothing
		? EAcCharacterPreviewFraming::Face : EAcCharacterPreviewFraming::Body,
		Domain->GetPresentedCreation().heritage_key);
	if (bCreating)
	{
		Domain->ShowCreationStep(CreationPage, bCreationShowsClothing);
	}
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
		Lore = bProfessionPage ? AcServerFeatures::GetProfessionText(*this, Option->Lore) : Option->Lore;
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
