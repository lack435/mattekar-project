#pragma once

#include "AcInputBindingProfiles.h"
#include "AcLocalSettingsScope.h"

class FConfigCacheIni;

class ACBRIDGE_API FAcInputBindingStore
{
public:
	bool Load(FAcInputBindingProfiles& OutProfiles, FString& OutWarning);
	/** #3699: whether the account scope Load resolved has bindings saved (Load's preset did not seed them). */
	bool HasSavedBindings() const { return bHasSavedBindings; }
	bool StageForSave(const FAcInputBindingProfiles& Profiles, FString& OutError) const;
	const FAcLocalAccountScope& GetScope() const { return Scope; }
	FString DescribeResolvedBindings(const FAcInputBindingSet& Bindings) const;
	/** Move Social off an older schema's shipped default (P in 1, J in 2) onto O, loaded from
	 *  FromSchema; left unbound when another action already has O. True when it migrated. */
	static bool MigrateOldSocialDefault(int32 FromSchema, FAcInputBindingSet& Bindings, FString& OutWarning);
	/** #3698: give an older schema's empty item_shortcut.1-9 second key plain 1-9 where nothing conflicts. */
	static bool MigrateItemShortcutNumberKeys(int32 FromSchema, FAcInputBindingSet& Bindings);
	/** #5940: give an older schema's view toggle F7 in its first empty slot where nothing conflicts. */
	static bool MigrateOriginalViewToggleKey(int32 FromSchema, FAcInputBindingSet& Bindings);
	/** #8410: give an older schema's empty second gait modifier key RightShift where nothing conflicts. */
	static bool MigrateRightShiftGaitModifier(int32 FromSchema, FAcInputBindingSet& Bindings);
	/** #10473: give an older schema's Examine Selected, with no key at all, T where nothing conflicts. */
	static bool MigrateExamineKey(int32 FromSchema, FAcInputBindingSet& Bindings);

private:
	friend struct FAcInputBindingStoreTestAccess;
	/** Settings' binding tests give the store a writable scope without an account on disk. */
	friend struct FAcSettingsWidgetTestAccess;

	/**
	 * Load's and StageForSave's work against one config section, so a test can use its own cache. An account with no
	 * section starts from BasePreset (#3699: the machine's chosen preset).
	 */
	static bool LoadSection(FConfigCacheIni& Config, const FString& Section, const FString& Filename,
		EAcInputPreset BasePreset, FAcInputBindingProfiles& OutProfiles, FString& OutWarning);
	static bool LoadNamedProfiles(FConfigCacheIni& Config, const FString& Section, const FString& Filename,
		int32 SchemaVersion, FAcInputBindingProfiles& OutProfiles, FString& OutWarning);
	static void LoadBindings(FConfigCacheIni& Config, const FString& Section, const FString& Filename,
		const FString& Prefix, int32 SchemaVersion, FAcInputBindingSet& OutBindings, FString& OutWarning);
	static void StageSection(FConfigCacheIni& Config, const FString& Section, const FString& Filename,
		const FAcInputBindingProfiles& Profiles);
	static void StageBindings(FConfigCacheIni& Config, const FString& Section, const FString& Filename,
		const FString& Prefix, const FAcInputBindingSet& Bindings);
	static FString ConfigKey(FName ActionId, EAcInputBindingDevice Device,
		EAcInputBindingSlot Slot);
	FAcLocalAccountScope Scope;
	bool bHasSavedBindings = false;
};
