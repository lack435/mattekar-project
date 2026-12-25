#pragma once

#include "AcPreWorldRosterButton.h"

#include "AcCharacterCreateChoiceButton.generated.h"

DECLARE_DELEGATE_OneParam(FAcCharacterCreateChosen, int32);

/** One row of a creator's list (UAcCharacterCreateChoices): a character row's look, for a choice. */
UCLASS()
class UAcCharacterCreateChoiceButton final : public UAcPreWorldRosterButton
{
	GENERATED_BODY()

public:
	/** What it stands for, and what a click on it tells. */
	void Bind(int32 InValue, FAcCharacterCreateChosen InChosen);
	int32 GetValue() const { return Value; }

private:
	UFUNCTION()
	void HandleChosen();

	FAcCharacterCreateChosen Chosen;
	int32 Value = INDEX_NONE;
};
