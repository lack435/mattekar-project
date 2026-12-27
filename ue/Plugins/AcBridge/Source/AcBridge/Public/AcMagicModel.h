#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "AcMagicModel.generated.h"

UENUM(BlueprintType)
enum class EAcMagicEffectClassification : uint8
{
	Beneficial = 0,
	Harmful = 1,
	Unclassified = 2,
};

UENUM(BlueprintType)
enum class EAcMagicEffectLifetime : uint8
{
	Timed = 0,
	SourceSustained = 1,
	Unknown = 2,
};

USTRUCT(BlueprintType)
struct FAcMagicSpellValue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int64 SpellId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int64 IconId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int32 Level = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int32 School = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int32 Power = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int32 BaseMana = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") float BaseRange = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") float RangePerSkill = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") float DurationSeconds = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int32 DisplayOrder = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") bool bLearned = false;
	/** The client's helpful bit (CSpellBase bitfield 0x04), the rule the Effects tab classifies by. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") bool bHelpful = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") FString Description;
	/** The client's CSpellBase bitfield: its icon's fill (0x10 Reversed) and corner mark (0x08, 0x2000; #2334). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int32 Bitfield = 0;
	/** The client's spell target mask (CSpellBase NonComponentTargetType, e.g. 0x10 Creature; #9857). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int32 TargetType = 0;
	/** Retail's scarab level (1-10; 0 unknown), which keys the icon's level bubble (#2334). Level is the spell level I-VIII. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int32 ScarabLevel = 0;
	/** The client's spell category (CSpellBase): every level of a spell line shares it, as do some sibling lines. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int64 Category = 0;
	/**
	 * A learned spell's line ("Frost Bolt" for Icy Torment too), which the Spellbook lists it under and its search
	 * matches; empty when no name in its line says one, and for a spell not learned (AcMagicSpellOrder::Arrange).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") FString LineName;
};

USTRUCT(BlueprintType)
struct FAcMagicEffectValue
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int64 RawEnchantmentId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int64 SpellId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int64 SourceObjectId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") EAcMagicEffectClassification Classification = EAcMagicEffectClassification::Unclassified;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") EAcMagicEffectLifetime Lifetime = EAcMagicEffectLifetime::Unknown;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") float DurationSeconds = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") float RemainingSeconds = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") FString Description;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int64 IconId = 0;
	/** The effect's spell definition's bitfield and scarab level, which compose its icon (#2334). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int32 Bitfield = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int32 ScarabLevel = 0;
	/**
	 * #2190: the enchantment's spell category (the client's Enchantment +0x0C); every level of a spell line
	 * shares it, so it keys an effect pin. 0 when the client gives none.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int64 Category = 0;
	/**
	 * #2190: the enchantment's power level (Enchantment +0x10), the spell's power (50, 100, ... 400): which of
	 * two effects in one category wins. Not ScarabLevel (1-10, the icon's bubble) nor the spell level (I-VIII).
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Magic") int32 PowerLevel = 0;
};

/** ADR 0046 P3-14c: whether one of an item's spells is known to be working. Never "inactive": the
 *  model sees only the player's effects, so an unmatched item spell stays Unknown. */
enum class EAcItemSpellActivity : uint8
{
	Unknown,
	Active,
};

/** ADR 0046 P3-14c: one of an item's spells as the Magic model knows it (UAcMagicModel::DescribeItemSpell). */
struct FAcItemSpellStatus
{
	/** The client SpellID with the active flag split off. */
	int64 SpellId = 0;
	/** Listed with the active flag (0x80000000): an enchantment on the item rather than one of its own
	 *  spells -- the client panel lists these under "Enchantments". */
	bool bEnchantment = false;
	/** The catalog definition (name, level, icon), or null when the Magic channel has no name for it.
	 *  Points into the model: valid until its next snapshot. */
	const FAcMagicSpellValue* Spell = nullptr;
	EAcItemSpellActivity Activity = EAcItemSpellActivity::Unknown;
	/** A timed effect on the player matches; RemainingSeconds is as of UAcMagicModel::GetObservedSeconds. */
	bool bTimed = false;
	float RemainingSeconds = 0.0f;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FAcOnMagicChanged);

/** ADR 0035 Blueprint-facing, client-authoritative read-only Magic model. */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcMagicModel final : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintPure, Category = "Mattekar|Magic")
	int32 GetMagicModelVersion() const { return 2; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Magic")
	bool IsConnected() const { return bConnected; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Magic")
	bool IsValid() const { return bValid; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Magic")
	int64 GetPlayerObjectId() const { return PlayerObjectId; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Magic")
	int64 GetGeneration() const { return Generation; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Magic")
	TArray<FAcMagicSpellValue> GetSpells() const { return Spells; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Magic")
	TArray<FAcMagicEffectValue> GetEffects() const { return Effects; }
	const TArray<FAcMagicSpellValue>& GetSpellValues() const { return Spells; }
	const TArray<FAcMagicEffectValue>& GetEffectValues() const { return Effects; }
	bool AreEffectsAvailable() const { return bEffectsAvailable; }
	bool ShouldDisplayEffectDurations() const { return bDisplayEffectDurations; }
	/** The learned spells' indices into GetSpellValues in the Spellbook's order: by line, then level (AcMagicSpellOrder). */
	const TArray<int32>& GetSpellbookOrder() const { return SpellbookOrder; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Magic")
	FString GetStatusMessage() const { return StatusMessage; }

	/**
	 * ADR 0046 P3-14c: the catalog definition for SpellId -- a learned spell, an active effect's, or
	 * one an appraised item names -- or null. Points into the model: valid until its next snapshot.
	 * The native session resolves any spell of the DAT's table here (SpellSource), so an item's spells keep
	 * their names whatever else is appraised (#9325); only the bridge lists an item's spells in the snapshot.
	 */
	const FAcMagicSpellValue* FindSpell(int64 SpellId) const;
	/** The player's active effects of SpellId (a spell can be layered), in snapshot order. */
	TArray<const FAcMagicEffectValue*> FindEffects(int64 SpellId) const;
	/**
	 * How ListedSpell (an entry of FAcUiInventoryDetail::Spells, active flag included) on item ItemIid
	 * stands: its name, and Active when the model shows it working -- an item's own spell by an effect
	 * the item sustains on the player; an enchantment on the item always (the server lists only those
	 * in force), timed by the longest matching timed effect on the player when the item is wielded.
	 */
	FAcItemSpellStatus DescribeItemSpell(int64 ItemIid, int64 ListedSpell, bool bItemWielded) const;
	/**
	 * Platform seconds at which the client took the current snapshot's countdowns: the basis for
	 * RemainingSeconds. Its arrival less its age (#2370), so a reader that starts after the snapshot
	 * was published (a PIE restart) does not show the full time left again.
	 */
	double GetObservedSeconds() const { return ObservedSeconds; }
	/**
	 * True when the latest snapshot changed only catalog definitions the spellbook does not list (an
	 * appraised item's spell names): the learned spells and the effects are as before, apart from
	 * countdowns. A window listing those need not re-list.
	 */
	bool WasLastChangeCatalogOnly() const { return bLastChangeCatalogOnly; }

	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Magic")
	FAcOnMagicChanged OnMagicChanged;

private:
	friend class UAcMagicDomain;
	/** Automation tests populate the model without a bridge (Private/AcUiModelTestAccess.h). */
	friend struct FAcUiModelTestAccess;
	/** AgeSeconds: how long before now the client took the effects' RemainingSeconds (#2370). */
	void ReplaceSnapshot(uint32 InPlayerIid, uint64 InGeneration,
		TArray<FAcMagicSpellValue>&& InSpells,
		TArray<FAcMagicEffectValue>&& InEffects, double AgeSeconds, bool bInEffectsAvailable = true);
	/** The effects' countdowns were taken AgeSeconds before now (#2387): no other change, no broadcast. */
	void RebaseEffectCountdowns(double AgeSeconds);
	void SetDisplayEffectDurations(bool bDisplay);
	void SetUnavailable(const FString& Message);
	/** Where FindSpell looks up a spell the snapshot does not list: the domain's, or none. */
	using FSpellSource = TFunction<bool(int64 SpellId, FAcMagicSpellValue& Out)>;
	void SetSpellSource(FSpellSource Source) { SpellSource = MoveTemp(Source); }

	UPROPERTY(Transient) bool bConnected = false;
	UPROPERTY(Transient) bool bValid = false;
	bool bEffectsAvailable = false;
	bool bDisplayEffectDurations = true;
	UPROPERTY(Transient) int64 PlayerObjectId = 0;
	UPROPERTY(Transient) int64 Generation = 0;
	UPROPERTY(Transient) FString StatusMessage;
	UPROPERTY(Transient) TArray<FAcMagicSpellValue> Spells;
	UPROPERTY(Transient) TArray<FAcMagicEffectValue> Effects;
	/** SpellId -> index into Spells. */
	TMap<int64, int32> SpellIndex;
	FSpellSource SpellSource;
	/** What SpellSource answered, by id: only spells someone looked up, so never more than the DAT's table holds. */
	mutable TMap<int64, TUniquePtr<FAcMagicSpellValue>> SourcedSpells;
	TArray<int32> SpellbookOrder;
	double ObservedSeconds = 0.0;
	bool bLastChangeCatalogOnly = false;
};
