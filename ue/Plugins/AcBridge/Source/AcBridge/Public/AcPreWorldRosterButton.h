#pragma once

#include "CoreMinimal.h"
#include "Components/Button.h"
#include "AcPreWorldRosterButton.generated.h"

class UAcPreWorldScreen;
class UTextBlock;

UCLASS()
class ACBRIDGE_API UAcPreWorldRosterButton : public UButton
{
	GENERATED_BODY()

public:
	void Configure(UAcPreWorldScreen* InOwner, int64 InGid);
	int64 GetCharacterGid() const { return Gid; }
	/** #8689: bind the row's character-name text block so StyleRosterRow can paint selected gold/shadow on theme switches. */
	void SetNameTextBlock(UTextBlock* InNameText);
	/** #8689: paint the row through the active skin's `row` pieces (ready/hover/held/selected) instead of SButton plates. */
	void SetSkinRowState(bool bInSkinRow, bool bInSelected, bool bInUnavailable, bool bInShellFocused);
	bool IsSkinRow() const { return bSkinRow; }
	/**
	 * #9476: a row in the character's scene has no plate at rest: the pointer and the choice light it, over a moment,
	 * where the theme draws no row art of its own and High Contrast is off. Set before the row is built.
	 */
	void SetQuiet(bool bInQuiet) { bQuiet = bInQuiet; }
	/** The row paints itself quietly now, with none of the kit's plates (AcTextStyle::StyleRosterRow). */
	bool IsPaintedQuiet() const;
	/** The row draws the shell's keyboard focus edge. */
	bool IsShowingFocusEdge() const;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	UFUNCTION()
	void HandleClicked();
	bool IsPointerLeading() const;

	TWeakObjectPtr<UAcPreWorldScreen> OwnerScreen;
	TWeakObjectPtr<UTextBlock> NameText;
	int64 Gid = 0;
	bool bQuiet = false;
	bool bSkinRow = false;
	bool bSkinSelected = false;
	bool bSkinUnavailable = false;
	bool bSkinShellFocused = false;
};
