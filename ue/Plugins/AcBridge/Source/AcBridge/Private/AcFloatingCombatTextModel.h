#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "UObject/NameTypes.h"

enum class EAcFloatingCombatText : uint8;
struct FAcUiCombatHit;
struct FAcUiSystemMessage;
struct FAcUiRadarState;
struct FAcUiVitalChange;
struct FAcUiSelection;

/**
 * #2341 S1: floating damage and miss numbers, as pure rules with no viewport, so they test
 * without one. A combat record becomes a number (MakeNumber), the number finds its anchor
 * (ResolveAnchor), and FAcFloatingCombatTextModel keeps the live numbers: their stacking slots,
 * caps, age and pose. UAcFloatingCombatTextDomain feeds it and paints it. #2341 S3: a heal or periodic
 * tick (the model's vital changes) becomes a number the same way. #2409: an outgoing hit takes its damage
 * type's colour, the killer's line puts a skull over the creature it names, numbers on you hang from your
 * legs and fall, and three filters hide your evades, the hits on you for nothing and your resists. #7374: the
 * target's resist (the server's "X resists your spell", a Magic line) shows over it, and three more filters hide
 * the target's evades, your hits on it for nothing and its resists.
 */
namespace AcFloatingCombatText
{
	/** What colour a number takes (theme roles: Text, AccentStrong, chat.combatIncoming, TextMuted, Positive). */
	enum class ETone : uint8
	{
		Outgoing,
		Critical,
		Incoming,
		Miss,
		/** S3: a heal, either way. */
		Heal,
	};

	/** The number one combat record shows. */
	struct FNumber
	{
		/** You hit them (anchors on them), else they hit you (anchors on you). */
		bool bOutgoing = false;
		bool bCritical = false;
		/** S3: a periodic tick, drawn smaller with no crit pop (the user's 6(a)). */
		bool bPeriodic = false;
		/** #2409: a miss that is a fully resisted spell, not a dodge (on you; #7374 over your target too). */
		bool bResist = false;
		/** #2409: a hit that did no damage ("0"): on you, or (#7374) yours on your target. */
		bool bNoDamage = false;
		/** #2409: the killing blow: a skull over the creature named, no text. */
		bool bKill = false;
		/** #2409: the hit's DAMAGE_TYPE mask (an outgoing hit's colour); 0 when the record has none. */
		int32 DamageType = 0;
		ETone Tone = ETone::Outgoing;
		/** "45", "45!", "-45", "+45", "Evaded", "Resisted". */
		FString Text;
		/** The other party's name; empty for a resist (retail's line carries it, not a name). */
		FString Name;
		/**
		 * v129 (#2409): the other party's object when the record names it (your spell hit or killing blow:
		 * the creature its projectile struck); 0 otherwise, and the name decides.
		 */
		int64 OtherIid = 0;
	};

	/**
	 * The number a combat record shows; false for a record that shows none: prose (bText
	 * without bEvasion: a victim or death line) and a negative amount. A hit shows its amount
	 * ("45", crit "45!"; on you "-45", crit "-45!"; a crit in the crit tone either way); an evasion either way "Evaded"; a resisted
	 * spell (the evasion record that carries retail's line) "Resisted". A magic drain out of stamina or
	 * mana shows none (#2376; the user's 3(a): health only).
	 */
	bool MakeNumber(const FAcUiCombatHit& Hit, FNumber& OutNumber);

	/**
	 * S3: the number a vital change shows; false for stamina and mana (3(a): health only) and for an
	 * amount of 0 (a heal on a full target). A heal reads "+N" in the heal tone either way (a kit's
	 * critical "+N!", with the pop); a loss reads as a hit does ("N" from you, "-N" on you). A periodic
	 * tick is marked bPeriodic and never critical.
	 */
	bool MakeNumber(const FAcUiVitalChange& Change, FNumber& OutNumber);

	/**
	 * #7374: your target's resist. The server says it only as a Magic line, "Drudge Skulker resists your spell"
	 * (re/offsets/chat.md), so the line is the record: an outgoing "Resisted" in the miss tone, named for its
	 * anchor. False for any other line.
	 */
	bool MakeNumber(const FAcUiSystemMessage& Message, FNumber& OutNumber);

	/**
	 * #2409: the killing blow. The killer's line (retail's prose, "Drudge Skulker's last strength withers before
	 * you!": a text record from you) carries no name field, so the creature is the longest of Candidates (the
	 * names you hit lately and the selection's) the line contains; false for any other record or no match.
	 * v129: a spell's killing blow names its creature's object (OtherIid), which is enough without a match.
	 */
	bool MakeKill(const FAcUiCombatHit& Hit, TArrayView<const FString> Candidates, FNumber& OutNumber);

	/** The player's Settings > Interface rows that decide which numbers show. */
	struct FFilters
	{
		/** interface.floating_combat_text (#2341 S2): Both, Outgoing Only, Incoming Only or Off. */
		EAcFloatingCombatText Direction{};
		/** interface.floating_combat_text_misses: every miss-tone number ("Evaded" either way, "Resisted"). */
		bool bShowMisses = true;
		/** #2409: interface.floating_combat_text_hide_self_evades: "Evaded" over you. */
		bool bHideEvadesOnYou = false;
		/** #2409: interface.floating_combat_text_hide_no_damage_taken: a hit on you for "0". */
		bool bHideNoDamageOnYou = false;
		/** #2409: interface.floating_combat_text_hide_self_resists: "Resisted" over you. */
		bool bHideResistsOnYou = false;
		/** #7374: interface.floating_combat_text_hide_target_evades: "Evaded" over your target. */
		bool bHideEvadesOnTarget = false;
		/** #7374: interface.floating_combat_text_hide_no_damage_dealt: your hit on your target for "0". */
		bool bHideNoDamageOnTarget = false;
		/** #7374: interface.floating_combat_text_hide_target_resists: "Resisted" over your target. */
		bool bHideResistsOnTarget = false;
	};

	/**
	 * #2341 S2: whether the player's settings show this number. The first-person rule for numbers on you is
	 * ResolveAnchor's, not this one's. A skull is outgoing.
	 */
	bool IsShown(const FNumber& Number, const FFilters& Filters);

	/**
	 * #2409: the theme token a number's colour comes from. A hit you deal takes its damage type's
	 * (damage.slashing ... damage.nether; damage.unknown for no type, a mixed mask or a vital's), a crit
	 * color.accentStrong, a hit on you chat.combatIncoming, a miss color.textMuted, a heal color.positive.
	 */
	FName ColorToken(ETone Tone, int32 DamageType);

	/**
	 * The object a number rides: on you, the player (none in first person: the user's 7(b) on
	 * #2341); from you, the object the record names (v129: your spell hit, so each creature an area
	 * spell struck gets its own number), else the selection when its name is the record's, else the
	 * nearest radar contact with exactly that name. 0 drops the number.
	 */
	int64 ResolveAnchor(const FNumber& Number, int64 PlayerIid, bool bFirstPerson,
		const FAcUiSelection& Selection, const FAcUiRadarState& Radar);

	/** #2409: a creature you hit lately, so the killing blow finds it after the selection moves on. */
	struct FRecentTarget
	{
		FString Name;
		int64 Iid = 0;
		/** The domain's clock when it was last hit. */
		double Seconds = 0.0;
		/**
		 * Where its head was last seen (world), kept while its actor is mirrored: the creature's object goes
		 * with the killing blow (ACE swaps it for a corpse), so its skull stands where it fell.
		 */
		FVector WorldHead = FVector::ZeroVector;
		bool bHasWorldHead = false;
	};

	/** How long a creature you hit stays a kill candidate. */
	inline constexpr double RecentTargetSeconds = 30.0;
	/** How many recent targets are kept (newest first). */
	inline constexpr int32 MaxRecentTargets = 8;

	/** Note a creature you hit: newest first, one entry per object, the oldest past the cap dropped. */
	void NoteRecentTarget(TArray<FRecentTarget>& Recent, const FString& Name, int64 Iid, double Seconds);

	/** Drop the recent targets older than RecentTargetSeconds at Seconds. */
	void ExpireRecentTargets(TArray<FRecentTarget>& Recent, double Seconds);

	/**
	 * #2409: the object a skull rides: the object the record names (v129, a spell's killing blow), else the
	 * newest recent target of that name (the object you were fighting),
	 * else the last selection of that name (a one-shot kill of a creature never hit before), else what
	 * ResolveAnchor gives an outgoing number of that name. 0 drops it. LastSelection may be null.
	 */
	int64 ResolveKillAnchor(const FNumber& Number, TArrayView<const FRecentTarget> Recent,
		const FRecentTarget* LastSelection, int64 PlayerIid, const FAcUiSelection& Selection,
		const FAcUiRadarState& Radar);
}

/** One live number. */
struct FAcFloatingCombatTextEntry
{
	int64 AnchorIid = 0;
	/** From you (over them), else on you (from your legs: hidden while the view is first person). */
	bool bOutgoing = false;
	/**
	 * Where it starts on its anchor, over the anchor's location, cached at spawn: the head for a number from you
	 * or a skull (AcWorldOverlayAnchor::HeadOffset), your legs for a number on you (LegsOffset, #2409).
	 */
	FVector AnchorOffset = FVector::ZeroVector;
	FString Text;
	AcFloatingCombatText::ETone Tone = AcFloatingCombatText::ETone::Outgoing;
	/** #2409: the hit's damage type (its colour, ColorToken). */
	int32 DamageType = 0;
	/** #2409: a skull, not text. */
	bool bKill = false;
	/**
	 * #2409: AnchorOffset is a world point, not an offset over the anchor's actor (a skull over a creature whose
	 * object has already gone), so it draws without the actor.
	 */
	bool bWorldFixed = false;
	bool bCritical = false;
	/** S3: a periodic tick (smaller, no pop). */
	bool bPeriodic = false;
	/** Seconds since spawn. */
	float Age = 0.0f;
	/** Seconds it shows for. */
	float Life = 0.0f;
	/** Its stacking slot over the anchor (0 = the first). */
	int32 Slot = 0;
	/** Its sideways jitter, alternating per spawn. */
	float JitterX = 0.0f;
};

/** Where a live number draws, relative to its anchor's projected head, in Slate units. */
struct FAcFloatingCombatTextPose
{
	/** Offset from the projected anchor point (negative Y is up). */
	FVector2f Offset = FVector2f::ZeroVector;
	/**
	 * #2409: it hangs below the point (its top on it: a number on you, falling) rather than standing on it (its
	 * baseline on it: a number from you or a skull, rising).
	 */
	bool bBelowAnchor = false;
	float Opacity = 1.0f;
	/** The crit pop: over 1 at spawn, settling to 1. */
	float Scale = 1.0f;
};

/** The live numbers: spawn with stacking and caps, age, expire, pose. */
class FAcFloatingCombatTextModel final
{
public:
	static constexpr float Life = 1.1f;
	static constexpr float CriticalLife = 1.4f;
	/** #2409: a skull stays a little longer. */
	static constexpr float KillLife = 1.8f;
	/** How far a number moves over its life (ease-out): up from a head, down from your legs. */
	static constexpr float RiseUnits = 48.0f;
	/** #2409: a skull drifts up only this far. */
	static constexpr float KillRiseUnits = 16.0f;
	/** #2409: a skull starts this far over the head, clear of the creature's nameplate (seen live: it covered it). */
	static constexpr float KillLiftUnits = 24.0f;
	/** The last share of its life a number fades over. */
	static constexpr float FadeShare = 0.3f;
	static constexpr float JitterUnits = 12.0f;
	/** A number spawned this soon after a younger one on its anchor takes the next slot up. */
	static constexpr float StackWindowSeconds = 0.25f;
	/** How far apart stacking slots start. */
	static constexpr float SlotUnits = 20.0f;
	static constexpr int32 MaxPerAnchor = 5;
	static constexpr int32 MaxTotal = 40;
	/** The crit pop's peak scale and how long it takes to settle. */
	static constexpr float CriticalPopScale = 1.5f;
	static constexpr float CriticalPopSeconds = 0.15f;

	/**
	 * Add a number on AnchorIid, starting at AnchorOffset over its location; past a cap the oldest (on that
	 * anchor, then overall) goes.
	 */
	void Spawn(int64 AnchorIid, const FVector& AnchorOffset, const AcFloatingCombatText::FNumber& Number);
	/** #2409: as Spawn, at a fixed world point that needs no actor (bWorldFixed). */
	void SpawnAtWorld(int64 AnchorIid, const FVector& WorldPoint, const AcFloatingCombatText::FNumber& Number);
	/**
	 * Age every number by Seconds x NumberTimeScale and drop the expired; the recent targets age by Seconds and
	 * drop past their time. #2485: NumberTimeScale is the diagnostic ac.FloatingCombatText.TimeScale (1 for the
	 * player); 0 holds every number where it is so a capture can catch it, and a negative scale counts as 0.
	 */
	void Advance(float Seconds, float NumberTimeScale = 1.0f);
	void Clear();

	/** #2409: remember a creature you hit (a kill candidate), at this model's clock. */
	void NoteTarget(const FString& Name, int64 Iid);
	/** #2409: where a remembered creature's head is now (its actor is still mirrored). */
	void SetTargetHead(int64 Iid, const FVector& WorldHead);
	/** #2409: a remembered creature, or null. */
	const AcFloatingCombatText::FRecentTarget* FindRecentTarget(int64 Iid) const;
	/**
	 * #2409: remember the selection (a kill candidate below every creature you hit) and where its head is, apart
	 * from the recent targets so re-noting it each frame never outranks the creature you hit.
	 */
	void NoteSelection(const FString& Name, int64 Iid, const FVector& WorldHead);
	/** A creature you hit or had selected lately, or null: where a skull stands when the creature's object has gone. */
	const AcFloatingCombatText::FRecentTarget* FindKnownTarget(int64 Iid) const;
	/** #2409: the last selection noted within RecentTargetSeconds, or null. */
	const AcFloatingCombatText::FRecentTarget* GetLastSelection() const;

	const TArray<FAcFloatingCombatTextEntry>& GetEntries() const { return Entries; }
	/** #2409: the creatures you hit lately, newest first. */
	const TArray<AcFloatingCombatText::FRecentTarget>& GetRecentTargets() const { return RecentTargets; }
	bool IsEmpty() const { return Entries.IsEmpty(); }

	static FAcFloatingCombatTextPose PoseFor(const FAcFloatingCombatTextEntry& Entry);

private:
	/** Oldest first. */
	TArray<FAcFloatingCombatTextEntry> Entries;
	/** #2409: newest first. */
	TArray<AcFloatingCombatText::FRecentTarget> RecentTargets;
	/** The selections noted, newest first: Early Auto Target moves on before the killer's line lands (#10461). */
	TArray<AcFloatingCombatText::FRecentTarget> RecentSelections;
	/** Seconds advanced since the last Clear (the recent targets' clock). */
	double ClockSeconds = 0.0;
	/** Flips per spawn so neighbouring numbers lean opposite ways. */
	bool bJitterRight = true;
};
