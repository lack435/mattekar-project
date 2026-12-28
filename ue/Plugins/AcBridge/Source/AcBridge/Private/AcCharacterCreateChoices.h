#pragma once

#include "AcCharacterCreateChoiceButton.h"
#include "Internationalization/Text.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "AcCharacterCreateChoices.generated.h"

class UTextBlock;
class UVerticalBox;
class UWidgetTree;

struct FAcCharacterCreateChoice
{
	int32 Value = INDEX_NONE;
	FText Name;
	/** One muted line under the name; empty for none. */
	FText Detail;
};

/**
 * A creator page's list to choose one of (#9476): the heritages, professions and towns, as rows that look and light as
 * the characters' do at select. It holds no choice of its own: a click tells its owner, whose next Show marks the row.
 */
UCLASS()
class UAcCharacterCreateChoices final : public UObject
{
	GENERATED_BODY()

public:
	/** Rows are named Stem0, Stem1... in Tree. */
	void Build(UWidgetTree& InTree, UVerticalBox& InBox, const FString& InStem);
	void Show(const TArray<FAcCharacterCreateChoice>& Choices, int32 Selected, bool bEnabled);
	FAcCharacterCreateChosen& OnChosen() { return Chosen; }
	/** The rows shown now, top to bottom. */
	TArray<UAcCharacterCreateChoiceButton*> GetRows() const;
	/** What the row under the pointer, or the one with the focus, stands for; INDEX_NONE for none. */
	int32 FindPointed(bool bByPointer) const;

private:
	void AddRow();

	UPROPERTY(Transient) TObjectPtr<UWidgetTree> Tree = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> Box = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcCharacterCreateChoiceButton>> Rows;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> Names;
	UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> Details;
	FAcCharacterCreateChosen Chosen;
	FString Stem;
	int32 ShownCount = 0;
};
