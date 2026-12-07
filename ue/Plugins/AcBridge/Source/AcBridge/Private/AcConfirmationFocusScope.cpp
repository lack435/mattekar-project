#include "AcConfirmationFocusScope.h"

#include "AcInputActionCatalog.h"
#include "AcUiFocusPolicy.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/PanelSlot.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "UObject/UnrealType.h"
#include "Widgets/SNullWidget.h"

void SAcConfirmationFocusScope::Construct(const FArguments& InArgs)
{
	OnConfirm = InArgs._OnConfirm;
	ChildSlot
	[
		InArgs._Content.Widget
	];
}

void SAcConfirmationFocusScope::SetContent(const TSharedRef<SWidget>& InContent)
{
	ChildSlot
	[
		InContent
	];
}

FReply SAcConfirmationFocusScope::OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	(void)MyGeometry;
	// Plain Enter only: a held key's repeats and modified chords stay with whatever follows.
	// Handled on the way down, so a button focused inside the prompt cannot take Enter as its
	// own Accept; editable text inside a scope keeps Enter as its commit.
	const FModifierKeysState& Modifiers = InKeyEvent.GetModifierKeys();
	const TSharedPtr<SWidget> Focused = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetUserFocusedWidget(InKeyEvent.GetUserIndex()) : nullptr;
	const bool bTyping = Focused.IsValid() && AcUiFocusPolicy::IsTextEntryWidget(*Focused);
	const bool bEnter = InKeyEvent.GetKey() == EKeys::Enter || InKeyEvent.GetKey() == AcInputKeys::NumPadEnter;
	if (bEnter && !InKeyEvent.IsRepeat() && !Modifiers.AnyModifiersDown() && !bTyping)
	{
		OnConfirm.ExecuteIfBound();
		return FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply SAcConfirmationFocusScope::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	(void)MyGeometry;
	(void)InKeyEvent;
	// Not SCompoundWidget::OnKeyDown: its key navigation would keep arrows from the game.
	return FReply::Unhandled();
}

UAcConfirmationFocusScope::UAcConfirmationFocusScope(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// The scope only holds keyboard focus; hit testing stays with the prompt inside it.
	SetVisibilityInternal(ESlateVisibility::SelfHitTestInvisible);
}

void UAcConfirmationFocusScope::SetActions(TFunction<void()> InConfirmAction, TFunction<void()> InCancelAction)
{
	ConfirmAction = MoveTemp(InConfirmAction);
	CancelAction = MoveTemp(InCancelAction);
}

bool UAcConfirmationFocusScope::Confirm()
{
	if (!ConfirmAction)
	{
		return false;
	}
	// Copied first: the action usually dismisses the prompt, which may rebuild this scope.
	const TFunction<void()> Action = ConfirmAction;
	Action();
	return true;
}

bool UAcConfirmationFocusScope::Cancel()
{
	if (!CancelAction)
	{
		return false;
	}
	const TFunction<void()> Action = CancelAction;
	Action();
	return true;
}

void UAcConfirmationFocusScope::HandleSlateConfirm()
{
	Confirm();
}

/**
 * The prompt's Slate widget. Its buttons take no keyboard focus first, so a press on one focuses
 * the scope (the leaf-most focusable widget under the pointer): Enter still confirms, and the
 * arrow keys still reach the game rather than moving focus between the buttons.
 */
static TSharedRef<SWidget> TakeContentWidget(UWidget* Content)
{
	if (!Content)
	{
		return SNullWidget::NullWidget;
	}
	// UButton's IsFocusable is read-only outside construction (InitIsFocusable is protected), and
	// it is read when the button builds its SButton: set it through its property first.
	static const FBoolProperty* FocusableProperty =
		FindFProperty<FBoolProperty>(UButton::StaticClass(), TEXT("IsFocusable"));
	const auto MakeUnfocusable = [](UWidget* Widget)
	{
		UButton* Button = Cast<UButton>(Widget);
		if (Button && FocusableProperty)
		{
			FocusableProperty->SetPropertyValue_InContainer(Button, false);
		}
	};
	// ForWidgetAndChildren visits the descendants only.
	MakeUnfocusable(Content);
	UWidgetTree::ForWidgetAndChildren(Content, MakeUnfocusable);
	return Content->TakeWidget();
}

TSharedRef<SWidget> UAcConfirmationFocusScope::RebuildWidget()
{
	MyScope = SNew(SAcConfirmationFocusScope)
		.OnConfirm(FSimpleDelegate::CreateUObject(this, &UAcConfirmationFocusScope::HandleSlateConfirm));
	if (GetChildrenCount() > 0)
	{
		MyScope->SetContent(TakeContentWidget(GetContentSlot()->Content));
	}
	return MyScope.ToSharedRef();
}

void UAcConfirmationFocusScope::OnSlotAdded(UPanelSlot* InSlot)
{
	if (MyScope.IsValid() && InSlot)
	{
		MyScope->SetContent(TakeContentWidget(InSlot->Content));
	}
}

void UAcConfirmationFocusScope::OnSlotRemoved(UPanelSlot* InSlot)
{
	(void)InSlot;
	if (MyScope.IsValid())
	{
		MyScope->SetContent(SNullWidget::NullWidget);
	}
}

void UAcConfirmationFocusScope::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	MyScope.Reset();
}
