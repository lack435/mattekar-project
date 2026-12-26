#pragma once

#include "Internationalization/Text.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "AcCharacterCreateGear.generated.h"

class UBorder;
class UHorizontalBox;
class UScrollBox;
class UTextBlock;
class UTexture2D;
class UVerticalBox;
class UWidgetTree;

/** Something the character will have in the pack. */
struct FAcCharacterCreateGearItem
{
	FText Name;
	/** Null until it is loaded. */
	UTexture2D* Icon = nullptr;
};

/**
 * The creator's panel of what the character starts with (#9476), under the attributes. There is nothing to choose in it,
 * so it takes only the room they leave: a line for each thing, else all of them in a few words, else those words at the
 * end of what scrolls over it.
 */
UCLASS()
class UAcCharacterCreateGear final : public UObject
{
	GENERATED_BODY()

public:
	void Build(UWidgetTree& InTree, UVerticalBox& Column);
	/** What scrolls over the panel. With none, the gear is left out where the panel has no room. */
	void SetScroll(UScrollBox& Scroll);
	/** Items: none hides the panel. */
	void Show(const TArray<FAcCharacterCreateGearItem>& Items);
	/** Room: the height the panel may take, its gap to what is above it included. */
	void Fit(float Room);

private:
	void AddLine();

	UPROPERTY(Transient) TObjectPtr<UWidgetTree> Tree = nullptr;
	UPROPERTY(Transient) TObjectPtr<UBorder> Panel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> Content = nullptr;
	/** At the end of the scroll; holds Content where the panel has no room. */
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> InScroll = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> Heading = nullptr;
	UPROPERTY(Transient) TObjectPtr<UVerticalBox> List = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UHorizontalBox>> Lines;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Words = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Note = nullptr;
	int32 ItemCount = 0;
	/** The words' height as last measured; it says how much room they need once they have been laid out. */
	float WordsHeight = 0.0f;
};
