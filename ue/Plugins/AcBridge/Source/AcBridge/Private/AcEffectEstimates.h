#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/Function.h"

/**
 * #2345 S1 ("My Casts"): estimated effects on nameplates, as pure rules with no bridge or viewport, so they test
 * without one. The spell table is the player's own DAT export (spell_effects.json, datpipe export-spell-effects in
 * the Local set): the client never says how long another creature's enchantment lasts, so the estimate is the DAT
 * duration from the moment the player's Magic line arrived (re/offsets/chat.md "Estimated effects (#2345)": the line
 * precedes its target script by 0-6 ms; no augmentation seen). The parser reads the player's own Magic lines; the
 * book keeps per target and spell category the strongest estimate. UAcNameplateDomain feeds and draws them.
 *
 * #2345 S2 ("All Observed"): the v134 play-script-type ring shows every landed spell's TargetEffect on any creature,
 * with the speed of its first scarab (I 0.05 ... V 0.6, VI-VIII 1.0). ResolveObserved maps one to the spell families
 * that play it (the export's target_effect index) at that level; FCastPairing binds the player's own Magic line to the
 * object of the script that follows it, and hands the scripts no line claimed on to the observed path.
 */
namespace AcEffectEstimates
{
	/** CSpellBase's beneficial bit (ACE SpellFlags.Beneficial): a spell without it is harmful. */
	inline constexpr uint32 BeneficialBit = 0x0004u;
	/** CSpellBase's self-targeted bit (ACE SpellFlags.SelfTargeted): never cast on another, so never observed on one. */
	inline constexpr uint32 SelfTargetedBit = 0x0008u;

	/** The play scripts a dispel shows on its target (ACE PlayScript DispelLife / DispelCreature / DispelAll). */
	inline constexpr uint32 DispelLifeScript = 0x92u;
	inline constexpr uint32 DispelCreatureScript = 0x93u;
	inline constexpr uint32 DispelAllScript = 0x94u;
	/** The DAT schools a dispel script reaches (ACE MagicSchool): Life 2, Creature 4. */
	inline constexpr uint32 LifeSchool = 2u;
	inline constexpr uint32 CreatureSchool = 4u;

	/** One spell from spell_effects.json (only a DurationSeconds over 0 is ever estimated). */
	struct FSpell
	{
		uint32 SpellId = 0;
		FString Name;
		/** The stacking family: every level of one line shares it (0: none, keyed by the spell itself). */
		uint32 Category = 0;
		int32 Power = 0;
		double DurationSeconds = 0.0;
		uint32 TargetEffect = 0;
		uint32 Bitfield = 0;
		uint32 IconId = 0;
		/** #2345 S2: the speed its scripts play at (its first scarab's); 0 when the export predates the field. */
		float Speed = 0.0f;
		/** #2345 S2: its school (ACE MagicSchool); 0 when unknown. */
		uint32 School = 0;

		bool IsHarmful() const { return (Bitfield & BeneficialBit) == 0u; }
		/** A timed spell another can cast on a target, so its TargetEffect may be seen played there. */
		bool IsObservable() const
		{
			return DurationSeconds > 0.0 && TargetEffect != 0u && (Bitfield & SelfTargetedBit) == 0u;
		}
	};

	/** The player's spells by id and by exact name. Empty when the export is missing (the feature shows nothing). */
	class FSpellTable
	{
	public:
		/** The largest spell_effects.json read (the real one is well under a megabyte). */
		static constexpr int64 MaxFileBytes = 16 * 1024 * 1024;

		/** Parse spell_effects.json's text; false (and the table emptied) on a malformed document. */
		bool LoadFromJson(const FString& Text, FString& OutError);
		/** Read and parse the file at Path; false when it is missing or malformed. */
		bool LoadFromFile(const FString& Path, FString& OutError);
		void Add(const FSpell& Spell);
		void Reset();

		const FSpell* Find(uint32 SpellId) const { return Spells.Find(SpellId); }
		const FSpell* FindByName(const FString& Name) const;
		/** #2345 S2: the observable spells (IsObservable) whose TargetEffect is ScriptType, by id; null for none. */
		const TArray<uint32>* FindByTargetEffect(uint32 ScriptType) const { return ByTargetEffect.Find(ScriptType); }
		bool IsEmpty() const { return Spells.IsEmpty(); }
		int32 Num() const { return Spells.Num(); }

	private:
		TMap<uint32, FSpell> Spells;
		/** Exact name -> the spell id (the first by id when two spells share a name). */
		TMap<FString, uint32> ByName;
		/** TargetEffect -> the observable spells that play it, in id order. */
		TMap<uint32, TArray<uint32>> ByTargetEffect;
	};

	/** What one of the player's Magic lines says. */
	enum class ELineKind : uint8
	{
		/** Not a line the estimator reads. */
		None,
		/** "You cast X on Y[...]" (Y not "yourself"). */
		Cast,
		/** "Y resists your spell": nothing landed. */
		Resist,
		/** "Your spell fizzled.": nothing landed. */
		Fizzle,
	};

	/** How a landed cast met what was already on the target (the line's tail). */
	enum class ECastOutcome : uint8
	{
		Landed,
		/** ", refreshing X": the same spell again. */
		Refreshing,
		/** ", surpassing X": a stronger spell over X. */
		Surpassing,
		/** ", but it is surpassed by X": a stronger X stays. */
		SurpassedBy,
	};

	struct FParsedLine
	{
		ELineKind Kind = ELineKind::None;
		FString SpellName;
		/** The target as the line names it (display name only: never an id). */
		FString TargetName;
		ECastOutcome Outcome = ECastOutcome::Landed;
		/** The other spell the tail names (refreshing / surpassing / surpassed by). */
		FString OtherSpellName;
		/** "and dispel: A, B, and C": the spells removed, as the line lists them. */
		TArray<FString> Dispelled;
	};

	/**
	 * Read one Magic line. IsSpellName decides where the spell's name ends in "You cast X on Y" (a name may itself hold
	 * " on "). A cast on yourself, a line with an unknown spell and anything else is None.
	 */
	FParsedLine ParseLine(const FString& Line, TFunctionRef<bool(const FString&)> IsSpellName);

	/** Where an estimate came from. */
	enum class ESource : uint8
	{
		/** The player's own Magic line: the spell is exact. */
		Own,
		/** #2345 S2: a spell effect seen on the target: the family is a guess at best, the level from its speed. */
		Observed,
	};

	/** #2345 S2: an observed level that is exact (I-V) stops here; above it the speed reads 1.0 for VI, VII and VIII. */
	inline constexpr int32 HighestExactLevel = 5;
	/** The level "VI or higher" (speed 1.0). */
	inline constexpr int32 SixOrHigherLevel = 6;

	/** #2345 S2: the level a script's speed says (1-5 exact, SixOrHigherLevel for VI-VIII), 0 for a speed no scarab sends. */
	int32 LevelFromSpeed(float Speed);

	/** #2345 S2: what one observed script stands for. */
	struct FObservation
	{
		/** The candidate shown: the shortest duration among them (ties: the lowest id). 0: nothing to estimate. */
		uint32 SpellId = 0;
		/** The book key: the family's when one family plays the script, else one shared by the script type. */
		uint64 Key = 0;
		/** The level from the speed (LevelFromSpeed). */
		int32 Level = 0;
		/** How many other spell families play the same script at that level (0: the family is certain). */
		int32 OtherFamilies = 0;

		bool IsValid() const { return SpellId != 0u; }
	};

	/**
	 * Map a script seen on a target (its PScriptType and speed) to the spells that play it: the observable spells with
	 * that TargetEffect at the speed's level (a spell whose speed the export does not know stays a candidate). With
	 * bHarmfulOnly (a player: the user's "debuffs only"), a script a buff also plays at that level is no guess at all
	 * (#2345 S3: another's buffs on players stay hidden, never shown as a debuff). One family: its spell at that level, the
	 * shortest when several (">= VI", or variants). Several families: the shortest of them all, keyed by the script
	 * (the user's default: an ambiguous level or family takes the shortest candidate duration, so an estimate never
	 * outlasts the effect it stands for), with OtherFamilies saying how uncertain it is.
	 */
	FObservation ResolveObserved(const FSpellTable& Table, uint32 ScriptType, float Speed, bool bHarmfulOnly);

	/**
	 * #2345 S3: Archmage's Endurance. Each of up to five augmentations lengthens every spell a player casts by 20% of its
	 * DAT duration (ACE EnchantmentManager: not a weapon spell, not a damage-over-time one), so a factor runs from 1 to 2.
	 */
	inline constexpr double DurationAugmentationStep = 0.2;
	inline constexpr double MaxDurationFactor = 2.0;

	/**
	 * #2345 S3: the duration factor one of the player's OWN timed effects shows (its caster is the player): its duration
	 * over the spell's DAT duration, clamped to [1, MaxDurationFactor] and rounded to the augmentation's steps. 0 when
	 * it says nothing (a spell the table does not time, or no duration).
	 */
	double DurationFactorFromEffect(const FSpellTable& Table, uint32 SpellId, double EffectDurationSeconds);

	/** One estimated effect on one target. */
	struct FEstimate
	{
		uint32 SpellId = 0;
		uint32 Category = 0;
		int32 Power = 0;
		bool bHarmful = true;
		double StartSeconds = 0.0;
		double ExpirySeconds = 0.0;
		ESource Source = ESource::Own;
		/** #2345 S2, Observed only: the level from the speed (LevelFromSpeed) and the other families it may be. */
		int32 ObservedLevel = 0;
		int32 OtherFamilies = 0;

		double RemainingSeconds(double Now) const { return ExpirySeconds > Now ? ExpirySeconds - Now : 0.0; }
		/** Time left over the whole duration, 0 to 1 (an effect pin's drain). */
		float Fill(double Now) const;
	};

	/**
	 * Every target's estimates, keyed by target and spell category (one per stacking family). An own cast follows the
	 * server's verdict on the stacking rule: a stronger spell ("surpassing") replaces the estimate, the same spell
	 * ("refreshing") restarts its clock, a weaker one ("but it is surpassed by") leaves the stronger one alone; a
	 * dispel removes the spells it names; "but it is surpassed by" a stronger spell drops a weaker estimate of the family
	 * (#2345 S3). Estimates end at their expiry, when their target leaves the roster or dies (RemoveTarget), and all at
	 * once through a portal or on bridge loss (Clear).
	 */
	class FBook
	{
	public:
		/** Apply one parsed line about TargetIid (0: the target could not be bound; nothing changes) at Now. */
		void Apply(uint32 TargetIid, const FParsedLine& Line, const FSpellTable& Table, double Now);
		/**
		 * #2345 S2: apply one observed script's meaning to TargetIid at Now. The server's stacking rule as seen from
		 * outside: a weaker spell than the one estimated changes nothing (a surpassed cast still plays its effect), the
		 * same spell restarts the clock (an own estimate stays own), anything else replaces the estimate.
		 */
		void ApplyObserved(uint32 TargetIid, const FObservation& Observation, const FSpellTable& Table, double Now);
		/** #2345 S2: an observed dispel script: TargetIid's estimates of that school go (DispelAllScript: every one). */
		void ApplyDispelScript(uint32 TargetIid, uint32 ScriptType, const FSpellTable& Table);
		/**
		 * #2345 S3 (My Casts, where observed estimates are not shown): another caster's script of the same family at a
		 * higher power than the player's own estimate there means that cast surpassed it, so the own estimate goes (its
		 * new clock is not known). Anything else changes nothing.
		 */
		void ApplySurpassingSighting(uint32 TargetIid, const FObservation& Observation, const FSpellTable& Table);
		/** #2345 S3: TargetIid's estimates go (it died: a creature's enchantments end with it, a player's mostly too). */
		void RemoveTarget(uint32 TargetIid) { Targets.Remove(TargetIid); }
		/**
		 * #2345 S3: the factor the player's own casts last (DurationFactorFromEffect; 1 unaugmented). It lengthens own
		 * estimates from the next cast on and survives Clear (it belongs to the character, not to the targets).
		 */
		void SetOwnDurationFactor(double Factor) { OwnDurationFactor = FMath::Clamp(Factor, 1.0, MaxDurationFactor); }
		double GetOwnDurationFactor() const { return OwnDurationFactor; }
		/** Drop every estimate whose time is up at Now. */
		void Expire(double Now);
		/** Keep only targets in Present (the roster); call only with a valid roster. */
		void RetainTargets(const TSet<int64>& Present);
		void Clear() { Targets.Reset(); }

		/** Target's estimates, harmful first, each group soonest-ending first (ties by spell id). */
		TArray<FEstimate> GetSorted(uint32 TargetIid) const;
		bool HasAny(uint32 TargetIid) const;
		int32 NumTargets() const { return Targets.Num(); }

	private:
		/** Per target: the category key (the spell id with the high bit when the category is 0) -> estimate. */
		TMap<uint32, TMap<uint64, FEstimate>> Targets;
		double OwnDurationFactor = 1.0;
	};

	/** The plate's icon row: at most MaxIcons icons, then "+N" for the rest. */
	inline constexpr int32 MaxIcons = 4;

	struct FIconRow
	{
		TArray<FEstimate> Shown;
		/** How many more estimates than the row shows (the "+N"). */
		int32 More = 0;
	};

	FIconRow MakeIconRow(const TArray<FEstimate>& Sorted);

	/** "~2:10" (M:SS) or "~1:05:00" (H:MM:SS), whole seconds rounded up. */
	FString FormatRemaining(double Seconds);

	/** "Fire Vulnerability Other VI -- estimated, ~2:10 left (from your cast)". */
	FString TooltipLine(const FString& SpellName, double RemainingSeconds, ESource Source);
	/**
	 * The line for one estimate: an own cast's as above; an observed one names the candidate shown ("or higher" past
	 * V, "level unknown" for an odd speed, "or N other spell lines" when several families play it) and says it was
	 * "estimated from a spell effect; level and time uncertain".
	 */
	FString TooltipLine(const FString& SpellName, double RemainingSeconds, const FEstimate& Estimate);

	/** #2345 S2: one script the ring showed, as the pairing holds it. */
	struct FScriptSighting
	{
		uint32 ObjectId = 0;
		/**
		 * #2661: the creature wielding ObjectId (the client's v95 child attachment), 0 when the script played on the
		 * creature itself. An item spell cast on a creature (Blood Loather, Turn Blade, Brittlemail ...) lands on its
		 * wielded weapon or shield, and its script plays there: the estimate belongs on the wielder's plate.
		 */
		uint32 WielderId = 0;
		uint32 ScriptType = 0;
		float Speed = 0.0f;
		double ArrivedSeconds = 0.0;

		/** The creature whose plate the script is about: the wielder of an item, else the object itself. */
		uint32 GetTargetId() const { return WielderId != 0u ? WielderId : ObjectId; }
	};

	/** #2345 S2: one of the player's own landed casts waiting for its target's script. */
	struct FPendingCast
	{
		FParsedLine Line;
		/** The spell's TargetEffect (0: none known; the cast takes its fallback at once). */
		uint32 TargetEffect = 0;
		/** S1's binding (the selection, name-checked; else the one creature of that name) taken when the line came. */
		uint32 FallbackIid = 0;
		/**
		 * #2661: whether a creature the player can see bears the line's target name. An item spell's line names the
		 * wielded item ("You cast Blood Loather I on Knife"), never the creature: such a line (false) binds by the
		 * wielder of the item its script played on instead.
		 */
		bool bNamesCreature = true;
		/** #2661: the player's recent selections when the line came (newest first): the wielders an item line may bind. */
		TArray<uint32> RecentSelections;
		double ArrivedSeconds = 0.0;
	};

	/**
	 * #2345 S2: the player's Magic line and the target script that follows it 0-6 ms later (one batch; re/offsets/chat.md
	 * "Estimated effects"). A line takes the first held script of its spell's TargetEffect on an object of the name the
	 * line gives, seen within WindowSeconds of the line (either side), so of two same-named creatures the one the spell
	 * landed on gets it and a stale sighting never does; a line that finds none within
	 * WindowSeconds falls back to S1's binding. A script no line claims within the window is handed on as observed (the
	 * line can reach the reader a tick after its script, so scripts wait too).
	 *
	 * #2661: a line that names no creature (bNamesCreature false) names a wielded item: it takes a script of its
	 * TargetEffect on an item whose wielder is one of its RecentSelections, and the cast is about that wielder; when the
	 * items of two such wielders played it, it takes neither. A line that names a creature never takes an item's script.
	 */
	class FCastPairing
	{
	public:
		static constexpr double WindowSeconds = 0.5;
		/** The scripts held at once; past it the oldest go on unpaired. */
		static constexpr int32 MaxScripts = 256;

		void AddCast(const FPendingCast& Cast) { Casts.Add(Cast); }
		void AddScript(const FScriptSighting& Script);
		/**
		 * Pair what can be paired at Now. OutCasts: each cast and the object it is about (the script's, else its
		 * fallback; a cast with neither is dropped). OutObserved: the scripts no line claimed, now past the window.
		 * NameOf gives an object's display name (null: unknown).
		 */
		void Resolve(double Now, TFunctionRef<const FString*(uint32)> NameOf, TArray<TPair<uint32, FPendingCast>>& OutCasts,
			TArray<FScriptSighting>& OutObserved);
		void Reset();
		int32 NumCasts() const { return Casts.Num(); }
		int32 NumScripts() const { return Scripts.Num(); }

	private:
		TArray<FPendingCast> Casts;
		TArray<FScriptSighting> Scripts;
	};

	/**
	 * The object a parsed cast is about (S0: the line names the target only by display name). The cast was issued on
	 * the player's selection, so RecentSelections (newest first: the selection now, then the ones before it within a
	 * cast's time) are tried first: the one on the Roster (object, name) under TargetName wins; two or more of that
	 * name (a switch between same-named creatures mid-cast) drop it. Else the one roster entry of that name, if
	 * exactly one; else 0 (dropped: never a guess between same-named creatures).
	 */
	uint32 BindTarget(const FString& TargetName, const TArray<uint32>& RecentSelections,
		const TArray<TPair<uint32, FString>>& Roster);
}
