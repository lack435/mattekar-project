#include "AcKeybindPresetLayer.h"

#include "AcInputActionCatalog.h"
#include "AcPreWorldScreenInternal.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScaleBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameInstance.h"
#include "GameFramework/PlayerController.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitStyle.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"

static constexpr float KeybindPromptWidth = 1400.0f;
static constexpr float KeybindChoiceWidth = 280.0f;

static const TCHAR* AnswerName(AcKeybindPresetPrompt::EAnswer Answer)
{
	switch (Answer)
	{
	case AcKeybindPresetPrompt::EAnswer::Classic:
		return TEXT("classic");
	case AcKeybindPresetPrompt::EAnswer::Keep:
		return TEXT("keep");
	case AcKeybindPresetPrompt::EAnswer::Import:
		return TEXT("import");
	default:
		return TEXT("modern");
	}
}

FName UAcKeybindPresetLayer::MakeName(const TCHAR* Suffix) const
{
	return FName(*(Host.NamePrefix + Suffix));
}

void UAcKeybindPresetLayer::Build(UUserWidget& InOwner, UWidgetTree& Tree, UOverlay& Stack, UWidget& InFrame,
	FAcKeybindPresetHost InHost)
{
	if (Layer)
	{
		return;
	}
	Owner = &InOwner;
	Frame = &InFrame;
	Host = MoveTemp(InHost);
	// Fitted to the screen as a whole, never scaled up: a small window shrinks it rather than clipping.
	UScaleBox* Fit = Tree.ConstructWidget<UScaleBox>(UScaleBox::StaticClass(), MakeName(TEXT("")));
	Fit->SetStretch(EStretch::ScaleToFit);
	Fit->SetStretchDirection(EStretchDirection::DownOnly);
	Fit->SetVisibility(ESlateVisibility::Collapsed);
	Layer = Fit;
	if (UOverlaySlot* LayerSlot = Stack.AddChildToOverlay(Fit))
	{
		LayerSlot->SetHorizontalAlignment(HAlign_Fill);
		LayerSlot->SetVerticalAlignment(VAlign_Fill);
	}
	USizeBox* Width = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), MakeName(TEXT("Width")));
	Width->SetWidthOverride(KeybindPromptWidth);
	Fit->SetContent(Width);
	// The kit confirmation's dark plate, as the brightness calibration's.
	Plate = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), MakeName(TEXT("Plate")));
	Plate->SetPadding(FMargin(56.0f, 40.0f));
	Width->SetContent(Plate);
	Paint();
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { Paint(); });
	UVerticalBox* Column = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), MakeName(TEXT("Column")));
	Plate->SetContent(Column);

	UTextBlock* Title = AcTextStyle::MakeText(&Tree, MakeName(TEXT("Title")),
		NSLOCTEXT("MattekarPreWorld", "KeybindPromptTitle", "Controls"), AcTextStyle::EAcTextRole::Title);
	Title->SetJustification(ETextJustify::Center);
	Column->AddChildToVerticalBox(Title)->SetHorizontalAlignment(HAlign_Center);
	USizeBox* RuleWidth = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), MakeName(TEXT("RuleWidth")));
	RuleWidth->SetWidthOverride(260.0f);
	RuleWidth->SetContent(AcPreWorldScreenPrivate::MakeBrandDoubleRule(Tree, MakeName(TEXT("Rule"))));
	UVerticalBoxSlot* RuleSlot = Column->AddChildToVerticalBox(RuleWidth);
	RuleSlot->SetHorizontalAlignment(HAlign_Center);
	RuleSlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 24.0f));

	UTextBlock* Prompt = AcTextStyle::MakeText(&Tree, MakeName(TEXT("Prompt")),
		NSLOCTEXT("MattekarPreWorld", "KeybindPrompt", "Which keys would you like to play with?"),
		AcTextStyle::EAcTextRole::Body);
	Prompt->SetJustification(ETextJustify::Center);
	Prompt->SetAutoWrapText(true);
	UVerticalBoxSlot* PromptSlot = Column->AddChildToVerticalBox(Prompt);
	PromptSlot->SetHorizontalAlignment(HAlign_Fill);
	PromptSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 20.0f));

	// Each choice is its button and the line that says what it is; the recommended one says so under it, in the
	// accent gold.
	const auto AddChoice = [&](const TCHAR* Suffix, const FText& Label, const FText& Line, EAcUiButtonRole Role,
		TObjectPtr<UAcUiButton>& OutButton, bool bRecommended = false, UTextBlock** OutLine = nullptr) -> UWidget*
	{
		UHorizontalBox* Row = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
			MakeName(*FString::Printf(TEXT("%sRow"), Suffix)));
		USizeBox* ButtonWidth = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(),
			MakeName(*FString::Printf(TEXT("%sWidth"), Suffix)));
		ButtonWidth->SetWidthOverride(KeybindChoiceWidth);
		OutButton = AcPreWorldScreenPrivate::MakeShellButton(Tree, MakeName(Suffix), Label, Role);
		OutButton->OnPayloadClicked().AddUObject(this, &UAcKeybindPresetLayer::HandleButton);
		ButtonWidth->SetContent(OutButton);
		Row->AddChildToHorizontalBox(ButtonWidth)->SetVerticalAlignment(VAlign_Center);
		UVerticalBox* Lines = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
			MakeName(*FString::Printf(TEXT("%sLines"), Suffix)));
		UTextBlock* LineText = AcTextStyle::MakeText(&Tree, MakeName(*FString::Printf(TEXT("%sLine"), Suffix)), Line,
			AcTextStyle::EAcTextRole::Body);
		LineText->SetAutoWrapText(true);
		Lines->AddChildToVerticalBox(LineText);
		if (OutLine)
		{
			*OutLine = LineText;
		}
		if (bRecommended)
		{
			UTextBlock* Recommended = AcTextStyle::MakeText(&Tree,
				MakeName(*FString::Printf(TEXT("%sRecommended"), Suffix)),
				NSLOCTEXT("MattekarPreWorld", "KeybindRecommended", "(Recommended)"), AcTextStyle::EAcTextRole::Body);
			AcTextStyle::RegisterTextColor(Recommended, AcTextStyle::EAcPaletteRole::AccentStrong);
			Lines->AddChildToVerticalBox(Recommended)->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 0.0f));
		}
		UHorizontalBoxSlot* LineSlot = Row->AddChildToHorizontalBox(Lines);
		LineSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		LineSlot->SetVerticalAlignment(VAlign_Center);
		LineSlot->SetPadding(FMargin(24.0f, 0.0f, 0.0f, 0.0f));
		Column->AddChildToVerticalBox(Row)->SetPadding(FMargin(0.0f, 10.0f));
		return Row;
	};
	AddChoice(TEXT("Modern"), NSLOCTEXT("MattekarPreWorld", "KeybindModern", "Modern"),
		NSLOCTEXT("MattekarPreWorld", "KeybindModernLine", "WASD to move, the right mouse button to look, T to examine, B for the inventory and M for the map."),
		EAcUiButtonRole::Primary, ModernButton, true);
	AddChoice(TEXT("Classic"), NSLOCTEXT("MattekarPreWorld", "KeybindClassic", "Classic"),
		NSLOCTEXT("MattekarPreWorld", "KeybindClassicLine", "Asheron's Call's original keys, with the middle mouse button to look."),
		EAcUiButtonRole::Secondary, ClassicButton);
	// The line names the keymap when the layer opens.
	UTextBlock* ImportLineText = nullptr;
	ImportRow = AddChoice(TEXT("Import"), NSLOCTEXT("MattekarPreWorld", "KeybindImport", "Import Mine"), FText::GetEmpty(),
		EAcUiButtonRole::Secondary, ImportButton, false, &ImportLineText);
	ImportLine = ImportLineText;
	KeepRow = AddChoice(TEXT("Keep"), NSLOCTEXT("MattekarPreWorld", "KeybindKeep", "Keep Current"),
		NSLOCTEXT("MattekarPreWorld", "KeybindKeepLine", "Keep the Mattekar key bindings you already set up."),
		EAcUiButtonRole::Secondary, KeepButton);

	UTextBlock* Note = AcTextStyle::MakeText(&Tree, MakeName(TEXT("Note")),
		NSLOCTEXT("MattekarPreWorld", "KeybindPromptNote", "You can change this later in Settings, under Controls."),
		AcTextStyle::EAcTextRole::Body);
	Note->SetJustification(ETextJustify::Center);
	Note->SetAutoWrapText(true);
	UVerticalBoxSlot* NoteSlot = Column->AddChildToVerticalBox(Note);
	NoteSlot->SetHorizontalAlignment(HAlign_Fill);
	NoteSlot->SetPadding(FMargin(0.0f, 20.0f, 0.0f, 0.0f));
}

void UAcKeybindPresetLayer::Paint()
{
	if (Plate)
	{
		Plate->SetBrush(AcUiKitStyle::MakeConfirmationPlate(
			AcUiKitStyle::ResolveConfirmation(AcUiPresentation::IsHighContrast())));
	}
}

void UAcKeybindPresetLayer::Open(bool bInCustomized, const FString& ImportFileName)
{
	if (!Layer || bOpen)
	{
		return;
	}
	bOpen = true;
	bCustomized = bInCustomized;
	bAnswered = false;
	bLastSaved = false;
	if (KeepRow)
	{
		KeepRow->SetVisibility(bCustomized ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	}
	bImportOffered = !ImportFileName.IsEmpty();
	if (ImportRow && ImportLine)
	{
		ImportRow->SetVisibility(bImportOffered ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
		ImportLine->SetText(FText::Format(NSLOCTEXT("MattekarPreWorld", "KeybindImportLine",
			"Your own Asheron's Call keys, from {0}. Your Asheron's Call files are not changed."),
			FText::FromString(ImportFileName)));
	}
	if (Frame)
	{
		FrameVisibility = Frame->GetVisibility();
		Frame->SetVisibility(ESlateVisibility::Collapsed);
	}
	Layer->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	Focus(ButtonFor(AcKeybindPresetPrompt::DefaultAnswer(bCustomized)));
	UGameplayStatics::AnnounceAccessibleString(
		TEXT("Controls. Which keys would you like to play with? Modern or Classic."));
}

void UAcKeybindPresetLayer::Close()
{
	bOpen = false;
	if (Layer)
	{
		Layer->SetVisibility(ESlateVisibility::Collapsed);
	}
	if (Frame)
	{
		Frame->SetVisibility(FrameVisibility);
	}
	if (Host.OnClosed)
	{
		Host.OnClosed();
	}
}

UAcUiButton* UAcKeybindPresetLayer::ButtonFor(AcKeybindPresetPrompt::EAnswer Answer) const
{
	switch (Answer)
	{
	case AcKeybindPresetPrompt::EAnswer::Classic:
		return ClassicButton;
	case AcKeybindPresetPrompt::EAnswer::Keep:
		return KeepButton;
	case AcKeybindPresetPrompt::EAnswer::Import:
		return ImportButton;
	default:
		return ModernButton;
	}
}

TArray<UAcUiButton*> UAcKeybindPresetLayer::ShownButtons() const
{
	TArray<UAcUiButton*> Buttons = {ModernButton, ClassicButton};
	if (bImportOffered)
	{
		Buttons.Add(ImportButton);
	}
	if (bCustomized)
	{
		Buttons.Add(KeepButton);
	}
	return Buttons;
}

void UAcKeybindPresetLayer::HandleButton(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Payload;
	Answer(&Button == ClassicButton ? AcKeybindPresetPrompt::EAnswer::Classic
		: &Button == KeepButton ? AcKeybindPresetPrompt::EAnswer::Keep
		: &Button == ImportButton ? AcKeybindPresetPrompt::EAnswer::Import : AcKeybindPresetPrompt::EAnswer::Modern);
}

bool UAcKeybindPresetLayer::Answer(AcKeybindPresetPrompt::EAnswer InAnswer)
{
	if (!bOpen || (InAnswer == AcKeybindPresetPrompt::EAnswer::Keep && !bCustomized) ||
		(InAnswer == AcKeybindPresetPrompt::EAnswer::Import && !bImportOffered))
	{
		return false;
	}
	bAnswered = true;
	LastAnswer = InAnswer;
	bLastSaved = Host.Answer ? Host.Answer(InAnswer) : false;
	Close();
	return true;
}

void UAcKeybindPresetLayer::AnswerDefault()
{
	Answer(AcKeybindPresetPrompt::DefaultAnswer(bCustomized));
}

bool UAcKeybindPresetLayer::HandleKey(const FKeyEvent& KeyEvent)
{
	if (!bOpen)
	{
		return false;
	}
	const FKey Key = KeyEvent.GetKey();
	const bool bBack = Key == EKeys::Up || Key == EKeys::Left || Key == EKeys::Gamepad_DPad_Up ||
		Key == EKeys::Gamepad_DPad_Left || (Key == EKeys::Tab && KeyEvent.IsShiftDown());
	const bool bForward = Key == EKeys::Down || Key == EKeys::Right || Key == EKeys::Gamepad_DPad_Down ||
		Key == EKeys::Gamepad_DPad_Right || (Key == EKeys::Tab && !KeyEvent.IsShiftDown());
	if (!bBack && !bForward)
	{
		return false;
	}
	const TArray<UAcUiButton*> Buttons = ShownButtons();
	int32 Current = Buttons.IndexOfByPredicate([](const UAcUiButton* Button) { return Button && Button->HasKeyboardFocus(); });
	Current = Current == INDEX_NONE ? 0 : (Current + (bForward ? 1 : Buttons.Num() - 1)) % Buttons.Num();
	Focus(Buttons[Current]);
	return true;
}

void UAcKeybindPresetLayer::Focus(UWidget* Widget) const
{
	if (!Widget)
	{
		return;
	}
	const UUserWidget* OwnerWidget = Owner.Get();
	if (APlayerController* Player = OwnerWidget ? OwnerWidget->GetOwningPlayer() : nullptr)
	{
		Widget->SetUserFocus(Player);
	}
	else
	{
		// No player (the automation tests): Slate's own keyboard focus, as a player's would move.
		Widget->SetKeyboardFocus();
	}
}

FString UAcKeybindPresetLayer::GetFocusedControlName() const
{
	if (!bOpen)
	{
		return FString();
	}
	for (const UAcUiButton* Button : ShownButtons())
	{
		if (Button && Button->HasKeyboardFocus())
		{
			return Button->GetName();
		}
	}
	return FString();
}

bool UAcKeybindPresetLayer::RestoreFocus()
{
	if (!bOpen)
	{
		return false;
	}
	if (GetFocusedControlName().IsEmpty())
	{
		Focus(ButtonFor(AcKeybindPresetPrompt::DefaultAnswer(bCustomized)));
	}
	return true;
}

FString UAcKeybindPresetLayer::Describe() const
{
	// The player's answer is read only where the player's settings are live (a game instance with its settings
	// subsystem); without them (the automation tests) it is unknown, -1.
	int32 Chosen = -1;
	FString Preset = TEXT("-1");
	const UUserWidget* OwnerWidget = Owner.Get();
	const UGameInstance* GameInstance = OwnerWidget ? OwnerWidget->GetGameInstance() : nullptr;
	if (GameInstance && GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
	{
		const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
		Chosen = Settings->IsKeybindPresetChosen() ? 1 : 0;
		Preset = Settings->GetDefaultKeybindPreset() == EAcInputPreset::Classic ? TEXT("classic") : TEXT("modern");
	}
	return FString::Printf(TEXT("open=%d customized=%d import=%d chosen=%d preset=%s answer=%s saved=%d"), bOpen ? 1 : 0,
		bCustomized ? 1 : 0, bImportOffered ? 1 : 0, Chosen, *Preset, bAnswered ? AnswerName(LastAnswer) : TEXT("none"), bLastSaved ? 1 : 0);
}
