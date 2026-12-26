#pragma once

#include "AcRetailOptionRows.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Templates/Tuple.h"

class UAcBridgeSubsystem;
class UAcSettingsModel;

namespace AcOptionsCharacter
{
	inline constexpr uint32 Page = 0x10000211;
	inline constexpr uint32 List = 0x100001FA;

	/** The page's check boxes' player-option indices, in page order. */
	TArray<uint32> GetCheckBoxOptions();
}

/**
 * How the Character page changes the character's options (#7118): the native session's preview, or the retail client's
 * options through the bridge, which takes each change at once. Edits are player values. Without Preview the page shows
 * the options read-only.
 */
struct FAcRetailCharacterOptionsStore
{
	/** An option's published native value, for one the settings model does not hold (the bridge cannot write it). */
	TFunction<bool(uint32 Option, bool& bOutNativeValue)> Read;
	TFunction<bool(TConstArrayView<TPair<FName, bool>> Edits)> Preview;
	TFunction<bool()> Apply;
	/**
	 * Restores the values from before the edits since the last Apply (Edits holds them). True once they are in place;
	 * false keeps them saved, and the page drops each as the model shows it and asks again for the rest.
	 */
	TFunction<bool(TConstArrayView<TPair<FName, bool>> Edits)> Revert;
};

/** The Character page previews changes in the shared settings authority until Apply or Reset. */
class FAcRetailOptionsCharacter final
{
public:
	void Tick(UAcBridgeSubsystem& Subsystem);
	/** This frame's options and how the page changes them. */
	void Observe(UAcSettingsModel& PlayerSettings, FAcRetailCharacterOptionsStore InStore);
	void Sync(IAcOriginalViewRetailWindow& Window);
	void HandleButton(uint32 ElementId);
	void Leave();
	void ReleaseRows();
	void ClearSession();
	FAcRetailOptionRows& GetRows() { return *Rows; }

private:
	void BuildRows(const IAcOriginalViewRetailWindow& Window);
	void SetOption(FName Id, bool bNativeValue);
	void Preview(TConstArrayView<TPair<FName, bool>> Edits);
	void Revert();
	bool CanEdit() const;

	TSharedRef<FAcRetailOptionRows> Rows = MakeShared<FAcRetailOptionRows>();
	FAcRetailCharacterOptionsStore Store;
	TWeakObjectPtr<UAcSettingsModel> Model;
	TMap<FName, bool> SavedValues;
	uint32 PlayerEpoch = 0;
	uint32 PlayerId = 0;
	uint32 BridgeEpoch = 0;
	bool bRowsBuilt = false;
	/** The options the page leaves out: the server has no use for them (AcServerFeatures). */
	uint64 HiddenOptions = 0u;
	bool bRevertPending = false;
	/** Restores sent since the player last asked for one; a restore that keeps failing stops at a cap (Reset retries). */
	int32 RevertAttempts = 0;
};
