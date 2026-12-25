#pragma once

#include "AcGamepadCross.h"
#include "AcHudPanel.h"
#include "AcGamepadCrossWidget.generated.h"

class UAcUiButtonPrompt;
class UAcUiItemSlot;
class UCanvasPanel;
class USizeBox;
struct FAcUiItemArt;
class UTextBlock;

/** What a set's heading says. */
struct FAcGamepadCrossHeading
{
	EAcGamepadCrossSet Set = EAcGamepadCrossSet::None;
	FKey LeftTrigger;
	FKey RightTrigger;
	/** The open spell tab, 0 the first; INDEX_NONE for item shortcuts. */
	int32 SpellTab = INDEX_NONE;
	/** The tab goes on past this set: the other trigger, held too, shows the rest. */
	bool bMoreSpells = false;
};

/** What it says while a spell is put on a button (FAcGamepadSpellAsk). */
struct FAcGamepadCrossAsk
{
	FText Title;
	/** What the last press did; empty shows how to answer instead. */
	FText Note;
	/** A trigger is held, so the slots' buttons answer. */
	bool bHeld = false;
};

/**
 * #9506: the set of eight slots under a held trigger, in the shape of the pad: the D-pad's four on the left and the face
 * buttons' four on the right, each with its button's picture. It stands over the action bar while the trigger is held,
 * takes no part in the HUD layout and passes the pointer through.
 */
UCLASS()
class ACBRIDGE_API UAcGamepadCrossWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcGamepadCrossWidget(const FObjectInitializer& ObjectInitializer);

	void ShowHeading(const FAcGamepadCrossHeading& Heading);
	/** Source is the bar's own tile (null: an empty slot); a place the set does not have is left out. */
	void ShowSlot(int32 Button, bool bExists, const UAcUiItemSlot* Source, bool bLit);
	/** The words round the slots while a spell is put on one; null takes them away. */
	void ShowAsk(const FAcGamepadCrossAsk* Ask, const FKey& HoldKey);
	/** A slot's own art, for a spell no bar shows now (null: an empty slot); MarkSlot says the rest. */
	void SetSlotArt(int32 Button, const FAcUiItemArt* Art);
	void MarkSlot(int32 Button, bool bExists, bool bLit);
	/** Over ActionBar, or where it would be. */
	void PlaceOnScreen(const UAcHudPanel* ActionBar);
	/** Just over the action bar while it shows, else where it would end: how far right of the screen's bottom center, and
	 * how far over it, in layout units. */
	static FVector2D FindFoot(const UAcHudPanel* ActionBar, const FVector2D& View, const FAcUiHudZoneOptions& Options);

	const UAcUiItemSlot* GetTile(int32 Button) const { return Tiles.IsValidIndex(Button) ? Tiles[Button].Get() : nullptr; }
	virtual bool TakesHudLayout() const override { return false; }

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	UPROPERTY(Transient) TObjectPtr<UWidget> Frame = nullptr;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiItemSlot>> Tiles;
	UPROPERTY(Transient) TArray<TObjectPtr<UAcUiButtonPrompt>> Buttons;
	UPROPERTY(Transient) TObjectPtr<UAcUiButtonPrompt> LeftTrigger = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButtonPrompt> RightTrigger = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButtonPrompt> PreviousTab = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButtonPrompt> NextTab = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButtonPrompt> MoreTrigger = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> Title = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> More = nullptr;
	UPROPERTY(Transient) TObjectPtr<USizeBox> AskWidth = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> AskTitle = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> AskNote = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButtonPrompt> AskHold = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiButtonPrompt> AskCancel = nullptr;
	UPROPERTY(Transient) TObjectPtr<UTextBlock> AskCancelWord = nullptr;
};
