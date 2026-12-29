#pragma once

#include "Components/Widget.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitTypes.h"

#include "AcUiLevelColumn.generated.h"

class SVerticalBox;
class UAcUiButton;
class UBorder;
class UHorizontalBox;
class UScrollBox;
class UVerticalBox;

DECLARE_MULTICAST_DELEGATE_OneParam(FAcUiLevelChosenEvent, int32);

/**
 * ADR 0046 kit, first used by ADR 0058's dungeon map: an elevator column of levels, highest at the
 * top. Each level is a pooled kit button named Level0, Level1, ... (top first) showing its number from
 * the top ("1" is the highest); the shown level is lit (a toggled Compact button), the others are quiet
 * Ghost buttons, and the marked level (where the player stands) has a red dot at its leading edge and says
 * so in its accessible label. A click
 * chooses that level (OnLevelChosen); the window decides what to show. With more levels than its room the column
 * scrolls, and a newly shown level is brought into view.
 *
 * It never takes the keyboard (ADR 0046 section 6). Experimental (mod-facing, may still change; ADR
 * 0046 Kit exit).
 */
UCLASS(Experimental, meta = (DisplayName = "Level Column (Mattekar)"))
class ACBRIDGE_API UAcUiLevelColumn : public UWidget, public IAcUiKitChrome
{
	GENERATED_BODY()

public:
	UAcUiLevelColumn(const FObjectInitializer& ObjectInitializer);

	/**
	 * Count levels, Selected lit (INDEX_NONE: none), Marked with a red dot (INDEX_NONE: none); indices from the
	 * top. Rebuilds only the buttons whose state changed.
	 */
	void SetLevels(int32 Count, int32 Selected, int32 Marked);
	/** The levels holding the player's personal markers: a gold dot after each, said in its accessible label. */
	void SetMarkerLevels(const TSet<int32>& Levels);
	bool HasMarkers(int32 Level) const { return MarkerLevels.Contains(Level); }

	int32 GetLevelCount() const { return LevelCount; }
	int32 GetSelectedLevel() const { return SelectedLevel; }
	int32 GetMarkedLevel() const { return MarkedLevel; }
	UAcUiButton* GetLevelButton(int32 Index) const;

	/** A level was clicked (its index from the top). */
	FAcUiLevelChosenEvent& OnLevelChosen() { return LevelChosen; }

	//~ IAcUiKitChrome: the level buttons shown.
	virtual void ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const override;

	//~ UWidget
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
#if WITH_EDITOR
	virtual const FText GetPaletteCategory() override;
#endif

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;

private:
	friend struct FAcUiLevelColumnTestAccess;

	void EnsureList();
	void Refresh();
	void ApplyTheme();
	void BringSelectedIntoView();
	void HandleLevelClicked(UAcUiButton& Button, const FAcUiPayload& Payload);

	UPROPERTY(Transient)
	TObjectPtr<UScrollBox> Scroll = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> List = nullptr;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UHorizontalBox>> Rows;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UBorder>> Marks;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcUiButton>> Buttons;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UBorder>> MarkerDots;
	TSet<int32> MarkerLevels;

	int32 LevelCount = 0;
	int32 SelectedLevel = INDEX_NONE;
	int32 MarkedLevel = INDEX_NONE;
	FAcUiLevelChosenEvent LevelChosen;
	FDelegateHandle PresentationRefreshHandle;
};
