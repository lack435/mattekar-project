#pragma once

#include "AcDomain.h"
#include "AcUiPlayerTypes.h"
#include "Misc/Optional.h"
#include "AcUiPlayer.generated.h"

class UAcCharacterModel;
class UAcInventoryDomain;
class UAcMagicModel;
class UAcUiInventoryModel;
struct FAcMagicSpellValue;
struct FAcNativeCastSnapshot;

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FAcUiOnPlayerChanged);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAcUiOnCastEnded, const FAcUiCastResult&, Result);

/**
 * #10576, UiModelVersion 17: the player's own character for mods (UAcUiModel::GetPlayer): effects, spells, stats, items,
 * and what a mod that acts for the player needs. Published like UAcUiModel: additive only.
 *
 * Each getter answers false while its data is not loaded (at login, between worlds), and true with an empty list when
 * there is nothing. Each event also comes when its data loads and when the player leaves the world. An action answers
 * true when the request was sent, by the same path as our own windows; the server still decides. Casting is
 * UAcUiModel::CastSpell.
 */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcUiPlayer final : public UAcDomain
{
	GENERATED_BODY()

public:
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;
	void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	void OnBridgeLost() override;

	// Callable, not pure: Blueprint evaluates a pure node again for every step of a loop over its list.

	/** The enchantments on the player, with the time left as of this call. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Player")
	bool GetActiveEffects(TArray<FAcUiEffect>& OutEffects) const;

	/** The spells the player has learned. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Player")
	bool GetKnownSpells(TArray<FAcUiSpell>& OutSpells) const;

	/** One spell, learned or not (bKnown); false also when the client does not know the id. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Player")
	bool FindSpell(int64 SpellId, FAcUiSpell& OutSpell) const;

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Player")
	bool GetAttributes(TArray<FAcUiStat>& OutAttributes) const;

	/** The most health, stamina and mana the player can have. What they have now is UAcUiModel::GetVitals. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Player")
	bool GetMaximumVitals(TArray<FAcUiStat>& OutVitals) const;

	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Player")
	bool GetSkills(TArray<FAcUiSkill>& OutSkills) const;

	/** Every item the player owns: in the main pack, in the side packs and worn. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Player")
	bool GetItems(TArray<FAcUiItem>& OutItems) const;

	/** One owned item; false also when the player does not own it. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Player")
	bool FindItem(int64 Iid, FAcUiItem& OutItem) const;

	/** What the player is doing as of this call: after a CastSpell that answered true, bCasting is already true. */
	UFUNCTION(BlueprintCallable, BlueprintPure = false, Category = "Mattekar|UI|Player")
	bool GetActivity(FAcUiPlayerActivity& OutActivity) const;

	/** Wear or wield an owned item where it belongs. Refused for one already worn, and while an item action is pending. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Player")
	bool EquipItem(int64 Iid);

	/** Put a worn item back in the pack. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Player")
	bool UnequipItem(int64 Iid);

	/**
	 * Use an owned item (a potion, a gem). Gear is worn with EquipItem instead. An item used on
	 * something (a healing kit) asks the player for the target. Refused while such a question is open.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Player")
	bool UseItem(int64 Iid);

	/**
	 * Enter this combat mode; asking for the current one changes nothing. Magic needs a wielded caster: without one the
	 * player is told so. False when the client cannot be asked for a mode (activity's bCastingKnown is false too).
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|UI|Player")
	bool RequestCombatMode(EAcUiCombatMode Mode);

	/** An effect came, went or was renewed. Time running down is no change. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Player")
	FAcUiOnPlayerChanged OnEffectsChanged;

	/** A spell was learned or forgotten. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Player")
	FAcUiOnPlayerChanged OnKnownSpellsChanged;

	/** An attribute, a maximum vital or a skill changed. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Player")
	FAcUiOnPlayerChanged OnStatsChanged;

	/** An owned item came, went, moved, was worn or taken off, or changed. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Player")
	FAcUiOnPlayerChanged OnItemsChanged;

	/** Something GetActivity answers changed. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Player")
	FAcUiOnPlayerChanged OnActivityChanged;

	/** A cast ended (any player or mod cast, and any plugin cast sent to the server). The activity already says so. */
	UPROPERTY(BlueprintAssignable, Category = "Mattekar|UI|Player")
	FAcUiOnCastEnded OnCastEnded;

private:
	/** Automation tests run it without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;

	struct FEffect
	{
		/** Its RemainingSeconds stays 0 here. */
		FAcUiEffect Value;
		/** Platform seconds. */
		double ExpiresAt = 0.0;
	};

	void Bind(UAcMagicModel* InMagic, UAcCharacterModel* InCharacter, UAcUiInventoryModel* InInventory);
	void Unbind();
	/** The models' part of a frame. */
	void Refresh();
	void RefreshEffects();
	void RefreshKnownSpells();
	void RefreshStats();
	void RefreshItems();
	/** The activity's and the casts' part of a frame. */
	void ApplyActivity(const FAcUiPlayerActivity& Current, const FAcNativeCastSnapshot* Casts);
	/** Not in the world: everything is unloaded. */
	void Clear();
	/** OutCasts is filled when the activity says casting is known. */
	bool ReadActivity(FAcUiPlayerActivity& OutActivity, FAcNativeCastSnapshot& OutCasts) const;
	/** The owner of the actions when Iid is an owned item and the player is in the world, else null. */
	UAcInventoryDomain* FindInventoryFor(int64 Iid, FAcUiItem& OutItem) const;
	static FAcUiSpell MakeSpell(const FAcMagicSpellValue& Spell);

	UFUNCTION() void HandleMagicChanged();
	UFUNCTION() void HandleCharacterChanged();
	UFUNCTION() void HandleInventoryChanged();

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcMagicModel> Magic = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcCharacterModel> Character = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcUiInventoryModel> Inventory = nullptr;

	bool bInWorld = false;
	bool bMagicDirty = true;
	bool bCharacterDirty = true;
	bool bInventoryDirty = true;
	/** The magic model's countdown basis the effects were read at: it moves without a broadcast. */
	double EffectsObservedSeconds = 0.0;

	// Unset while not loaded.
	TOptional<TArray<FEffect>> Effects;
	TOptional<TArray<int64>> KnownSpellIds;
	TOptional<TArray<FAcUiItem>> Items;
	bool bStatsLoaded = false;
	TArray<FAcUiStat> Attributes;
	TArray<FAcUiStat> MaximumVitals;
	TArray<FAcUiSkill> Skills;
	TOptional<FAcUiPlayerActivity> Activity;
	/** The last cast result handed on; unset until the first look in this world. */
	TOptional<uint32> LastCastSequence;
};
