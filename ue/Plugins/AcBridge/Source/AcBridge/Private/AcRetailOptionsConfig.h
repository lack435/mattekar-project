#pragma once

#include "AcRetailOptionRows.h"
#include "AcSettingsModel.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

class UAcBridgeSubsystem;
class UMattekarSettingsSubsystem;

namespace AcOriginalView
{
	struct FTexturePreferences;
}

namespace AcOptionsConfig
{
	inline constexpr uint32 Page = 0x10000213u;
	inline constexpr uint32 List = 0x10000200u;
	inline constexpr uint32 Apply = 0x100001FCu;
	inline constexpr uint32 Reset = 0x100001FDu;
	inline constexpr uint32 Defaults = 0x100001FEu;
}

/**
 * The Mattekar setting a Config row edits (re/wire/ui-options-chat-config.md); None for a row kept in retail's own
 * preferences file. The display rows edit Mattekar's engine display settings, which both views share.
 */
enum class EAcRetailConfigSetting : uint8
{
	None,
	WorldVolume,
	AmbienceVolume,
	InterfaceVolume,
	MonoAudio,
	ChatFontSize,
	LookSensitivity,
	Resolution,
	FullScreen,
	SyncToRefresh,
};

/** What the Config page edits in Mattekar's settings: the player's own values and the engine's display values. */
struct FAcRetailConfigValues
{
	FMattekarLocalSettingsValues Local;
	FMattekarEngineSettingsValues Engine;
};

namespace AcRetailConfig
{
	/** Retail's mouselook slider (0.01-1, default 0.55) to Mattekar's look sensitivity (0.1-3, default 1), and back. */
	float LookFromRetail(float RetailValue);
	float RetailFromLook(float LookSensitivity);
	/**
	 * A setting on its row's scale: a volume 0-1, a check box 0 or 1, a menu's choice, retail's mouselook value. The
	 * resolution is not on a scale of its own (the page's menu lists the sizes); it reads 0.
	 */
	float Read(const FAcRetailConfigValues& Values, EAcRetailConfigSetting Setting);
	void Write(FAcRetailConfigValues& Values, EAcRetailConfigSetting Setting, float RowValue);
}

/**
 * Where the Config page's edits go. Mattekar's settings are its draft, previewed live, as the Settings page edits it;
 * Apply commits and saves it. The other rows are retail's client-local preferences ("Section.Key"), read from and
 * written to retail's UserPreferences.ini.
 */
struct FAcRetailConfigStore
{
	TFunction<void(const FAcRetailConfigValues& Desired)> Preview;
	TFunction<bool()> Apply;
	TFunction<void()> Cancel;
	/** A saved preference's text; empty when it was never saved. */
	TFunction<FString(const FString& Name)> ReadPreference;
	TFunction<bool(const TArray<TPair<FString, FString>>& Values)> WritePreferences;
};

/**
 * #5954, #6484: the Options window's Config page, every row editable as the stock client's is. A row Mattekar has a
 * setting for edits that setting's draft live. A retail preference is held on the page until Apply writes it,
 * with opt-in preview callbacks for renderer consumers. Apply commits both, Reset or leaving the page reverts both,
 * and Defaults restores Mattekar's defaults and
 * retail's, leaving the display (machine-detected, shared with Remastered) as it is.
 */
class FAcRetailOptionsConfig final
{
public:
	void Tick(UAcBridgeSubsystem& Subsystem);
	/**
	 * This frame's settings and the display sizes the Resolution menu offers. With a full store every row edits; without
	 * one every row is ghosted.
	 */
	void Observe(const FAcRetailConfigValues& InDraft, const FAcRetailConfigValues& InCommitted,
		const TArray<FIntPoint>& InResolutions, FAcRetailConfigStore InStore);
	void Sync(IAcOriginalViewRetailWindow& Window);
	void HandleButton(uint32 ElementId);
	bool ApplyMouseTurningPreset(bool& bOutChanged);
	/** A setting edited on its row's scale (AcRetailConfig::Read). */
	void Edit(EAcRetailConfigSetting Setting, float RowValue);
	/** A row edited on its own scale: a setting's (Edit), the Resolution menu's choice, or a preference's value. */
	void EditRow(int32 RowIndex, float RowValue);
	/** A volume's check box: clearing it sets the volume to 0, ticking it restores the last level above 0. */
	void CheckVolume(EAcRetailConfigSetting Setting, bool bChecked);
	void Leave();
	void ReleaseRows();
	void ClearSession();
	FAcRetailOptionRows& GetRows() { return *Rows; }
	/** The row index of a retail preference ("Render.FieldOfView"), INDEX_NONE when no row keeps it. */
	static int32 FindPreferenceRow(const TCHAR* Name);
	/** A preference row's value as the page holds it, on the row's scale. */
	float GetPreferenceValue(int32 RowIndex) const;
	/** Parse saved or preview text using the same range and default as its Config row. */
	static float ParsePreferenceValue(const TCHAR* Name, const FString& Text);
	static AcOriginalView::FTexturePreferences ReadTexturePreferences(TFunctionRef<FString(const TCHAR*)> Read);
	FDelegateHandle RegisterPreferencePreview(const TCHAR* Name, TFunction<void(const FString&)> Preview,
		TFunction<void()> Clear);
	void UnregisterPreferencePreview(const TCHAR* Name, FDelegateHandle Handle);

private:
	void BuildRows(const IAcOriginalViewRetailWindow& Window);
	void LoadPreferences();
	void SetPreferenceDraft(int32 RowIndex, float Value);
	void ResetPreferenceDraft();
	void NotifyPreferencePreview(int32 RowIndex) const;
	bool HasSettingChanges() const;
	bool HasPreferenceChanges() const;
	bool CanEdit() const;
	int32 FindResolutionChoice(FIntPoint Resolution) const;

	TSharedRef<FAcRetailOptionRows> Rows = MakeShared<FAcRetailOptionRows>();
	FAcRetailConfigStore Store;
	FAcRetailConfigValues Draft;
	FAcRetailConfigValues Committed;
	FMattekarLocalSettingsValues Defaults;
	/** The Resolution menu's sizes, fixed when the rows are built. */
	TArray<FIntPoint> Resolutions;
	TArray<FIntPoint> ObservedResolutions;
	/** Each row's preference value (rows without one keep 0): as edited, and as last saved. */
	TArray<float> PreferenceDraft;
	TArray<float> PreferenceSaved;
	DECLARE_MULTICAST_DELEGATE_OneParam(FPreferencePreview, const TOptional<FString>&);
	TMap<int32, TSharedPtr<FPreferencePreview>> PreferencePreviews;
	/** Each volume's last value above 0 (world, ambience, interface), which its check box restores; in memory only. */
	float LastVolumes[3] = {0.0f, 0.0f, 0.0f};
	bool bHasSettings = false;
	bool bHasDefaults = false;
	bool bHasPreferences = false;
	bool bRowsBuilt = false;
};
