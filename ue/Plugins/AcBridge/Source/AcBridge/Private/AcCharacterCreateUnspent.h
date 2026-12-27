#pragma once

#include "Delegates/Delegate.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "AcCharacterCreateUnspent.generated.h"

class UAcUiButton;
class UTextBlock;
class UVerticalBox;
class UWidget;
class UWidgetTree;

/** A Spend button was pressed: for the attribute points, or for the skill credits. */
DECLARE_DELEGATE_OneParam(FAcCharacterCreateSpend, bool /*bPoints*/);

/**
 * The summary's one panel (#9476): what the player has not spent, what becomes of it, and the way to its step. With
 * everything spent there is no panel.
 */
UCLASS()
class UAcCharacterCreateUnspent final : public UObject
{
	GENERATED_BODY()

public:
	void Build(UWidgetTree& Tree, UVerticalBox& Column);
	/** The attribute points and skill credits left; none of either hides the panel. */
	void Show(int32 Points, int32 Credits);
	FAcCharacterCreateSpend& OnSpend() { return Spend; }
	UAcUiButton& GetPointsButton() const { return *Points.Button; }
	UAcUiButton& GetCreditsButton() const { return *Credits.Button; }

private:
	struct FLine
	{
		TWeakObjectPtr<UVerticalBox> Box;
		TWeakObjectPtr<UTextBlock> Amount;
		TWeakObjectPtr<UTextBlock> Says;
		TWeakObjectPtr<UAcUiButton> Button;
	};

	FLine BuildLine(UWidgetTree& Tree, UVerticalBox& Column, const TCHAR* Stem);

	UFUNCTION() void HandleSpendPoints();
	UFUNCTION() void HandleSpendCredits();

	/** The panel with the strip at its edge. The tree holds it and everything in it. */
	UPROPERTY(Transient) TObjectPtr<UWidget> Panel = nullptr;
	FLine Points;
	FLine Credits;
	FAcCharacterCreateSpend Spend;
};
