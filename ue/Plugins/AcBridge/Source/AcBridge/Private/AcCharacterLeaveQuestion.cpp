#include "AcCharacterLeaveQuestion.h"

#include "AcCharacterScreenStyle.h"
#include "AcPreWorldScreenInternal.h"
#include "AcTextStyle.h"
#include "Kit/AcUiButton.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"

#define LOCTEXT_NAMESPACE "MattekarPreWorld"

static constexpr float LeaveQuestionWidth = 520.0f;
static constexpr float LeaveQuestionShade = 0.45f;
/** Low, over the name and clear of the actions: the face it asks about stays in view. */
static constexpr float LeaveQuestionRise = 150.0f;

void UAcCharacterLeaveQuestion::Build(UWidgetTree& Tree, UOverlay& Stack, TFunction<void(UWidget&)> InFocus,
	TFunction<void(bool)> InAnswered)
{
	using namespace AcCharacterScreenStyle;
	Focus = MoveTemp(InFocus);
	Answered = MoveTemp(InAnswered);
	// Darkens what lies under it, and keeps the pointer from it.
	UBorder* Shade = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("PreWorldLeave"));
	Shade->SetBrushColor(FLinearColor(0.0f, 0.0f, 0.0f, LeaveQuestionShade));
	Shade->SetHorizontalAlignment(HAlign_Center);
	Shade->SetVerticalAlignment(VAlign_Bottom);
	Shade->SetPadding(FMargin(0.0f, 0.0f, 0.0f, LeaveQuestionRise));
	Shade->SetVisibility(ESlateVisibility::Collapsed);
	Layer = Shade;
	UOverlaySlot* LayerSlot = Stack.AddChildToOverlay(Shade);
	LayerSlot->SetHorizontalAlignment(HAlign_Fill);
	LayerSlot->SetVerticalAlignment(VAlign_Fill);

	UBorder* Panel = MakePanel(Tree, TEXT("PreWorldLeavePanel"));
	Shade->SetContent(Panel);
	USizeBox* Width = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldLeaveWidth"));
	Width->SetWidthOverride(LeaveQuestionWidth);
	Panel->SetContent(Width);
	UVerticalBox* Column = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldLeaveColumn"));
	Width->SetContent(Column);

	Title = AcTextStyle::MakeText(&Tree, TEXT("PreWorldLeaveTitle"), FText(), AcTextStyle::EAcTextRole::WindowTitle,
		AcTextStyle::EAcTextSurface::Shell, HeadingSize);
	UTextBlock* Note = AcTextStyle::MakeText(&Tree, TEXT("PreWorldLeaveNote"),
		LOCTEXT("LeaveCreatorNote", "Your choices are kept for this session."),
		AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell, BodySize);
	AcTextStyle::RegisterTextColor(Note, AcTextStyle::EAcPaletteRole::TextMuted);
	for (UTextBlock* Text : {Title.Get(), Note})
	{
		Text->SetAutoWrapText(true);
		Text->SetJustification(ETextJustify::Center);
		Column->AddChildToVerticalBox(Text)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, Text == Note ? GroupGap + RowGap : RowGap));
	}
	UHorizontalBox* Answers = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("PreWorldLeaveAnswers"));
	Column->AddChildToVerticalBox(Answers);
	StayButton = AcPreWorldScreenPrivate::MakeShellButton(Tree, TEXT("PreWorldLeaveStay"),
		LOCTEXT("LeaveCreatorStay", "Keep Creating"), EAcUiButtonRole::Primary);
	LeaveButton = AcPreWorldScreenPrivate::MakeShellButton(Tree, TEXT("PreWorldLeaveGo"),
		LOCTEXT("LeaveCreatorGo", "Leave"), EAcUiButtonRole::Secondary);
	for (UAcUiButton* Button : {LeaveButton.Get(), StayButton.Get()})
	{
		Button->OnPayloadClicked().AddUObject(this, &UAcCharacterLeaveQuestion::HandleButton);
		UHorizontalBoxSlot* ButtonSlot = Answers->AddChildToHorizontalBox(Button);
		ButtonSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		ButtonSlot->SetPadding(FMargin(Button == StayButton ? GroupGap : 0.0f, 0.0f, 0.0f, 0.0f));
	}
}

void UAcCharacterLeaveQuestion::Ask(const FString& CharacterName)
{
	if (bOpen)
	{
		return;
	}
	bOpen = true;
	Title->SetText(CharacterName.IsEmpty() ? LOCTEXT("LeaveCreatorUnnamed", "Leave without creating your character?")
		: FText::Format(LOCTEXT("LeaveCreator", "Leave without creating {0}?"), FText::FromString(CharacterName)));
	Layer->SetVisibility(ESlateVisibility::Visible);
	Focus(*StayButton);
}

void UAcCharacterLeaveQuestion::Withdraw()
{
	bOpen = false;
	Layer->SetVisibility(ESlateVisibility::Collapsed);
}

void UAcCharacterLeaveQuestion::Answer(bool bLeave)
{
	if (bOpen)
	{
		Withdraw();
		Answered(bLeave);
	}
}

void UAcCharacterLeaveQuestion::HandleButton(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	Answer(&Button == LeaveButton);
}

bool UAcCharacterLeaveQuestion::HandleKey(const FKeyEvent& Event)
{
	const FKey Key = Event.GetKey();
	const FKey Moves[] = {EKeys::Tab, EKeys::Left, EKeys::Right, EKeys::Up, EKeys::Down, EKeys::Gamepad_DPad_Left,
		EKeys::Gamepad_DPad_Right, EKeys::Gamepad_DPad_Up, EKeys::Gamepad_DPad_Down};
	if (!bOpen || !MakeArrayView(Moves).Contains(Key))
	{
		return false;
	}
	// Two answers: every way is the other one.
	Focus(StayButton->HasKeyboardFocus() ? *LeaveButton : *StayButton);
	return true;
}

FString UAcCharacterLeaveQuestion::GetFocusedControlName() const
{
	for (const UAcUiButton* Button : {StayButton.Get(), LeaveButton.Get()})
	{
		if (bOpen && Button->HasKeyboardFocus())
		{
			return Button->GetName();
		}
	}
	return FString();
}

bool UAcCharacterLeaveQuestion::RestoreFocus()
{
	if (bOpen && GetFocusedControlName().IsEmpty())
	{
		Focus(*StayButton);
	}
	return bOpen;
}

#undef LOCTEXT_NAMESPACE
