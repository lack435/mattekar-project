#pragma once

#include "Templates/Function.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "AcCharacterLeaveQuestion.generated.h"

class UAcUiButton;
class UOverlay;
class UTextBlock;
class UWidget;
class UWidgetTree;
struct FAcUiPayload;
struct FKeyEvent;

/**
 * The creator's question before it is left with a changed character (#9476): over the darkened screen, with staying as
 * the default answer. The screen it lies over asks and acts on the answer.
 */
UCLASS()
class UAcCharacterLeaveQuestion final : public UObject
{
	GENERATED_BODY()

public:
	/** InFocus gives a control the keyboard; InAnswered is told whether to leave, once the question has closed. */
	void Build(UWidgetTree& Tree, UOverlay& Stack, TFunction<void(UWidget&)> InFocus, TFunction<void(bool)> InAnswered);
	bool IsOpen() const { return bOpen; }
	/** Asks about the character so named, or yet to be named. */
	void Ask(const FString& CharacterName);
	void Answer(bool bLeave);
	/** Closes unanswered: the creator has gone from under it. */
	void Withdraw();
	/** Tab and the arrows move between the answers. True when handled. */
	bool HandleKey(const FKeyEvent& Event);
	/** While open and neither answer holds the keyboard, gives it to the default. True when open. */
	bool RestoreFocus();
	FString GetFocusedControlName() const;

private:
	void HandleButton(UAcUiButton& Button, const FAcUiPayload& Payload);

	UPROPERTY(Transient) TObjectPtr<UWidget> Layer = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Title = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> StayButton = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButton> LeaveButton = nullptr;
	TFunction<void(UWidget&)> Focus;
	TFunction<void(bool)> Answered;
	bool bOpen = false;
};
