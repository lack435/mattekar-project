#pragma once

#include "AcHudPanel.h"
#include "AcSocialModel.h"
#include "Kit/AcUiKitTypes.h"
#include "AcFellowshipHudWidget.generated.h"

class UAcSocialDomain;
class UAcUiListRow;
class UAcUiModel;
class UAcUiVitalMeter;
class UVerticalBox;
struct FAcUiPayload;
struct FAcUiRadarState;

/** #2401: one member's row on the HUD's fellowship element, as the snapshot and the radar say. */
struct FAcFellowshipHudRow
{
	int64 ObjectId = 0;
	FString Name;
	bool bLeader = false;
	/** The player's own row. */
	bool bSelf = false;
	/** Out of range: the radar is valid and does not show this fellow (never the player). */
	bool bOutOfRange = false;
	/** The member is the world selection. */
	bool bSelected = false;
	int32 CurrentHealth = 0;
	int32 MaxHealth = 0;
	int32 CurrentStamina = 0;
	int32 MaxStamina = 0;
	int32 CurrentMana = 0;
	int32 MaxMana = 0;
};

namespace AcFellowshipHud
{
	/** The most members a fellowship holds (AC_FELLOWSHIP_MAX_MEMBERS), and so the most rows. */
	inline constexpr int32 MaxRows = 9;

	/**
	 * The rows for Members in the snapshot's order (the client's own, as retail's panel walks it): each the
	 * member's name and vitals, the leader marked, the world selection SelectedIid marked, and a fellow the
	 * valid Radar does not show out of range (dimmed). An invalid radar dims no one. Pure.
	 */
	TArray<FAcFellowshipHudRow> BuildRows(TConstArrayView<FAcFellowshipMemberValue> Members, int64 PlayerIid,
		const FAcUiRadarState& Radar, int64 SelectedIid);
}

/**
 * #2401: the HUD's fellowship element (panel Fellowship, "Fellowship"; its own Edit HUD element in the player
 * column under the pinned effects). One compact row per member, up to nine: a kit list row with the name (the
 * leader marked "Leader") over a thin health meter, and, when the player turns them on in the element's menu
 * (options `stamina` and `mana`, both hidden by default), a stamina and a mana meter under it. A fellow the radar
 * does not show is out of range: its row is muted and its meters faded. The member that is the world selection
 * shows the selected plate. A left click selects the member; a right click opens Social's fellowship member
 * actions on it (its Fellowship tab, the member selected).
 *
 * Shown only while the player is in a fellowship, except in Edit HUD, where one placeholder row stands in.
 * UAcSocialDomain owns it in world.
 */
UCLASS()
class ACBRIDGE_API UAcFellowshipHudWidget final : public UAcHudPanel
{
	GENERATED_BODY()

public:
	UAcFellowshipHudWidget(const FObjectInitializer& ObjectInitializer);

	/** Show the domain's fellowship and send clicks to it, with UiModel's radar and selection (null detaches). */
	void SetModels(UAcSocialDomain* InDomain, UAcUiModel* InUiModel);

	//~ UAcHudPanel
	void GetElementOptions(TArray<FAcHudElementOption>& OutOptions) const override;

	/** The element's options: show each member's stamina, and mana, meter (both off by default). */
	bool ShowsStamina() const;
	bool ShowsMana() const;
	/** The rows as last painted (the placeholder is not one). */
	const TArray<FAcFellowshipHudRow>& GetRows() const { return Rows; }
	/** Row Index's widgets, once built (FellowshipRow0, FellowshipHealth0, ...). */
	UAcUiListRow* GetRowWidget(int32 Index) const;
	UAcUiVitalMeter* GetMeter(int32 Index, EAcUiVital Vital) const;
	/** A right click on row Index: Social's member actions on it. */
	void OpenMemberActions(int32 Index);

protected:
	virtual bool PaintsFromCache() const override { return true; }
	TSharedRef<SWidget> RebuildWidget() override;
	void NativeConstruct() override;
	void NativeDestruct() override;
	void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	FReply NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	void OnElementOptionsChanged() override;

private:
	void HandleRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload);
	UFUNCTION()
	void HandleSocialChanged();
	UFUNCTION()
	void HandleSelectionChanged(const FAcUiSelection& Selection);
	/** Rebuild the rows from the models, show or hide the element, and repaint. */
	void Refresh();
	/** Each pooled row's words, meters and marks from Rows (or the placeholder). */
	void Paint();
	/** The row under ScreenPosition (Slate absolute), or INDEX_NONE. */
	int32 FindRowAt(const FVector2D& ScreenPosition) const;

	UPROPERTY(Transient)
	TObjectPtr<UAcSocialDomain> Domain = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UAcUiModel> UiModel = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<UVerticalBox> RowList = nullptr;
	/** One slot per row: the row over its meters. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UVerticalBox>> RowSlots;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcUiListRow>> RowWidgets;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcUiVitalMeter>> HealthMeters;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcUiVitalMeter>> StaminaMeters;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAcUiVitalMeter>> ManaMeters;

	TArray<FAcFellowshipHudRow> Rows;
	/** Paint last drew Edit HUD's placeholder row. */
	bool bPaintedPlaceholder = false;
	FDelegateHandle EditHudChangedHandle;
};
